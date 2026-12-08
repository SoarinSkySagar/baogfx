// Internal interfaces between the baogfx source files. Not part of the API.
#ifndef BAOGFX_INTERNAL_H
#define BAOGFX_INTERNAL_H

#include "baogfx.h"

// ---- GPIO registers (16-bit), from baochip-sdk/src/gpio.rs. Port B = 0, C = 1 ----
#define BG_GPIO_OUT(port) (*(volatile uint16_t *)(0x5012f134u + 4u * (port)))
#define BG_GPIO_OE(port)  (*(volatile uint16_t *)(0x5012f14cu + 4u * (port)))
#define BG_GPIO_PU(port)  (*(volatile uint16_t *)(0x5012f164u + 4u * (port)))
#define BG_GPIO_IN(port)  (*(volatile uint16_t *)(0x5012f17cu + 4u * (port)))
#define BG_AFSEL(port, pin) (*(volatile uint16_t *)(0x5012f008u + 8u * (port) + ((pin) >= 8 ? 4u : 0u)))
#define BG_PIN_NONE(p) ((p).port == 0xFF)

// ---- a bus: how bytes travel (plug-in point #1) ------------------------------------
struct bg_bus {
    const char *name;
    int (*init)(bg_display_t *d);  // 0 ok
    // Send bytes as commands (data = 0) or as data (data = 1). SPI: DC line.
    // I2C: one transaction with control byte 0x00 / 0x40.
    void (*write)(bg_display_t *d, int data, const uint8_t *bytes, int n);
};
extern const struct bg_bus bg_bus_spi, bg_bus_i2c;

// ---- a controller driver: what the bytes mean (plug-in point #2) --------------------
struct bg_controller {
    const char *name;
    int buses;  // BG_BUS_SPI | BG_BUS_I2C it can be used on
    // From d->cfg and d->panel, compute d->w, d->h, d->xoff, d->yoff, d->orient.
    void (*geometry)(bg_display_t *d);
    void (*init)(bg_display_t *d);         // reset + power-up + apply all settings
    void (*orientation)(bg_display_t *d);  // send what geometry computed
    // Send part of the framebuffer, converting to the wire format. Every controller
    // has one; the SPI + DMA + RGB565 fast path in display.c bypasses it.
    void (*flush)(bg_display_t *d, int x, int y, int w, int h);
    // Only for controllers that use the generic RGB window + stream (else NULL).
    void (*window)(bg_display_t *d, int x0, int y0, int x1, int y1);
    void (*invert)(bg_display_t *d, int on);
    int (*refresh)(bg_display_t *d, int hz);  // returns the real rate; NULL: not supported
    void (*sleep)(bg_display_t *d, int asleep);
    void (*tearing)(bg_display_t *d, int on);  // NULL: no TE output
    int (*contrast)(bg_display_t *d, int level);  // NULL: not supported
};

// ---- the display instance -------------------------------------------------------------
struct bg_display {
    bg_config_t cfg;
    const bg_panel_t *panel;
    const struct bg_controller *ctrl;
    const struct bg_bus *bus;
    int w, h;          // canvas size, after rotation
    int xoff, yoff;    // RAM address offset of the visible area, after rotation
    uint8_t orient;    // controller orientation register (MADCTL on ST77xx)
    int invert, bgr;   // resolved from config / panel defaults
    int format;        // wire format
    unsigned spi_div;  // SCK = 50 MHz / spi_div
    int refresh_hz;
    int direct;        // 1: SPI + DMA + RGB565 straight from the IFRAM framebuffer
    uint16_t *ram_fb;  // framebuffer in RAM (cfg.framebuffer), else NULL (IFRAM)
    bg_canvas_t canvas;
    // console
    int con_col, con_row;
    uint16_t con_fg, con_bg;
    // timing and stats
    uint32_t last_present, frames, fps_t0, fps_count;
    int fps;
    int sending;
    uint32_t send_start, last_send_ms;
    int backlight, dimmed, asleep;
};

// Helpers for controllers.
static inline void bg_cmd(bg_display_t *d, uint8_t c, const uint8_t *args, int n) {
    d->bus->write(d, 0, &c, 1);  // command byte
    if (n) d->bus->write(d, 1, args, n);  // its arguments are data (ST77xx style)
}
static inline void bg_cmds(bg_display_t *d, const uint8_t *seq, int n) {
    d->bus->write(d, 0, seq, n);  // all command bytes (SSD13xx style)
}
// Generic RGB flush for window-based controllers: window(), then rows converted to
// d->format and written as data through a staging buffer.
void bg_flush_rgb(bg_display_t *d, int x, int y, int w, int h);
// Mono OLED page conversion: fills out[] with the 8 vertical pixels of (column, page)
// for every column, in panel coordinates (after software rotation). 1 = lit.
void bg_mono_page(bg_display_t *d, int page, int columns, uint8_t *out);
// Staging buffer for converted rows and OLED pages (IFRAM on the board). A build may set
// -DBG_STAGING_BYTES=n; the default is 4 KB.
uint8_t *bg_staging(void);
#ifndef BG_STAGING_BYTES
#define BG_STAGING_BYTES 4096
#endif

// ---- bus_spi.c: GPIO bit-bang and the SPIM2 uDMA ------------------------------------------
void bus_pin_output(bg_pin_t p);
void bus_pin_input(bg_pin_t p);
void bus_pin_write(bg_pin_t p, int v);
int bus_pin_read(bg_pin_t p);
void bus_gpio_mode(void);  // wait for the DMA, hand the SPI pins back to GPIO
void spi_set_dc(bg_pin_t dc);

int fb_layout(int w, int h);  // place framebuffer rows in IFRAM; 0 or -1
uint16_t *fb_row(int y);
uint32_t fb_capacity(void);   // bytes of IFRAM available for a framebuffer

void dma_init(unsigned div);
void dma_frame(void);
void dma_rect(int x, int y, int w, int h);
void dma_poll(void);
int dma_busy(void);
void dma_wait(void);
extern int bus_err;
extern int bus_use_dma;

uint32_t bg_now_ms(void);
void bg_sleep_ms(uint32_t ms);

#endif
