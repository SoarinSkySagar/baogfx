// Host unit tests for canvas drawing (canvas.c).   make -C baogfx test
#include <stdio.h>
#include <string.h>
#include "baogfx.h"

#define W 40
#define H 30
static uint16_t px[W * H];
static bg_canvas_t cv, *c = &cv;
static int checks, fails;

#define CHECK(cond, msg) do { checks++; if (!(cond)) { fails++; printf("FAIL line %d: %s\n", __LINE__, msg); } } while (0)

static int count(uint16_t col) {
    int n = 0;
    for (int i = 0; i < W * H; i++) n += px[i] == col;
    return n;
}
static uint16_t at(int x, int y) { return px[y * W + x]; }
static void reset(void) { bg_clear(c, 0); }

int main(void) {
    bg_canvas_init(c, px, W, H);

    bg_clear(c, 7);
    CHECK(count(7) == W * H, "clear fills every pixel");

    reset();
    bg_pixel(c, -1, 0, 1); bg_pixel(c, 0, -1, 1); bg_pixel(c, W, 0, 1); bg_pixel(c, 0, H, 1);
    CHECK(count(1) == 0, "out-of-range pixels are ignored");
    bg_pixel(c, 3, 4, 1);
    CHECK(at(3, 4) == 1 && count(1) == 1, "pixel lands where asked");
    CHECK(bg_canvas_row(c, -1) == 0 && bg_canvas_row(c, H) == 0 && bg_canvas_row(c, 0) == px, "row bounds");

    reset();
    bg_fill_rect(c, -5, -5, 10, 10, 2);
    CHECK(count(2) == 25, "fill_rect clipped at the top-left corner");
    reset();
    bg_fill_rect(c, W - 3, H - 2, 10, 10, 2);
    CHECK(count(2) == 6, "fill_rect clipped at the bottom-right corner");
    reset();
    bg_fill_rect(c, 5, 5, 0, 4, 2); bg_fill_rect(c, 5, 5, 4, -1, 2);
    CHECK(count(2) == 0, "empty rectangles draw nothing");

    reset();
    bg_rect(c, 2, 2, 6, 4, 3);
    CHECK(count(3) == 2 * 6 + 2 * 4 - 4, "rect outline pixel count");
    CHECK(at(2, 2) == 3 && at(7, 5) == 3 && at(4, 3) == 0, "rect corners set, inside empty");

    reset();
    bg_line(c, 0, 0, 9, 9, 4);
    CHECK(count(4) == 10 && at(0, 0) == 4 && at(9, 9) == 4, "diagonal line");
    reset();
    bg_line(c, 10, 5, 1, 5, 4);
    CHECK(count(4) == 10 && at(1, 5) == 4 && at(10, 5) == 4, "horizontal line drawn right to left");
    reset();
    bg_line(c, 5, 2, 7, 20, 4);
    CHECK(at(5, 2) == 4 && at(7, 20) == 4 && count(4) == 19, "steep line has one pixel per row");
    reset();
    bg_line(c, -10, -10, 40, 40, 4);
    CHECK(at(0, 0) == 4 && at(H - 1, H - 1) == 4 && count(4) == H, "45-degree line clipped at the edges");

    reset();
    bg_circle(c, 20, 15, 5, 5);
    CHECK(at(25, 15) == 5 && at(15, 15) == 5 && at(20, 10) == 5 && at(20, 20) == 5, "circle extremes");
    CHECK(at(20, 15) == 0, "circle is hollow");
    reset();
    bg_fill_circle(c, 20, 15, 5, 5);
    int area = count(5);
    CHECK(at(20, 15) == 5 && area >= 78 && area <= 100, "filled circle area between pi r^2 and pi (r+.5)^2");
    reset();
    bg_fill_circle(c, 0, 0, 50, 5);
    CHECK(count(5) > 0, "huge circle clipped, no crash");

    reset();
    CHECK(bg_text_width("abc", 1) == 3 * BG_FONT_W && bg_text_width("abc", 2) == 6 * BG_FONT_W, "text width");
    int wdt = bg_text(c, 1, 1, "H", 6, BG_TRANSPARENT, 1);
    int ink1 = count(6);
    CHECK(wdt == BG_FONT_W && ink1 > 5, "transparent text draws only the glyph");
    CHECK(count(0) == W * H - ink1, "transparent text leaves the background");
    reset();
    bg_text(c, 1, 1, "H", 6, 9, 1);
    CHECK(count(6) + count(9) == BG_FONT_W * BG_FONT_H, "opaque text fills its whole cell");
    reset();
    bg_text(c, W - 2, H - 2, "WW", 6, 9, 1);
    CHECK(count(6) + count(9) == 4, "text clipped at the edge");
    reset();
    int w2 = bg_text(c, 1, 1, "H", 6, BG_TRANSPARENT, 2);
    CHECK(w2 == 2 * BG_FONT_W && count(6) == 4 * ink1, "scale 2 doubles width and quadruples ink");

    reset();
    uint16_t img[4 * 3];
    for (int i = 0; i < 12; i++) img[i] = (uint16_t)(100 + i);
    bg_blit(c, -1, 0, 4, 3, img, 4);
    CHECK(at(0, 0) == 101 && at(2, 2) == 111 && count(100) == 0, "blit clipped on the left");
    reset();
    uint8_t idx[2 * 2] = { 0, 1, 2, 3 };
    uint16_t pal[256] = { 0 };
    pal[0] = 10; pal[1] = 11; pal[2] = 12; pal[3] = 13;
    bg_blit_indexed(c, 5, 5, 2, 2, idx, 2, pal);
    CHECK(at(5, 5) == 10 && at(6, 5) == 11 && at(5, 6) == 12 && at(6, 6) == 13, "indexed blit uses the palette");

    reset();
    uint16_t tiny[2 * 2] = { 20, 21, 22, 23 };
    bg_blit_scaled(c, 4, 4, 4, 6, tiny, 2, 2, 2);  // 2x2 -> 4x6 (2x wide, 3x tall)
    CHECK(at(4, 4) == 20 && at(5, 4) == 20 && at(6, 4) == 21 && at(7, 6) == 21, "scaled blit top half");
    CHECK(at(4, 7) == 22 && at(7, 9) == 23 && count(20) == 6 && count(23) == 6, "scaled blit bottom half");
    reset();
    bg_blit_scaled(c, -2, -2, 50, 50, tiny, 2, 2, 2);
    CHECK(count(0) == 0, "scaled blit clipped on all sides, covers the canvas");

    // two canvases are independent
    reset();
    uint16_t other[4];
    bg_canvas_t o;
    bg_canvas_init(&o, other, 2, 2);
    bg_clear(&o, 8);
    CHECK(count(8) == 0 && other[3] == 8, "drawing goes only to the canvas given");

    printf("draw: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
