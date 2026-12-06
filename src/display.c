// The display instance: config checking, framebuffer, presenting frames, frame
// pacing, backlight, statistics and the text console.
//
// Two ways a frame reaches the glass:
//   direct  SPI + DMA + an RGB565 panel + the framebuffer in IFRAM: the DMA
//           streams the framebuffer as is, in the background (tested on the board);
//   flush   everything else (18-bit panels, mono OLEDs, I2C, DMA off, RAM
//           framebuffer): the controller converts and sends, blocking.

#include <stdio.h>
#include "internal.h"
#include "font6x10.h"

#define SPIM_BASE_HZ 50000000u

static struct bg_display the_display;
static int display_in_use;
static const char *last_error = "";
static char error_buf[120];

const char *bg_last_error(void) { return last_error; }

static bg_display_t *fail(const char *why) {
    last_error = why;
    return 0;
}

bg_config_t bg_config_defaults(const bg_panel_t *panel) {
    bg_config_t c;
    c.panel = panel;
    c.dc = BG_PC(2);
    c.reset = BG_PB(4);
    c.backlight = BG_PB(5);
    c.te = BG_NO_PIN;
    c.bus = BG_BUS_SPI;
    c.spi_hz = 25000000;
    c.use_dma = 1;
    c.sda = BG_PC(7);
    c.scl = BG_PC(8);
    c.i2c_addr = 0x3C;
    c.i2c_hz = 400000;
    c.framebuffer = 0;
    c.framebuffer_bytes = 0;
    c.rotation = BG_ROTATE_0;
    c.mirror_x = 0;
    c.mirror_y = 0;
    c.invert = BG_PANEL_DEFAULT;
    c.bgr = BG_PANEL_DEFAULT;
    c.color_format = BG_PANEL_DEFAULT;
    c.refresh_hz = 60;
    c.contrast = 128;
    c.fps_limit = 0;
    c.tear_sync = 0;
    c.backlight_on = 1;
    c.dim_after_ms = 0;
    return c;
}

static const char *format_name(int f) {
    return f == BG_RGB565 ? "RGB565" : f == BG_RGB666 ? "RGB666" : f == BG_MONO ? "1-bit mono" : "RGB444";
}

// ---- framebuffer -------------------------------------------------------------------------------
static uint16_t *ifram_row(const bg_canvas_t *c, int y) { (void)c; return fb_row(y); }

static int setup_framebuffer(bg_display_t *d) {
    uint32_t need = (uint32_t)d->w * (uint32_t)d->h * 2u;
    if (d->cfg.framebuffer) {
        if (d->cfg.framebuffer_bytes < need) {
            snprintf(error_buf, sizeof error_buf, "framebuffer: %u bytes given, %u needed (%dx%d x 2)",
                     (unsigned)d->cfg.framebuffer_bytes, (unsigned)need, d->w, d->h);
            return -1;
        }
        d->ram_fb = d->cfg.framebuffer;
        bg_canvas_init(&d->canvas, d->ram_fb, d->w, d->h);
        return 0;
    }
    if (fb_layout(d->w, d->h)) {
        snprintf(error_buf, sizeof error_buf,
                 "framebuffer: %u bytes needed but IFRAM holds %u; pass cfg.framebuffer (RAM)",
                 (unsigned)need, (unsigned)fb_capacity());
        return -1;
    }
    d->ram_fb = 0;
    d->canvas.w = d->w;
    d->canvas.h = d->h;
    d->canvas.row = ifram_row;
    d->canvas.pixels = 0;
    d->canvas.stride = 0;
    return 0;
}

