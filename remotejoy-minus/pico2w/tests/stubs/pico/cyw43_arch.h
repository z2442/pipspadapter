#ifndef TEST_CYW_ARCH_H
#define TEST_CYW_ARCH_H
#include "lwip/netif.h"
#define CYW43_ITF_STA 0
struct MockCyw43 { struct netif netif[2]; };
extern struct MockCyw43 cyw43_state;
static inline void cyw43_arch_enable_sta_mode(void) { }
static inline void cyw43_arch_lwip_begin(void) { }
static inline void cyw43_arch_lwip_end(void) { }
#endif
