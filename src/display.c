// The display instance: config checking, framebuffer, presenting frames, frame
// pacing, backlight, statistics and the text console.
//
// Two ways a frame reaches the glass:
//   direct  SPI + DMA + an RGB565 panel + the framebuffer in IFRAM: the DMA
//           streams the framebuffer as is, in the background (tested on the board);
//   flush   everything else (18-bit panels, mono OLEDs, I2C, DMA off, RAM
//           framebuffer): the controller converts and sends, blocking.

#include <stdarg.h>
#include <stddef.h>
#include "internal.h"
#include "font6x10.h"

#define SPIM_BASE_HZ 50000000u

static struct bg_display the_display;
static int display_in_use;
static const char *last_error = "";
static char error_buf[120];

// A minimal snprintf for the error messages (%s %u %d only), so the core needs no libc.
static void bg_format(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    size_t o = 0;
#define BG_PUT(c) do { if (o + 1 < n) buf[o] = (c); o++; } while (0)
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') { BG_PUT(*fmt); continue; }
        fmt++;
        if (*fmt == 's') {
            const char *str = va_arg(ap, const char *);
            while (*str) { BG_PUT(*str); str++; }
        } else if (*fmt == 'u' || *fmt == 'd') {
            unsigned v;
            int neg = 0;
            if (*fmt == 'd') {
                int x = va_arg(ap, int);
                neg = x < 0;
                v = neg ? 0u - (unsigned)x : (unsigned)x;
            } else {
                v = va_arg(ap, unsigned);
            }
            char tmp[12];
            int t = 0;
            do { tmp[t++] = (char)('0' + v % 10); v /= 10; } while (v);
            if (neg) BG_PUT('-');
            while (t) BG_PUT(tmp[--t]);
        } else {
            BG_PUT(*fmt);  // "%%", or anything unknown: the character itself
        }
    }
    va_end(ap);
