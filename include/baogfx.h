// baogfx: display driver + graphics library for the Baochip-1x (Dabao).
//
// How it is organised (the same layering as Zephyr's display API or LVGL):
//
//   panel driver   everything specific to one display controller (ST7789 today):
//                  its commands, address offsets, refresh-rate table. Plug-in.
//   display        an INSTANCE you create from a config: owns the framebuffer,
//                  sends frames (DMA or GPIO), paces the frame rate, backlight,
//                  sleep, statistics.
//   canvas         what you draw on: the display's framebuffer, or any RAM
//                  buffer. Every drawing call takes the canvas first.
//
// Like Express (`const app = express(); app.set(...); app.get(...)`):
//
//   bg_config_t cfg = bg_config_defaults(&bg_panel_st7789_240x280);  // 1. describe
//   cfg.rotation  = BG_ROTATE_90;                                     //    and tune
//   cfg.spi_hz    = 25000000;
//   cfg.fps_limit = 30;
//
//   bg_display_t *lcd = bg_display_create(&cfg);                      // 2. instance
//   if (!lcd) puts(bg_last_error());
//
//   bg_canvas_t *c = bg_display_canvas(lcd);                          // 3. use it
//   bg_clear(c, BG_BLACK);
//   bg_text(c, 10, 10, "hello", BG_WHITE, BG_TRANSPARENT, 2);
//   bg_display_present(lcd);
//
// Bare metal C; needs baochip-sdk for its millisecond timer.

#ifndef BAOGFX_H
#define BAOGFX_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// =============================================================================
// Pins
// =============================================================================
enum { BG_PORT_B = 0, BG_PORT_C = 1 };
typedef struct { uint8_t port, pin; } bg_pin_t;
#define BG_PB(n) ((bg_pin_t){ BG_PORT_B, (n) })
#define BG_PC(n) ((bg_pin_t){ BG_PORT_C, (n) })
#define BG_NO_PIN ((bg_pin_t){ 0xFF, 0xFF })
// SCK, MOSI and CS are fixed by the chip: PC0, PC1, PC3 (the SPIM2 pins).

// =============================================================================
// Panels: a physical display module = a controller driver + its geometry
// =============================================================================
struct bg_controller;  // a controller driver (internal interface)

// What the panel takes on the wire. Apps always draw RGB565; the driver converts.
enum { BG_RGB565 = 0, BG_RGB444 = 1, BG_RGB666 = 2, BG_MONO = 3 };
// How the panel is connected.
enum { BG_BUS_SPI = 1, BG_BUS_I2C = 2 };

typedef struct {
    const char *name;
    const struct bg_controller *controller;
    uint16_t width, height;          // visible pixels, native (portrait) orientation
    uint16_t ram_width, ram_height;  // the controller's memory (ST7789: 240 x 320)
    uint16_t offset_x, offset_y;     // where the visible area sits in that memory
    uint8_t invert;                  // 1: colours must be inverted (IPS panels)
    uint8_t bgr;                     // 1: blue and red are swapped on the glass
    uint8_t format;                  // BG_RGB565, BG_RGB666 or BG_MONO
    uint8_t variant;                 // controller-specific detail (see the preset)
} bg_panel_t;

// ---- presets: pick the one that matches your module ----------------------------
// Tested on the board:
extern const bg_panel_t bg_panel_st7789_240x280;   // 1.69" IPS (rounded corners)
// Compiled and unit-tested only (no hardware here to try them on):
extern const bg_panel_t bg_panel_st7789_240x240;   // 1.3" / 1.54" IPS
extern const bg_panel_t bg_panel_st7789_240x320;   // 2.0" / 2.4" IPS
extern const bg_panel_t bg_panel_st7789_135x240;   // 1.14" IPS (TTGO T-Display style)
extern const bg_panel_t bg_panel_st7789_170x320;   // 1.9" IPS
extern const bg_panel_t bg_panel_st7789_172x320;   // 1.47" IPS
extern const bg_panel_t bg_panel_st7735_128x160;   // 1.8" TFT, "red/black tab"
extern const bg_panel_t bg_panel_st7735_128x160_green;  // 1.8" TFT, "green tab"
extern const bg_panel_t bg_panel_st7735_80x160;    // 0.96" IPS
extern const bg_panel_t bg_panel_ili9341_240x320;  // 2.2" - 2.8" TFT
extern const bg_panel_t bg_panel_ili9488_320x480;  // 3.5" TFT, 18-bit colour over SPI
extern const bg_panel_t bg_panel_ssd1306_128x64;   // 0.96" / 1.3" mono OLED, I2C or SPI
extern const bg_panel_t bg_panel_ssd1306_128x32;   // 0.91" mono OLED, I2C or SPI
extern const bg_panel_t bg_panel_sh1106_128x64;    // 1.3" mono OLED, I2C or SPI
extern const bg_panel_t bg_panel_sh1107_128x128;   // 1.5" mono OLED (as on Baosec)

