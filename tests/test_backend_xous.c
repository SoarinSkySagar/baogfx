// Host test for the Xous backend glue (src/backend_xous.c).
//
// The real core and the real glue run against a fake `bgx_*` layer, the part the
// Rust side provides on Xous, that records every call. This checks what the Xous
// side would be asked to do, byte for byte, without Xous or a board.
//   make -C baogfx test
#include <stdio.h>
#include <string.h>
#include "baogfx.h"

static int checks, fails;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { fails++; printf("FAIL line %d: %s\n", __LINE__, msg); } } while (0)

// ---- the fake Rust side ---------------------------------------------------------------------
enum { OP_OUT, OP_IN, OP_WRITE };
typedef struct { int op, port, pin, level; } pin_ev_t;
typedef struct { int data, n; uint8_t head[8]; } spi_ev_t;

static pin_ev_t pins[256];
static int npins;
static spi_ev_t spi[4096];
static int nspi;
static uint32_t spi_hz, spi_inits;
static uint32_t pixel_bytes_total;  // data written after a RAMWR (0x2C)
static int in_ramwr, max_data_write;
static int fail_spi;

static void reset_fake(void) {
    npins = nspi = 0;
    spi_hz = spi_inits = 0;
    pixel_bytes_total = 0;
    in_ramwr = max_data_write = 0;
    fail_spi = 0;
}

uint32_t bgx_now_ms(void) { static uint32_t t; return t += 1; }
void bgx_sleep_ms(uint32_t ms) { (void)ms; }
void bgx_pin_output(int port, int pin) { if (npins < 256) pins[npins++] = (pin_ev_t){ OP_OUT, port, pin, 0 }; }
void bgx_pin_input(int port, int pin) { if (npins < 256) pins[npins++] = (pin_ev_t){ OP_IN, port, pin, 0 }; }
void bgx_pin_write(int port, int pin, int level) { if (npins < 256) pins[npins++] = (pin_ev_t){ OP_WRITE, port, pin, level }; }
int bgx_pin_read(int port, int pin) { (void)port; (void)pin; return 0; }
int bgx_spi_init(uint32_t hz) { spi_hz = hz; spi_inits++; return 0; }
int bgx_spi_write(int data, const uint8_t *b, int n, int dc_port, int dc_pin) {
    (void)dc_port; (void)dc_pin;
    if (nspi < 4096) {
        spi_ev_t *e = &spi[nspi++];
        e->data = data;
        e->n = n;
        memcpy(e->head, b, (size_t)(n < 8 ? n : 8));
    }
    if (!data) in_ramwr = (n == 1 && b[0] == 0x2C);
    else if (in_ramwr) {
        pixel_bytes_total += (uint32_t)n;
        if (n > max_data_write) max_data_write = n;
    }
    return fail_spi;
}

// ---- helpers ------------------------------------------------------------------------------------
static int has_pin(int op, int port, int pin, int level) {
    for (int i = 0; i < npins; i++)
        if (pins[i].op == op && pins[i].port == port && pins[i].pin == pin && (op != OP_WRITE || pins[i].level == level))
            return 1;
    return 0;
}
// The data bytes that followed command `cmd` (ST77xx style: command, then its arguments as data).
static const spi_ev_t *args_of(uint8_t cmd) {
    for (int i = nspi - 2; i >= 0; i--)
        if (!spi[i].data && spi[i].n == 1 && spi[i].head[0] == cmd && spi[i + 1].data) return &spi[i + 1];
    return 0;
}

static uint16_t fb[240 * 280];

