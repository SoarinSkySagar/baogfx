// Host tests for the display instance and every controller driver, with the bus
// stubbed out (tests/stub_bus.c records every byte sent).   make -C baogfx test
#include <stdio.h>
#include <string.h>
#include "baogfx.h"
#include "stub_bus.h"

static int checks, fails;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { fails++; printf("FAIL line %d: %s\n", __LINE__, msg); } } while (0)

// The arguments last sent with single-byte command `cmd` (ST77xx style: command, then data).
static int args_of(uint8_t cmd, uint8_t *out) {
    for (int i = stub_nlog - 2; i >= 0; i--)
        if (!stub_log[i].data && stub_log[i].n == 1 && stub_log[i].bytes[0] == cmd && stub_log[i + 1].data) {
            memcpy(out, stub_log[i + 1].bytes, (size_t)stub_log[i + 1].n);
            return stub_log[i + 1].n;
        }
    return -1;
}
// Is `seq` inside any command write (SSD13xx style: whole sequences as commands)?
static int has_cmds(const uint8_t *seq, int n) {
    for (int i = 0; i < stub_nlog; i++) {
        if (stub_log[i].data) continue;
        for (int j = 0; j + n <= stub_log[i].n; j++)
            if (!memcmp(stub_log[i].bytes + j, seq, (size_t)n)) return 1;
    }
    return 0;
}
static int count_data_writes(void) {
    int n = 0;
    for (int i = 0; i < stub_nlog; i++) n += stub_log[i].data;
    return n;
}
static const stub_write_t *data_write(int k) {
    for (int i = 0; i < stub_nlog; i++)
        if (stub_log[i].data && k-- == 0) return &stub_log[i];
    return 0;
}
// Pixel bytes only: data sent after a RAMWR (0x2C), not command arguments.
static long pixel_bytes(void) {
    long total = 0;
    int in_ram = 0;
    for (int i = 0; i < stub_nlog; i++) {
        if (!stub_log[i].data) in_ram = stub_log[i].n == 1 && stub_log[i].bytes[0] == 0x2C;
        else if (in_ram) total += stub_log[i].n;
    }
    return total;
}
static int all_on_bus(int bus) {
    for (int i = 0; i < stub_nlog; i++) if (stub_log[i].bus != bus) return 0;
    return stub_nlog > 0;
}

// Where does pixel (0,0) land in the controller's RAM? Read it back from CASET/RASET.
static void origin(bg_display_t *d, int *x, int *y) {
    uint8_t a[8];
    stub_reset();
    bg_display_present_rect(d, 0, 0, 1, 1);
    *x = args_of(0x2A, a) == 4 ? (a[0] << 8 | a[1]) : -1;
    *y = args_of(0x2B, a) == 4 ? (a[0] << 8 | a[1]) : -1;
}

static uint16_t big_fb[320 * 480];