// =============================================================================
// Configuration: set every field you care about, then create the display
// =============================================================================
enum { BG_ROTATE_0 = 0, BG_ROTATE_90 = 1, BG_ROTATE_180 = 2, BG_ROTATE_270 = 3 };  // clockwise
#define BG_PANEL_DEFAULT (-1)

typedef struct {
    const bg_panel_t *panel;  // which module (required)

    // wiring
    bg_pin_t dc;         // data/command                         default PC2
    bg_pin_t reset;      // panel reset                          default PB4
    bg_pin_t backlight;  // backlight enable                     default PB5
    bg_pin_t te;         // tearing-effect output, if wired      default BG_NO_PIN

    // bus
    int bus;          // BG_BUS_SPI (default) or BG_BUS_I2C (mono OLEDs only)
    uint32_t spi_hz;  // SPI clock wanted; the chip makes 50 MHz / n, so this is rounded
                      // down to 25, 16.7, 12.5, 10 ... MHz. Default 25 MHz.
    int use_dma;      // 1: pixels by DMA (fast). 0: bit-banged GPIO (slow, always works)
    bg_pin_t sda, scl;   // I2C pins (any port B/C pins; needs pull-ups)  default PC7, PC8
    uint8_t i2c_addr;    // 7-bit I2C address                             default 0x3C
    uint32_t i2c_hz;     // I2C clock (bit-banged, approximate)           default 400 kHz

    // framebuffer: by default it lives in IFRAM (what the DMA can read), which
    // holds about 125,000 pixels. For bigger panels give it RAM here
    // (width * height * 2 bytes); pixels are then streamed out through IFRAM.
    uint16_t *framebuffer;
    uint32_t framebuffer_bytes;

    // picture
    int rotation;      // BG_ROTATE_*                                   default 0
    int mirror_x;      // flip left-right after rotating                default 0
    int mirror_y;      // flip top-bottom after rotating                default 0
    int invert;        // colour inversion: 0, 1 or BG_PANEL_DEFAULT
    int bgr;           // red/blue order:   0, 1 or BG_PANEL_DEFAULT
    int color_format;  // what goes over the wire: BG_PANEL_DEFAULT (the panel's own)
    int refresh_hz;    // the panel's own scan rate, 39..119 Hz         default 60
                       // (controllers without a rate table ignore it)
    int contrast;      // mono OLEDs: 0..255                            default 128

    // timing
    int fps_limit;       // cap on presents per second, 0 = no cap       default 0
    int tear_sync;       // 1: start each frame on the TE signal (needs te)  default 0

    // power
    int backlight_on;     // backlight state after create               default 1
    uint32_t dim_after_ms; // turn the backlight off after this long without a
                           // present, 0 = never; the next present turns it back on
} bg_config_t;

// A config with every field at its default for this panel.
bg_config_t bg_config_defaults(const bg_panel_t *panel);

// =============================================================================
// The display instance
// =============================================================================
typedef struct bg_display bg_display_t;

// Checks the config, sets up the hardware and the framebuffer. NULL on failure;
// bg_last_error() then says which setting was rejected and why.
bg_display_t *bg_display_create(const bg_config_t *cfg);
void bg_display_destroy(bg_display_t *d);  // backlight off, panel asleep
const char *bg_last_error(void);

// What you actually got (after rounding and rotation), plus live statistics.
typedef struct {
    const char *panel;
    int width, height;          // after rotation
    int rotation;
    int pixel_aspect_x, pixel_aspect_y;  // pixel shape, 1:1 = square
    int bus;                    // BG_BUS_SPI or BG_BUS_I2C
    int format;                 // what goes over the wire: BG_RGB565, BG_RGB666, BG_MONO
    uint32_t spi_hz;            // the real SPI clock
    int refresh_hz;             // the real panel scan rate (0: not controllable)
    int dma;                    // 1 if frames go straight from IFRAM by DMA
    uint32_t bytes_per_frame;
    uint32_t frames;            // presents so far
    int fps;                    // presents in the last second
    uint32_t last_send_ms;      // how long the last full frame took on the wire
} bg_info_t;
void bg_display_info(bg_display_t *d, bg_info_t *out);

// Sending the framebuffer to the glass.
void bg_display_present(bg_display_t *d);        // whole screen, returns when sent
void bg_display_present_async(bg_display_t *d);  // whole screen, returns at once
void bg_display_present_rect(bg_display_t *d, int x, int y, int w, int h);  // part, blocking
void bg_display_poll(bg_display_t *d);  // keeps a background send moving; call often
int bg_display_busy(bg_display_t *d);
void bg_display_wait(bg_display_t *d);  // call before drawing on the screen canvas again

