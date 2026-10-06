#include "ui.h"
#include <pspdebug.h>
#include <pspdisplay.h>
#include <stdarg.h>
#include <stdio.h>
static unsigned offset;
static volatile uint32_t *pixels;
void ui_init(void)
{
    pspDebugScreenInit();
    pspDebugScreenEnableBackColor(0);
    offset = 0;
}
void ui_rect(int x, int y, int w, int h, uint32_t color)
{
    for (int j = y < 0 ? 0 : y; j < y + h && j < 272; ++j)
        for (int i = x < 0 ? 0 : x; i < x + w && i < 480; ++i)
            pixels[j * 512 + i] = color;
}
void ui_text(int x, int y, uint32_t color, const char *format, ...)
{
    char line[160];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    for (unsigned i = 0; line[i] && x + 7 <= 480; ++i, x += 7)
        pspDebugScreenPutChar(x, y, color,
            (unsigned char)line[i] >= 32 && (unsigned char)line[i] < 127 ? line[i] : '?');
}
static void title_text(const char *title)
{
    int x = 30;
    for (unsigned i = 0; title[i] && x + 14 < 400; ++i, x += 14) {
        ui_rect(0, 264, 8, 8, UI_BG);
        pspDebugScreenPutChar(0, 264, UI_TEXT, (unsigned char)title[i]);
        for (unsigned row = 0; row < 8; ++row)
            for (unsigned col = 0; col < 7; ++col)
                if (pixels[(264 + row) * 512 + col] == UI_TEXT)
                    ui_rect(x + col * 2, 15 + row * 2, 2, 2, UI_TEXT);
    }
    ui_rect(0, 264, 8, 8, UI_BG);
}
void ui_begin(const char *title, const char *subtitle, int online)
{
    offset ^= 0x88000;
    pixels = (volatile uint32_t *)(0x44000000U + offset);
    pspDebugScreenSetOffset(offset);
    ui_rect(0, 0, 480, 272, UI_BG);
    ui_rect(18, 18, 4, 27, UI_ACCENT);
    title_text(title);
    ui_text(30, 36, UI_MUTED, "%.48s", subtitle);
    ui_rect(405, 18, 57, 16, online ? 0xff44382aU : UI_PANEL);
    ui_text(411, 22, online ? UI_ACCENT : UI_WARN, "%s", online ? "LINKED" : "NO USB");
}
void ui_end(const char *hint, const char *message)
{
    ui_rect(18, 223, 444, 1, UI_PANEL);
    ui_text(18, 232, UI_WARN, "%.63s", message);
    ui_text(18, 253, UI_MUTED, "%.63s", hint);
    sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf((void *)(0x04000000U + offset), 512,
        PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
}
static void icon(int x, int y, unsigned kind, uint32_t color)
{
    if (kind == 2) { /* headphones */
        ui_rect(x + 3, y, 22, 3, color);
        ui_rect(x, y + 3, 3, 19, color);
        ui_rect(x + 25, y + 3, 3, 19, color);
        ui_rect(x + 3, y + 13, 5, 13, color);
        ui_rect(x + 20, y + 13, 5, 13, color);
    } else if (kind == 1) { /* controller */
        ui_rect(x, y + 5, 28, 16, color);
        ui_rect(x + 4, y + 9, 9, 3, UI_PANEL);
        ui_rect(x + 7, y + 6, 3, 9, UI_PANEL);
        ui_rect(x + 20, y + 9, 3, 3, UI_PANEL);
        ui_rect(x + 17, y + 13, 3, 3, UI_PANEL);
    } else if (kind == 3) {
        ui_rect(x, y, 10, 8, color); ui_rect(x + 18, y, 10, 8, color);
        ui_rect(x + 4, y + 8, 2, 7, color); ui_rect(x + 22, y + 8, 2, 7, color);
        ui_rect(x + 4, y + 13, 20, 2, color); ui_rect(x + 13, y + 13, 2, 7, color);
        ui_rect(x + 9, y + 20, 10, 7, color);
    } else if (kind == 4) {
        ui_rect(x, y + 13, 8, 2, color); ui_rect(x + 6, y + 7, 2, 8, color);
        ui_rect(x + 7, y + 6, 6, 2, color); ui_rect(x + 11, y + 6, 2, 16, color);
        ui_rect(x + 12, y + 20, 6, 2, color); ui_rect(x + 16, y + 13, 2, 9, color);
        ui_rect(x + 17, y + 13, 11, 2, color);
    } else if (kind == 5) {
        ui_rect(x + 5, y + 5, 18, 18, color);
        ui_rect(x + 10, y, 8, 28, color); ui_rect(x, y + 10, 28, 8, color);
        ui_rect(x + 10, y + 10, 8, 8, UI_PANEL);
    } else {
        for (unsigned i = 0; i < 4; ++i)
            ui_rect(x + i * 7, y + 24 - i * 6, 4, i * 6 + 3, color);
    }
}
void ui_card(unsigned index, int selected, const char *title, const char *detail, unsigned kind)
{
    int x = 18 + (index % 3) * 151, y = 59 + (index / 3) * 80;
    ui_rect(x, y, 142, 72, selected ? 0xff49362aU : UI_PANEL);
    if (selected) ui_rect(x, y, 3, 72, UI_ACCENT);
    icon(x + 11, y + 9, kind, selected ? UI_ACCENT : UI_MUTED);
    ui_text(x + 10, y + 42, UI_TEXT, "%.18s", title);
    ui_text(x + 10, y + 57, selected ? UI_ACCENT : UI_MUTED, "%.18s", detail);
}
void ui_row(unsigned row, int selected, const char *title, const char *detail)
{
    int y = 57 + row * 27;
    if (selected) {
        ui_rect(18, y, 444, 24, UI_PANEL);
        ui_rect(18, y, 3, 24, UI_ACCENT);
    }
    ui_text(30, y + 4, selected ? UI_ACCENT : UI_TEXT, "%.38s", title);
    if (detail) ui_text(310, y + 4, UI_MUTED, "%.20s", detail);
}
void ui_value(unsigned row, const char *label, const char *value)
{
    int y = 59 + row * 23;
    ui_text(28, y, UI_MUTED, "%.22s", label);
    ui_text(201, y, UI_TEXT, "%.36s", value);
}
void ui_empty(const char *title, const char *detail)
{
    ui_rect(18, 80, 444, 110, UI_PANEL);
    ui_text(32, 105, UI_TEXT, "%.58s", title);
    ui_text(32, 131, UI_MUTED, "%.58s", detail);
}

void ui_device(unsigned row, int selected, const char *name, const uint8_t *address, int rssi)
{
    int y = 70 + row * 29;
    if (selected) {
        ui_rect(18, y, 444, 27, UI_PANEL);
        ui_rect(18, y, 3, 27, UI_ACCENT);
    }
    ui_text(30, y + 3, selected ? UI_ACCENT : UI_TEXT, "%.39s", name[0] ? name : "Unnamed device");
    ui_text(387, y + 3, UI_MUTED, "%4d dBm", rssi);
    ui_text(30, y + 15, UI_MUTED, "%02X:%02X:%02X:%02X:%02X:%02X",
        address[0], address[1], address[2], address[3], address[4], address[5]);
}
