// Port: the only place baogfx touches anything outside itself. It needs a
// millisecond clock and a millisecond sleep; here they come from baochip-sdk
// (https://github.com/samblenny/baochip-sdk).
//
// Using another runtime? Build without this file (make PORT=none, or leave it
// out of your source list) and define these two functions yourself.

#include "internal.h"
#include "baochip_sdk.h"

uint32_t bg_now_ms(void) { return (uint32_t)dbs_timer_millis(); }
void bg_sleep_ms(uint32_t ms) { dbs_timer_sleep_ms(ms); }
