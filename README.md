# baogfx

Display driver and graphics library for the **Baochip-1x** ([Dabao](https://www.crowdsupply.com/baochip/dabao)
board). Bare-metal C, with `no_std` Rust bindings in [`rust/`](rust/). Its only outside dependency
is a millisecond clock, taken from [baochip-sdk](https://github.com/samblenny/baochip-sdk) by
default (`src/port_sdk.c`).

**New here?** The [usage guide](docs/USAGE.md) goes from a blank project to a first frame in C,
then shows the same in Rust.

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

## Example

The [usage guide](docs/USAGE.md#part-1-c) walks through this step by step, and
then does the same in Rust.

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

## Displays

Pick the preset that matches your module; nothing else in your app changes.

| Preset | Controller | Size | Wire format | Bus | Status |
|---|---|---|---|---|---|
| `bg_panel_st7789_240x280` | ST7789 | 240x280 | RGB565 | SPI | **on the board** (Doom, 21 fps) |
| `bg_panel_st7789_240x240` / `_240x320` / `_135x240` / `_170x320` / `_172x320` | ST7789 | as named | RGB565 | SPI | unit-tested |
| `bg_panel_st7735_128x160` (red/black tab), `_128x160_green`, `_80x160` | ST7735 | as named | RGB565 | SPI | unit-tested |
| `bg_panel_ili9341_240x320` | ILI9341 | 240x320 | RGB565 | SPI | unit-tested |
| `bg_panel_ili9488_320x480` | ILI9488 | 320x480 | RGB666 (18-bit) | SPI | unit-tested; needs `cfg.framebuffer` (307 KB of RAM) |
| `bg_panel_ssd1306_128x64` / `_128x32` | SSD1306 | as named | 1-bit mono | I2C or SPI | unit-tested |
| `bg_panel_sh1106_128x64` | SH1106 | 128x64 | 1-bit mono | I2C or SPI | unit-tested |
| `bg_panel_sh1107_128x128` | SH1107 | 128x128 | 1-bit mono | I2C or SPI | unit-tested |

Apps always draw RGB565. The driver converts on the way out: to 3 bytes per pixel for 18-bit
panels, or to 1 bit (lit = brighter than half) packed into 8-row pages for OLEDs. OLED rotation
is done in software during that step. Only the ST7789 240x280 has run on real hardware; the rest
follow the init sequences in common use (Adafruit, TFT_eSPI, xous-core for the SH1107) and are
checked byte-for-byte on the host.

Not possible on this chip: RGB/DPI parallel panels (not enough pins, frame too big for IFRAM)
and MIPI DSI (no D-PHY). Not written yet: 8080 parallel (would need the BIO cores), GC9A01,
4-bit grey OLEDs (SSD1327).

## Every setting (`bg_config_t`)

| Field | Default | Meaning |
|---|---|---|
| `panel` | (required) | the display module: `&bg_panel_st7789_240x280` |
| `dc`, `reset`, `backlight` | PC2, PB4, PB5 | wiring; any port B/C pin |
| `te` | none | tearing-effect output, if your module has one wired |
| `bus` | SPI | `BG_BUS_SPI` or `BG_BUS_I2C` (mono OLEDs) |
| `sda`, `scl`, `i2c_addr`, `i2c_hz` | PC7, PC8, 0x3C, 400 kHz | I2C wiring (needs pull-ups, usually on the module) |
| `framebuffer`, `framebuffer_bytes` | none | RAM for the framebuffer when it does not fit in IFRAM (~125,000 pixels) |
| `spi_hz` | 25 MHz | SPI clock; the chip makes 50 MHz / n, so it is rounded down (25, 16.7, 12.5 … MHz) |
| `use_dma` | 1 | 1: pixels by DMA (fast); 0: bit-banged GPIO (slow, always works) |
| `rotation` | 0 | `BG_ROTATE_0/90/180/270`, clockwise |
| `mirror_x`, `mirror_y` | 0 | flip after rotating |
| `invert` | panel default | colour inversion (IPS panels need it) |
| `bgr` | panel default | red/blue order |
| `color_format` | panel's own | what goes over the wire; asking for something the panel cannot take is refused |
| `refresh_hz` | 60 | the panel's own scan rate, 39–119 Hz, snapped to the controller's table (ST7789, ILI9341; others ignore it) |
| `contrast` | 128 | mono OLEDs: 0–255 |
| `fps_limit` | 0 | cap on presents per second (0 = none) |
| `tear_sync` | 0 | start each frame on the TE signal (needs `te`) |
| `backlight_on` | 1 | backlight after create |
| `dim_after_ms` | 0 | backlight off after this long without a present; the next present turns it on |

Resolution, aspect ratio and pixel shape come from the panel and the rotation; read them back
with `bg_display_info()` along with the real SPI clock, refresh rate, measured fps and how long
the last frame took on the wire. To show content made for another resolution or pixel shape,
draw it with `bg_blit_scaled`.

Change things later with `bg_display_set_rotation / _set_backlight / _set_invert /
_set_refresh / _set_contrast / _set_fps_limit / _sleep`.

## Wiring

| Signal | Pin | |
|---|---|---|
| SCK | PC0 | fixed: SPIM2 |
| MOSI | PC1 | fixed: SPIM2 |
| CS | PC3 | fixed: SPIM2 |
| DC / RES / BLK | config | defaults PC2 / PB4 / PB5 |

3.3 V only.

## Numbers (280x240; fps measured on the board, 86 ms measured, 43 ms computed)

| SPI clock | full frame on the wire | Doom |
|---|---|---|
| 12.5 MHz | 86 ms | 11 fps |
| 25 MHz (default) | 43 ms | 21 fps |

The SPI link is the limit, not the CPU: `bg_display_present_async` overlaps the transfer with
rendering, so the frame rate tracks the wire time.

## Hard-won rules (from bringing Doom up)

* **Panel commands go over GPIO, pixel data over the SPIM.** Sending CASET/RASET/RAMWR through
  the SPIM blanked the panel on the board. The likely reason, per a comment in xous-core's
  sh1107.rs: the uDMA reports "done" before the last byte has left the wire, so the DC line
  flipped while a command byte was still going out.
* **MADCTL's MX/MY mirror the RAM's physical columns/rows, not the logical x/y.** With
  rows/columns exchanged (MV), that decides which end of RAM the visible window sits at. Our
  panel's symmetric offsets hid the difference; the 135x240 test against TFT_eSPI's offsets
  caught it.
* **A SPIM TxData command carries at most 65,536 words** (16-bit length field); a whole frame in
  one command overflows into the word-size field and sends garbage. Frames are chunked.
* **DMA transfers are at most 65,534 bytes** and only read IFRAM (`0x50000000`–`0x5003FFFF`).
  Framebuffer rows are laid out across both IFRAM banks; the first 2 KB is left for the SDK UART
  and the top 256 bytes hold the SPIM command list.
* Every wait has a timeout that scales with the SPI clock and sets an error bit
  (`bg_display_error`).
* One instance at a time: there is one SPIM2 and one IFRAM.

## Adding another display controller or bus

A controller is a `struct bg_controller` (see `src/internal.h`: geometry, init, orientation,
flush, window, invert, refresh, sleep, tearing, contrast) plus `bg_panel_t` presets. A
window-based colour chip reuses `bg_flush_rgb`; anything else writes its own `flush`. A bus is a
`struct bg_bus` (init, write). Apps do not change.

## Rust bindings

`rust/` is a `no_std` crate: raw FFI in `baogfx::sys` plus safe wrappers
(`Config`, `Display`, `Canvas`, `CanvasBuffer`, `Color`, ...). Its build script
compiles this library with the same Makefile, for the board or for the host
stub bus used by the tests.

```toml
[dependencies]
baogfx = { path = "lib/baogfx/rust" }
```

```rust
use baogfx::{Color, Config, Display, Panel, Rotation};

let cfg = Config::new(Panel::ST7789_240X280).rotation(Rotation::Deg90);
let mut lcd = Display::create(&cfg).unwrap();
let mut c = lcd.canvas();
c.clear(Color::BLACK);
c.fill_circle(140, 120, 30, Color::RED);
drop(c);
lcd.present();
```

The [Rust part of the usage guide](docs/USAGE.md#part-2-rust) mirrors the C
walkthrough; [`rust/README.md`](rust/README.md) has the board build flags and
the full API. `cargo test` in `rust/` (or `make rust-test`) runs on the host.

## Xous display service

`xous/` is a separate crate, `baogfx-xous`, that runs baogfx as a Xous service: one process owns
the panel, other Xous apps draw into their own frame and send it over. Only the hardware layer is
replaced (`src/backend_xous.c` plus Rust glue on bao1x-hal); the canvas, controller drivers and
config are the same code. See [`xous/README.md`](xous/README.md). **It compiles for
`riscv32imac-unknown-xous-elf` and is tested on a PC against a mock bus, but has not been run on a
board yet.**

## Tests and status

`make test` runs on the host: drawing (29 checks) and every controller driver with the bus
replaced by a recorder (77 checks): geometry against TFT_eSPI's offsets for all four rotations,
the 18-bit conversion, OLED page packing and software rotation, I2C framing, RAM framebuffers,
refresh tables, contrast, and every refused setting with its message.

On the board: the ST7789 240x280 at rotation 0 and 90, DMA full frames, background sends
overlapping rendering (Doom at 21 fps), the GPIO fallback and the console. Everything else is
host-tested only until someone plugs in that display.

The Rust bindings have their own host tests (`make rust-test`): drawing, blits, colours and a
full display lifecycle against the recording bus.

## Credits

* SPIM / uDMA register layout and command encoding, and the SH1107 init sequence: from
  [xous-core](https://github.com/betrusted-io/xous-core) (`libs/bao1x-hal`).
* GPIO register addresses: [baochip-sdk](https://github.com/samblenny/baochip-sdk).
* Panel init sequences: as commonly used by Adafruit's display libraries and TFT_eSPI.
* `src/font6x10.h` is rendered from DejaVu Sans Mono by `tools/gen_font.py`.
