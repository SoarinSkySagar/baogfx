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

static int busy_tx(void) { return R(TX_SADDR) != 0; }
static int busy_cmd(void) { return R(CMD_SADDR) != 0; }

static void wait_cmd(void) {
    uint32_t t = bg_now_ms();
    while (busy_cmd()) if (bg_now_ms() - t > chunk_timeout_ms) { bus_err |= 1; return; }
}
static void wait_tx(void) {
    uint32_t t = bg_now_ms();
    while (busy_tx()) if (bg_now_ms() - t > chunk_timeout_ms) { bus_err |= 2; return; }
}

static void send_cmds(const uint32_t *c, int n) {
    volatile uint32_t *buf = (volatile uint32_t *)CMD_BUF;
    wait_cmd();
    for (int i = 0; i < n; i++) buf[i] = c[i];
    R(CMD_SADDR) = CMD_BUF;
    R(CMD_SIZE) = (uint32_t)n * 4;
    R(CMD_CFG) = CFG_EN | SZ32 | CFG_BP;
}

static uint32_t c_start(void) { return 1u << 28; }  // CS0
static uint32_t c_end(void) { return 9u << 28; }
// TxData, MSB first; the length field holds at most 65,536 words
static uint32_t c_tx(unsigned bits, uint32_t words) { return (6u << 28) | ((bits - 1) << 16) | (words - 1); }

static int pins_spim;
static void pins_to_spim(void) {
    if (pins_spim) return;
    uint16_t af = BG_AFSEL(BG_PORT_C, 0) & (uint16_t)~((3u << 0) | (3u << 2) | (3u << 6));
    BG_AFSEL(BG_PORT_C, 0) = af | (2u << 0) | (2u << 2) | (2u << 6);
    pins_spim = 1;
}
static void pins_to_gpio(void) {
    if (!pins_spim) return;
    BG_AFSEL(BG_PORT_C, 0) &= (uint16_t)~((3u << 0) | (3u << 2) | (3u << 6));
    pins_spim = 0;
}

void bus_gpio_mode(void) {
    if (!bus_use_dma) return;
    dma_wait();
    pins_to_gpio();
}

void dma_init(unsigned div) {
    spi_div = div;
    chunk_timeout_ms = (MAX_DMA_BYTES * 8u * div) / 50000u * 2u + 50u;
    UDMA_CG |= 1u << 6;  // SPIM2 clock
    uint32_t cfg = div & 0xFF;  // CPOL 0, CPHA 0, clock divider
    send_cmds(&cfg, 1);
    wait_cmd();
}

// ---- streaming the IFRAM framebuffer (fast path) ---------------------------------------------
enum { MODE_FRAME, MODE_RECT };
static int active, mode, next, nseg, end_sent;
static int rect_x, rect_y, rect_w;
static uint32_t started, timeout_ms;

static void feed(void) {
    uint32_t addr, bytes;
    if (mode == MODE_FRAME) { addr = chunk[next].addr; bytes = chunk[next].bytes; }
    else { addr = row_addr[rect_y + next] + (uint32_t)rect_x * 2; bytes = (uint32_t)rect_w * 2; }
    next++;
    uint32_t c = c_tx(16, bytes / 2);
    send_cmds(&c, 1);
    R(TX_SADDR) = addr;
    R(TX_SIZE) = bytes;
    R(TX_CFG) = CFG_EN | SZ16 | CFG_BP;
}

static void begin(int m, int segments, uint32_t bytes) {
    wait_cmd();
    wait_tx();
    pins_to_spim();
    bus_pin_write(dc_pin, 1);  // pixel data
    uint32_t s = c_start();
    send_cmds(&s, 1);
    wait_cmd();
    mode = m;
    nseg = segments;
    next = 0;
    end_sent = 0;
    active = 1;
    started = bg_now_ms();
    timeout_ms = (bytes * 8u * spi_div) / 50000u * 2u + 200u;
    feed();
}

void dma_frame(void) { begin(MODE_FRAME, nchunks, total_bytes); }

void dma_rect(int x, int y, int w, int h) {
    rect_x = x; rect_y = y; rect_w = w;
    begin(MODE_RECT, h, (uint32_t)w * (uint32_t)h * 2);
}

void dma_poll(void) {
    if (!active) return;
    if (busy_tx() || busy_cmd()) {
        if (bg_now_ms() - started > timeout_ms) { bus_err |= 4; active = 0; }
        return;
    }
    if (next < nseg) {
        feed();
    } else if (!end_sent) {
        uint32_t e = c_end();
        send_cmds(&e, 1);
        end_sent = 1;
    } else {
        active = 0;
    }
}

int dma_busy(void) { dma_poll(); return active; }
void dma_wait(void) { while (dma_busy()) {} }

// Blocking 8-bit DMA of bytes that already sit in IFRAM (e.g. the staging buffer).
static void dma_bytes(const uint8_t *p, int n) {
    wait_cmd();
    wait_tx();
    pins_to_spim();
    uint32_t s = c_start();
    send_cmds(&s, 1);
    wait_cmd();
    for (int done = 0; done < n;) {
        int len = n - done > 32768 ? 32768 : n - done;
        uint32_t c = c_tx(8, (uint32_t)len);
        send_cmds(&c, 1);
        R(TX_SADDR) = (uint32_t)(p + done);
        R(TX_SIZE) = (uint32_t)len;
        R(TX_CFG) = CFG_EN | SZ8 | CFG_BP;
        wait_tx();
        done += len;
    }
    uint32_t e = c_end();
    send_cmds(&e, 1);
    wait_cmd();
}

// ---- the bus interface ---------------------------------------------------------------------------
static int spi_init(bg_display_t *d) {
    spi_set_dc(d->cfg.dc);
    bus_pin_output(BG_PC(0));
    bus_pin_output(BG_PC(1));
    bus_pin_output(BG_PC(3));
    bus_pin_output(d->cfg.dc);
    c_shadow = BG_GPIO_OUT(BG_PORT_C);
    c_shadow = (uint16_t)((c_shadow | CS_BIT) & ~(SCK_BIT | MOSI_BIT));  // CS high, SCK low
    BG_GPIO_OUT(BG_PORT_C) = c_shadow;
    return 0;
}

static int in_ifram(const void *p) {
    uint32_t a = (uint32_t)(uintptr_t)p;
    return a >= IFRAM0 && a < IFRAM_END;
}

static void spi_write(bg_display_t *d, int data, const uint8_t *b, int n) {
    (void)d;
    if (n <= 0) return;
    bus_gpio_mode();
    bus_pin_write(dc_pin, data);
    if (data && bus_use_dma && in_ifram(b) && n >= 32) {
        dma_bytes(b, n);
        return;
    }
    c_shadow = BG_GPIO_OUT(BG_PORT_C);
    cs(0);
    for (int i = 0; i < n; i++) bb_byte(b[i]);
    cs(1);
}

const struct bg_bus bg_bus_spi = { "SPI", spi_init, spi_write };
