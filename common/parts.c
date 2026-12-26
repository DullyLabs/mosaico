#include "parts.h"
#include "platform.h"
#include <string.h>

lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color) {
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
    return obj;
}

// One short buzz under the finger.
void on_press(lv_event_t *e) { platform_tick(); }

lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color, lv_event_cb_t tapped, intptr_t data) {
    lv_obj_t *obj = box(parent, x, y, w, h, radius, color);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_recolor(obj, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_recolor_opa(obj, LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_set_style_opa(obj, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(obj, on_press, LV_EVENT_PRESSED, NULL);
    if (tapped) lv_obj_add_event_cb(obj, tapped, LV_EVENT_CLICKED, (void *)data);
    return obj;
}

lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *words) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, words);
    return label;
}

// Setting the same text or colour again would redraw it, and light the CPU and the bus for nothing.
void set_text(lv_obj_t *label, const char *words) { if (strcmp(lv_label_get_text(label), words)) lv_label_set_text(label, words); }
void set_text_color(lv_obj_t *obj, lv_color_t color) {
    if (!lv_color_eq(lv_obj_get_style_text_color(obj, 0), color)) lv_obj_set_style_text_color(obj, color, 0);
}
void set_fill(lv_obj_t *obj, lv_color_t color) {
    if (!lv_color_eq(lv_obj_get_style_bg_color(obj, 0), color)) lv_obj_set_style_bg_color(obj, color, 0);
}
void set_enabled(lv_obj_t *obj, bool enabled) {
    if (lv_obj_has_state(obj, LV_STATE_DISABLED) == enabled) lv_obj_set_state(obj, LV_STATE_DISABLED, !enabled);
}
void set_ring(lv_obj_t *obj, bool on) {
    if ((lv_obj_get_style_border_width(obj, 0) != 0) == on) return;
    lv_obj_set_style_border_width(obj, on ? 4 : 0, 0);
    // The ring takes the padding's place, so nothing inside moves.
    lv_obj_set_style_pad_all(obj, on ? 0 : 4, 0);
}
