# Include this from your project's Makefile to build baogfx with your own flags:
#
#   include path/to/baogfx/baogfx.mk
#   CFLAGS += $(BAOGFX_CFLAGS)
#   SRCS   += $(BAOGFX_SRCS)
#
# baogfx needs baochip_sdk.h on the include path (for src/port_sdk.c), or set
# BAOGFX_PORT = none before including this and define bg_now_ms() and
# bg_sleep_ms() yourself.

BAOGFX_DIR  := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
BAOGFX_PORT ?= sdk
BAOGFX_SRCS := $(addprefix $(BAOGFX_DIR)/src/,bus_spi.c bus_i2c.c display.c st77xx.c ssd13xx.c canvas.c)
ifeq ($(BAOGFX_PORT),sdk)
BAOGFX_SRCS += $(BAOGFX_DIR)/src/port_sdk.c
endif
BAOGFX_CFLAGS := -I$(BAOGFX_DIR)/include
