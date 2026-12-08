# baogfx for Rust

Rust bindings for the baogfx display driver. `no_std`, no allocation, no
dependencies beyond the C library it wraps.

- [`baogfx::sys`](src/sys.rs) — raw FFI, one item per declaration in
  `include/baogfx.h` (opaque types, structs, constants, panel presets).
- crate root — safe wrappers: `Config` builder, `Display`, `Canvas`,
  `CanvasBuffer`, `Color`, `TextBg`, `Panel`, `Rotation`, `Info`, `Error`.

The build script compiles the C library for you:

| Target | What is built |
|---|---|
| `riscv32*-none-elf` | `libbaogfx.a` for the board, with the project's `Makefile` |
| anything else (host) | the portable driver + `tests/stub_bus.c`, so `cargo test` works on a PC |

## Requirements

- Rust with the `riscv32imac-unknown-none-elf` target
  (`rustup target add riscv32imac-unknown-none-elf`)
- `riscv64-unknown-elf-gcc` / `-ar`
- picolibc (for `memcpy`/`memset` in the bare-metal build; the Xous build does not need it)
- [baochip-sdk](https://github.com/samblenny/baochip-sdk) checked out next to
  this repository (the default is `../baochip-sdk` from the repo root)

## Use

```toml
[dependencies]
baogfx = { path = "lib/baogfx/rust" }
baochip-sdk = { path = "lib/baochip-sdk" }   # supplies dbs_timer_millis()
```

```rust
#![no_std]
#![no_main]

use baogfx::{Color, Config, Display, Panel, Rotation, TextBg};

#[unsafe(no_mangle)]
pub extern "C" fn main() -> ! {
    let cfg = Config::new(Panel::ST7789_240X280)
        .rotation(Rotation::Deg90)      // landscape 280x240
        .spi_hz(25_000_000)
        .fps_limit(30);

    let mut lcd = match Display::create(&cfg) {
        Ok(lcd) => lcd,
        Err(_) => loop {},              // baogfx::last_error() says what was refused
    };

    {
        let mut c = lcd.canvas();
        c.clear(Color::BLACK);
        c.fill_circle(140, 120, 30, Color::RED);
        c.text(100, 20, "hello", Color::WHITE, TextBg::Transparent, 2);
    }
    lcd.present_async();
    // ... compute the next frame, calling lcd.poll() now and then ...
    loop {
        lcd.wait();
        lcd.poll();
    }
}
```

Add the SDK's linker script like the SDK's own examples do:

```toml
# .cargo/config.toml
[build]
target = "riscv32imac-unknown-none-elf"

[target.riscv32imac-unknown-none-elf]
linker = "rust-lld"
rustflags = ["-C", "link-arg=-Tlink.x"]   # baochip-sdk/link.x
```

The build script finds picolibc's `libc.a` in the usual Debian/Ubuntu location
and links it. Point `BAOGFX_LIBC_DIR` at another directory, or set
`BAOGFX_NO_LIBC=1` to link it yourself.

`Panel` has a constant for every preset in the C library:
`ST7789_240X280`, `ST7789_240X240`, `ST7789_240X320`, `ST7789_135X240`,
`ST7789_170X320`, `ST7789_172X320`, `ST7735_128X160`,
`ST7735_128X160_GREEN`, `ST7735_80X160`, `ILI9341_240X320`,
`ILI9488_320X480`, `SSD1306_128X64`, `SSD1306_128X32`, `SH1106_128X64`,
`SH1107_128X128`.

## Typical loop

`Display::present_async` starts a DMA transfer and returns. Compute the next
frame while it runs, calling `poll` occasionally, then `wait` before drawing
into the framebuffer again (the C driver documents the same rule).

For an off-screen buffer:

```rust
let mut pixels = [0u16; 128 * 64];
let mut buf = baogfx::CanvasBuffer::new(&mut pixels, 128, 64).unwrap();
buf.canvas().fill_rect(8, 8, 32, 16, Color::CYAN);
```

## Building the C library

The build script runs the repository `Makefile`, so `make test` and the Rust
crate share the same sources. Override the defaults with environment variables:

| Variable | Meaning | Default |
|---|---|---|
| `BAOGFX_SDK` | directory holding `baochip_sdk.h` | `../baochip-sdk` |
| `BAOGFX_PORT` | `sdk` or `none` | `sdk` |
| `BAOGFX_CC` / `BAOGFX_AR` | RISC-V compiler and archiver | `riscv64-unknown-elf-*` |
| `BAOGFX_PICOLIBC_INC` | picolibc headers | `/usr/lib/picolibc/riscv64-unknown-elf/include` |
| `BAOGFX_LIBC_DIR` | directory with picolibc `libc.a` | Debian path above |
| `BAOGFX_NO_LIBC` | set to skip linking picolibc | unset |

If you build with `BAOGFX_PORT=none` (a runtime that is not the SDK), export
the two clock functions yourself:

```rust
#[unsafe(no_mangle)]
pub extern "C" fn bg_now_ms() -> u32 { /* milliseconds since boot */ 0 }

#[unsafe(no_mangle)]
pub extern "C" fn bg_sleep_ms(ms: u32) { /* sleep */ }
```

## Host tests

```sh
cargo test                 # from rust/
```

`build.rs` compiles `canvas.c`, `display.c`, `st77xx.c`, `ssd13xx.c` and
`tests/stub_bus.c` for the host, so the tests exercise the real drawing code
and the controller drivers with a recording bus, no board attached.

## Notes

- The display is a singleton. `Display::create` fails while another `Display`
  is alive, and `Drop` turns the backlight off and sleeps the panel.
- `Canvas` borrows the display mutably; you cannot present while a canvas is
  alive, which matches the driver's "wait before drawing again" rule.
- Strings are copied into a 255-byte NUL-terminated buffer for the C calls;
  longer strings are truncated at a UTF-8 boundary. The font is ASCII, so
  other bytes render as `?`.
- Drawing always uses RGB565. The C driver converts to RGB666 or 1-bit mono on
  the way out.
- `Config::framebuffer` is `unsafe`: the buffer must outlive the `Display`.
