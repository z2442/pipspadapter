#pragma once
#define RESETS_RESET_USBCTRL_BITS 1
static inline void reset_block(unsigned n) { (void)n; }
static inline void unreset_block_wait(unsigned n) { (void)n; }
