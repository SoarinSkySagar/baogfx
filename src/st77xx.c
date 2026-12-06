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

// =============================================================================================
// ST7735 / ST7735S (sequence after Adafruit's "Rcmd" lists)
// =============================================================================================
static const uint8_t st7735_seq[] = {
    0x01, 0, 0xFE, 15,                         // SWRESET
    0x11, 0, 0xFE, 25,                         // SLPOUT
    0xB1, 3, 0x01, 0x2C, 0x2D,                 // FRMCTR1
    0xB2, 3, 0x01, 0x2C, 0x2D,                 // FRMCTR2
    0xB3, 6, 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D,  // FRMCTR3
    0xB4, 1, 0x07,                             // INVCTR
    0xC0, 3, 0xA2, 0x02, 0x84,                 // PWCTR1
    0xC1, 1, 0xC5,                             // PWCTR2
    0xC2, 2, 0x0A, 0x00,                       // PWCTR3
    0xC3, 2, 0x8A, 0x2A,                       // PWCTR4
    0xC4, 2, 0x8A, 0xEE,                       // PWCTR5
    0xC5, 1, 0x0E,                             // VMCTR1
    0x3A, 1, 0x05,                             // COLMOD: RGB565
    0xE0, 16, 0x02, 0x1C, 0x07, 0x12, 0x37, 0x32, 0x29, 0x2D, 0x29, 0x25, 0x2B, 0x39, 0x00, 0x01, 0x03, 0x10,
    0xE1, 16, 0x03, 0x1D, 0x07, 0x06, 0x2E, 0x2C, 0x29, 0x2D, 0x2E, 0x2E, 0x37, 0x3F, 0x00, 0x00, 0x02, 0x10,
    0xFF,
};
static void st7735_init(bg_display_t *d) {
    hw_reset(d);
    run(d, st7735_seq);
    common_tail(d);
}
const struct bg_controller bg_ctrl_st7735 = {
    "ST7735", BG_BUS_SPI, geometry, st7735_init, orientation, bg_flush_rgb, window,
    invert, 0, sleep_, tearing, 0,
};

// =============================================================================================
// ILI9341 (sequence after Adafruit_ILI9341)
// =============================================================================================
static const uint8_t ili9341_seq[] = {
    0x01, 0, 0xFE, 15,                         // SWRESET
    0xEF, 3, 0x03, 0x80, 0x02,
    0xCF, 3, 0x00, 0xC1, 0x30,
    0xED, 4, 0x64, 0x03, 0x12, 0x81,
    0xE8, 3, 0x85, 0x00, 0x78,
    0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
    0xF7, 1, 0x20,
    0xEA, 2, 0x00, 0x00,
    0xC0, 1, 0x23,                             // power control 1
    0xC1, 1, 0x10,                             // power control 2
    0xC5, 2, 0x3E, 0x28,                       // VCOM control 1
    0xC7, 1, 0x86,                             // VCOM control 2
    0x37, 1, 0x00,                             // vertical scroll start
    0x3A, 1, 0x55,                             // COLMOD: RGB565
    0xB6, 3, 0x08, 0x82, 0x27,                 // display function control
    0xF2, 1, 0x00,                             // 3-gamma off
    0x26, 1, 0x01,                             // gamma curve 1
    0xE0, 15, 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00,
    0xE1, 15, 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F,
    0x11, 0, 0xFE, 12,                         // SLPOUT
    0xFF,
};
// FRMCTR1 (0xB1) with DIVA = 0: RTNA 0x10..0x1F, ILI9341 datasheet table
static const uint8_t ili9341_hz[16] = { 119, 112, 106, 100, 95, 90, 86, 83, 79, 76, 73, 70, 68, 65, 63, 61 };
static int ili9341_refresh(bg_display_t *d, int hz) {
    int i = nearest(ili9341_hz, 16, hz);
    uint8_t args[2] = { 0x00, (uint8_t)(0x10 + i) };
    bg_cmd(d, 0xB1, args, 2);
    return ili9341_hz[i];
}
static void ili9341_init(bg_display_t *d) {
    hw_reset(d);
    run(d, ili9341_seq);
    common_tail(d);
}
const struct bg_controller bg_ctrl_ili9341 = {
    "ILI9341", BG_BUS_SPI, geometry, ili9341_init, orientation, bg_flush_rgb, window,
    invert, ili9341_refresh, sleep_, tearing, 0,
};

