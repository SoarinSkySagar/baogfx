// SPI bus: SPIM2 pins (PC0 SCK, PC1 MOSI, PC3 CS) plus a DC line.
//   * commands always go out bit-banged over GPIO;
//   * pixel data goes through SPIM2 + uDMA from IFRAM (the framebuffer, or the
//     staging buffer for converted data), or over GPIO when DMA is off.
// Why commands never use the SPIM: the uDMA reports "done" before the last byte
// has left the wire (see xous-core sh1107.rs), so flipping DC right after a
// SPIM-sent command corrupts it. That blanked our panel on the board.
// Register layout and command encoding follow xous-core/libs/bao1x-hal/src/udma.

#include "internal.h"

#define SCK_BIT  (1u << 0)
#define MOSI_BIT (1u << 1)
#define CS_BIT   (1u << 3)

int bus_err;
int bus_use_dma;
static bg_pin_t dc_pin = { 0xFF, 0xFF };
static uint16_t c_shadow;  // port C output latch: SCK, MOSI, CS (and maybe DC) live here

// ---- pins -------------------------------------------------------------------------------
void bus_pin_output(bg_pin_t p) {
    if (BG_PIN_NONE(p)) return;
    BG_AFSEL(p.port, p.pin) &= (uint16_t)~(3u << ((p.pin % 8) * 2));
    BG_GPIO_OE(p.port) |= (uint16_t)(1u << p.pin);
}

void bus_pin_input(bg_pin_t p) {
    if (BG_PIN_NONE(p)) return;
    BG_AFSEL(p.port, p.pin) &= (uint16_t)~(3u << ((p.pin % 8) * 2));
    BG_GPIO_OE(p.port) &= (uint16_t)~(1u << p.pin);
}

void bus_pin_write(bg_pin_t p, int v) {
    if (BG_PIN_NONE(p)) return;
    uint16_t m = (uint16_t)(1u << p.pin);
    if (p.port == BG_PORT_C) {
        c_shadow = BG_GPIO_OUT(BG_PORT_C);
        c_shadow = v ? (c_shadow | m) : (c_shadow & (uint16_t)~m);
        BG_GPIO_OUT(BG_PORT_C) = c_shadow;
    } else if (v) {
        BG_GPIO_OUT(BG_PORT_B) |= m;
    } else {
        BG_GPIO_OUT(BG_PORT_B) &= (uint16_t)~m;
    }
}

int bus_pin_read(bg_pin_t p) {
    if (BG_PIN_NONE(p)) return 0;
    return (BG_GPIO_IN(p.port) >> p.pin) & 1;
}

void spi_set_dc(bg_pin_t dc) { dc_pin = dc; }

static void cs(int level) {
    c_shadow = level ? (c_shadow | CS_BIT) : (c_shadow & (uint16_t)~CS_BIT);
    BG_GPIO_OUT(BG_PORT_C) = c_shadow;
}

// ---- bit-banged SPI, mode 0, MSB first ----------------------------------------------------
static void bb_byte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        uint16_t base = c_shadow & (uint16_t)~(SCK_BIT | MOSI_BIT);
        if (b & (1u << i)) base |= MOSI_BIT;
        BG_GPIO_OUT(BG_PORT_C) = base;
        BG_GPIO_OUT(BG_PORT_C) = base | SCK_BIT;
        c_shadow = base | SCK_BIT;
    }
    c_shadow &= (uint16_t)~SCK_BIT;
    BG_GPIO_OUT(BG_PORT_C) = c_shadow;
}

// =============================================================================================
// SPIM2 + uDMA
// =============================================================================================
#define UDMA_CG   (*(volatile uint32_t *)0x50100000u)
#define SPIM2     0x50107000u
#define R(off)    (*(volatile uint32_t *)(SPIM2 + (off)))
#define TX_SADDR  0x10
#define TX_SIZE   0x14
#define TX_CFG    0x18
#define CMD_SADDR 0x20
#define CMD_SIZE  0x24
#define CMD_CFG   0x28
#define CFG_EN 0x10u
#define CFG_BP 0x80u  // backpressure; the Xous driver always sets it
#define SZ8    0x0u
#define SZ16   0x2u
#define SZ32   0x4u

// IFRAM: the only memory the uDMA can read. Rows never straddle the two banks.
#define IFRAM0    0x50000000u
#define IFRAM1    0x50020000u
#define IFRAM_END 0x50040000u
#define FB_START  (IFRAM0 + 0x800u)                       // first 2 KB: the SDK's UART
#define CMD_BUF   (IFRAM_END - 0x100u)                     // 16-byte SPIM command list
#define STAGING   (CMD_BUF - BG_STAGING_BYTES)             // converted rows / OLED pages
#define FB_LIMIT1 STAGING
#define MAX_ROWS 480
#define MAX_CHUNKS 24
#define MAX_DMA_BYTES 65534u  // the DMA size register is 16 bits

static uint32_t row_addr[MAX_ROWS];
static struct { uint32_t addr, bytes; } chunk[MAX_CHUNKS];
static int nchunks;
static uint32_t total_bytes;
static unsigned spi_div = 2;
static uint32_t chunk_timeout_ms = 300;

uint8_t *bg_staging(void) { return (uint8_t *)STAGING; }
uint32_t fb_capacity(void) { return (IFRAM1 - FB_START) + (FB_LIMIT1 - IFRAM1); }

int fb_layout(int w, int h) {
    if (h > MAX_ROWS || w <= 0 || h <= 0) return -1;
    uint32_t stride = (uint32_t)w * 2, addr = FB_START, limit = IFRAM1;
    for (int y = 0; y < h; y++) {
        if (addr + stride > limit) {
            if (limit != IFRAM1) return -1;  // both banks full
            addr = IFRAM1;
            limit = FB_LIMIT1;
            if (addr + stride > limit) return -1;
        }
        row_addr[y] = addr;
        addr += stride;
    }
    nchunks = 0;
    total_bytes = 0;
    for (int y = 0; y < h; y++) {
        total_bytes += stride;
        if (nchunks && row_addr[y] == chunk[nchunks - 1].addr + chunk[nchunks - 1].bytes &&
            chunk[nchunks - 1].bytes + stride <= MAX_DMA_BYTES) {
            chunk[nchunks - 1].bytes += stride;
        } else {
            if (nchunks == MAX_CHUNKS) return -1;
            chunk[nchunks].addr = row_addr[y];
            chunk[nchunks].bytes = stride;
            nchunks++;
        }
    }
    return 0;
}

uint16_t *fb_row(int y) { return (uint16_t *)row_addr[y]; }
