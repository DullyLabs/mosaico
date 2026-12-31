#include "ui.h"
#include "../../common/apps.h"
#include "../../common/fonts/icons.h"
#include "../../common/platform.h"
#include "hid.h"
#include "pad.h"
#include <stdio.h>

enum { PAD_Y = 96, KEYS_Y = 372, KEY_W = 228, KEYS_H = SIZE - EDGE - KEYS_Y, SLIDER = 60, CHOICE_W = 110 };
#define LIT HEX(0x55555C)

typedef enum { TRACKPAD, SETTINGS, APPS } page_t;
static const struct { const char *name; int seconds; } off_times[] = {{"15 s", 15}, {"30 s", 30}, {"1 min", 60}, {"2 min", 120}};
static const char *const speeds[] = {"Slow", "Normal", "Fast"};

static struct {
    page_t page;
    lv_obj_t *screen, *zones[ZONES], *note, *fill, *percent, *times[4], *speeds[3];
    int brightness, off_seconds, speed;
    const char *wrong;
} ui;

static void show(page_t page);
int ui_brightness(void) { return ui.brightness; }
int ui_off_ms(void) { return ui.off_seconds * 1000; }

// MARK: - The trackpad

static zone_t zone_at(int x, int y) {
    if (y >= KEYS_Y - EDGE / 2) return x < SIZE / 2 ? LEFT : RIGHT;
    if (y >= PAD_Y - EDGE / 2) return PAD;
    return x < SIZE / 2 ? DICTATE : NOWHERE;
}
static void build_trackpad(void) {
    build_battery(ui.screen);
    ui.zones[DICTATE] = box(ui.screen, EDGE, EDGE, KEY_W, PAD_Y - 2 * EDGE, 40, CARD);
    lv_obj_align(text(ui.zones[DICTATE], &icons32, TEXT, ICON_MIC), LV_ALIGN_LEFT_MID, 34, 0);
    lv_obj_align(text(ui.zones[DICTATE], &text30, TEXT, "Dictate"), LV_ALIGN_LEFT_MID, 80, 0);
    ui.zones[PAD] = box(ui.screen, EDGE, PAD_Y, WIDE, KEYS_Y - PAD_Y - EDGE, 32, CARD);
    ui.zones[LEFT] = box(ui.screen, EDGE, KEYS_Y, KEY_W, KEYS_H, 46, CARD);
    ui.zones[RIGHT] = box(ui.screen, SIZE - EDGE - KEY_W, KEYS_Y, KEY_W, KEYS_H, 46, CARD);
    ui.note = text(ui.zones[PAD], &text30, DIM, "");
    lv_obj_set_width(ui.note, WIDE - 48);
    lv_obj_set_style_text_align(ui.note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ui.note);
}
static void refresh_trackpad(void) {
    hid_state_t state = hid_state();
    set_text(ui.note, ui.wrong ? ui.wrong : state == HID_READY ? "" : state == HID_AWAY ? "Connecting\u2026" : "On your Mac, open Bluetooth settings and connect Mosaico Trackpad");
    for (zone_t zone = LEFT; zone < ZONES; zone++) set_fill(ui.zones[zone], pad_held(zone) ? LIT : CARD);
}
bool ui_touch(const finger_t *fingers, int count) {
    if (ui.page != TRACKPAD) return false;
    bool before[ZONES], held = pad_held(PAD);
    for (zone_t zone = LEFT; zone < ZONES; zone++) before[zone] = pad_held(zone);
    pad_touch(fingers, count, lv_tick_get(), zone_at);
    for (zone_t zone = LEFT; zone < ZONES; zone++) {
        held |= pad_held(zone);
        if (pad_held(zone) && !before[zone]) platform_tick();
    }
    refresh_trackpad();
    return held;
}

// MARK: - Settings

