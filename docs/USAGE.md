# Using baogfx

This guide takes you from a blank project to a running display. It is in two
parts:

1. **C** — the library's native API, and the one the driver is written in.
2. **Rust** — the `no_std` bindings in [`rust/`](../rust/), which wrap the same
   C library.

Both parts use the same example: create a display, draw a shape and some text,
then present frames in a loop. The API reference is [`include/baogfx.h`](../include/baogfx.h)
for C and [`rust/src/lib.rs`](../rust/src/lib.rs) for Rust; panel presets and
configuration fields are listed in the [README](../README.md).

---

# Part 1: C

## 1. Build and link

As a submodule:

```sh
git submodule add https://github.com/SoarinSkySagar/baogfx.git lib/baogfx
git submodule update --init
```

Either build a static library:

```sh
make -C lib/baogfx SDK=path/to/baochip-sdk
# compile with -Ilib/baogfx/include, link lib/baogfx/build/libbaogfx.a
```

or add the sources to your own build:

```make
include lib/baogfx/baogfx.mk
CFLAGS += $(BAOGFX_CFLAGS)
SRCS   += $(BAOGFX_SRCS)
```

The board build needs `riscv64-unknown-elf-gcc` and picolibc headers. Without
baochip-sdk, build with `make PORT=none` (or `BAOGFX_PORT = none`) and define
the two clock functions yourself:

```c
uint32_t bg_now_ms(void);       // milliseconds since boot
void bg_sleep_ms(uint32_t ms);
```

## 2. Your first frame

```c
#include "baogfx.h"

int main(void) {
    // 1. Describe the display. Defaults for the panel, then change what you need.
    bg_config_t cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.rotation  = BG_ROTATE_90;   // landscape 280x240
    cfg.spi_hz    = 25000000;
    cfg.fps_limit = 30;

    // 2. Create the instance.
    bg_display_t *lcd = bg_display_create(&cfg);
    if (!lcd) {
        // bg_last_error() says which setting was rejected and why.
        for (;;) {}
    }

    // 3. Draw on its canvas.
    bg_canvas_t *c = bg_display_canvas(lcd);
    bg_clear(c, BG_BLACK);
    bg_fill_circle(c, 140, 120, 30, BG_RED);
    bg_text(c, 100, 20, "hello", BG_WHITE, BG_TRANSPARENT, 2);

    // 4. Send the framebuffer to the glass.
    bg_display_present(lcd);
    for (;;) {}
}
```

That is the whole shape of the API:

- `bg_config_defaults()` gives you a config for one panel; the panel pointer is
  the only required field.
- `bg_display_create()` checks the config, claims the hardware, and sets up the
  framebuffer. It returns `NULL` on failure.
- `bg_display_canvas()` returns the framebuffer you draw on.
- `bg_display_present()` sends it to the panel and returns when it has left.

There is one display instance at a time (one SPIM2 and one IFRAM). Creating a
second one fails with a message from `bg_last_error()`.

## 3. The frame loop

Blocking present:

```c
for (;;) {
    bg_clear(c, BG_BLACK);
    draw_scene(c);
    bg_display_present(lcd);     // CPU waits for the wire
}
```

For animation, send in the background and compute while the DMA runs:

```c
for (;;) {
    bg_display_wait(lcd);        // previous frame has left the framebuffer
    bg_clear(c, BG_BLACK);
    draw_scene(c);
    bg_display_present_async(lcd);
    game_tick();
    bg_display_poll(lcd);        // keeps the transfer moving, checks dim_after_ms
}
```

Never draw into the framebuffer while a background send is reading it:
`bg_display_wait()` (or `bg_display_poll()` until `!bg_display_busy()`) is the
rule. `bg_display_present_rect()` sends a dirty rectangle and blocks.

`cfg.fps_limit` caps presents per second (0 = no cap). `cfg.tear_sync = 1`
starts each frame on the TE signal, if you wired the `te` pin and the
controller supports it.

## 4. Drawing

Everything is clipped to the canvas, so coordinates may be negative or past the
edge. Colours are RGB565:

```c
bg_clear(c, BG_BLACK);
bg_pixel(c, x, y, BG_WHITE);
bg_hline(c, x, y, w, BG_RED);
bg_vline(c, x, y, h, BG_RED);
bg_rect(c, x, y, w, h, BG_GREEN);        // outline
bg_fill_rect(c, x, y, w, h, BG_BLUE);    // filled
bg_line(c, x0, y0, x1, y1, BG_YELLOW);
bg_circle(c, cx, cy, r, BG_CYAN);        // outline
bg_fill_circle(c, cx, cy, r, BG_MAGENTA);
```

