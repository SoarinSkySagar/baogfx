// Monochrome OLED controllers: SSD1306, SH1106, SH1107. 1 bit per pixel, stored
// in "pages" of 8 rows (one byte = 8 vertical pixels, bit 0 at the top). They
// work on SPI (DC line) or I2C (control byte 0x00 / 0x40).
//
// Apps still draw on an RGB565 canvas; flush() thresholds it (lit = brighter
// than half) and packs it into pages. Rotation and mirroring are done in that
// step, in software, since these chips can only flip, not rotate.
//
// SSD1306 / SH1106 sequences follow the ones in common use (Adafruit); SH1107
// follows xous-core's sh1107.rs (Baosec). None is tested on hardware here.

#include "internal.h"

static void geometry(bg_display_t *d) {
    const bg_panel_t *p = d->panel;
    int swap = d->cfg.rotation & 1;
    d->w = swap ? p->height : p->width;
    d->h = swap ? p->width : p->height;
    d->xoff = d->yoff = 0;
    d->orient = 0;
}

static void orientation(bg_display_t *d) { (void)d; }  // done in software, at flush time

static void hw_reset(bg_display_t *d) {
    if (BG_PIN_NONE(d->cfg.reset)) return;  // most I2C modules have no reset pin
    bus_pin_output(d->cfg.reset);
    bus_pin_write(d->cfg.reset, 1); bg_sleep_ms(2);
    bus_pin_write(d->cfg.reset, 0); bg_sleep_ms(10);
    bus_pin_write(d->cfg.reset, 1); bg_sleep_ms(10);
}

static void invert(bg_display_t *d, int on) {
    uint8_t c = on ? 0xA7 : 0xA6;
    bg_cmds(d, &c, 1);
}

static void sleep_(bg_display_t *d, int asleep) {
    uint8_t c = asleep ? 0xAE : 0xAF;
    bg_cmds(d, &c, 1);
}

static int contrast(bg_display_t *d, int level) {
    if (level < 0) level = 0;
    if (level > 255) level = 255;
    uint8_t c[2] = { 0x81, (uint8_t)level };
    bg_cmds(d, c, 2);
    return level;
}

// =============================================================================================
// Canvas -> pages, with software rotation and mirroring
// =============================================================================================
static int lit(uint16_t c) {
    int r = (c >> 11) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
    return (r * 77 + g * 150 + b * 29) >> 8 >= 128;
}

// Panel pixel (px, py) shows canvas pixel (x, y): the inverse of rotating the
// canvas clockwise onto the panel, then the mirrors.
static int canvas_at(bg_display_t *d, int px, int py) {
    int pw = d->panel->width, ph = d->panel->height, x, y;
    switch (d->cfg.rotation & 3) {
    case 0: x = px; y = py; break;
    case 1: x = py; y = pw - 1 - px; break;
    case 2: x = pw - 1 - px; y = ph - 1 - py; break;
    default: x = ph - 1 - py; y = px; break;
    }
    if (d->cfg.mirror_x) x = d->w - 1 - x;
    if (d->cfg.mirror_y) y = d->h - 1 - y;
    uint16_t *row = bg_canvas_row(&d->canvas, y);
    return row && x >= 0 && x < d->w && lit(row[x]);
}

void bg_mono_page(bg_display_t *d, int page, int columns, uint8_t *out) {
    for (int col = 0; col < columns; col++) {
        uint8_t b = 0;
        for (int bit = 0; bit < 8; bit++)
            if (canvas_at(d, col, page * 8 + bit)) b |= (uint8_t)(1u << bit);
        out[col] = b;
    }
}