int main(void) {
    bg_config_t cfg;
    bg_info_t info;
    bg_display_t *d;
    uint8_t a[16];
    int x, y;

    // ---------------------------------------------------------------- defaults, one instance
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    CHECK(cfg.spi_hz == 25000000 && cfg.use_dma && cfg.bus == BG_BUS_SPI && cfg.i2c_addr == 0x3C, "defaults");
    d = bg_display_create(&cfg);
    CHECK(d != 0, "create with defaults");
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "already"), "second instance refused");
    bg_display_info(d, &info);
    CHECK(info.width == 240 && info.height == 280 && info.spi_hz == 25000000 && info.dma, "portrait, 25 MHz, DMA");
    CHECK(info.format == BG_RGB565 && info.bus == BG_BUS_SPI && info.refresh_hz == 60, "RGB565 over SPI at 60 Hz");
    CHECK(args_of(0x36, a) == 1 && a[0] == 0x00, "rotation 0: MADCTL 0x00 (verified on the board)");
    origin(d, &x, &y);
    CHECK(x == 0 && y == 20, "240x280 rotation 0 starts at RAM (0,20) (verified on the board)");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- 240x280 landscape (on the board)
    cfg.rotation = BG_ROTATE_90;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(info.width == 280 && info.height == 240, "rotation 90 is 280x240");
    CHECK(args_of(0x36, a) == 1 && a[0] == 0x60, "rotation 90: MADCTL 0x60 (verified on the board)");
    origin(d, &x, &y);
    CHECK(x == 20 && y == 0, "240x280 rotation 90 starts at RAM (20,0) (verified on the board)");
    CHECK(bg_display_set_rotation(d, BG_ROTATE_180) == 0 && args_of(0x36, a) == 1 && a[0] == 0xC0, "rotation 180: MX|MY");
    CHECK(bg_display_set_rotation(d, BG_ROTATE_270) == 0 && args_of(0x36, a) == 1 && a[0] == 0xA0, "rotation 270: MV|MY");
    CHECK(bg_display_set_rotation(d, 7) == -1, "bad rotation refused");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- geometry vs TFT_eSPI (135x240)
    // TFT_eSPI's ST7789 135x240 offsets (colstart, rowstart): r0 52,40  r1 40,53  r2 53,40  r3 40,52
    {
        static const int want[4][2] = { { 52, 40 }, { 40, 53 }, { 53, 40 }, { 40, 52 } };
        for (int r = 0; r < 4; r++) {
            cfg = bg_config_defaults(&bg_panel_st7789_135x240);
            cfg.rotation = r;
            d = bg_display_create(&cfg);
            origin(d, &x, &y);
            char msg[64];
            snprintf(msg, sizeof msg, "135x240 rotation %d origin %d,%d", r * 90, x, y);
            CHECK(x == want[r][0] && y == want[r][1], msg);
            bg_display_destroy(d);
        }
    }
    // 240x240 in a 240x320 RAM: the 80 spare rows move to the start when flipped
    cfg = bg_config_defaults(&bg_panel_st7789_240x240);
    cfg.rotation = BG_ROTATE_180;
    d = bg_display_create(&cfg);
    origin(d, &x, &y);
    CHECK(x == 0 && y == 80, "240x240 rotation 180 starts at row 80");
    bg_display_set_rotation(d, BG_ROTATE_270);
    origin(d, &x, &y);
    CHECK(x == 80 && y == 0, "240x240 rotation 270 starts at column 80");
    bg_display_destroy(d);
    // mirroring and colour order
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.mirror_x = 1;
    cfg.bgr = 1;
    d = bg_display_create(&cfg);
    CHECK(args_of(0x36, a) == 1 && a[0] == (0x40 | 0x08), "mirror_x sets MX, bgr sets BGR");
    bg_display_destroy(d);
    cfg.rotation = BG_ROTATE_90;  // with rows/columns exchanged, flipping x means MY
    d = bg_display_create(&cfg);
    CHECK(args_of(0x36, a) == 1 && a[0] == (0x20 | 0x40 | 0x80 | 0x08), "mirror_x at 90 degrees toggles MY");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- clock and refresh
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.spi_hz = 20000000;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(info.spi_hz == 16666666, "20 MHz asked -> 16.67 MHz (50/3)");
    bg_display_destroy(d);
    cfg.spi_hz = 80000000;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(info.spi_hz == 25000000, "80 MHz asked -> capped at 25 MHz");
    bg_display_destroy(d);
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.refresh_hz = 100;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(info.refresh_hz == 99 && args_of(0xC6, a) == 1 && a[0] == 0x03, "ST7789 100 Hz -> 99 Hz, FRCTRL2 0x03");
    CHECK(bg_display_set_refresh(d, 40) == 40, "set refresh 40 Hz at runtime");
    CHECK(bg_display_set_contrast(d, 10) == -1, "TFTs have no contrast setting");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- other RGB565 controllers
    cfg = bg_config_defaults(&bg_panel_ili9341_240x320);
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(d && info.width == 240 && info.height == 320 && info.dma, "ILI9341 240x320 with DMA");
    CHECK(args_of(0x36, a) == 1 && a[0] == 0x08, "ILI9341 modules are BGR");
    CHECK(args_of(0x3A, a) == 1 && a[0] == 0x55, "ILI9341 in RGB565");
    CHECK(info.refresh_hz == 61 && args_of(0xB1, a) == 2 && a[1] == 0x1F, "ILI9341 60 Hz -> 61 Hz (RTNA 0x1F)");
    bg_display_destroy(d);

    cfg = bg_config_defaults(&bg_panel_st7735_80x160);
    cfg.rotation = BG_ROTATE_90;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(d && info.width == 160 && info.height == 80, "ST7735 0.96in landscape is 160x80");
    origin(d, &x, &y);
    CHECK(x == 1 && y == 26, "ST7735 80x160 rotated: offsets 1,26");
    CHECK(info.refresh_hz == 0 && bg_display_set_refresh(d, 50) == 0, "ST7735: refresh not controllable");
    bg_display_destroy(d);

    cfg = bg_config_defaults(&bg_panel_st7735_128x160_green);
    d = bg_display_create(&cfg);
    origin(d, &x, &y);
    CHECK(x == 2 && y == 1, "ST7735 green tab starts at 2,1");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- 18-bit: ILI9488 320x480
    cfg = bg_config_defaults(&bg_panel_ili9488_320x480);
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "cfg.framebuffer"),
          "ILI9488 framebuffer too big for IFRAM: says to pass RAM");
    cfg.framebuffer = big_fb;
    cfg.framebuffer_bytes = 100;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "307200 needed"), "too small RAM buffer refused");
    cfg.framebuffer_bytes = sizeof big_fb;
    cfg.color_format = BG_RGB565;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "only takes RGB666"), "ILI9488 refuses RGB565");
    cfg.color_format = BG_PANEL_DEFAULT;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(d && info.format == BG_RGB666 && !info.dma && info.bytes_per_frame == 320 * 480 * 3, "ILI9488: RGB666, staged");
    CHECK(args_of(0x3A, a) == 1 && a[0] == 0x66, "ILI9488 COLMOD 18-bit");
    bg_canvas_t *c = bg_display_canvas(d);
    bg_pixel(c, 0, 0, BG_RED);
    bg_pixel(c, 1, 0, BG_WHITE);
    bg_pixel(c, 2, 0, BG_RGB(0, 128, 0));
    stub_reset();
    bg_display_present_rect(d, 0, 0, 3, 1);
    const stub_write_t *w = data_write(count_data_writes() - 1);
    CHECK(w && w->n == 9, "3 pixels = 9 bytes");
    CHECK(w && w->bytes[0] == 0xFC && w->bytes[1] == 0 && w->bytes[2] == 0, "red -> FC 00 00");
    CHECK(w && w->bytes[3] == 0xFC && w->bytes[4] == 0xFC && w->bytes[5] == 0xFC, "white -> FC FC FC");
    CHECK(w && w->bytes[6] == 0 && w->bytes[7] == 0x80 && w->bytes[8] == 0, "mid green -> 00 80 00");
    stub_reset();
    bg_display_present(d);
    CHECK(pixel_bytes() == 320 * 480 * 3, "a full ILI9488 frame is 460,800 pixel bytes");
    bg_display_destroy(d);

    // RGB565 through the staged path (DMA off): big-endian bytes
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.use_dma = 0;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(!info.dma, "DMA off: no direct path");
    bg_pixel(bg_display_canvas(d), 0, 0, 0x1234);
    stub_reset();
    bg_display_present_rect(d, 0, 0, 1, 1);
    w = data_write(count_data_writes() - 1);
    CHECK(w && w->n == 2 && w->bytes[0] == 0x12 && w->bytes[1] == 0x34, "RGB565 goes out high byte first");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- mono: SSD1306 over I2C
    cfg = bg_config_defaults(&bg_panel_ssd1306_128x64);
    cfg.bus = BG_BUS_I2C;
    cfg.reset = BG_NO_PIN;
    stub_reset();
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(d && info.width == 128 && info.height == 64 && info.format == BG_MONO && info.bus == BG_BUS_I2C,
          "SSD1306 128x64 over I2C");
    CHECK(all_on_bus(BG_BUS_I2C), "every byte went over I2C");
    CHECK(has_cmds((const uint8_t[]){ 0xA8, 0x3F }, 2) && has_cmds((const uint8_t[]){ 0xDA, 0x12 }, 2),
          "multiplex 64 and COM pins 0x12");
    CHECK(has_cmds((const uint8_t[]){ 0x8D, 0x14 }, 2), "charge pump on");
    CHECK(has_cmds((const uint8_t[]){ 0x81, 128 }, 2), "default contrast 128");
    c = bg_display_canvas(d);
    bg_clear(c, BG_BLACK);
    bg_pixel(c, 0, 0, BG_WHITE);
    bg_pixel(c, 0, 7, BG_WHITE);
    bg_pixel(c, 5, 8, BG_WHITE);
    bg_pixel(c, 9, 0, BG_RGB(40, 40, 40));  // dark: stays off
    stub_reset();
    bg_display_present(d);
    w = data_write(0);
    CHECK(w && w->n == 1024 && count_data_writes() == 1, "one 1024-byte data transfer");
    CHECK(w && w->bytes[0] == 0x81, "column 0, page 0: rows 0 and 7 lit");
    CHECK(w && w->bytes[128 + 5] == 0x01, "column 5, page 1: row 8 lit");
    CHECK(w && w->bytes[9] == 0, "dark grey is off");
    CHECK(has_cmds((const uint8_t[]){ 0x21, 0x00, 0x7F, 0x22, 0x00, 0x07 }, 6), "column and page range set");
    CHECK(bg_display_set_contrast(d, 200) == 200 && has_cmds((const uint8_t[]){ 0x81, 200 }, 2), "contrast 200");
    bg_display_destroy(d);

    // rotation in software: 90 degrees -> 64x128 canvas, (0,0) lands at panel column 127
    cfg.rotation = BG_ROTATE_90;
    d = bg_display_create(&cfg);
    bg_display_info(d, &info);
    CHECK(info.width == 64 && info.height == 128, "SSD1306 rotated is 64x128");
    c = bg_display_canvas(d);
    bg_clear(c, BG_BLACK);
    bg_pixel(c, 0, 0, BG_WHITE);
    stub_reset();
    bg_display_present(d);
    w = data_write(0);
    CHECK(w && w->bytes[127] == 0x01 && w->bytes[0] == 0, "rotated (0,0) -> panel column 127, row 0");
    bg_display_destroy(d);

    // 128x32 variant
    cfg = bg_config_defaults(&bg_panel_ssd1306_128x32);
    cfg.bus = BG_BUS_I2C;
    stub_reset();
    d = bg_display_create(&cfg);
    CHECK(has_cmds((const uint8_t[]){ 0xA8, 0x1F }, 2) && has_cmds((const uint8_t[]){ 0xDA, 0x02 }, 2),
          "128x32: multiplex 32, COM pins 0x02");
    stub_reset();
    bg_display_present(d);
    CHECK(data_write(0) && data_write(0)->n == 512, "128x32 frame is 512 bytes");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- mono: SH1106 (SPI), SH1107
    cfg = bg_config_defaults(&bg_panel_sh1106_128x64);
    d = bg_display_create(&cfg);
    bg_clear(bg_display_canvas(d), BG_BLACK);
    stub_reset();
    bg_display_present(d);
    CHECK(all_on_bus(BG_BUS_SPI) && count_data_writes() == 8, "SH1106 over SPI: 8 pages");
    CHECK(has_cmds((const uint8_t[]){ 0xB3, 0x02, 0x10 }, 3), "SH1106 page 3 at column 2");
    CHECK(data_write(0)->n == 128, "128 bytes per page");
    bg_display_destroy(d);

    cfg = bg_config_defaults(&bg_panel_sh1107_128x128);
    d = bg_display_create(&cfg);
    c = bg_display_canvas(d);
    bg_clear(c, BG_BLACK);
    bg_pixel(c, 3, 9, BG_WHITE);  // column 3, page 1, bit 1
    stub_reset();
    bg_display_present(d);
    CHECK(count_data_writes() == 128 && data_write(0)->n == 16, "SH1107: 128 columns of 16 bytes");
    CHECK(data_write(3)->bytes[1] == 0x02, "SH1107 column 3, page 1, bit 1");
    CHECK(has_cmds((const uint8_t[]){ 0xB0, 0x03, 0x10 }, 3), "SH1107 column 3 address");
    bg_display_destroy(d);

    // ---------------------------------------------------------------- refused settings
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.bus = BG_BUS_I2C;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "cannot be used over I2C"), "ST7789 over I2C refused");
    cfg = bg_config_defaults(&bg_panel_ssd1306_128x64);
    cfg.bus = BG_BUS_I2C;
    cfg.scl = cfg.sda;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "two different pins"), "I2C needs two pins");
    cfg = bg_config_defaults(&bg_panel_ssd1306_128x64);
    cfg.bus = BG_BUS_I2C;
    cfg.i2c_addr = 0x80;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "i2c_addr"), "bad I2C address refused");
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.color_format = BG_RGB444;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "only takes RGB565"), "RGB444 refused");
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.refresh_hz = 200;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "refresh_hz"), "refresh out of range refused");
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.tear_sync = 1;
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "te pin"), "tear_sync without a te pin refused");
    cfg = bg_config_defaults(0);
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "panel"), "missing panel refused");
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    cfg.dc = BG_PB(20);
    CHECK(bg_display_create(&cfg) == 0 && strstr(bg_last_error(), "pin"), "bad pin refused");

    // ---------------------------------------------------------------- stats and console
    cfg = bg_config_defaults(&bg_panel_st7789_240x280);
    d = bg_display_create(&cfg);
    for (int i = 0; i < 5; i++) bg_display_present(d);
    bg_display_info(d, &info);
    CHECK(info.frames == 5, "frames counted");
    stub_reset();
    bg_console_print(d, "A");
    CHECK(pixel_bytes() == BG_FONT_W * BG_FONT_H * 2, "console sends one 6x10 cell");
    bg_display_destroy(d);

    printf("display: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
