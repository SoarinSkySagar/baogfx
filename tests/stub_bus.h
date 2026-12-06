// What the stub bus recorded (see stub_bus.c).
#ifndef STUB_BUS_H
#define STUB_BUS_H
#include <stdint.h>

#define STUB_LOG_MAX 4096
#define STUB_BYTES_MAX 1024
typedef struct {
    int bus;   // BG_BUS_SPI or BG_BUS_I2C
    int data;  // 0 = command bytes, 1 = data bytes
    int n;
    uint8_t bytes[STUB_BYTES_MAX];
} stub_write_t;

extern stub_write_t stub_log[STUB_LOG_MAX];
extern int stub_nlog;
void stub_reset(void);

#endif
