# baogfx: display driver + graphics library for the Baochip-1x (Dabao).
#   make                       build/libbaogfx.a for the board (rv32imac)
#   make SDK=path/to/baochip-sdk   where baochip_sdk.h lives (default ../baochip-sdk)
#   make PORT=none             leave out src/port_sdk.c; you define bg_now_ms/bg_sleep_ms
#   make test                  host unit tests (no board, no RISC-V toolchain needed)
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

.PHONY: all test clean
all: $(OUT)/libbaogfx.a

