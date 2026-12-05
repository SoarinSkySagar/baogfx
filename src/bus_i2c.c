// I2C bus, bit-banged over any two port B/C pins (open drain: a line is pulled
// low by driving 0, released by turning the pin into an input; the pull-ups,
// usually on the OLED module, take it high). Used by mono OLEDs.
//
// Each write() is one transaction: START, address, control byte (0x00 for
// commands, 0x40 for data, the SSD13xx convention), the bytes, STOP.
// A missing acknowledge sets error bit 8.

#include "internal.h"

static bg_pin_t sda, scl;
static uint32_t half_period_loops = 50;

static void delay(void) {
    for (volatile uint32_t i = 0; i < half_period_loops; i++) {}
}

static void line(bg_pin_t p, int high) {
    uint16_t m = (uint16_t)(1u << p.pin);
    if (high) BG_GPIO_OE(p.port) &= (uint16_t)~m;  // release: pull-up takes it high
    else BG_GPIO_OE(p.port) |= m;                   // drive the 0 already in OUT
}

static void scl_high(void) {
    line(scl, 1);
    // honour clock stretching, but never hang
    for (int i = 0; i < 10000 && !bus_pin_read(scl); i++) {}
}

static void start(void) {
    line(sda, 1); scl_high(); delay();
    line(sda, 0); delay();
    line(scl, 0); delay();
}

static void stop(void) {
    line(sda, 0); delay();
    scl_high(); delay();
    line(sda, 1); delay();
}

static int write_byte(uint8_t b) {
    for (int i = 7; i >= 0; i--) {
        line(sda, (b >> i) & 1);
        delay();
        scl_high(); delay();
        line(scl, 0);
    }
    line(sda, 1);  // let the device answer
    delay();
    scl_high(); delay();
    int ack = !bus_pin_read(sda);
    line(scl, 0);
    delay();
    return ack;
}

// How many empty loop turns make half an I2C clock period.
static void calibrate(uint32_t hz) {
    uint32_t t0 = bg_now_ms();
    while (bg_now_ms() == t0) {}
    t0 = bg_now_ms();
    uint32_t loops = 0;
    while (bg_now_ms() - t0 < 4) {
        for (volatile int i = 0; i < 100; i++) {}
        loops += 100;
    }
    uint32_t per_ms = loops / 4;
    uint32_t half_ns = 500000000u / hz;  // half period in ns
    half_period_loops = per_ms * half_ns / 1000000u;
    if (half_period_loops < 1) half_period_loops = 1;
}

static int i2c_init(bg_display_t *d) {
    sda = d->cfg.sda;
    scl = d->cfg.scl;
    if (BG_PIN_NONE(sda) || BG_PIN_NONE(scl)) return -1;
    // OUT = 0 on both, start released (inputs, with the chip's pull-ups as a backup)
    bus_pin_input(sda);
    bus_pin_input(scl);
    BG_GPIO_OUT(sda.port) &= (uint16_t)~(1u << sda.pin);
    BG_GPIO_OUT(scl.port) &= (uint16_t)~(1u << scl.pin);
    BG_GPIO_PU(sda.port) |= (uint16_t)(1u << sda.pin);
    BG_GPIO_PU(scl.port) |= (uint16_t)(1u << scl.pin);
    calibrate(d->cfg.i2c_hz ? d->cfg.i2c_hz : 400000);
    stop();  // a known idle state
    return 0;
}

static void i2c_write(bg_display_t *d, int data, const uint8_t *b, int n) {
    if (n <= 0) return;
    start();
    int ok = write_byte((uint8_t)(d->cfg.i2c_addr << 1));
    ok &= write_byte(data ? 0x40 : 0x00);
    for (int i = 0; i < n && ok; i++) ok &= write_byte(b[i]);
    stop();
    if (!ok) bus_err |= 8;
}

const struct bg_bus bg_bus_i2c = { "I2C", i2c_init, i2c_write };
