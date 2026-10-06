#ifndef AUDIO_TEST_STDLIB_H
#define AUDIO_TEST_STDLIB_H
#include <stdint.h>
extern uint32_t mock_audio_us;
static inline uint32_t get_absolute_time(void) { return mock_audio_us / 1000; }
static inline uint32_t to_ms_since_boot(uint32_t t) { return t; }
static inline uint32_t time_us_32(void) { return mock_audio_us; }
#endif
