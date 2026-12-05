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
