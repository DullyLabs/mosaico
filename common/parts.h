// What both apps' screens are made of.
#pragma once
#include <lvgl.h>

LV_FONT_DECLARE(text24) LV_FONT_DECLARE(text30) LV_FONT_DECLARE(text44) LV_FONT_DECLARE(digits108)
LV_FONT_DECLARE(icons32) LV_FONT_DECLARE(icons40) LV_FONT_DECLARE(icons56)

enum { SIZE = 480, EDGE = 8, WIDE = SIZE - 2 * EDGE, TOP = 100 };
#define HEX(c) lv_color_hex(c)
// Black costs an AMOLED nothing, so the pages are black and the cards dark.
#define CARD HEX(0x1A1A1D)
#define TEXT HEX(0xF2F2F2)
#define DIM HEX(0x9A9AA2)
#define BAD HEX(0xFF5147)

lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color);
lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color, lv_event_cb_t tapped, intptr_t data);
void on_press(lv_event_t *e);
lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *words);
void set_text(lv_obj_t *label, const char *words);
void set_text_color(lv_obj_t *obj, lv_color_t color);
void set_fill(lv_obj_t *obj, lv_color_t color);
void set_width(lv_obj_t *obj, int width);
void set_enabled(lv_obj_t *obj, bool enabled);
void set_ring(lv_obj_t *obj, bool on);

// Decision: the Mosaico's battery is the same in every app: the bare number, top right. A tap swaps it for `words`.
enum { CORNER_X = 40, CORNER_Y = 10, CORNER_H = 46 };
void build_battery(lv_obj_t *screen);
// `percent` is -1 when not known. `words` are e.g. "-61mA · 38m left".
void show_battery(int percent, bool charging, const char *words);
