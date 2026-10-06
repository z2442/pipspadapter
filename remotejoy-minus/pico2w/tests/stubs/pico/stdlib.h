#ifndef TEST_PICO_STDLIB_H
#define TEST_PICO_STDLIB_H
#include <stdint.h>
static inline uint32_t get_absolute_time(void) { return 1000; }
static inline uint32_t to_ms_since_boot(uint32_t t) { return t; }
static inline uint64_t time_us_64(void) { return 1000000; }
#endif
