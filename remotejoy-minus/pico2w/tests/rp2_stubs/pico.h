#pragma once
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
typedef unsigned int uint;
#define PICO_RP2350 1
#define PICO_RP2040 0
#define _u(x) x##u
#define __unused __attribute__((unused))
#define __no_inline_not_in_flash_func(x) x
#define panic(...) abort()
static inline void busy_wait_at_least_cycles(unsigned n) { (void)n; }

void rp2_test_poll(void);
#define tight_loop_contents() rp2_test_poll()
