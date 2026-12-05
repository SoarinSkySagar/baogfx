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

