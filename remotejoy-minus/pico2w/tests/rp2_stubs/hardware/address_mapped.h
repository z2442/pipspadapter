#pragma once
#include "pico.h"
#include "hardware/regs/addressmap.h"
#define _REG_(x)
typedef volatile uint32_t io_rw_32;
typedef volatile uint32_t io_ro_32;
typedef volatile uint32_t io_wo_32;
typedef volatile uint16_t io_rw_16;
/* Alias writes are inspected explicitly by the test; no physical MMIO. */
#define hw_set_alias_untyped(x) (x)
#define hw_clear_alias_untyped(x) (x)
