// Drawing onto a canvas. Hardware-independent: it only sees row pointers, so it
// runs (and is unit-tested) on the host too.

#include "baogfx.h"
#include "font6x10.h"

static uint16_t *ram_row(const bg_canvas_t *c, int y) { return c->pixels + (size_t)y * (size_t)c->stride; }

void bg_canvas_init(bg_canvas_t *c, uint16_t *pixels, int w, int h) {
    c->w = w;
    c->h = h;
    c->pixels = pixels;
    c->stride = w;
    c->row = ram_row;
}

uint16_t *bg_canvas_row(const bg_canvas_t *c, int y) {
    if (!c || y < 0 || y >= c->h) return 0;
    return c->row(c, y);
}

void bg_clear(bg_canvas_t *c, uint16_t color) {
    for (int y = 0; y < c->h; y++) {
        uint16_t *r = c->row(c, y);
        for (int x = 0; x < c->w; x++) r[x] = color;
    }
}

void bg_pixel(bg_canvas_t *c, int x, int y, uint16_t color) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    c->row(c, y)[x] = color;
}

void bg_fill_rect(bg_canvas_t *c, int x, int y, int w, int h, uint16_t color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > c->w) w = c->w - x;
    if (y + h > c->h) h = c->h - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        uint16_t *r = c->row(c, y + j) + x;
        for (int i = 0; i < w; i++) r[i] = color;
    }
}

void bg_hline(bg_canvas_t *c, int x, int y, int w, uint16_t color) { bg_fill_rect(c, x, y, w, 1, color); }
void bg_vline(bg_canvas_t *c, int x, int y, int h, uint16_t color) { bg_fill_rect(c, x, y, 1, h, color); }

void bg_rect(bg_canvas_t *c, int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    bg_hline(c, x, y, w, color);
    bg_hline(c, x, y + h - 1, w, color);
    bg_vline(c, x, y + 1, h - 2, color);
    bg_vline(c, x + w - 1, y + 1, h - 2, color);
}
