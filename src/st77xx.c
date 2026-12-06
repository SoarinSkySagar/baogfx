// The ST77xx / ILI9xxx family: colour TFT controllers on SPI that share the
// MADCTL / CASET / RASET / RAMWR command set. ST7789, ST7735, ILI9341 (RGB565)
// and ILI9488 (RGB666 over SPI). They differ in their power-up sequences,
// refresh-rate tables and wire format; geometry and windows are shared.
//
// Init sequences: ST7789 is the one proven on the board; the others follow the
// sequences in common use (Adafruit / TFT_eSPI) and are not tested on hardware.

#include "internal.h"

// MADCTL bits
#define MY  0x80  // RAM rows run backwards
#define MX  0x40  // RAM columns run backwards
#define MV  0x20  // exchange rows and columns
#define BGR 0x08

// MX / MY mirror the RAM's physical columns / rows. MV makes logical x run along
// RAM rows. A mirrored RAM axis puts the visible window at the far end of it.
// (Checked against TFT_eSPI's offsets for the 135x240 ST7789 in tests.)
static void geometry(bg_display_t *d) {
    static const uint8_t rot[4] = { 0, MV | MX, MX | MY, MV | MY };
    const bg_panel_t *p = d->panel;
    uint8_t m = rot[d->cfg.rotation & 3];
    int swap = (m & MV) != 0;
    if (d->cfg.mirror_x) m ^= swap ? MY : MX;  // flip logical x
    if (d->cfg.mirror_y) m ^= swap ? MX : MY;  // flip logical y
    if (d->bgr) m |= BGR;
    d->orient = m;

    int col0 = (m & MX) ? p->ram_width - p->width - p->offset_x : p->offset_x;
    int row0 = (m & MY) ? p->ram_height - p->height - p->offset_y : p->offset_y;
    if (!swap) { d->w = p->width;  d->h = p->height; d->xoff = col0; d->yoff = row0; }
    else       { d->w = p->height; d->h = p->width;  d->xoff = row0; d->yoff = col0; }
}

static void orientation(bg_display_t *d) { bg_cmd(d, 0x36, &d->orient, 1); }  // MADCTL

static void window(bg_display_t *d, int x0, int y0, int x1, int y1) {
    x0 += d->xoff; x1 += d->xoff; y0 += d->yoff; y1 += d->yoff;
    uint8_t ca[4] = { (uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1 };
    uint8_t ra[4] = { (uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1 };
    bg_cmd(d, 0x2A, ca, 4);  // CASET
    bg_cmd(d, 0x2B, ra, 4);  // RASET
    bg_cmd(d, 0x2C, 0, 0);   // RAMWR
}

static void invert(bg_display_t *d, int on) { bg_cmd(d, on ? 0x21 : 0x20, 0, 0); }

static void sleep_(bg_display_t *d, int asleep) {
    if (asleep) {
        bg_cmd(d, 0x28, 0, 0);  // DISPOFF
        bg_cmd(d, 0x10, 0, 0);  // SLPIN
        bg_sleep_ms(5);
    } else {
        bg_cmd(d, 0x11, 0, 0);  // SLPOUT
        bg_sleep_ms(120);
        bg_cmd(d, 0x29, 0, 0);  // DISPON
    }
}

static void tearing(bg_display_t *d, int on) {
    uint8_t mode = 0;  // V-blank only
    if (on) bg_cmd(d, 0x35, &mode, 1);  // TEON
    else bg_cmd(d, 0x34, 0, 0);         // TEOFF
}

static void hw_reset(bg_display_t *d) {
    bus_pin_output(d->cfg.reset);
    bus_pin_write(d->cfg.reset, 1); bg_sleep_ms(5);
    bus_pin_write(d->cfg.reset, 0); bg_sleep_ms(20);
    bus_pin_write(d->cfg.reset, 1); bg_sleep_ms(150);
}

// A command list: cmd, nargs, args...; 0xFF ends it. 0xFE n = sleep n*10 ms.
static void run(bg_display_t *d, const uint8_t *s) {
    while (*s != 0xFF) {
        if (*s == 0xFE) { bg_sleep_ms(s[1] * 10u); s += 2; continue; }
        bg_cmd(d, s[0], s + 2, s[1]);
        s += 2 + s[1];
    }
}

static int nearest(const uint8_t *table, int n, int hz) {
    int best = 0, err = 1000;
    for (int i = 0; i < n; i++) {
        int e = table[i] > hz ? table[i] - hz : hz - table[i];
        if (e < err) { err = e; best = i; }
    }
    return best;
}

static void common_tail(bg_display_t *d) {
    orientation(d);
    invert(d, d->invert);
    if (d->ctrl->refresh) d->refresh_hz = d->ctrl->refresh(d, d->cfg.refresh_hz);
    if (d->cfg.tear_sync) tearing(d, 1);
    bg_cmd(d, 0x13, 0, 0);  // NORON
    bg_cmd(d, 0x29, 0, 0);  // DISPON
}

// =============================================================================================
// ST7789 (tested on the board)
// =============================================================================================
// FRCTRL2 (0xC6) frame rates, ST7789V datasheet table
static const uint8_t st7789_hz[32] = {
    119, 111, 105, 99, 94, 90, 86, 82, 78, 75, 72, 69, 67, 64, 62, 60,
    58, 57, 55, 53, 52, 50, 49, 48, 46, 45, 44, 43, 42, 41, 40, 39,
};
static int st7789_refresh(bg_display_t *d, int hz) {
    uint8_t v = (uint8_t)nearest(st7789_hz, 32, hz);
    bg_cmd(d, 0xC6, &v, 1);
    return st7789_hz[v];
}
static void st7789_init(bg_display_t *d) {
    hw_reset(d);
    bg_cmd(d, 0x01, 0, 0); bg_sleep_ms(150);  // SWRESET
    bg_cmd(d, 0x11, 0, 0); bg_sleep_ms(120);  // SLPOUT
    uint8_t colmod = 0x55;                    // RGB565
    bg_cmd(d, 0x3A, &colmod, 1);
    common_tail(d);
}
const struct bg_controller bg_ctrl_st7789 = {
    "ST7789", BG_BUS_SPI, geometry, st7789_init, orientation, bg_flush_rgb, window,
    invert, st7789_refresh, sleep_, tearing, 0,
};

