# baogfx: display driver + graphics library for the Baochip-1x (Dabao).
#   make                       build/libbaogfx.a for the board (rv32imac)
#   make SDK=path/to/baochip-sdk   where baochip_sdk.h lives (default ../baochip-sdk)
#   make PORT=none             leave out src/port_sdk.c; you define bg_now_ms/bg_sleep_ms
#   make test                  host unit tests (no board, no RISC-V toolchain needed)
#   make rust-test             Rust bindings tests on the host
#   make rust                  build the Rust crate for the board (rustup target needed)
SDK ?= ../baochip-sdk
PORT ?= sdk
OUT := build
CC := riscv64-unknown-elf-gcc
AR := riscv64-unknown-elf-ar
PICOLIBC_INC ?= /usr/lib/picolibc/riscv64-unknown-elf/include

BAOGFX_PORT := $(PORT)
include baogfx.mk

CFLAGS := -march=rv32imac -mabi=ilp32 -mstrict-align -Os -Wall -Wextra \
	-ffunction-sections -fdata-sections \
	-I$(PICOLIBC_INC) -Iinclude -Isrc -I$(SDK)
SRCS := $(patsubst $(BAOGFX_DIR)/%,%,$(BAOGFX_SRCS))
OBJS := $(patsubst src/%.c,$(OUT)/%.o,$(SRCS))
HDRS := include/baogfx.h src/internal.h src/font6x10.h
HOSTCC := cc -Wall -Wextra -O1 -Iinclude -Isrc
DRIVERS := src/display.c src/st77xx.c src/ssd13xx.c src/canvas.c

.PHONY: all test clean rust-test rust
all: $(OUT)/libbaogfx.a

$(OUT)/%.o: src/%.c $(HDRS)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/libbaogfx.a: $(OBJS)
	rm -f $@
	$(AR) rcs $@ $^

test: $(OUT)/test_draw $(OUT)/test_display $(OUT)/test_backend_xous
	./$(OUT)/test_draw
	./$(OUT)/test_display
	./$(OUT)/test_backend_xous

$(OUT)/test_draw: tests/test_draw.c src/canvas.c $(HDRS)
	@mkdir -p $(OUT)
	$(HOSTCC) tests/test_draw.c src/canvas.c -o $@

$(OUT)/test_display: tests/test_display.c tests/stub_bus.c tests/stub_bus.h $(DRIVERS) $(HDRS)
	@mkdir -p $(OUT)
	$(HOSTCC) -Itests tests/test_display.c tests/stub_bus.c $(DRIVERS) -o $@

# the Xous glue (src/backend_xous.c) against a fake of the Rust side, on the host
$(OUT)/test_backend_xous: tests/test_backend_xous.c src/backend_xous.c $(DRIVERS) $(HDRS)
	@mkdir -p $(OUT)
	$(HOSTCC) tests/test_backend_xous.c src/backend_xous.c $(DRIVERS) -o $@

clean:
	rm -f $(OUT)/*.o $(OUT)/libbaogfx.a $(OUT)/test_draw $(OUT)/test_display $(OUT)/test_backend_xous

# Rust bindings (rust/). `make rust` builds the crate for the board; the crate's
# build script invokes this Makefile for the C library.
rust-test:
	cargo test --manifest-path rust/Cargo.toml

rust:
	cargo build --release --manifest-path rust/Cargo.toml --target riscv32imac-unknown-none-elf
