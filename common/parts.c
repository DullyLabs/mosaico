#include "parts.h"
#include "fonts/icons.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>

static bool styles_ready;
static lv_style_t st_box, st_card, st_black, st_pressed, st_disabled, st_text, st_dim;

static void init_styles(void) {
    if (styles_ready) return;
    styles_ready = true;
    lv_style_init(&st_box);
    lv_style_set_bg_opa(&st_box, LV_OPA_COVER);
    lv_style_init(&st_card);
    lv_style_set_bg_opa(&st_card, LV_OPA_COVER);
    lv_style_set_bg_color(&st_card, CARD);
    lv_style_init(&st_black);
    lv_style_set_bg_opa(&st_black, LV_OPA_COVER);
    lv_style_set_bg_color(&st_black, lv_color_black());
    lv_style_init(&st_pressed);
    lv_style_set_recolor(&st_pressed, lv_color_white());
    lv_style_set_recolor_opa(&st_pressed, LV_OPA_20);
    lv_style_init(&st_disabled);
    lv_style_set_opa(&st_disabled, LV_OPA_40);
    lv_style_init(&st_text);
    lv_style_set_text_color(&st_text, TEXT);
    lv_style_init(&st_dim);
    lv_style_set_text_color(&st_dim, DIM);
}

lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, lv_color_t color) {
    init_styles();
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    if (radius) lv_obj_set_style_radius(obj, radius, 0);
    if (lv_color_eq(color, CARD)) lv_obj_add_style(obj, &st_card, 0);
    else if (lv_color_eq(color, lv_color_black())) lv_obj_add_style(obj, &st_black, 0);
    else {
        lv_obj_add_style(obj, &st_box, 0);
        lv_obj_set_style_bg_color(obj, color, 0);
    }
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
    lv_obj_add_style(obj, &st_pressed, LV_STATE_PRESSED);
    lv_obj_add_event_cb(obj, on_press, LV_EVENT_PRESSED, NULL);
    if (tapped) lv_obj_add_event_cb(obj, tapped, LV_EVENT_CLICKED, (void *)data);
    return obj;
}

lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *words) {
    init_styles();
    lv_obj_t *label = lv_label_create(parent);
    if (font != &text24) lv_obj_set_style_text_font(label, font, 0);
    if (lv_color_eq(color, TEXT)) lv_obj_add_style(label, &st_text, 0);
    else if (lv_color_eq(color, DIM)) lv_obj_add_style(label, &st_dim, 0);
    else lv_obj_set_style_text_color(label, color, 0);
    if (!*words) lv_label_set_text_static(label, "");
    else lv_label_set_text(label, words);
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
// Compared with what was asked, as the object itself only changes at the next redraw.
void set_width(lv_obj_t *obj, int width) {
    if (lv_obj_get_style_width(obj, 0) != width) lv_obj_set_width(obj, width);
}
void set_enabled(lv_obj_t *obj, bool enabled) {
    if (lv_obj_has_state(obj, LV_STATE_DISABLED) == enabled) {
        if (!enabled) { init_styles(); lv_obj_add_style(obj, &st_disabled, LV_STATE_DISABLED); }
        else lv_obj_remove_style(obj, &st_disabled, LV_STATE_DISABLED);
        lv_obj_set_state(obj, LV_STATE_DISABLED, !enabled);
    }
}
void set_ring(lv_obj_t *obj, bool on) {
    if ((lv_obj_get_style_border_width(obj, 0) != 0) == on) return;
    lv_obj_set_style_border_width(obj, on ? 4 : 0, 0);
    // The ring takes the padding's place, so nothing inside moves.
    lv_obj_set_style_pad_all(obj, on ? 0 : 4, 0);
}

static struct { lv_obj_t *label; int percent; bool charging, detailed; char words[64]; } battery = {.percent = -1};

static void refresh_battery(void) {
    if (!battery.label) return;
    char number[16];
    snprintf(number, sizeof number, battery.percent < 0 ? "" : battery.charging ? "%d%%" ICON_BOLT : "%d%%", battery.percent);
    set_text(battery.label, battery.detailed && *battery.words ? battery.words : number);
    set_text_color(battery.label, battery.percent >= 0 && battery.percent <= 15 && !battery.charging ? BAD : DIM);
}
static void tap_battery(lv_event_t *e) {
    battery.detailed = !battery.detailed;
    if (battery.detailed) platform_battery();
    refresh_battery();
}
// The old page goes after the new one is built.
static void battery_gone(lv_event_t *e) { if (battery.label == lv_event_get_target(e)) battery.label = NULL; }

void build_battery(lv_obj_t *screen) {
    button(screen, SIZE / 2, 0, SIZE / 2, CORNER_H, 0, lv_color_black(), tap_battery, 0);
    battery.label = text(screen, &text24, DIM, "");
    lv_obj_align(battery.label, LV_ALIGN_TOP_RIGHT, -CORNER_X, CORNER_Y);
    lv_obj_add_event_cb(battery.label, battery_gone, LV_EVENT_DELETE, NULL);
    refresh_battery();
}
void show_battery(int percent, bool charging, const char *words) {
    battery.percent = percent;
    battery.charging = charging;
    snprintf(battery.words, sizeof battery.words, "%s", words);
    refresh_battery();
}