int main(void) {
    bg_config_t cfg;
    bg_display_t *d;
    bg_info_t info;
    const spi_ev_t *a;

    // ---- the landscape ST7789 the project runs on: a RAM framebuffer, no DMA -----------------
    reset_fake();
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.rotation = BG_ROTATE_90;
    cfg.use_dma = 0;
    cfg.framebuffer = fb;
    cfg.framebuffer_bytes = sizeof fb;
    d = bg_display_create(&cfg);
    CHECK(d != 0, "display creates over the Xous glue");
    CHECK(spi_inits == 1 && spi_hz == 25000000, "the SPI master is started once at 25 MHz");
    CHECK(has_pin(OP_OUT, 1, 2, 0), "DC (PC2) is made an output");
    CHECK(has_pin(OP_OUT, 0, 4, 0) && has_pin(OP_OUT, 0, 5, 0), "reset (PB4) and backlight (PB5) are outputs");
    CHECK(has_pin(OP_WRITE, 0, 5, 1), "backlight is switched on");
    CHECK(nspi > 0 && !spi[0].data && spi[0].n == 1 && spi[0].head[0] == 0x01, "the first SPI write is SWRESET, as a command");
    a = args_of(0x36);
    CHECK(a && a->n == 1 && a->head[0] == 0x60, "MADCTL 0x60 (landscape) goes out as data after its command");
    a = args_of(0x3A);
    CHECK(a && a->head[0] == 0x55, "colour format RGB565");
    bg_display_info(d, &info);
    CHECK(info.width == 280 && info.height == 240 && !info.dma, "280x240, no DMA fast path");

    // ---- a frame: window commands, then exactly w*h*2 pixel bytes, high byte first -----------
    bg_canvas_t *c = bg_display_canvas(d);
    bg_clear(c, 0);
    bg_pixel(c, 0, 0, 0x1234);
    nspi = 0;
    pixel_bytes_total = 0;
    bg_display_present(d);
    a = args_of(0x2A);
    CHECK(a && a->n == 4 && a->head[0] == 0 && a->head[1] == 20 && a->head[2] == 0x01 && a->head[3] == 0x2B,
          "CASET covers columns 20..299 (landscape offset)");
    a = args_of(0x2B);
    CHECK(a && a->n == 4 && a->head[1] == 0 && a->head[3] == 239, "RASET covers rows 0..239");
    CHECK(pixel_bytes_total == 280u * 240u * 2u, "a full frame is 134,400 pixel bytes");
    CHECK(max_data_write <= 4096, "pixel data goes out in batches no larger than the staging buffer");
    int first_data = -1;
    for (int i = 0; i < nspi; i++)
        if (spi[i].data && spi[i].n > 8) { first_data = i; break; }
    CHECK(first_data >= 0 && spi[first_data].head[0] == 0x12 && spi[first_data].head[1] == 0x34,
          "the first pixel is 0x1234, sent high byte first");

    // ---- pins and errors ---------------------------------------------------------------------------
    npins = 0;
    bg_display_set_backlight(d, 0);
    CHECK(has_pin(OP_WRITE, 0, 5, 0), "backlight off reaches the pin layer");
    bg_display_clear_error(d);
    fail_spi = 1;
    bg_display_present_rect(d, 0, 0, 4, 4);
    CHECK(bg_display_error(d) & 2, "a failed SPI write sets the data error bit");
    fail_spi = 0;
    bg_display_destroy(d);

    // ---- what this backend refuses, with a clear reason ----------------------------------------------
    reset_fake();
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.use_dma = 0;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "cfg.framebuffer"),
          "no RAM framebuffer: the error says to pass cfg.framebuffer");
    cfg.framebuffer = fb;
    cfg.framebuffer_bytes = 100;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "need"), "a too-small RAM framebuffer is refused");
    cfg = bg_config_defaults(&bg_panel_ssd1306_128x64);
    cfg.bus = BG_BUS_I2C;
    cfg.framebuffer = fb;
    cfg.framebuffer_bytes = sizeof fb;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "bus initialisation"), "I2C is refused cleanly");

    // ---- a mono OLED over SPI still works through the same glue ---------------------------------------
    reset_fake();
    cfg = bg_config_defaults(&bg_panel_ssd1306_128x64);
    cfg.use_dma = 0;
    cfg.framebuffer = fb;
    cfg.framebuffer_bytes = sizeof fb;
    d = bg_display_create(&cfg);
    CHECK(d != 0, "SSD1306 over SPI creates");
    bg_pixel(bg_display_canvas(d), 0, 0, BG_WHITE);
    nspi = 0;
    bg_display_present(d);
    int bytes = 0;
    for (int i = 0; i < nspi; i++) if (spi[i].data) bytes += spi[i].n;
    CHECK(bytes == 1024, "an SSD1306 frame is 1024 data bytes");
    bg_display_destroy(d);

    printf("xous glue: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
