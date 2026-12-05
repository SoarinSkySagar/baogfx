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

