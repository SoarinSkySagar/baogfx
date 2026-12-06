// Host stand-ins for the hardware layer (bus_spi.c, bus_i2c.c) so display.c and
// the controller drivers can be tested without the board. Every byte a driver
// sends is recorded, with which bus it went to and whether it was command or data.
#include <string.h>
#include "internal.h"
#include "stub_bus.h"

int bus_err, bus_use_dma;
stub_write_t stub_log[STUB_LOG_MAX];
int stub_nlog;
static uint8_t staging[BG_STAGING_BYTES];
static uint16_t ifram_fb[255744 / 2];
static int fb_w, fb_h;

void stub_reset(void) { stub_nlog = 0; }

static void record(int bus, int data, const uint8_t *b, int n) {
    if (stub_nlog >= STUB_LOG_MAX) return;
    stub_write_t *w = &stub_log[stub_nlog++];
    w->bus = bus;
    w->data = data;
    w->n = n;
    memcpy(w->bytes, b, (size_t)(n < STUB_BYTES_MAX ? n : STUB_BYTES_MAX));
}

static int spi_init(bg_display_t *d) { (void)d; return 0; }
static void spi_write(bg_display_t *d, int data, const uint8_t *b, int n) { (void)d; record(BG_BUS_SPI, data, b, n); }
static int i2c_init(bg_display_t *d) { (void)d; return 0; }
static void i2c_write(bg_display_t *d, int data, const uint8_t *b, int n) { (void)d; record(BG_BUS_I2C, data, b, n); }
const struct bg_bus bg_bus_spi = { "SPI", spi_init, spi_write };
const struct bg_bus bg_bus_i2c = { "I2C", i2c_init, i2c_write };

uint8_t *bg_staging(void) { return staging; }
uint32_t bg_now_ms(void) { static uint32_t t; return t += 1; }
void bg_sleep_ms(uint32_t ms) { (void)ms; }
void bus_pin_output(bg_pin_t p) { (void)p; }
void bus_pin_input(bg_pin_t p) { (void)p; }
void bus_pin_write(bg_pin_t p, int v) { (void)p; (void)v; }
int bus_pin_read(bg_pin_t p) { (void)p; return 0; }
void bus_gpio_mode(void) {}
void spi_set_dc(bg_pin_t dc) { (void)dc; }
uint32_t fb_capacity(void) { return sizeof ifram_fb; }
int fb_layout(int w, int h) {  // same capacity as the real IFRAM layout
    if (h > 480 || (uint32_t)w * (uint32_t)h * 2u > sizeof ifram_fb) return -1;
    fb_w = w; fb_h = h;
    return 0;
}
uint16_t *fb_row(int y) { return ifram_fb + (size_t)y * (size_t)fb_w; }
void dma_init(unsigned div) { (void)div; }
void dma_frame(void) {}
void dma_rect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void dma_poll(void) {}
int dma_busy(void) { return 0; }
void dma_wait(void) {}
