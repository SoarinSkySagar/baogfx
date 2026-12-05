# baogfx

Display driver and graphics library for the **Baochip-1x** ([Dabao](https://www.crowdsupply.com/baochip/dabao)
board). Bare-metal C. Its only outside dependency is a millisecond clock, taken from
[baochip-sdk](https://github.com/samblenny/baochip-sdk) by default (`src/port_sdk.c`). Doom runs on
it at 21 fps on a 240x280 ST7789.

## Add it to your project

As a git submodule:

```sh
git submodule add https://github.com/SoarinSkySagar/baogfx.git lib/baogfx
git submodule update --init          # after cloning a project that already has it
```

Then either build the library and link it:

```sh
make -C lib/baogfx SDK=path/to/baochip-sdk     # -> lib/baogfx/build/libbaogfx.a
# compile your code with -Ilib/baogfx/include, link lib/baogfx/build/libbaogfx.a
```

or compile its sources with your own flags from your Makefile:

```make
include lib/baogfx/baogfx.mk
CFLAGS += $(BAOGFX_CFLAGS)      # -I.../include
SRCS   += $(BAOGFX_SRCS)        # the .c files
```

Not using baochip-sdk? Build with `make PORT=none` (or set `BAOGFX_PORT = none` before including
`baogfx.mk`) and define these two yourself:

```c
uint32_t bg_now_ms(void);       // milliseconds since boot
void bg_sleep_ms(uint32_t ms);
```

When linking with the SDK's static library, wrap the libraries in `-Wl,--start-group ... -Wl,--end-group`
so the order does not matter.

Needs: `riscv64-unknown-elf-gcc` and picolibc headers for the board build (Debian/Ubuntu:
`gcc-riscv64-unknown-elf picolibc-riscv64-unknown-elf`; override the header path with
`PICOLIBC_INC=`), any host `cc` for `make test`.

## How it is built

Three layers, the same split as Zephyr's display API or LVGL:

| Layer | What it is | Files |
|---|---|---|
| **Bus** | how bytes travel: SPI (SPIM2 + DMA, commands over GPIO) or I2C (bit-banged). | `src/bus_spi.c`, `src/bus_i2c.c` |
| **Controller driver** | everything specific to one display chip: commands, address offsets, refresh table, wire format. | `src/st77xx.c`, `src/ssd13xx.c` |
| **Display instance** | created from a config. Owns the framebuffer, sends frames (DMA straight from IFRAM, or converted through a staging buffer), paces the frame rate, backlight, sleep, statistics, text console. | `src/display.c` |
| **Canvas** | what you draw on: the display's framebuffer or any RAM buffer. Every drawing call takes the canvas first. | `src/canvas.c` |

## Use it like Express

```c
#include "baogfx.h"

// 1. describe the display (start from the panel's defaults, change what you need)
bg_config_t cfg = bg_config_defaults(&bg_panel_st7789_240x280);
cfg.rotation  = BG_ROTATE_90;     // landscape 280x240
cfg.spi_hz    = 25000000;
cfg.fps_limit = 30;

// 2. create the instance
bg_display_t *lcd = bg_display_create(&cfg);
if (!lcd) { /* bg_last_error() says which setting was rejected */ }

// 3. use it
bg_canvas_t *c = bg_display_canvas(lcd);
for (;;) {
    bg_display_wait(lcd);                 // last frame has left the framebuffer
    bg_clear(c, BG_BLACK);
    bg_fill_circle(c, 140, 120, 30, BG_RED);
    bg_text(c, 100, 20, "hello", BG_WHITE, BG_TRANSPARENT, 2);
    bg_display_present_async(lcd);        // DMA sends it while you compute the next frame
    // ... game logic, calling bg_display_poll(lcd) now and then ...
}
```
