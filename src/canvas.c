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

void bg_line(bg_canvas_t *c, int x0, int y0, int x1, int y1, uint16_t color) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        bg_pixel(c, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void bg_circle(bg_canvas_t *c, int cx, int cy, int r, uint16_t color) {
    if (r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        bg_pixel(c, cx + x, cy + y, color); bg_pixel(c, cx - x, cy + y, color);
        bg_pixel(c, cx + x, cy - y, color); bg_pixel(c, cx - x, cy - y, color);
        bg_pixel(c, cx + y, cy + x, color); bg_pixel(c, cx - y, cy + x, color);
        bg_pixel(c, cx + y, cy - x, color); bg_pixel(c, cx - y, cy - x, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void bg_fill_circle(bg_canvas_t *c, int cx, int cy, int r, uint16_t color) {
    if (r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        bg_hline(c, cx - x, cy + y, 2 * x + 1, color);
        bg_hline(c, cx - x, cy - y, 2 * x + 1, color);
        bg_hline(c, cx - y, cy + x, 2 * y + 1, color);
        bg_hline(c, cx - y, cy - x, 2 * y + 1, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

int bg_text_width(const char *s, int scale) {
    int n = 0;
    while (s[n]) n++;
    return n * BG_FONT_W * (scale < 1 ? 1 : scale);
}

int bg_text(bg_canvas_t *c, int x, int y, const char *s, uint16_t fg, uint32_t bg, int scale) {
    if (scale < 1) scale = 1;
    int x0 = x;
    for (; *s; s++, x += BG_FONT_W * scale) {
        char ch = *s;
        if (ch < FONT_FIRST || ch > FONT_LAST) ch = '?';
        const uint8_t *g = font6x10[ch - FONT_FIRST];
        for (int j = 0; j < BG_FONT_H; j++)
            for (int i = 0; i < BG_FONT_W; i++) {
                int on = (g[j] >> (BG_FONT_W - 1 - i)) & 1;
                if (!on && bg == BG_TRANSPARENT) continue;
                bg_fill_rect(c, x + i * scale, y + j * scale, scale, scale, on ? fg : (uint16_t)bg);
            }
    }
    return x - x0;
}

// Clip a w x h image placed at (x, y); returns 0 if nothing is visible.
static int clip(const bg_canvas_t *c, int *x, int *y, int *w, int *h, int *sx, int *sy) {
    *sx = *sy = 0;
    if (*x < 0) { *sx = -*x; *w += *x; *x = 0; }
    if (*y < 0) { *sy = -*y; *h += *y; *y = 0; }
    if (*x + *w > c->w) *w = c->w - *x;
    if (*y + *h > c->h) *h = c->h - *y;
    return *w > 0 && *h > 0;
}

void bg_blit(bg_canvas_t *c, int x, int y, int w, int h, const uint16_t *src, int stride) {
    int sx, sy;
    if (!clip(c, &x, &y, &w, &h, &sx, &sy)) return;
    for (int j = 0; j < h; j++) {
        uint16_t *d = c->row(c, y + j) + x;
        const uint16_t *s = src + (size_t)(sy + j) * (size_t)stride + sx;
        for (int i = 0; i < w; i++) d[i] = s[i];
    }
}

void bg_blit_indexed(bg_canvas_t *c, int x, int y, int w, int h, const uint8_t *src, int stride,
                     const uint16_t palette[256]) {
    int sx, sy;
    if (!clip(c, &x, &y, &w, &h, &sx, &sy)) return;
    for (int j = 0; j < h; j++) {
        uint16_t *d = c->row(c, y + j) + x;
        const uint8_t *s = src + (size_t)(sy + j) * (size_t)stride + sx;
        for (int i = 0; i < w; i++) d[i] = palette[s[i]];
    }
}

void bg_blit_scaled(bg_canvas_t *c, int x, int y, int dw, int dh, const uint16_t *src, int sw, int sh,
                    int stride) {
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    for (int j = 0; j < dh; j++) {
        int ty = y + j;
        if (ty < 0 || ty >= c->h) continue;
        const uint16_t *s = src + (size_t)(j * sh / dh) * (size_t)stride;
        uint16_t *d = c->row(c, ty);
        for (int i = 0; i < dw; i++) {
            int tx = x + i;
            if (tx < 0 || tx >= c->w) continue;
            d[tx] = s[i * sw / dw];
        }
    }
}