There are constants for black, white, red, green, blue, yellow, cyan, magenta
and gray, plus `BG_RGB(r, g, b)` and a raw `uint16_t`.

Text uses a 6x10 ASCII font, with each font pixel drawn `scale` by `scale`:

```c
int w = bg_text(c, 10, 10, "Doom", BG_WHITE, BG_BLACK, 2);
int expected = bg_text_width("Doom", 2);   // both are 4 * 6 * 2
```

With `BG_TRANSPARENT` as the background, only the glyph pixels are drawn and the
existing picture shows through. Unknown characters render as `?`.

Images are copied with `bg_blit()` (`stride` = pixels per source row),
`bg_blit_indexed()` (8-bit pixels plus a 256-entry RGB565 palette), or
`bg_blit_scaled()` (nearest-neighbour stretch, for a different resolution or
pixel shape):

```c
bg_blit(c, 10, 10, w, h, image, w);
bg_blit_indexed(c, 10, 10, w, h, indexed, w, palette);
bg_blit_scaled(c, 0, 0, 280, 240, image, 320, 320, 320);
```

## 5. Panels, buses and wiring

Pick a preset from the README and pass it to `bg_config_defaults()`. The
preset carries the controller driver, geometry, RAM offsets, inversion and wire
format; your drawing code does not change between panels.

| Signal | Default | Notes |
|---|---|---|
| SCK, MOSI, CS | PC0, PC1, PC3 | fixed by the chip (SPIM2) |
| DC, RES, BLK | PC2, PB4, PB5 | set `cfg.dc`, `cfg.reset`, `cfg.backlight` |
| TE | none | `cfg.te`, needed for `tear_sync` |

SPI is the default bus, 25 MHz and DMA on. A mono OLED over I2C:

```c
bg_config_t cfg = bg_config_defaults(&bg_panel_ssd1306_128x64);
cfg.bus      = BG_BUS_I2C;
cfg.sda      = BG_PC(7);
cfg.scl      = BG_PC(8);
cfg.i2c_addr = 0x3C;
cfg.i2c_hz   = 400000;
cfg.reset    = BG_NO_PIN;   // most I2C modules have no reset pin
```

Mono panels are still drawn in RGB565; on the way out the driver lights a pixel
when its colour is brighter than half. Rotation and mirroring are done in
software for them.

Large panels can need more framebuffer than IFRAM holds. Give the driver RAM:

```c
static uint16_t fb[320 * 480];   // ILI9488: 307,200 bytes
cfg.framebuffer       = fb;
cfg.framebuffer_bytes = sizeof fb;
```

The ILI9488 also only takes RGB666; leave `cfg.color_format` at
`BG_PANEL_DEFAULT` and the driver converts from your RGB565 canvas.

## 6. Changing settings later

```c
bg_display_set_rotation(lcd, BG_ROTATE_180);   // 0 on success, -1 if refused
bg_display_set_backlight(lcd, 1);
bg_display_set_invert(lcd, 1);
int hz  = bg_display_set_refresh(lcd, 60);     // real rate, 0 if unsupported
int lev = bg_display_set_contrast(lcd, 200);   // mono OLEDs, -1 if unsupported
bg_display_set_fps_limit(lcd, 30);
bg_display_sleep(lcd, 1);                      // panel off; settings kept
bg_display_sleep(lcd, 0);
```

`bg_display_info(lcd, &info)` reports the size after rotation, the real SPI
clock and refresh rate, the wire format, bytes per frame, frame count, measured
fps and the duration of the last send.

## 7. Console

For boot logs and errors, the console writes characters straight through to the
glass without you managing a frame loop:

```c
bg_console_clear(lcd, BG_BLACK);
bg_console_color(lcd, BG_WHITE, BG_BLACK);
bg_console_goto(lcd, 0, 0);
bg_console_print(lcd, "boot: ok\n");
```

`bg_console_putc()` writes one character, `bg_console_goto()` moves to a
column/row, and the console scrolls by clearing when it reaches the bottom.

## 8. Off-screen canvases

A `bg_canvas_t` does not have to belong to a display; point it at any RAM and
draw on it, then blit it to the screen:

