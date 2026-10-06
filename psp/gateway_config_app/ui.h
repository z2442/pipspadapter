#ifndef GATEWAY_UI_H
#define GATEWAY_UI_H
#include <stdint.h>
#define UI_BG 0xff19120eU
#define UI_PANEL 0xff2b211aU
#define UI_TEXT 0xfff7f1e7U
#define UI_MUTED 0xffbaa897U
#define UI_ACCENT 0xffdcd04fU
#define UI_WARN 0xff7daff1U
void ui_init(void);
void ui_begin(const char *title, const char *subtitle, int online);
void ui_end(const char *hint, const char *message);
void ui_rect(int x, int y, int w, int h, uint32_t color);
void ui_text(int x, int y, uint32_t color, const char *format, ...);
void ui_card(unsigned index, int selected, const char *title, const char *detail, unsigned icon);
void ui_row(unsigned row, int selected, const char *title, const char *detail);
void ui_device(unsigned row, int selected, const char *name, const uint8_t *address, int rssi);
void ui_value(unsigned row, const char *label, const char *value);
void ui_empty(const char *title, const char *detail);
#endif