#undef BG_PUT
    if (n) buf[o < n ? o : n - 1] = 0;
}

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
            bg_format(error_buf, sizeof error_buf, "framebuffer: %u bytes given, %u needed (%dx%d x 2)",
                     (unsigned)d->cfg.framebuffer_bytes, (unsigned)need, d->w, d->h);
            return -1;
        }
        d->ram_fb = d->cfg.framebuffer;
        bg_canvas_init(&d->canvas, d->ram_fb, d->w, d->h);
        return 0;
    }
    if (fb_layout(d->w, d->h)) {
        bg_format(error_buf, sizeof error_buf,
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

// ---- create ------------------------------------------------------------------------------------
static int pin_ok(bg_pin_t p) { return BG_PIN_NONE(p) || (p.port <= BG_PORT_C && p.pin < 16); }

bg_display_t *bg_display_create(const bg_config_t *cfg) {
    if (display_in_use) return fail("a display already exists (there is one SPIM2 and one IFRAM)");
    if (!cfg || !cfg->panel || !cfg->panel->controller) return fail("config.panel is missing");
    const bg_panel_t *panel = cfg->panel;
    const struct bg_controller *ctrl = panel->controller;
    if (cfg->bus != BG_BUS_SPI && cfg->bus != BG_BUS_I2C) return fail("bus must be BG_BUS_SPI or BG_BUS_I2C");
    if (!(ctrl->buses & cfg->bus)) {
        bg_format(error_buf, sizeof error_buf, "bus: %s cannot be used over %s", ctrl->name,
                 cfg->bus == BG_BUS_I2C ? "I2C" : "SPI");
        return fail(error_buf);
    }
    int format = cfg->color_format == BG_PANEL_DEFAULT ? panel->format : cfg->color_format;
    if (format != panel->format) {
        bg_format(error_buf, sizeof error_buf, "color_format: %s only takes %s", ctrl->name,
                 format_name(panel->format));
        return fail(error_buf);
    }
    if (cfg->rotation < 0 || cfg->rotation > 3) return fail("rotation must be 0..3 (BG_ROTATE_*)");
    if (cfg->refresh_hz < 39 || cfg->refresh_hz > 119) return fail("refresh_hz must be 39..119");
    if (cfg->fps_limit < 0 || cfg->fps_limit > 1000) return fail("fps_limit must be 0..1000");
    if (!pin_ok(cfg->dc) || !pin_ok(cfg->reset) || !pin_ok(cfg->backlight) || !pin_ok(cfg->te) ||
        !pin_ok(cfg->sda) || !pin_ok(cfg->scl))
        return fail("a pin is not on port B or C, or its number is over 15");
    if (cfg->tear_sync && (BG_PIN_NONE(cfg->te) || !ctrl->tearing))
        return fail("tear_sync needs the te pin and a controller with a TE output");
    if (cfg->bus == BG_BUS_SPI) {
        if (BG_PIN_NONE(cfg->dc)) return fail("SPI panels need the dc pin");
        if (cfg->spi_hz == 0) return fail("spi_hz must be > 0");
    } else {
        if (BG_PIN_NONE(cfg->sda) || BG_PIN_NONE(cfg->scl) ||
            (cfg->sda.port == cfg->scl.port && cfg->sda.pin == cfg->scl.pin))
            return fail("I2C needs two different pins, sda and scl");
        if (cfg->i2c_addr < 0x08 || cfg->i2c_addr > 0x77) return fail("i2c_addr must be 0x08..0x77");
        if (cfg->i2c_hz < 10000 || cfg->i2c_hz > 1000000) return fail("i2c_hz must be 10 kHz..1 MHz");
    }

    bg_display_t *d = &the_display;
    *d = (struct bg_display){ 0 };
    d->cfg = *cfg;
    d->panel = panel;
    d->ctrl = ctrl;
    d->bus = cfg->bus == BG_BUS_I2C ? &bg_bus_i2c : &bg_bus_spi;
    d->format = format;
    d->invert = cfg->invert == BG_PANEL_DEFAULT ? panel->invert : cfg->invert;
    d->bgr = cfg->bgr == BG_PANEL_DEFAULT ? panel->bgr : cfg->bgr;

    // SCK = 50 MHz / div; never faster than asked, and at least /2 (25 MHz)
    unsigned div = (SPIM_BASE_HZ + cfg->spi_hz - 1) / (cfg->spi_hz ? cfg->spi_hz : 1);
    if (div < 2) div = 2;
    if (cfg->bus == BG_BUS_SPI && div > 255) return fail("spi_hz too low (minimum 196 kHz)");
    d->spi_div = div;

    ctrl->geometry(d);
    if (setup_framebuffer(d)) return fail(error_buf);
    d->direct = cfg->bus == BG_BUS_SPI && cfg->use_dma && format == BG_RGB565 && !d->ram_fb;

    bus_use_dma = cfg->bus == BG_BUS_SPI && cfg->use_dma;
    bus_err = 0;
    if (d->bus->init(d)) return fail("bus initialisation failed");
    bus_pin_output(cfg->backlight);
    bus_pin_input(cfg->te);
    ctrl->init(d);
    if (bus_use_dma) dma_init(div);
    d->con_fg = BG_WHITE;
    d->con_bg = BG_BLACK;
    d->last_present = bg_now_ms();
    d->fps_t0 = d->last_present;
    bg_display_set_backlight(d, cfg->backlight_on);
    display_in_use = 1;
    last_error = "";
    return d;
}

void bg_display_destroy(bg_display_t *d) {
    if (!d) return;
    bg_display_wait(d);
    bg_display_set_backlight(d, 0);
    bus_gpio_mode();
    d->ctrl->sleep(d, 1);
    display_in_use = 0;
}

void bg_display_info(bg_display_t *d, bg_info_t *o) {
    o->panel = d->panel->name;
    o->width = d->w;
    o->height = d->h;
    o->rotation = d->cfg.rotation;
    o->pixel_aspect_x = 1;  // every preset here has square pixels
    o->pixel_aspect_y = 1;
    o->bus = d->cfg.bus;
    o->format = d->format;
    o->spi_hz = d->cfg.bus == BG_BUS_SPI ? SPIM_BASE_HZ / d->spi_div : 0;
    o->refresh_hz = d->refresh_hz;
    o->dma = d->direct;
    o->bytes_per_frame = d->format == BG_MONO ? (uint32_t)(d->w * d->h / 8)
                       : (uint32_t)(d->w * d->h) * (d->format == BG_RGB666 ? 3u : 2u);
    o->frames = d->frames;
    o->fps = d->fps;
    o->last_send_ms = d->last_send_ms;
}

bg_canvas_t *bg_display_canvas(bg_display_t *d) { return &d->canvas; }

// ---- generic RGB flush: window, then rows converted through the staging buffer ------------------
void bg_flush_rgb(bg_display_t *d, int x, int y, int w, int h) {
    d->ctrl->window(d, x, y, x + w - 1, y + h - 1);
    int bpp = d->format == BG_RGB666 ? 3 : 2;
    int row_bytes = w * bpp;
    int rows_per_batch = BG_STAGING_BYTES / row_bytes;
    if (rows_per_batch < 1) rows_per_batch = 1;  // (never: 4 KB holds a 480-pixel 18-bit row)
    uint8_t *buf = bg_staging();
    for (int r = 0; r < h;) {
        int n = h - r < rows_per_batch ? h - r : rows_per_batch;
        uint8_t *o = buf;
        for (int j = 0; j < n; j++) {
            const uint16_t *src = bg_canvas_row(&d->canvas, y + r + j) + x;
            for (int i = 0; i < w; i++) {
                uint16_t c = src[i];
                if (bpp == 2) {
                    *o++ = (uint8_t)(c >> 8);
                    *o++ = (uint8_t)c;
                } else {  // RGB666: 6 bits per channel, left-aligned in a byte
                    unsigned r5 = c >> 11, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
                    *o++ = (uint8_t)(((r5 << 1) | (r5 >> 4)) << 2);
                    *o++ = (uint8_t)(g6 << 2);
                    *o++ = (uint8_t)(((b5 << 1) | (b5 >> 4)) << 2);
                }
            }
        }
        d->bus->write(d, 1, buf, (int)(o - buf));
        r += n;
    }
}

// ---- presenting -----------------------------------------------------------------------------
static void track_send(bg_display_t *d) {
    if (d->sending && !dma_busy()) {
        d->sending = 0;
        d->last_send_ms = bg_now_ms() - d->send_start;
    }
}

void bg_display_poll(bg_display_t *d) {
    if (d->direct) { dma_poll(); track_send(d); }
    if (d->cfg.dim_after_ms && d->backlight && !d->dimmed &&
        bg_now_ms() - d->last_present > d->cfg.dim_after_ms) {
        bus_pin_write(d->cfg.backlight, 0);
        d->dimmed = 1;
    }
}

int bg_display_busy(bg_display_t *d) {
    bg_display_poll(d);
    return d->direct && dma_busy();
}

void bg_display_wait(bg_display_t *d) {
    while (bg_display_busy(d)) {}
}

static void before_present(bg_display_t *d) {
    if (d->cfg.fps_limit) {
        uint32_t interval = 1000u / (uint32_t)d->cfg.fps_limit;
        while (bg_now_ms() - d->last_present < interval) bg_display_poll(d);
    }
    bg_display_wait(d);
    bus_gpio_mode();
    if (d->dimmed) { bus_pin_write(d->cfg.backlight, 1); d->dimmed = 0; }
    if (d->cfg.tear_sync) {
        // wait for the start of vertical blanking: TE low then high (max ~25 ms)
        uint32_t t = bg_now_ms();
        while (bus_pin_read(d->cfg.te) && bg_now_ms() - t < 25) {}
        while (!bus_pin_read(d->cfg.te) && bg_now_ms() - t < 25) {}
    }
}

static void count_frame(bg_display_t *d) {
    uint32_t now = bg_now_ms();
    d->last_present = now;
    d->frames++;
    d->fps_count++;
    if (now - d->fps_t0 >= 1000) {
        d->fps = (int)(d->fps_count * 1000u / (now - d->fps_t0));
        d->fps_count = 0;
        d->fps_t0 = now;
    }
}

void bg_display_present_async(bg_display_t *d) {
    before_present(d);
    d->send_start = bg_now_ms();
    if (d->direct) {
        d->ctrl->window(d, 0, 0, d->w - 1, d->h - 1);
        dma_frame();
        d->sending = 1;
    } else {
        d->ctrl->flush(d, 0, 0, d->w, d->h);
        d->last_send_ms = bg_now_ms() - d->send_start;
    }
    count_frame(d);
}

void bg_display_present(bg_display_t *d) {
    bg_display_present_async(d);
    bg_display_wait(d);
}

void bg_display_present_rect(bg_display_t *d, int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > d->w) w = d->w - x;
    if (y + h > d->h) h = d->h - y;
    if (w <= 0 || h <= 0) return;
    before_present(d);
    if (d->direct) {
        d->ctrl->window(d, x, y, x + w - 1, y + h - 1);
        dma_rect(x, y, w, h);
        dma_wait();
    } else {
        d->ctrl->flush(d, x, y, w, h);
    }
    count_frame(d);
}

// ---- settings after creation -----------------------------------------------------------------
int bg_display_set_rotation(bg_display_t *d, int rotation) {
    if (rotation < 0 || rotation > 3) return -1;
    bg_display_wait(d);
    int old = d->cfg.rotation;
    d->cfg.rotation = rotation;
    d->ctrl->geometry(d);
    if (setup_framebuffer(d)) {  // cannot happen for a panel that fit before, but be safe
        d->cfg.rotation = old;
        d->ctrl->geometry(d);
        setup_framebuffer(d);
        return -1;
    }
    bus_gpio_mode();
    d->ctrl->orientation(d);
    bg_clear(&d->canvas, BG_BLACK);
    return 0;
}

void bg_display_set_backlight(bg_display_t *d, int on) {
    d->backlight = on != 0;
    d->dimmed = 0;
    bus_pin_write(d->cfg.backlight, d->backlight);
}

void bg_display_set_invert(bg_display_t *d, int on) {
    bg_display_wait(d);
    bus_gpio_mode();
    d->invert = on != 0;
    d->ctrl->invert(d, d->invert);
}

int bg_display_set_refresh(bg_display_t *d, int hz) {
    if (!d->ctrl->refresh) return 0;
    bg_display_wait(d);
    bus_gpio_mode();
    d->refresh_hz = d->ctrl->refresh(d, hz);
    return d->refresh_hz;
}

int bg_display_set_contrast(bg_display_t *d, int level) {
    if (!d->ctrl->contrast) return -1;
    bg_display_wait(d);
    bus_gpio_mode();
    return d->ctrl->contrast(d, level);
}

void bg_display_set_fps_limit(bg_display_t *d, int fps) { d->cfg.fps_limit = fps < 0 ? 0 : fps; }

void bg_display_sleep(bg_display_t *d, int asleep) {
    bg_display_wait(d);
    bus_gpio_mode();
    d->ctrl->sleep(d, asleep);
    d->asleep = asleep != 0;
    bus_pin_write(d->cfg.backlight, asleep ? 0 : d->backlight);
}

int bg_display_error(bg_display_t *d) { (void)d; return bus_err; }
void bg_display_clear_error(bg_display_t *d) { (void)d; bus_err = 0; }

// ---- console: text drawn into the framebuffer and sent straight away ---------------------------
static int con_cols(bg_display_t *d) { return d->w / BG_FONT_W; }
static int con_rows(bg_display_t *d) { return d->h / BG_FONT_H; }

void bg_console_color(bg_display_t *d, uint16_t fg, uint16_t bg) { d->con_fg = fg; d->con_bg = bg; }
void bg_console_goto(bg_display_t *d, int col, int row) { d->con_col = col; d->con_row = row; }

void bg_console_clear(bg_display_t *d, uint16_t bg) {
    bg_display_wait(d);
    bg_clear(&d->canvas, bg);
    bg_display_present(d);
    d->con_col = d->con_row = 0;
}

// Send one character cell. RGB panels: window + the cell's pixels from a stack
// buffer, over GPIO (the path proven on the board). Mono: the whole small frame.
static void con_send_cell(bg_display_t *d, int x0, int y0) {
    if (!d->ctrl->window) {
        d->ctrl->flush(d, 0, 0, d->w, d->h);
        return;
    }
    uint8_t px[BG_FONT_W * BG_FONT_H * 3];
    int n = 0;
    for (int y = 0; y < BG_FONT_H; y++) {
        const uint16_t *row = bg_canvas_row(&d->canvas, y0 + y) + x0;
        for (int x = 0; x < BG_FONT_W; x++) {
            uint16_t c = row[x];
            if (d->format == BG_RGB666) {
                unsigned r5 = c >> 11, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
                px[n++] = (uint8_t)(((r5 << 1) | (r5 >> 4)) << 2);
                px[n++] = (uint8_t)(g6 << 2);
                px[n++] = (uint8_t)(((b5 << 1) | (b5 >> 4)) << 2);
            } else {
                px[n++] = (uint8_t)(c >> 8);
                px[n++] = (uint8_t)c;
            }
        }
    }
    d->ctrl->window(d, x0, y0, x0 + BG_FONT_W - 1, y0 + BG_FONT_H - 1);
    d->bus->write(d, 1, px, n);
}

static void con_glyph(bg_display_t *d, char ch) {
    int x0 = d->con_col * BG_FONT_W, y0 = d->con_row * BG_FONT_H;
    char s[2] = { ch, 0 };
    bg_display_wait(d);
    bg_text(&d->canvas, x0, y0, s, d->con_fg, d->con_bg, 1);
    bus_gpio_mode();
    con_send_cell(d, x0, y0);
}

void bg_console_putc(bg_display_t *d, char ch) {
    if (ch == '\n') { d->con_col = 0; d->con_row++; }
    else if (ch == '\r') { d->con_col = 0; }
    else {
        if (d->con_col >= con_cols(d)) { d->con_col = 0; d->con_row++; }
        if (d->con_row >= con_rows(d)) bg_console_clear(d, d->con_bg);
        con_glyph(d, ch);
        d->con_col++;
    }
    if (d->con_row >= con_rows(d)) bg_console_clear(d, d->con_bg);
}

void bg_console_print(bg_display_t *d, const char *s) { while (*s) bg_console_putc(d, *s++); }