// Changing settings later.
int bg_display_set_rotation(bg_display_t *d, int rotation);  // 0 or -1; clears the picture
void bg_display_set_backlight(bg_display_t *d, int on);
void bg_display_set_invert(bg_display_t *d, int on);
int bg_display_set_refresh(bg_display_t *d, int hz);         // returns the real rate, 0 if n/a
int bg_display_set_contrast(bg_display_t *d, int level);     // mono OLEDs 0..255; -1 if n/a
void bg_display_set_fps_limit(bg_display_t *d, int fps);
void bg_display_sleep(bg_display_t *d, int asleep);           // panel off/on, keeps settings

// Mono panels: a pixel is lit if its RGB565 colour is brighter than half.
//
// Errors: bit 1 command DMA stuck, 2 data DMA stuck, 4 frame never finished,
// 8 I2C device did not acknowledge.
int bg_display_error(bg_display_t *d);
void bg_display_clear_error(bg_display_t *d);

// =============================================================================
// Canvases and drawing
// =============================================================================
typedef struct bg_canvas {
    int w, h;
    uint16_t *(*row)(const struct bg_canvas *c, int y);  // pointer to row y
    uint16_t *pixels;  // RAM canvases: base pointer
    int stride;        // RAM canvases: pixels per row
} bg_canvas_t;

bg_canvas_t *bg_display_canvas(bg_display_t *d);  // the screen (lives in IFRAM)
void bg_canvas_init(bg_canvas_t *c, uint16_t *pixels, int w, int h);  // an off-screen RAM canvas
uint16_t *bg_canvas_row(const bg_canvas_t *c, int y);  // NULL if out of range

// Colours are RGB565.
#define BG_RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define BG_BLACK   0x0000
#define BG_WHITE   0xFFFF
#define BG_RED     0xF800
#define BG_GREEN   0x07E0
#define BG_BLUE    0x001F
#define BG_YELLOW  0xFFE0
#define BG_CYAN    0x07FF
#define BG_MAGENTA 0xF81F
#define BG_GRAY    0x8410
#define BG_TRANSPARENT 0xFFFFFFFFu  // as a text background: leave pixels alone

// All drawing is clipped to the canvas.
void bg_clear(bg_canvas_t *c, uint16_t color);
void bg_pixel(bg_canvas_t *c, int x, int y, uint16_t color);
void bg_hline(bg_canvas_t *c, int x, int y, int w, uint16_t color);
void bg_vline(bg_canvas_t *c, int x, int y, int h, uint16_t color);
void bg_rect(bg_canvas_t *c, int x, int y, int w, int h, uint16_t color);
void bg_fill_rect(bg_canvas_t *c, int x, int y, int w, int h, uint16_t color);
void bg_line(bg_canvas_t *c, int x0, int y0, int x1, int y1, uint16_t color);
void bg_circle(bg_canvas_t *c, int cx, int cy, int r, uint16_t color);
void bg_fill_circle(bg_canvas_t *c, int cx, int cy, int r, uint16_t color);

// Text: 6x10 font, each font pixel drawn as scale x scale. bg: colour or
// BG_TRANSPARENT. Returns the width drawn.
#define BG_FONT_W 6
#define BG_FONT_H 10
int bg_text(bg_canvas_t *c, int x, int y, const char *s, uint16_t fg, uint32_t bg, int scale);
int bg_text_width(const char *s, int scale);

// Images. stride = pixels per source row.
void bg_blit(bg_canvas_t *c, int x, int y, int w, int h, const uint16_t *src, int stride);
void bg_blit_indexed(bg_canvas_t *c, int x, int y, int w, int h, const uint8_t *src, int stride,
                     const uint16_t palette[256]);
// Stretch a sw x sh image onto a dw x dh area (nearest neighbour): for
// resolutions or pixel shapes that differ from the panel's.
void bg_blit_scaled(bg_canvas_t *c, int x, int y, int dw, int dh, const uint16_t *src, int sw, int sh,
                    int stride);

// =============================================================================
// Console: text straight to the glass (boot logs, errors), no framebuffer
// =============================================================================
void bg_console_clear(bg_display_t *d, uint16_t bg);
void bg_console_color(bg_display_t *d, uint16_t fg, uint16_t bg);
void bg_console_goto(bg_display_t *d, int col, int row);
void bg_console_putc(bg_display_t *d, char ch);
void bg_console_print(bg_display_t *d, const char *s);

#ifdef __cplusplus
}
#endif

#endif
