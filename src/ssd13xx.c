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

// =============================================================================================
// SSD1306: horizontal addressing, the whole frame in one data transfer
// =============================================================================================
static void ssd1306_init(bg_display_t *d) {
    hw_reset(d);
    int h = d->panel->height;
    uint8_t seq[] = {
        0xAE,                    // display off
        0xD5, 0x80,              // clock divide / oscillator
        0xA8, (uint8_t)(h - 1),  // multiplex ratio
        0xD3, 0x00,              // display offset
        0x40,                    // start line 0
        0x8D, 0x14,              // charge pump on (internal VCC)
        0x20, 0x00,              // horizontal addressing
        0xA1,                    // segment remap (column 127 = SEG0)
        0xC8,                    // COM scan from the bottom
        0xDA, d->panel->variant, // COM pins: 0x12 for 64 rows, 0x02 for 32
        0xD9, 0xF1,              // pre-charge
        0xDB, 0x40,              // VCOMH deselect
        0xA4,                    // show RAM
        0x2E,                    // scrolling off
    };
    bg_cmds(d, seq, sizeof seq);
    contrast(d, d->cfg.contrast);
    invert(d, d->invert);
    sleep_(d, 0);
}

static void ssd1306_flush(bg_display_t *d, int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;  // always the whole (tiny) frame
    int cols = d->panel->width, pages = d->panel->height / 8;
    uint8_t *buf = bg_staging();
    for (int p = 0; p < pages; p++) bg_mono_page(d, p, cols, buf + p * cols);
    uint8_t addr[] = { 0x21, 0x00, (uint8_t)(cols - 1), 0x22, 0x00, (uint8_t)(pages - 1) };
    bg_cmds(d, addr, sizeof addr);
    d->bus->write(d, 1, buf, cols * pages);
}

const struct bg_controller bg_ctrl_ssd1306 = {
    "SSD1306", BG_BUS_SPI | BG_BUS_I2C, geometry, ssd1306_init, orientation, ssd1306_flush, 0,
    invert, 0, sleep_, 0, contrast,
};

// =============================================================================================
// SH1106: 132-column RAM, the 128 visible columns start at 2; page addressing only
// =============================================================================================
static void sh1106_init(bg_display_t *d) {
    hw_reset(d);
    uint8_t seq[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0xAD, 0x8B,  // DC-DC on
        0xA1, 0xC8, 0xDA, 0x12,
        0xD9, 0x22, 0xDB, 0x35, 0xA4,
    };
    bg_cmds(d, seq, sizeof seq);
    contrast(d, d->cfg.contrast);
    invert(d, d->invert);
    sleep_(d, 0);
}

static void sh1106_flush(bg_display_t *d, int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;
    int cols = d->panel->width, pages = d->panel->height / 8, off = d->panel->offset_x;
    uint8_t *buf = bg_staging();
    for (int p = 0; p < pages; p++) {
        bg_mono_page(d, p, cols, buf);
        uint8_t a[] = { (uint8_t)(0xB0 | p), (uint8_t)(off & 0x0F), (uint8_t)(0x10 | (off >> 4)) };
        bg_cmds(d, a, sizeof a);
        d->bus->write(d, 1, buf, cols);
    }
}

const struct bg_controller bg_ctrl_sh1106 = {
    "SH1106", BG_BUS_SPI | BG_BUS_I2C, geometry, sh1106_init, orientation, sh1106_flush, 0,
    invert, 0, sleep_, 0, contrast,
};

// =============================================================================================
// SH1107 128x128: column addressing as in xous-core (each column = 16 bytes down)
// =============================================================================================
static void sh1107_init(bg_display_t *d) {
    hw_reset(d);
    uint8_t seq[] = {
        0xAE,        // display off
        0xAD, 0x80,  // DC-DC settings
        0xDC, 0x00,  // start line 0
        0xD3, 0x00,  // display offset 0
        0x21,        // column addressing
        0xA0,        // segment remap off
        0xC8,        // COM scan inverted
        0xA8, 0x7F,  // multiplex 128
        0xD5, 0x60,  // clock divider 1, oscillator +5 %
        0xD9, 0x22,  // charge periods
        0xDB, 0x35,  // VCOMH deselect
        0xB0,        // page 0
        0xA4,        // show RAM
    };
    bg_cmds(d, seq, sizeof seq);
    contrast(d, d->cfg.contrast);
    invert(d, d->invert);
    sleep_(d, 0);
}

static void sh1107_flush(bg_display_t *d, int x, int y, int w, int h) {
    (void)x; (void)y; (void)w; (void)h;
    int cols = d->panel->width, pages = d->panel->height / 8;  // 128 x 16
    uint8_t *buf = bg_staging();                                 // [page][column]
    for (int p = 0; p < pages; p++) bg_mono_page(d, p, cols, buf + p * cols);
    uint8_t *col = buf + pages * cols;                           // one column's 16 bytes
    for (int c = 0; c < cols; c++) {
        for (int p = 0; p < pages; p++) col[p] = buf[p * cols + c];
        uint8_t a[] = { 0xB0, (uint8_t)(c & 0x0F), (uint8_t)(0x10 | ((c >> 4) & 0x07)) };
        bg_cmds(d, a, sizeof a);
        d->bus->write(d, 1, col, pages);
    }
}

const struct bg_controller bg_ctrl_sh1107 = {
    "SH1107", BG_BUS_SPI | BG_BUS_I2C, geometry, sh1107_init, orientation, sh1107_flush, 0,
    invert, 0, sleep_, 0, contrast,
};

// ---- presets: { name, controller, w, h, ram_w, ram_h, off_x, off_y, invert, bgr, format, variant }
const bg_panel_t bg_panel_ssd1306_128x64 = { "SSD1306 128x64 OLED", &bg_ctrl_ssd1306, 128, 64, 128, 64, 0, 0, 0, 0, BG_MONO, 0x12 };
const bg_panel_t bg_panel_ssd1306_128x32 = { "SSD1306 128x32 OLED", &bg_ctrl_ssd1306, 128, 32, 128, 32, 0, 0, 0, 0, BG_MONO, 0x02 };
const bg_panel_t bg_panel_sh1106_128x64 = { "SH1106 128x64 OLED", &bg_ctrl_sh1106, 128, 64, 132, 64, 2, 0, 0, 0, BG_MONO, 0 };
const bg_panel_t bg_panel_sh1107_128x128 = { "SH1107 128x128 OLED", &bg_ctrl_sh1107, 128, 128, 128, 128, 0, 0, 0, 0, BG_MONO, 0 };
