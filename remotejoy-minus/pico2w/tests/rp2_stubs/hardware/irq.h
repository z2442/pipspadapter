#pragma once
#define USBCTRL_IRQ 0
#define PICO_SHARED_IRQ_HANDLER_HIGHEST_ORDER_PRIORITY 0
static inline void irq_remove_handler(int n, void (*f)(void)) { (void)n;(void)f; }
static inline void irq_add_shared_handler(int n, void (*f)(void), int p) { (void)n;(void)f;(void)p; }
static inline void irq_set_enabled(int n, int e) { (void)n;(void)e; }