// =============================================================================================
// ILI9488 over SPI: only takes 18-bit colour (3 bytes per pixel); the driver
// converts from the RGB565 canvas as it sends. (Sequence after TFT_eSPI.)
// =============================================================================================
static const uint8_t ili9488_seq[] = {
    0x01, 0, 0xFE, 15,                         // SWRESET
    0xE0, 15, 0x00, 0x03, 0x09, 0x08, 0x16, 0x0A, 0x3F, 0x78, 0x4C, 0x09, 0x0A, 0x08, 0x16, 0x1A, 0x0F,
    0xE1, 15, 0x00, 0x16, 0x19, 0x03, 0x0F, 0x05, 0x32, 0x45, 0x46, 0x04, 0x0E, 0x0D, 0x35, 0x37, 0x0F,
    0xC0, 2, 0x17, 0x15,                       // power control 1
    0xC1, 1, 0x41,                             // power control 2
    0xC5, 3, 0x00, 0x12, 0x80,                 // VCOM
    0x3A, 1, 0x66,                             // COLMOD: 18 bits per pixel
    0xB0, 1, 0x00,                             // interface mode
    0xB1, 1, 0xA0,                             // frame rate ~60 Hz
    0xB4, 1, 0x02,                             // display inversion control
    0xB6, 3, 0x02, 0x02, 0x3B,                 // display function control
    0xB7, 1, 0xC6,                             // entry mode
    0xF7, 4, 0xA9, 0x51, 0x2C, 0x82,           // adjust control 3
    0x11, 0, 0xFE, 12,                         // SLPOUT
    0xFF,
};
static void ili9488_init(bg_display_t *d) {
    hw_reset(d);
    run(d, ili9488_seq);
    common_tail(d);
}
const struct bg_controller bg_ctrl_ili9488 = {
    "ILI9488", BG_BUS_SPI, geometry, ili9488_init, orientation, bg_flush_rgb, window,
    invert, 0, sleep_, tearing, 0,
};

// =============================================================================================
// Panel presets: { name, controller, w, h, ram_w, ram_h, off_x, off_y, invert, bgr, format, variant }
// =============================================================================================
const bg_panel_t bg_panel_st7789_240x280 = { "ST7789 1.69in 240x280 IPS", &bg_ctrl_st7789, 240, 280, 240, 320, 0, 20, 1, 0, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7789_240x240 = { "ST7789 1.3in 240x240 IPS", &bg_ctrl_st7789, 240, 240, 240, 320, 0, 0, 1, 0, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7789_240x320 = { "ST7789 2.0in 240x320 IPS", &bg_ctrl_st7789, 240, 320, 240, 320, 0, 0, 1, 0, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7789_135x240 = { "ST7789 1.14in 135x240 IPS", &bg_ctrl_st7789, 135, 240, 240, 320, 52, 40, 1, 0, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7789_170x320 = { "ST7789 1.9in 170x320 IPS", &bg_ctrl_st7789, 170, 320, 240, 320, 35, 0, 1, 0, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7789_172x320 = { "ST7789 1.47in 172x320 IPS", &bg_ctrl_st7789, 172, 320, 240, 320, 34, 0, 1, 0, BG_RGB565, 0 };
// ST7735: red/black-tab modules map the glass 1:1 onto a 128x160 RAM; green-tab and
// the 0.96" use the 132x162 RAM with offsets.
const bg_panel_t bg_panel_st7735_128x160 = { "ST7735 1.8in 128x160 red/black tab", &bg_ctrl_st7735, 128, 160, 128, 160, 0, 0, 0, 0, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7735_128x160_green = { "ST7735 1.8in 128x160 green tab", &bg_ctrl_st7735, 128, 160, 132, 162, 2, 1, 0, 1, BG_RGB565, 0 };
const bg_panel_t bg_panel_st7735_80x160 = { "ST7735 0.96in 80x160 IPS", &bg_ctrl_st7735, 80, 160, 132, 162, 26, 1, 1, 1, BG_RGB565, 0 };
const bg_panel_t bg_panel_ili9341_240x320 = { "ILI9341 240x320", &bg_ctrl_ili9341, 240, 320, 240, 320, 0, 0, 0, 1, BG_RGB565, 0 };
const bg_panel_t bg_panel_ili9488_320x480 = { "ILI9488 3.5in 320x480", &bg_ctrl_ili9488, 320, 480, 320, 480, 0, 0, 0, 1, BG_RGB666, 0 };