```c
static uint16_t pixels[128 * 64];
bg_canvas_t off;
bg_canvas_init(&off, pixels, 128, 64);

bg_fill_rect(&off, 0, 0, 128, 64, BG_BLUE);
bg_text(&off, 4, 4, "hud", BG_WHITE, BG_BLUE, 1);

bg_blit(c, x, y, 128, 64, pixels, 128);
```

The drawing code only needs row pointers, so it also runs on a host; that is
how `make test` checks it without a board.

## 9. Errors

The display keeps error bits for hardware trouble:

| Bit | Meaning |
|---|---|
| 1 | command DMA stuck |
| 2 | data DMA stuck |
| 4 | frame never finished |
| 8 | I2C device did not acknowledge |

```c
int err = bg_display_error(lcd);
bg_display_clear_error(lcd);
```

Wrong configuration is reported by `bg_display_create()` returning `NULL` and
`bg_last_error()` naming the field and the reason.

---

# Part 2: Rust

The crate in [`rust/`](../rust/) has raw FFI in `baogfx::sys` and safe wrappers
at the crate root. It is `no_std`, allocation-free, and builds the C library
itself. This section mirrors the C walkthrough; [`rust/README.md`](../rust/README.md)
has the build details.

## 1. Add the crate

```toml
[dependencies]
baogfx = { path = "lib/baogfx/rust" }
baochip-sdk = { path = "lib/baochip-sdk" }   # provides dbs_timer_millis()
```

You need the `riscv32imac-unknown-none-elf` target, `riscv64-unknown-elf-gcc`
and picolibc. The build script finds the usual Debian/Ubuntu picolibc path and
links it; `BAOGFX_LIBC_DIR`, `BAOGFX_SDK`, `BAOGFX_CC` and friends override the
defaults, and `BAOGFX_NO_LIBC=1` opts out of the automatic `libc.a`.

Link with the SDK's linker script as its Rust examples do:

```toml
# .cargo/config.toml
[build]
target = "riscv32imac-unknown-none-elf"

[target.riscv32imac-unknown-none-elf]
linker = "rust-lld"
rustflags = ["-C", "link-arg=-Tlink.x"]   # baochip-sdk/link.x
```

## 2. Your first frame

```rust
#![no_std]
#![no_main]

use baogfx::{Color, Config, Display, Panel, Rotation, TextBg};

#[unsafe(no_mangle)]
pub extern "C" fn main() -> ! {
    let cfg = Config::new(Panel::ST7789_240X280)
        .rotation(Rotation::Deg90)   // landscape 280x240
        .spi_hz(25_000_000)
        .fps_limit(30);

    let mut lcd = match Display::create(&cfg) {
        Ok(lcd) => lcd,
        Err(e) => panic!("{}", e.as_str()),   // e.g. "refresh_hz must be 39..119"
    };

    {
        let mut c = lcd.canvas();
        c.clear(Color::BLACK);
        c.fill_circle(140, 120, 30, Color::RED);
        c.text(100, 20, "hello", Color::WHITE, TextBg::Transparent, 2);
    }   // the canvas borrow ends here

    lcd.present();
    loop {}
}

#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    loop {}
}
```

`Panel` and `Rotation` replace the C constants; `Config` is a builder over
`bg_config_t`. `Display` is the single instance: a second `Display::create()`
fails while one is alive, and dropping it turns the backlight off and sleeps the
panel. `Canvas` borrows the display mutably, so the compiler enforces the
"do not draw while presenting" rule.

## 3. The frame loop

```rust
loop {
    lcd.wait();                  // previous frame has left the framebuffer
    {
        let mut c = lcd.canvas();
        c.clear(Color::BLACK);
        draw_scene(&mut c);
    }
    lcd.present_async();
    game_tick();
    lcd.poll();                  // keeps a background DMA send moving
}
```

Blocking alternatives are `present()` and `present_rect(x, y, w, h)`;
`busy()` and `wait()` query the background send. `set_fps_limit()` changes the
cap at runtime.

## 4. Drawing

```rust
use baogfx::{Canvas, Color, TextBg};

c.clear(Color::BLACK);
c.pixel(x, y, Color::WHITE);
c.hline(x, y, w, Color::RED);
c.vline(x, y, h, Color::RED);
c.rect(x, y, w, h, Color::GREEN);
c.fill_rect(x, y, w, h, Color::BLUE);
c.line(x0, y0, x1, y1, Color::YELLOW);
c.circle(cx, cy, r, Color::CYAN);
c.fill_circle(cx, cy, r, Color::MAGENTA);

let w = c.text(10, 10, "Doom", Color::WHITE, TextBg::Transparent, 2);
let expected = Canvas::text_width("Doom", 2);
```

