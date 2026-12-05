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
