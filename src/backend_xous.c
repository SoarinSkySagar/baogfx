// Xous backend glue: the hardware layer of baogfx for programs running under Xous.
//
// On the bare-metal board baogfx reads and writes registers at fixed physical
// addresses (bus_spi.c, bus_i2c.c, port_sdk.c). Under Xous that is not allowed:
// programs run in virtual memory, so GPIO goes through the HAL service and the
// SPI master is driven through bao1x-hal. This file keeps the same interface the
// core already uses and forwards everything to a handful of scalar-only
// functions that the Rust side (xous/ in this repository) provides:
//
//     bgx_now_ms / bgx_sleep_ms     time
//     bgx_pin_*                     GPIO through the HAL service
//     bgx_spi_init / bgx_spi_write  the SPI master
//
// Scalars only, on purpose: no C struct ever crosses the language boundary.
//
// What this backend does not do (yet):
//   * the framebuffer must be in RAM: pass cfg.framebuffer, since IFRAM belongs
//     to the Xous kernel's allocator here, not to us;
//   * no DMA fast path (use_dma is ignored): frames are converted through the
//     staging buffer and handed to the SPI driver in batches;
//   * no I2C bus: creating an I2C display fails cleanly.

#include "internal.h"

extern uint32_t bgx_now_ms(void);
extern void bgx_sleep_ms(uint32_t ms);
extern void bgx_pin_output(int port, int pin);
extern void bgx_pin_input(int port, int pin);
extern void bgx_pin_write(int port, int pin, int level);
extern int bgx_pin_read(int port, int pin);
extern int bgx_spi_init(uint32_t hz);                                   // 0 = ok
extern int bgx_spi_write(int data, const uint8_t *bytes, int n, int dc_port, int dc_pin);  // 0 = ok

int bus_err;
int bus_use_dma;

uint32_t bg_now_ms(void) { return bgx_now_ms(); }
void bg_sleep_ms(uint32_t ms) { bgx_sleep_ms(ms); }

void bus_pin_output(bg_pin_t p) { if (!BG_PIN_NONE(p)) bgx_pin_output(p.port, p.pin); }
void bus_pin_input(bg_pin_t p) { if (!BG_PIN_NONE(p)) bgx_pin_input(p.port, p.pin); }
void bus_pin_write(bg_pin_t p, int v) { if (!BG_PIN_NONE(p)) bgx_pin_write(p.port, p.pin, v); }
int bus_pin_read(bg_pin_t p) { return BG_PIN_NONE(p) ? 0 : bgx_pin_read(p.port, p.pin); }
void bus_gpio_mode(void) {}
void spi_set_dc(bg_pin_t dc) { (void)dc; }

static uint8_t staging[BG_STAGING_BYTES] __attribute__((aligned(4)));
uint8_t *bg_staging(void) { return staging; }

// no IFRAM framebuffer, no DMA fast path: see the notes at the top
uint32_t fb_capacity(void) { return 0; }
int fb_layout(int w, int h) { (void)w; (void)h; return -1; }
uint16_t *fb_row(int y) { (void)y; return 0; }
void dma_init(unsigned div) { (void)div; }
void dma_frame(void) {}
void dma_rect(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void dma_poll(void) {}
int dma_busy(void) { return 0; }
void dma_wait(void) {}

// ---- SPI ---------------------------------------------------------------------------------
static int spi_init(bg_display_t *d) {
    if (BG_PIN_NONE(d->cfg.dc)) return -1;
    bus_pin_output(d->cfg.dc);
    return bgx_spi_init(50000000u / d->spi_div);  // SCK = 50 MHz / spi_div
}

static void spi_write(bg_display_t *d, int data, const uint8_t *b, int n) {
    if (n <= 0) return;
    if (bgx_spi_write(data, b, n, d->cfg.dc.port, d->cfg.dc.pin)) bus_err |= 2;
}

const struct bg_bus bg_bus_spi = { "SPI", spi_init, spi_write };

// ---- I2C: not available under Xous yet -------------------------------------------------
static int i2c_init(bg_display_t *d) { (void)d; return -1; }
static void i2c_write(bg_display_t *d, int data, const uint8_t *b, int n) { (void)d; (void)data; (void)b; (void)n; }

const struct bg_bus bg_bus_i2c = { "I2C", i2c_init, i2c_write };