`Color::rgb(r, g, b)` builds an RGB565 colour, and `Color` converts to and from
`u16`. The text background takes either `TextBg::Transparent` or any `Color`.
Strings are copied into a 255-byte NUL-terminated buffer for C; longer text is
truncated at a UTF-8 boundary, and non-ASCII bytes render as `?`.

Blits have the same three forms:

```rust
c.blit(x, y, w, h, &image, w);
c.blit_indexed(x, y, w, h, &indexed, w, &palette);   // palette: [u16; 256]
c.blit_scaled(x, y, 280, 240, &image, 320, 320, 320);
```

`Canvas::row(y)` returns a `&[u16]` row for direct inspection or drawing.

## 5. Panels and config

`Panel` has a constant for every preset:

```rust
Panel::ST7789_240X280
Panel::ST7735_80X160
Panel::ILI9341_240X320
Panel::ILI9488_320X480
Panel::SSD1306_128X64
Panel::SH1107_128X128
// ... and the rest, see rust/src/lib.rs
```

Mono OLED over I2C:

```rust
use baogfx::{NO_PIN, pin_c};

let cfg = Config::new(Panel::SSD1306_128X64)
    .i2c(pin_c(7), pin_c(8), 0x3C, 400_000)
    .pins(pin_c(2), NO_PIN, NO_PIN);
```

A RAM framebuffer for a large panel (the buffer must outlive the display):

```rust
let mut fb = [0u16; 320 * 480];
let cfg = unsafe {
    Config::new(Panel::ILI9488_320X480).framebuffer(fb.as_mut_ptr(), fb.len())
};
let lcd = Display::create(&cfg).expect("ILI9488");
// use lcd while fb is still alive
```

Other builder methods: `mirror_x`, `mirror_y`, `invert`, `bgr`, `pins`, `te`,
`spi_hz`, `use_dma`, `refresh_hz`, `contrast`, `fps_limit`, `tear_sync`,
`backlight_on` and `dim_after_ms`. `Config::raw()` exposes the C struct for
anything not wrapped.

## 6. Runtime controls, console and errors

```rust
lcd.set_rotation(Rotation::Deg180);   // false if refused
lcd.set_backlight(true);
lcd.set_invert(true);
let hz  = lcd.set_refresh(60);        // real rate, 0 if unsupported
let lev = lcd.set_contrast(200);      // mono OLEDs, -1 if unsupported
lcd.set_fps_limit(30);
lcd.sleep(true);
lcd.sleep(false);

lcd.console_clear(Color::BLACK);
lcd.console_color(Color::WHITE, Color::BLACK);
lcd.console_goto(0, 0);
lcd.console_print("boot: ok\n");

let info = lcd.info();
let (w, h) = (info.width(), info.height());
let _fps = info.fps();
let err = lcd.error();                // same bits as the C API
lcd.clear_error();
```

`Display::create()` returns `Err(baogfx::Error)` whose `as_str()` is the same
message `bg_last_error()` would give. `baogfx::last_error()` fetches it without
a display.

## 7. Off-screen canvases

```rust
use baogfx::{Canvas, CanvasBuffer, Color};

let mut pixels = [0u16; 128 * 64];
let mut buf = CanvasBuffer::new(&mut pixels, 128, 64).expect("buffer fits");
{
    let mut c = buf.canvas();
    c.fill_rect(0, 0, 128, 64, Color::BLUE);
    c.text(4, 4, "hud", Color::WHITE, Color::BLUE, 1);
}
// then copy pixels to the screen canvas with blit(...)
```

`CanvasBuffer::new` fails if the slice is smaller than `width * height`.

## 8. Raw FFI

`baogfx::sys` mirrors `include/baogfx.h` exactly. Every safe wrapper exposes
its raw pointer, so you can mix the two:

```rust
let raw = lcd.as_ptr();
unsafe { baogfx::sys::bg_display_set_fps_limit(raw, 60) };
```

Raw panel pointers can be wrapped with `unsafe { Panel::from_raw(ptr) }`.

## 9. Tests

```sh
make rust-test         # or: cargo test --manifest-path rust/Cargo.toml
```

On a host target, the build script compiles the portable driver with
`tests/stub_bus.c`, so these tests exercise the real drawing code and controller
drivers with a recording bus, no board needed. On a RISC-V target it builds the
same `libbaogfx.a` the C users link.