static void back(lv_event_t *e) { show(TRACKPAD); }
static void refresh_settings(void) {
    char words[8];
    snprintf(words, sizeof words, "%d%%", ui.brightness);
    set_text(ui.percent, words);
    set_width(ui.fill, SLIDER + (ui.brightness - 5) * (WIDE - SLIDER) / 95);
    for (int i = 0; i < 4; i++) set_fill(ui.times[i], off_times[i].seconds == ui.off_seconds ? LIT : CARD);
    for (int i = 0; i < 3; i++) set_fill(ui.speeds[i], i + 1 == ui.speed ? LIT : CARD);
}
static void drag_brightness(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) remember("brightness", ui.brightness);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int room = WIDE - SLIDER;
    ui.brightness = 5 * (1 + (LV_CLAMP(0, p.x - EDGE - SLIDER / 2, room) * 19 + room / 2) / room);
    refresh_settings();
}
static void tap_time(lv_event_t *e) {
    remember("off", ui.off_seconds = (intptr_t)lv_event_get_user_data(e));
    refresh_settings();
}
static void tap_speed(lv_event_t *e) {
    remember("speed", ui.speed = (intptr_t)lv_event_get_user_data(e));
    pad_speed(ui.speed);
    refresh_settings();
}
static void build_settings(void) {
    lv_obj_t *corner = button(ui.screen, 4, 0, 100, 96, 48, lv_color_black(), back, 0);
    lv_obj_align(text(box(corner, 10, 10, 76, 76, LV_RADIUS_CIRCLE, CARD), &icons40, TEXT, ICON_BACK), LV_ALIGN_CENTER, -2, 0);
    lv_obj_set_pos(text(ui.screen, &text30, TEXT, "Settings"), 108, 30);
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Brightness"), 28, 104);
    lv_obj_t *track = box(ui.screen, EDGE, 136, WIDE, SLIDER, SLIDER / 2, CARD);
    lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(track, on_press, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(track, drag_brightness, LV_EVENT_ALL, NULL);
    ui.fill = box(track, 0, 0, 0, SLIDER, SLIDER / 2, HEX(0x6A6A72));
    lv_obj_center(ui.percent = text(track, &text24, TEXT, ""));
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Screen off after"), 28, 212);
    for (int i = 0; i < 4; i++) {
        ui.times[i] = button(ui.screen, EDGE + i * 118, 244, CHOICE_W, 76, 32, CARD, tap_time, off_times[i].seconds);
        lv_obj_center(text(ui.times[i], &text24, TEXT, off_times[i].name));
    }
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Pointer speed"), 28, 336);
    for (int i = 0; i < 3; i++) {
        ui.speeds[i] = button(ui.screen, EDGE + i * 157, 368, 150, 92, 46, CARD, tap_speed, i + 1);
        lv_obj_center(text(ui.speeds[i], &text24, TEXT, speeds[i]));
    }
}

// MARK: - Pages

static void build_apps(void) { apps_build(ui.screen, 2, back, platform_switch_app); }
static void on_swipe(lv_event_t *e) {
    if (ui.page == TRACKPAD || lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_RIGHT) return;
    lv_indev_wait_release(lv_indev_active());
    show(TRACKPAD);
}
static void show(page_t page) {
    static void (*const builders[])(void) = {build_trackpad, build_settings, build_apps};
    pad_release();
    ui.page = page;
    lv_obj_t *old = ui.screen;
    ui.screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(ui.screen);
    lv_obj_set_style_bg_color(ui.screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ui.screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ui.screen, on_swipe, LV_EVENT_GESTURE, NULL);
    builders[page]();
    ui_refresh();
    lv_screen_load(ui.screen);
    if (old) lv_obj_delete_async(old);
}
static void go(page_t page) {
    platform_tick();
    lv_display_trigger_activity(NULL);
    show(page);
}
void ui_show_settings(void) { go(ui.page == SETTINGS ? TRACKPAD : SETTINGS); }
void ui_show_apps(void) { go(APPS); }
void ui_refresh(void) {
    if (ui.page == TRACKPAD) refresh_trackpad();
    else if (ui.page == SETTINGS) refresh_settings();
}
void ui_wrong(const char *wrong) { ui.wrong = wrong; ui_refresh(); }
void ui_init(void) {
    ui.brightness = recall("brightness", 25);
    ui.off_seconds = recall("off", 15);
    pad_speed(ui.speed = recall("speed", 2));
    show(TRACKPAD);
}
