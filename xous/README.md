# baogfx-xous: baogfx as a Xous display service

A Xous service that owns the display, and a small client library for apps that want to draw.
The service wraps the same C core as everywhere else in baogfx. Only the hardware layer is
new: `src/backend_xous.c` (pins and the SPI master as a few `bgx_*` calls) and `src/backend.rs`
(those calls on bao1x-hal: `IoxHal` for GPIO, `Spim` channel 2 for SPI).

## Status

| | |
|---|---|
| Compiles for `riscv32imac-unknown-xous-elf` (service and client example) | yes |
| Service logic, protocol and C glue tested on a PC against a mock bus | yes (3 + 10 Rust tests, 21 C checks) |
| Run in Xous hosted mode | **no** |
| Run on a Dabao | **no** |

The host tests check what would be sent to the panel, byte for byte. They do not exercise Xous
messaging or real hardware.

**First thing to check on a board:** that the screen comes up. The bare-metal driver found that
sending panel commands through the SPI master blanked the ST7789, so it sends them over GPIO.
This layer sends commands through the SPI master the way xous-core's SH1107 driver does
(full duplex, wait for the reply). That is proven for that OLED, not for this TFT.

## Limits

- No DMA fast path and no IFRAM framebuffer: frames are copied into a RAM framebuffer and sent in
  16 KiB batches. Speed is unmeasured.
- No I2C panels (the Xous layer refuses them with a message); SPI panels and SPI mono OLEDs work.
- One display, one service.

## Layout

```
src/protocol.rs   message ids and wire types (no Xous dependency)
src/service.rs    owns the Display; handles requests (no IPC, no hardware)
src/server.rs     registers the name, receives messages, calls Service (Xous)
src/client.rs     Client + Frame: connect, draw into a Frame, present
src/backend.rs    bgx_* on bao1x-hal (Xous only)
src/mock.rs       recording fake of bgx_* (PC only)
src/bin/baogfx-service.rs   service for ST7789 240x280, rotation 90, 25 MHz
examples/hello.rs           client: circle and text
tests/service.rs            host tests
```

## Protocol

A client draws into its own page-aligned frame (`width * height` RGB565 `u16`) and lends it with
`PRESENT`; the service copies it into the display and sends it. Everything else is a scalar:
`INFO`, `SET_ROTATION`, `SET_BACKLIGHT`, `SET_INVERT`, `SET_CONTRAST`, `SET_FPS_LIMIT`, `SLEEP`,
`STATS`, `SHUTDOWN`. A frame of the wrong size is refused and counted. Details in
`src/protocol.rs`.

```rust
let client = baogfx_xous::client::Client::connect()?;
let mut frame = client.new_frame()?;
let mut canvas = frame.canvas();
// draw with the normal baogfx canvas API ...
drop(canvas);
client.present(&frame)?;
```

## Build

Needs an xous-core checkout two directories above this crate (`../../xous-core`), the
`riscv32imac-unknown-xous-elf` Rust target, and a `Cargo.lock` that pins `usb-device`
(the one in this directory does).

```bash
cargo test                                   # host: protocol + service tests
cargo build --release --features server --bin baogfx-service --target riscv32imac-unknown-xous-elf
cargo build --release --example hello --target riscv32imac-unknown-xous-elf
```

Packing the service into a bootable image is done with xous-core's `cargo xtask` for the Dabao.
That step has not been done here.
