#include "ui.h"
#include "../../common/apps.h"
#include "../../common/platform.h"
#include "../../common/fonts/icons.h"
#include "oft_ble.h"
#include "oft_network.h"
#include "oft_udp.h"
#include "oft_video.h"
#include "touch.h"
#include <esp_timer.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PICTURE_X = (SIZE - OFT_VIDEO_WIDTH) / 2, PICTURE_Y = 44, STICK = 216, KNOB = 84,
       REST = 12, FULL = 78,            // px from where the finger landed: still, and top speed
       SHUTTER = 100, ICON = 60, NO_ZOOM = 217,                   // the lens position for 1x
       SPEED = 30,                  // Decision: the joystick starts slow; the camera's own stick does the big moves and this one the small corrections
       EV_SPAN = 3,                 // Decision: exposure stops at +1 and -1, in the camera's thirds: more is never used, and few steps are easier to hit
       LEAST = 32,                  // px of a dragged box: the camera wants 9% of the picture, and less is a tap
       TRIES = 3, RETRY_MS = 2000, SAID_MS = 3000,
       LOST_MS = 600000,
       TIMES = 5, ODD = 60 };       // connections remembered, and the seconds from which one was trouble and is not

#define ON HEX(0x1D5F8A)
#define RECORD HEX(0xE5342B)
#define TRACKED HEX(0x4CD964)

typedef enum { CONNECT, LIVE, MENU, CHOICES, SETTINGS, HOLD_AI, STEER, GIMBAL, APPS } page_t;

static struct {
    page_t page, under_settings, under_apps;
    int brightness, speed, hold_ai;
    lv_obj_t *screen, *title, *detail, *retry;
    lv_obj_t *battery, *camera, *recording, *left, *picture, *frame, *stop, *moves[2], *mic, *empty, *note, *note_text, *stick, *knob, *hint, *shutter, *every;
    lv_obj_t *cards[16], *texts[9], *fills[5];
    struct { oft_setting_action_t action; int a, b; } offers[9];       // a choice page's
    int offered, choosing;
    int percent, value;                 // what a finger drags a slider to
    lv_obj_t *dragged;
    bool charging, detailed, active, framing;
    char detail_words[40];
    int sliders, contents;             // what the menu was built for
    // Connecting again by itself, unless told to disconnect.
    bool stay, leaving;
    int tries, next_app;
    // The connection being made, and the longest of the last few in seconds, or 0.
    bool timing, usual_way;
    int usual;
    uint32_t timed_at, tried_at, ready_at, left_at, said_at, framed_at;
    char said[64];
    oft_input_t input;
} ui = {.percent = -1};

static oft_udp_snapshot_t udp;
static oft_ble_snapshot_t ble;
static oft_network_snapshot_t wifi;
static oft_settings_snapshot_t set;
static oft_video_snapshot_t video;
static oft_interval_t run;
static uint32_t shown;
static lv_image_dsc_t image;

static void show(page_t page);
static void say(const char *words);

static void show_if(lv_obj_t *obj, bool wanted) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == wanted) lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !wanted);
}
static bool photo(void) { return udp.camera.mode == OFT_CAPTURE_PHOTO; }
static bool films(void) { return oft_capture_films(udp.camera.mode); }
static bool can_set(void) { return udp.camera.valid && !udp.camera.recording && !run.running && !udp.shutter_busy && !set.busy; }

// MARK: - Tracking

static void stop_tracking(lv_event_t *e) { oft_udp_stop_tracking(); }

// Where the picture itself is, without the black beside a portrait one.
static lv_area_t picture_area(void) {
    int x = PICTURE_X + (OFT_VIDEO_WIDTH - video.width) / 2, y = PICTURE_Y + (OFT_VIDEO_HEIGHT - video.height) / 2;
    return (lv_area_t){x, y, x + video.width - 1, y + video.height - 1};
}
static void place_frame(int x, int y, int w, int h) {
    lv_obj_set_pos(ui.frame, x, y);
    lv_obj_set_size(ui.frame, w, h);
}

// A tap tracks what is under the finger, a drag what is in the box it draws.
static void on_picture(lv_event_t *e) {
    static lv_point_t from;
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
    lv_area_t area = picture_area();
    int w = video.width, h = video.height;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) {
        bool tracks = photo() || udp.camera.mode == OFT_CAPTURE_VIDEO;
        if (!tracks) say("No tracking in this mode");
        ui.framing = tracks && esp_timer_get_time() - video.last_frame_us < 3000000 && p.x >= area.x1 && p.x <= area.x2 && p.y >= area.y1 && p.y <= area.y2;
        from = (lv_point_t){p.x - area.x1, p.y - area.y1};
    }
    if (!ui.framing) return;
    int x = LV_CLAMP(0, p.x - area.x1, w), y = LV_CLAMP(0, p.y - area.y1, h), side = LV_MIN(w, h) / 3;
    int left = LV_MIN(from.x, x), top = LV_MIN(from.y, y), right = LV_MAX(from.x, x), bottom = LV_MAX(from.y, y);
    if (right - left < LEAST || bottom - top < LEAST) {
        left = LV_CLAMP(0, from.x - side / 2, w - side);
        top = LV_CLAMP(0, from.y - side / 2, h - side);
        right = left + side;
        bottom = top + side;
    }
    place_frame(area.x1 + left, area.y1 + top, right - left, bottom - top);
    show_if(ui.frame, true);
    if (code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
    ui.framing = false;
    int wide = ((right - left) * 1000 / w) & ~1, high = ((bottom - top) * 1000 / h) & ~1;
    unsigned middle = (left * 1000 / w + wide / 2) << 16 | (top * 1000 / h + high / 2);
    if (code == LV_EVENT_RELEASED && oft_udp_setting(OFT_SET_TRACK, middle, wide << 16 | high)) ui.framed_at = lv_tick_get();
}

static void refresh_tracking(void) {
    const oft_settings_state_t *s = &set.values;
    show_if(ui.stop, s->tracking);
    uint32_t since = lv_tick_elaps(ui.framed_at);
    bool seen = shown && s->tracking && esp_timer_get_time() - s->box_us < 1500000;
    if (ui.framing || since < (seen ? 300 : 1000)) return;
    if (seen) {
        lv_area_t area = picture_area();
        place_frame(area.x1 + (s->box.x - s->box.w / 2) * video.width / 1000, area.y1 + (s->box.y - s->box.h / 2) * video.height / 1000,
                    s->box.w * video.width / 1000, s->box.h * video.height / 1000);
    }
    show_if(ui.frame, seen);
}

// MARK: - The joystick

static void steer(float yaw, float pitch, bool active) {
    ui.active = active;
    ui.input = (oft_input_t){.yaw = yaw, .pitch = pitch, .active = active, .gesture = ui.input.gesture, .timestamp_us = esp_timer_get_time()};
    oft_udp_input(&ui.input);
}
static void let_go(void) {
    steer(0, 0, false);
    oft_udp_head_hold(false, false);
    touch_tilt_area(&(lv_area_t){0}, false);
}

static void on_stick(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    static lv_point_t origin;
    static bool at_edge;
    float yaw = 0, pitch = 0, x = 0, y = 0;
    bool down = code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING;
    if (code == LV_EVENT_PRESSED) stop_tracking(NULL);
    if (udp.head_mode || (down && udp.panorama) || (!down && code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST)) return;
    if (code == LV_EVENT_PRESSING && !ui.active) return;
    if (down) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        if (code == LV_EVENT_PRESSED) { ui.input.gesture++; origin = p; at_edge = false; }
        float dx = p.x - origin.x, dy = origin.y - p.y, far = sqrtf(dx * dx + dy * dy);
        if (far > REST) {
            float push = fminf(1, (far - REST) / (FULL - REST)), speed = fminf(1, .1201f + .88f * push * push * ui.speed / 100);
            yaw = dx / far * speed;
            pitch = dy / far * speed;
            x = dx / far * push;
            y = dy / far * push;
            if (push == 1 && !at_edge) platform_tick();
            if (push == 1 || push < .9f) at_edge = push == 1;
        }
    }
    steer(yaw, pitch, down);
    lv_obj_align(ui.knob, LV_ALIGN_CENTER, x * (STICK - KNOB) / 2, -y * (STICK - KNOB) / 2);
}

// MARK: - Modes

// Decision: a row of small icons on top of the menu, so that nobody has to scroll to a mode.
static const struct { uint8_t mode; const char *icon, *name; } modes[] = {
    {OFT_MODE_VIDEO, ICON_VIDEO, "Video"}, {OFT_MODE_PHOTO, ICON_PHOTO, "Photo"}, {OFT_MODE_SLOW, ICON_SLOW, "Slow motion"},
    {OFT_MODE_LAPSE, ICON_LAPSE, "Timelapse"}, {OFT_MODE_PANORAMA, ICON_PANORAMA, "Panorama"},
};
enum { MODES = sizeof modes / sizeof *modes };

static void tap_mode(lv_event_t *e) {
    int i = (intptr_t)lv_event_get_user_data(e), mode = modes[i].mode;
    if (mode == udp.camera.raw_mode) say(modes[i].name);
    else if (mode == OFT_MODE_SLOW && !set.values.slow_seen) say("Open slow motion on the camera");
    else if (oft_udp_setting(OFT_SET_MODE, mode, 0)) say(modes[i].name);
}

// MARK: - Live

static void open_menu(lv_event_t *e) { show(MENU); }
static void tap_shutter(lv_event_t *e) { oft_udp_shutter(esp_timer_get_time()); }

static void build_note(int y, lv_opa_t opacity) {
    ui.note = box(ui.screen, PICTURE_X, y, OFT_VIDEO_WIDTH, 38, 0, lv_color_black());
    lv_obj_set_style_bg_opa(ui.note, opacity, 0);
    lv_obj_center(ui.note_text = text(ui.note, &text24, TEXT, ""));
}

static lv_obj_t *centered(const lv_font_t *font, int x, int y, int w) {
    lv_obj_t *label = text(ui.screen, font, DIM, "");
    lv_obj_set_width(label, w);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(label, x, y);
    return label;
}
static lv_obj_t *icon(int x, int y, int size, const char *name, lv_event_cb_t tapped, intptr_t data) {
    lv_obj_t *disc = button(ui.screen, x, y, size, size, LV_RADIUS_CIRCLE, CARD, tapped, data);
    lv_obj_center(text(disc, &icons32, TEXT, name));
    return disc;
}
static void tap_move(lv_event_t *e) {
    if (oft_udp_action((intptr_t)lv_event_get_user_data(e)) && ui.page != LIVE) show(LIVE);
}
static void tap_mic(lv_event_t *e) { oft_udp_setting(OFT_SET_MUTE, !set.values.mic_muted, 0); }

// Both main pages have it in the corner. A tap says how long it lasts.
static void tap_battery(lv_event_t *e) {
    ui.detailed = !ui.detailed;
    if (ui.detailed) platform_battery();
}
static void build_battery(void) {
    button(ui.screen, 0, 0, 300, PICTURE_Y, 0, lv_color_black(), tap_battery, 0);
    ui.battery = text(ui.screen, &text24, DIM, "");
    lv_obj_set_pos(ui.battery, 40, 8);
}
static void refresh_battery(void) {
    char words[32];
    snprintf(words, sizeof words, ui.percent < 0 ? "" : ui.charging ? "Charging %d%%" : "Remote %d%%", ui.percent);
    set_text(ui.battery, ui.detailed && *ui.detail_words ? ui.detail_words : words);
    set_text_color(ui.battery, ui.percent >= 0 && ui.percent <= 15 && !ui.charging ? BAD : DIM);
}

static void build_live(void) {
    build_battery();
    ui.camera = text(ui.screen, &text24, DIM, "");
    lv_obj_align(ui.camera, LV_ALIGN_TOP_RIGHT, -40, 8);
    ui.left = centered(&text24, SIZE - PICTURE_X, PICTURE_Y + 4, PICTURE_X);
    ui.empty = box(ui.screen, PICTURE_X, PICTURE_Y, OFT_VIDEO_WIDTH, OFT_VIDEO_HEIGHT, 0, CARD);
    lv_obj_center(text(ui.empty, &text24, DIM, ""));
    ui.picture = lv_image_create(ui.screen);
    lv_obj_set_pos(ui.picture, PICTURE_X, PICTURE_Y);
    if (shown) lv_image_set_src(ui.picture, &image);
    lv_obj_add_flag(ui.picture, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui.picture, on_picture, LV_EVENT_ALL, NULL);
    ui.frame = box(ui.screen, 0, 0, 0, 0, 6, TRACKED);
    lv_obj_set_style_bg_opa(ui.frame, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ui.frame, 3, 0);
    lv_obj_set_style_border_color(ui.frame, TRACKED, 0);
    show_if(ui.frame, false);
    ui.stop = button(ui.screen, 2, PICTURE_Y + 4, ICON, ICON, LV_RADIUS_CIRCLE, CARD, stop_tracking, 0);
    lv_obj_center(text(ui.stop, &text30, TRACKED, "X"));
    for (int i = 0; i < 2; i++) ui.moves[i] = icon(i ? SIZE - 2 - ICON : 2, PICTURE_Y + OFT_VIDEO_HEIGHT - ICON, ICON, i ? ICON_AROUND : ICON_CENTER, tap_move, i);
    build_note(PICTURE_Y + OFT_VIDEO_HEIGHT - 38, LV_OPA_70);

    ui.stick = box(ui.screen, (SIZE - STICK) / 2, 254, STICK, STICK, LV_RADIUS_CIRCLE, CARD);
    lv_obj_add_flag(ui.stick, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_remove_flag(ui.stick, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ui.stick, on_stick, LV_EVENT_ALL, NULL);
    ui.knob = box(ui.stick, 0, 0, KNOB, KNOB, LV_RADIUS_CIRCLE, HEX(0x6A6A72));
    lv_obj_center(ui.knob);
    ui.hint = text(ui.stick, &text24, TEXT, "");
    lv_obj_set_width(ui.hint, STICK - 24);
    lv_obj_set_style_text_align(ui.hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(ui.hint);

    lv_obj_t *menu = button(ui.screen, 16, 314, SHUTTER, SHUTTER, LV_RADIUS_CIRCLE, CARD, open_menu, 0);
    for (int i = 0; i < 3; i++) box(menu, 30, 35 + i * 13, 40, 5, 2, TEXT);
    lv_obj_t *ring = button(ui.screen, SIZE - 16 - SHUTTER, 314, SHUTTER, SHUTTER, LV_RADIUS_CIRCLE, lv_color_black(), tap_shutter, 0);
    lv_obj_set_style_border_width(ring, 5, 0);
    lv_obj_set_style_border_color(ring, TEXT, 0);
    ui.shutter = box(ring, 0, 0, 74, 74, 37, RECORD);
    lv_obj_center(ui.shutter);
    lv_obj_center(text(ui.shutter, &icons32, TEXT, ""));
    ui.recording = centered(&text30, SIZE - 32 - SHUTTER, 268, SHUTTER + 32);
    ui.mic = icon(SIZE - 16 - (SHUTTER + 52) / 2, 420, 52, ICON_MIC, tap_mic, 0);
    ui.every = centered(&text30, SIZE - 16 - SHUTTER, 429, SHUTTER);
}

static void say(const char *words) {
    snprintf(ui.said, sizeof ui.said, "%s", words);
    ui.said_at = lv_tick_get();
}

// What just happened, for a moment, or what is wrong for as long as it is.
static const char *news(void) {
    static unsigned heard[2];
    if (heard[0] != udp.shutter_news && *udp.shutter_detail) say(udp.shutter_detail);
    if (heard[1] != set.failures && *set.detail) say(set.detail);
    heard[0] = udp.shutter_news;
    heard[1] = set.failures;
    return *ui.said && lv_tick_elaps(ui.said_at) < SAID_MS ? ui.said : "";
}
static const char *live_note(void) {
    const char *said = news();
    if (*said) return said;
    if (udp.panorama) return "Taking the panorama";
    if (udp.head_mode && udp.head_limit_mask) return "As far as it turns";
    if (shown && esp_timer_get_time() - video.last_frame_us > 5000000) return "Old picture";
    return "";
}

static void refresh_note(const char *words) {
    set_text(ui.note_text, words);
    show_if(ui.note, *words);
}

static const char *period(unsigned seconds) {
    static char words[16];
    snprintf(words, sizeof words, seconds < 60 ? "%u s" : "%u min", seconds < 60 ? seconds : seconds / 60);
    return words;
}

static void refresh_live(void) {
    char words[32];
    refresh_battery();
    int64_t now = esp_timer_get_time();
    int camera = udp.battery_valid && now - udp.battery_updated_us < 5000000 ? udp.battery : ble.battery_valid ? ble.battery : -1;
    snprintf(words, sizeof words, camera < 0 ? "" : "Camera %d%%", camera);
    set_text(ui.camera, words);
    set_text_color(ui.camera, camera >= 0 && camera <= 15 ? BAD : DIM);

    bool fresh = udp.camera.valid && now - udp.camera.updated_us < 2000000, recording = fresh && udp.camera.recording;
    int spent = udp.camera.recorded_s, left = udp.camera.left_s;
    snprintf(words, sizeof words, !recording ? "" : !spent ? "REC" : spent < 6000 ? "%d:%02d" : "%dh%02d", spent < 6000 ? spent / 60 : spent / 3600, spent < 6000 ? spent % 60 : spent / 60 % 60);
    if (run.running) snprintf(words, sizeof words, run.total ? "%u/%u" : "%u", run.taken, run.total);
    set_text(ui.recording, words);
    const lv_font_t *font = run.running && run.total >= 1000 ? &text24 : &text30;
    if (lv_obj_get_style_text_font(ui.recording, 0) != font) lv_obj_set_style_text_font(ui.recording, font, 0);
    set_text_color(ui.recording, RECORD);
    for (int i = 0; i < 2; i++) set_enabled(ui.moves[i], !udp.action_busy && !udp.panorama);
    bool muted = set.values.mic_muted;
    show_if(ui.mic, fresh && films() && set.values.mic_valid);
    set_enabled(ui.mic, !recording);
    set_text(lv_obj_get_child(ui.mic, 0), muted ? ICON_MUTED : ICON_MIC);
    set_text_color(lv_obj_get_child(ui.mic, 0), muted ? BAD : TEXT);
    snprintf(words, sizeof words, !fresh || !films() || !udp.camera.card ? "" : left < 6000 ? "%d\nmin\nleft" : left < 36000 ? "%dh%02d\nleft" : "%dh\nleft", left < 6000 ? left / 60 : left / 3600, left / 60 % 60);
    set_text(ui.left, words);
    set_text_color(ui.left, left < 300 ? BAD : DIM);
    bool square = recording || run.running;
    int size = square ? 40 : 74;
    if (lv_obj_get_width(ui.shutter) != size) {
        lv_obj_set_size(ui.shutter, size, size);
        lv_obj_set_style_radius(ui.shutter, square ? 8 : 37, 0);
    }
    bool panorama = udp.camera.mode == OFT_CAPTURE_PANORAMA;
    set_fill(ui.shutter, fresh && (photo() || panorama) && !run.running ? TEXT : RECORD);
    lv_obj_t *kind = lv_obj_get_child(ui.shutter, 0);       // which of the modes that share a colour
    set_text(kind, !fresh || square ? "" : panorama ? ICON_PANORAMA : udp.camera.mode == OFT_CAPTURE_SLOW ? ICON_SLOW : udp.camera.mode == OFT_CAPTURE_LAPSE ? ICON_LAPSE : "");
    set_text_color(kind, panorama ? lv_color_black() : TEXT);
    set_enabled(lv_obj_get_parent(ui.shutter), run.running || (fresh && !udp.shutter_busy));
    set_text(ui.every, fresh && photo() && run.every_s && !run.running ? period(run.every_s) : "");

    const uint16_t *pixels = NULL;
    uint32_t next = oft_video_latest(shown, &pixels);
    if (next) {
        image = (lv_image_dsc_t){.header = {.magic = LV_IMAGE_HEADER_MAGIC, .w = OFT_VIDEO_WIDTH, .h = OFT_VIDEO_HEIGHT, .stride = OFT_VIDEO_WIDTH * 2,
                                            .cf = LV_DRAW_SW_SUPPORT_RGB565_SWAPPED ? LV_COLOR_FORMAT_RGB565_SWAPPED : LV_COLOR_FORMAT_RGB565},
                                 .data_size = OFT_VIDEO_WIDTH * OFT_VIDEO_HEIGHT * 2, .data = (const uint8_t *)pixels};
        if (!shown) lv_image_set_src(ui.picture, &image);
        lv_obj_invalidate(ui.picture);
        shown = next;
    }
    show_if(ui.picture, shown);
    show_if(ui.empty, !shown);
    set_text(lv_obj_get_child(ui.empty, 0), video.decode_errors ? "Could not show the picture" : udp.keyframe_failures ? "Pocket 3 sent no picture" : "Waiting for the picture");
    refresh_tracking();
    refresh_note(live_note());

    show_if(ui.knob, !udp.head_mode);
    show_if(ui.hint, udp.head_mode);
    set_text(ui.hint, !udp.head_sensor_calibrated ? "Keep the remote still" : udp.head_tracking ? "Tilt to aim" : "Hold here, then tilt");
    set_fill(ui.stick, udp.head_tracking ? ON : CARD);
    lv_area_t area;
    lv_obj_get_coords(ui.stick, &area);
    touch_tilt_area(&area, udp.head_mode && !udp.action_busy && !udp.panorama);
    if (udp.panorama && ui.active) let_go();
}

// MARK: - Menu

static page_t before(page_t page) {
    return page == APPS ? ui.under_apps : page == SETTINGS ? ui.under_settings : page > SETTINGS ? SETTINGS : page == MENU ? LIVE : MENU;
}
static void back(lv_event_t *e) { if (!ui.leaving) show(before(ui.page)); }
static void on_swipe(lv_event_t *e) {
    if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_RIGHT || ui.page < MENU) return;
    lv_indev_wait_release(lv_indev_active());
    back(NULL);
}

static void header(const char *title) {
    lv_obj_t *obj = button(ui.screen, 4, 0, 100, 96, 48, lv_color_black(), back, 0);
    lv_obj_t *disc = box(obj, 10, 10, 76, 76, LV_RADIUS_CIRCLE, CARD);
    lv_obj_align(text(disc, &icons40, TEXT, ICON_BACK), LV_ALIGN_CENTER, -2, 0);
    lv_obj_set_pos(text(ui.screen, &text30, TEXT, title), 108, 30);
}

static int widest_zoom(void) {
    int size = photo() ? set.values.photo_valid && set.values.photo_aspect == 1 ? 0x10 : 0 : set.values.resolution;
    return NO_ZOOM * (int)oft_settings_zoom_max(udp.camera.raw_mode, size) / 100;
}

static void tap_open(lv_event_t *e) { show((page_t)(intptr_t)lv_event_get_user_data(e)); }

// The place of the finger on a slider from `low` to `high`, or -1 when it is not dragging it.
static int drag(lv_event_t *e, int low, int high) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) ui.dragged = NULL;
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return -1;
    ui.dragged = lv_event_get_target_obj(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int end = lv_obj_get_height(ui.dragged) / 2, room = WIDE - 2 * end;
    return low + (LV_CLAMP(0, p.x - EDGE - end, room) * (high - low) + room / 2) / room;
}
static void fill(int slot, int value, int low, int high) {
    int least = lv_obj_get_style_height(ui.cards[slot], 0);
    set_width(ui.fills[slot], least + LV_CLAMP(0, value - low, high - low) * (WIDE - least) / (high - low));
}

static void drag_zoom(lv_event_t *e) {
    bool first = !ui.dragged;
    int widest = widest_zoom(), zoom = drag(e, NO_ZOOM, LV_MAX(widest, NO_ZOOM + 1));
    if (zoom < 0 || widest <= NO_ZOOM || (!first && abs(zoom - ui.value) < 4 && zoom != widest && zoom != NO_ZOOM) || (!first && zoom == ui.value)) return;
    oft_udp_setting(OFT_SET_ZOOM, ui.value = zoom, 0);
}
static void drag_exposure(lv_event_t *e) {
    bool first = !ui.dragged;
    int ev = drag(e, OFT_EV_ZERO - EV_SPAN, OFT_EV_ZERO + EV_SPAN);
    if (ev < 0 || (!first && ev == ui.value)) return;
    oft_udp_setting(OFT_SET_EV, ui.value = ev, 0);
}

static void drag_mic(lv_event_t *e) {
    bool first = !ui.dragged;
    int gain = drag(e, 0, 2 * OFT_MIC_ZERO);
    if (gain < 0 || (!first && gain == ui.value)) return;
    oft_udp_setting(OFT_SET_MIC, ui.value = gain, 0);
}

static void slider(int slot, int y, int h, lv_event_cb_t dragged) {
    lv_obj_t *track = ui.cards[slot] = box(ui.screen, EDGE, y, WIDE, h, h / 2, CARD);
    lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(track, on_press, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(track, dragged, LV_EVENT_ALL, NULL);
    ui.fills[slot] = box(track, 0, 0, 0, h, h / 2, ON);
    lv_obj_center(ui.texts[slot] = text(track, &text24, TEXT, ""));
}

static lv_obj_t *cell(int slot, int x, int y, int w, int h, const char *name, lv_event_cb_t tapped, intptr_t data) {
    ui.cards[slot] = button(ui.screen, x, y, w, h, LV_MIN(h / 2, 32), CARD, tapped, data);
    lv_obj_center(ui.texts[slot] = text(ui.cards[slot], &text24, TEXT, name));
    return ui.cards[slot];
}

// MARK: - What the camera can be set to

// Decision: no warmth or focus here; they are always on auto and continuous.
typedef enum { SIZE_OF, RATE, COLOR, SHAPE, FILE_TYPE, TIMER, INTERVAL, PANORAMA } choice_t;
static const char *const choice_names[] = {"Size", "Frame rate", "Color", "Shape", "File", "Timer", "Interval", "Shape"};

// Those of the mode it is in, and how many.
static int choices(const choice_t **list) {
    static const choice_t film[] = {SIZE_OF, RATE, COLOR}, still[] = {SHAPE, FILE_TYPE, TIMER, INTERVAL}, wide[] = {PANORAMA};
    switch (udp.camera.mode) {
    case OFT_CAPTURE_PHOTO: *list = still; return 4;
    case OFT_CAPTURE_PANORAMA: *list = wide; return 1;
    case OFT_CAPTURE_LAPSE: *list = NULL; return 0;
    case OFT_CAPTURE_SLOW: *list = film; return oft_settings_slow_color(&set.values) ? 3 : 2;
    default: *list = film; return 3;
    }
}

static void tap_choice(lv_event_t *e) { ui.choosing = (intptr_t)lv_event_get_user_data(e); show(CHOICES); }

static const char *shape_name(int aspect) { return aspect == 1 ? "16:9" : "Square"; }
static const char *panorama_name(int shape) { return shape == OFT_PANORAMA_WIDE ? "180°" : "3 by 3"; }
static const char *file_name(int file) { return file == 1 ? "JPEG" : "RAW + JPEG"; }
static const char *color_name(int color) { return color == 0x3d ? "D-Log M" : color == 0x3c ? "HLG" : "Normal"; }
static const char *const gimbal_names[] = {"Follow", "Tilt lock", "FPV"}, *const speed_names[] = {"Fast", "Normal", "Slow"};
static int gimbal(void) { return set.values.gimbal == OFT_GIMBAL_FPV ? OFT_GIMBAL_FPV : set.values.tilt_locked ? OFT_GIMBAL_TILT_LOCKED : OFT_GIMBAL_FOLLOW; }
static const char *number(const char *format, int value) {
    static char words[24];
    snprintf(words, sizeof words, format, value);
    return words;
}

static const char *interval_name(void) {
    static char words[24];
    if (!run.every_s) return "Off";
    if (!run.total) return period(run.every_s);
    snprintf(words, sizeof words, "%s x %u", period(run.every_s), run.total);
    return words;
}

// What it is set to now, or nothing when the camera has not said.
static const char *chosen(choice_t choice) {
    const oft_settings_state_t *s = &set.values;
    switch (choice) {
    case SIZE_OF: return s->video_valid && oft_settings_resolution(s->resolution) ? oft_settings_resolution(s->resolution) : "";
    case RATE: return s->video_valid ? number("%d fps", oft_settings_fps(s->fps)) : "";
    case COLOR: return s->color_valid ? color_name(s->color) : "";
    case SHAPE: return s->photo_valid ? shape_name(s->photo_aspect) : "";
    case FILE_TYPE: return s->photo_file_valid ? file_name(s->photo_file) : "";
    case PANORAMA: return s->panorama_valid ? panorama_name(s->panorama) : "";
    case TIMER: return !s->timer_valid ? "" : s->timer ? number("%d s", s->timer) : "Off";
    case INTERVAL: return interval_name();
    }
    return "";
}
static bool choosable(choice_t choice) {
    const oft_settings_state_t *s = &set.values;
    return can_set() && (choice == SIZE_OF || choice == RATE ? s->video_valid && s->pair_count : choice == SHAPE ? s->photo_valid : choice == FILE_TYPE ? s->photo_file_valid : choice == PANORAMA ? s->panorama_valid : true);
}

static void tap_offer(lv_event_t *e) {
    int i = (intptr_t)lv_event_get_user_data(e);
    if (oft_udp_setting(ui.offers[i].action, ui.offers[i].a, ui.offers[i].b) && ui.offers[i].action == OFT_SET_TIMER && ui.offers[i].a && run.every_s) {
        oft_udp_set_interval(0, run.total);
        oft_udp_interval(&run);
    }
    show(before(ui.page));
}
static void offer(const char *name, bool now, oft_setting_action_t action, int a, int b) {
    for (int i = 0; i < ui.offered; i++) if (ui.offers[i].action == action && ui.offers[i].a == a && ui.offers[i].b == b) return;
    if (ui.offered == 9) return;
    int i = ui.offered++;
    ui.offers[i].action = action;
    ui.offers[i].a = a;
    ui.offers[i].b = b;
    cell(i, EDGE + i % 3 * 157, TOP + i / 3 * 124, 150, 116, name, tap_offer, i);
    if (now) set_fill(ui.cards[i], ON);
}

static void build_pill(void) {
    build_note(SIZE - 40, LV_OPA_COVER);
    lv_obj_set_style_radius(ui.note, 19, 0);
}

static const unsigned periods[] = {0, 1, 2, 5, 10, 30, 60, 300}, totals[] = {0, 10, 20, 50, 100, 200, 500, 1000};

static void tap_interval(lv_event_t *e) {
    int i = (intptr_t)lv_event_get_user_data(e);
    unsigned every = i < 8 ? periods[i] : run.every_s, total = i < 8 ? run.total : totals[i - 8];
    if (i < 8 && every && set.values.timer && !oft_udp_setting(OFT_SET_TIMER, 0, 0)) return;
    oft_udp_set_interval(every, total);
    oft_udp_interval(&run);
    show(CHOICES);
}

static void build_interval(void) {
    char words[32];
    unsigned takes = run.total ? (run.total - 1) * run.every_s : 0;
    if (takes) {
        if (takes < 60) snprintf(words, sizeof words, "Takes %u s", takes);
        else if (takes < 3600) snprintf(words, sizeof words, "Takes %u min", (takes + 30) / 60);
        else snprintf(words, sizeof words, "Takes %u h %02u", takes / 3600, takes / 60 % 60);
        lv_obj_align(text(ui.screen, &text24, DIM, words), LV_ALIGN_TOP_RIGHT, -40, 36);
    }
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Every"), EDGE + 16, TOP);
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Photos"), EDGE + 16, TOP + 172);
    for (int i = 0; i < 16; i++) {
        unsigned value = i < 8 ? periods[i] : totals[i - 8];
        const char *name = !value ? i < 8 ? "Off" : "No limit" : i < 8 ? period(value) : number("%d", value);
        cell(i, EDGE + i % 4 * 118, TOP + 32 + i / 4 * 68 + i / 8 * 36, 110, 60, name, tap_interval, i);
        if (value == (i < 8 ? run.every_s : run.total)) set_fill(ui.cards[i], ON);
    }
    build_pill();
}

static void refresh_choices(void) {
    if (ui.choosing != INTERVAL) return;
    if (run.running) show(MENU);
    else refresh_note(news());
}

static void build_choices(void) {
    static const uint8_t colors[] = {0, 0x3c, 0x3d}, seconds[] = {0, 3, 5, 7};
    const oft_settings_state_t *s = &set.values;
    ui.offered = 0;
    header(choice_names[ui.choosing]);
    switch ((choice_t)ui.choosing) {
    case SIZE_OF:
        for (int i = 0; i < s->pair_count; i++) {
            int size = s->pairs[i].resolution, rate = s->fps;
            for (int j = 7; j && !oft_settings_video_pair(s, size, rate); j--) rate = j;
            if (oft_settings_video_pair(s, size, rate)) offer(oft_settings_resolution(size), s->resolution == size, OFT_SET_VIDEO, size, rate);
        }
        break;
    case RATE:
        for (int i = 1; i <= 10; i++) if (oft_settings_video_pair(s, s->resolution, i)) offer(number("%d fps", oft_settings_fps(i)), s->fps == i, OFT_SET_VIDEO, s->resolution, i);
        break;
    case COLOR: for (int i = 0; i < 3; i++) offer(color_name(colors[i]), s->color_valid && s->color == colors[i], OFT_SET_COLOR, colors[i], 0); break;
    // 3 is square, in the camera's own numbers.
    case SHAPE: for (int i = 1; i <= 3; i += 2) offer(shape_name(i), s->photo_aspect == i, OFT_SET_PHOTO_SIZE, s->photo_size, i); break;
    case FILE_TYPE: for (int i = 1; i <= 2; i++) offer(file_name(i), s->photo_file == i, OFT_SET_PHOTO_FILE, i, 0); break;
    case INTERVAL: build_interval(); break;
    case PANORAMA: for (int i = OFT_PANORAMA_WIDE; i <= OFT_PANORAMA_GRID; i += 2) offer(panorama_name(i), s->panorama_valid && s->panorama == i, OFT_SET_PANORAMA, i, 0); break;
    case TIMER: for (int i = 0; i < 4; i++) offer(i ? number("%d s", seconds[i]) : "Off", s->timer_valid && s->timer == seconds[i], OFT_SET_TIMER, seconds[i], 0); break;
    }
}

enum { ZOOM_SLOT, EXPOSURE_SLOT, MIC_SLOT, MODE_SLOT };
static lv_obj_t *menu_values[4], *menu_cells[6], *lapse;

// Which sliders the camera has now.
typedef enum { ZOOMS = 1, HEARS = 2 } sliders_t;
static int sliders(void) { return (widest_zoom() > NO_ZOOM && set.values.lens_valid ? ZOOMS : 0) | (films() && set.values.mic_valid ? HEARS : 0); }
// All that decides what is on the menu.
static int contents(void) {
    const choice_t *list;
    return sliders() | choices(&list) << 2 | udp.camera.mode << 5;
}

// Read only: the survey could not name every byte of the command that changes it.
static void refresh_lapse(void) {
    const oft_settings_state_t *s = &set.values;
    char words[96] = "", until[24] = "until you stop it";
    unsigned minutes = s->lapse_for / 60;
    if (minutes && minutes <= 24 * 60) snprintf(until, sizeof until, minutes < 60 ? "for %u min" : "for %u h", minutes < 60 ? minutes : minutes / 60);
    char every[8];
    snprintf(every, sizeof every, s->lapse_every % 10 ? "%d.%d" : "%d", s->lapse_every / 10, s->lapse_every % 10);
    if (s->lapse_valid) snprintf(words, sizeof words, "A picture every %s s, %s\nChange it on the camera", every, until);
    set_text(lapse, words);
}

static void build_menu(void) {
    header("");
    for (int i = 0; i < MODES; i++) {
        ui.cards[MODE_SLOT + i] = button(ui.screen, 108 + i * 74, 10, 68, 76, 32, CARD, tap_mode, i);
        lv_obj_center(ui.texts[MODE_SLOT + i] = text(ui.cards[MODE_SLOT + i], &icons32, TEXT, modes[i].icon));
    }
    int y = TOP;
    ui.contents = contents();
    ui.sliders = sliders();
    if (ui.sliders & ZOOMS) { slider(ZOOM_SLOT, y, 60, drag_zoom); y += 68; }
    slider(EXPOSURE_SLOT, y, 60, drag_exposure);
    y += 68;
    if (ui.sliders & HEARS) { slider(MIC_SLOT, y, 60, drag_mic); y += 68; }
    const choice_t *list;
    int count = choices(&list), across = count == 4 ? 2 : count, rows = count == 4 ? 3 : 2, h = (SIZE - EDGE - y - 8 * (rows - 1)) / rows;
    lapse = centered(&text24, EDGE, y + h / 2 - 30, WIDE);
    for (int i = 0; i < count; i++) {
        int w = across == 3 ? 150 : (WIDE - 8 * (across - 1)) / across;
        menu_cells[i] = button(ui.screen, EDGE + i % across * (w + (across == 3 ? 7 : 8)), y + i / across * (h + 8), w, h, LV_MIN(h / 2, 32), CARD, tap_choice, list[i]);
        lv_obj_align(text(menu_cells[i], &text24, DIM, choice_names[list[i]]), LV_ALIGN_CENTER, 0, -15);
        lv_obj_align(menu_values[i] = text(menu_cells[i], &text24, TEXT, ""), LV_ALIGN_CENTER, 0, 15);
    }
    for (int i = 0; i < 2; i++) {
        menu_cells[4 + i] = button(ui.screen, EDGE + i * 236, y + (rows - 1) * (h + 8), 228, h, LV_MIN(h / 2, 32), CARD, tap_move, i);
        lv_obj_center(text(menu_cells[4 + i], &text24, TEXT, i ? "Turn 180°" : "Center"));
    }
    build_pill();
}

static void refresh_menu(void) {
    const oft_settings_state_t *s = &set.values;
    if (!ui.dragged && ui.contents != contents()) { show(MENU); return; }
    bool can = can_set();
    for (int i = 0; i < MODES; i++) {
        set_fill(ui.cards[MODE_SLOT + i], udp.camera.valid && udp.camera.raw_mode == modes[i].mode ? ON : CARD);
        set_text_color(ui.texts[MODE_SLOT + i], modes[i].mode == OFT_MODE_SLOW && !s->slow_seen ? DIM : TEXT);
        set_enabled(ui.cards[MODE_SLOT + i], can);
    }
    char words[32];
    if (ui.sliders & ZOOMS) {
        int widest = widest_zoom(), zoom = ui.dragged == ui.cards[ZOOM_SLOT] ? ui.value : s->lens;
        snprintf(words, sizeof words, "Zoom %d.%dx", zoom / NO_ZOOM, zoom % NO_ZOOM * 10 / NO_ZOOM);
        set_text(ui.texts[ZOOM_SLOT], words);
        fill(ZOOM_SLOT, zoom, NO_ZOOM, LV_MAX(widest, NO_ZOOM + 1));
    }
    bool dragged = ui.dragged == ui.cards[EXPOSURE_SLOT];
    int ev = dragged ? ui.value : s->ev_valid ? s->ev : OFT_EV_ZERO, tenths = abs(ev - OFT_EV_ZERO) * 10 / 3;
    snprintf(words, sizeof words, !dragged && !s->ev_valid ? "Exposure" : "Exposure %s%d.%d", ev > OFT_EV_ZERO ? "+" : ev < OFT_EV_ZERO ? "\u2013" : "", tenths / 10, tenths % 10);
    set_text(ui.texts[EXPOSURE_SLOT], words);
    fill(EXPOSURE_SLOT, ev, OFT_EV_ZERO - EV_SPAN, OFT_EV_ZERO + EV_SPAN);
    if (ui.sliders & HEARS) {
        int gain = ui.dragged == ui.cards[MIC_SLOT] ? ui.value - OFT_MIC_ZERO : s->mic;
        snprintf(words, sizeof words, s->mic_muted ? "Microphone muted" : "Microphone %s%d dB", gain > 0 ? "+" : gain < 0 ? "\u2013" : "", abs(gain));
        set_text(ui.texts[MIC_SLOT], words);
        fill(MIC_SLOT, gain, -OFT_MIC_ZERO, OFT_MIC_ZERO);
        set_enabled(ui.cards[MIC_SLOT], !udp.camera.recording);
    }
    const choice_t *list;
    int count = ui.contents >> 2 & 7;        // what was built, as a finger on a slider keeps the old menu
    if (ui.contents == contents()) for (choices(&list); count--;) {
        set_text(menu_values[count], chosen(list[count]));
        set_enabled(menu_cells[count], choosable(list[count]));
    }
    if (udp.camera.mode == OFT_CAPTURE_LAPSE) refresh_lapse();
    for (int i = 0; i < 2; i++) set_enabled(menu_cells[4 + i], !udp.action_busy && !udp.panorama);
    refresh_note(news());
}

// MARK: - Connecting

static void tap_camera(lv_event_t *e) { oft_ble_select((intptr_t)lv_event_get_user_data(e)); }
static void tap_retry(lv_event_t *e) {
    ui.stay = false;
    ui.tries = 0;
    ui.tried_at = lv_tick_get() - RETRY_MS;
}

static void build_connect(void) {
    build_battery();
    ui.title = text(ui.screen, &text30, TEXT, "");
    lv_obj_align(ui.title, LV_ALIGN_TOP_MID, 0, 60);
    ui.detail = text(ui.screen, &text24, DIM, "");
    lv_obj_set_width(ui.detail, 400);
    lv_obj_set_style_text_align(ui.detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui.detail, LV_ALIGN_TOP_MID, 0, 104);
    for (int i = 0; i < OFT_BLE_CHOICES; i++) {
        cell(i, EDGE, 104 + i * 70, WIDE, 64, "", tap_camera, i);
        show_if(ui.cards[i], false);
    }
    ui.retry = button(ui.screen, EDGE, 392, WIDE, 76, 38, ON, tap_retry, 0);
    lv_obj_center(text(ui.retry, &text24, TEXT, "Connect"));
}

static bool failed(void) {
    return ble.state == OFT_BLE_IDLE || ble.state == OFT_BLE_FAULT ||
           (ble.state == OFT_BLE_READY && (wifi.state == OFT_NETWORK_FAULT || udp.state == OFT_UDP_FAULT));
}

static const char *const took[TIMES] = {"took0", "took1", "took2", "took3", "took4"};

// From finding the camera to its picture. One that waited for a tap on the camera says nothing about the next.
static void time_connection(void) {
    bool there = udp.state == OFT_UDP_READY, under_way = ble.state >= OFT_BLE_CONNECTING && ble.state <= OFT_BLE_READY && !failed();
    if (ui.timing && there && ui.usual_way) {
        int seconds = (lv_tick_elaps(ui.timed_at) + 999) / 1000, next = recall("took_next", 0) % TIMES;
        if (seconds < ODD) {
            remember(took[next], seconds);
            remember("took_next", (next + 1) % TIMES);
        }
    }
    if (there || !under_way) { ui.timing = false; return; }
    if (!ui.timing) {
        ui.timing = ui.usual_way = true;
        ui.timed_at = lv_tick_get();
        ui.usual = 0;
        for (int i = 0; i < TIMES; i++) ui.usual = LV_MAX(ui.usual, recall(took[i], 0));
    }
    if (ble.state == OFT_BLE_CONFIRM) ui.usual_way = false;
}

static void refresh_connect(void) {
    char words[64], counting[40] = "Connecting\u2026";
    bool gave_up = failed() && (ui.stay || ui.tries >= TRIES), choosing = ble.state == OFT_BLE_SCANNING && ble.choice_count;
    refresh_battery();
    if (ui.timing && ui.usual_way && ui.usual) {
        int left = ui.usual - (int)(lv_tick_elaps(ui.timed_at) / 1000);
        if (left > 0) snprintf(counting, sizeof counting, "Connecting\u2026 %d s", left);
        else strcpy(counting, "Taking longer than usual");
    }
    // Decision: said on every connect, not only after a failure: on 5.8 GHz the Mosaico cannot see the camera, and it looked stuck.
    const char *title = counting, *detail = "If it stays here, set the Pocket 3's Wi-Fi Frequency to 2.4 GHz";
    if (gave_up && ui.stay) { title = "Disconnected"; detail = ""; }
    else if (gave_up) { title = "Could not connect"; detail = udp.state == OFT_UDP_FAULT ? udp.detail : wifi.state == OFT_NETWORK_FAULT ? "On the Pocket 3, open Settings, Wireless Connection, Wi-Fi Frequency and choose 2.4 GHz" : ble.detail; }
    else if (choosing) { title = "Choose your Pocket 3"; detail = ""; }
    else if (ble.state == OFT_BLE_SCANNING) { title = "Looking for your Pocket 3"; detail = "Turn it on and keep it near"; }
    else if (ble.state == OFT_BLE_CONFIRM) { title = "Confirm on the Pocket 3"; detail = "Only this first time"; }
    set_text(ui.title, title);
    set_text(ui.detail, detail);
    show_if(ui.retry, gave_up);
    for (int i = 0; i < OFT_BLE_CHOICES; i++) {
        bool there = choosing && i < (int)ble.choice_count;
        show_if(ui.cards[i], there);
        if (!there) continue;
        // The end of its address tells two of them apart.
        snprintf(words, sizeof words, "%.20s  %02X%02X", ble.choices[i].name, ble.choices[i].address[1], ble.choices[i].address[0]);
        set_text(ui.texts[i], words);
    }
}

static void switch_app(void) {
    platform_switch_app(ui.next_app);
    ui.leaving = false;
    apps_say("Not installed");
}

// Tries again by itself: the camera drops the link whenever it sleeps.
static void keep_connected(void) {
    if (ui.leaving) {
        bool off = ble.state == OFT_BLE_OFF || ble.state == OFT_BLE_IDLE || ble.state == OFT_BLE_FAULT;
        if (lv_tick_elaps(ui.left_at) < 1500 && (!off || lv_tick_elaps(ui.left_at) < 400)) return;
        switch_app();
    }
    if (udp.state == OFT_UDP_READY) { ui.tries = 0; ui.ready_at = lv_tick_get(); return; }
    if (run.running && lv_tick_elaps(ui.ready_at) > LOST_MS) oft_udp_stop_interval();
    if (!failed() || ui.stay || (ui.tries >= TRIES && !run.running) || lv_tick_elaps(ui.tried_at) < RETRY_MS) return;
    ui.tried_at = lv_tick_get();
    if (ble.state == OFT_BLE_READY) oft_udp_disconnect();
    else { ui.tries++; oft_ble_rescan(); }
}

// MARK: - Settings

typedef enum { HOLD_MODE, HOLD_TURN, HOLD_CENTER, HOLD_STEER, HOLD_COUNT } hold_t;
static const char *const holds[HOLD_COUNT] = {"Photo or video", "Turn 180°", "Center", "Joystick or tilting"};

int ui_brightness(void) { return ui.brightness; }

static void tap_hold(lv_event_t *e) {
    ui.hold_ai = (intptr_t)lv_event_get_user_data(e);
    remember("hold_ai", ui.hold_ai);
    show(SETTINGS);
}
static void set_steering(bool tilt) {
    if (udp.head_mode == tilt) return;
    let_go();
    oft_udp_head_mode(tilt);
}
static void tap_steer(lv_event_t *e) {
    set_steering((intptr_t)lv_event_get_user_data(e));
    show(ui.under_settings == CONNECT ? SETTINGS : LIVE);
}
static void tap_disconnect(lv_event_t *e) { ui.stay = true; oft_udp_stop_interval(); oft_udp_disconnect(); show(ui.under_settings); }

static void keep_slider(lv_obj_t *slid) {
    if (slid == ui.cards[1]) remember("stick_speed", ui.speed);
    else remember("brightness", ui.brightness);
}
static void drag_setting(lv_event_t *e) {
    lv_obj_t *was = ui.dragged;
    bool speed = lv_event_get_target_obj(e) == ui.cards[1];
    int step = drag(e, 1, speed ? 10 : 20);
    if (step > 0) *(speed ? &ui.speed : &ui.brightness) = step * (speed ? 10 : 5);
    else if (was && !ui.dragged) keep_slider(was);
}

static lv_obj_t *row(int slot, int y, int h, const char *name, const char *more, lv_event_cb_t tapped, intptr_t data) {
    ui.cards[slot] = button(ui.screen, EDGE, y, WIDE, h, h / 2, CARD, tapped, data);
    lv_obj_align(text(ui.cards[slot], &text24, TEXT, name), LV_ALIGN_LEFT_MID, 28, 0);
    lv_obj_align(ui.texts[slot] = text(ui.cards[slot], &text24, DIM, more), LV_ALIGN_RIGHT_MID, -28, 0);
    return ui.cards[slot];
}

static void build_settings(void) {
    header("Settings");
    slider(0, 100, 68, drag_setting);
    slider(1, 175, 68, drag_setting);
    row(2, 250, 68, "Hold AI", holds[ui.hold_ai], tap_open, HOLD_AI);
    row(3, 325, 68, "Steer by", "", tap_open, STEER);
    cell(4, EDGE, 400, 228, 68, "Gimbal", tap_open, GIMBAL);
    cell(5, EDGE + 236, 400, 228, 68, "Disconnect", tap_disconnect, 0);
    build_pill();
}
static void refresh_settings(void) {
    char words[32];
    snprintf(words, sizeof words, "Brightness %d%%", ui.brightness);
    set_text(ui.texts[0], words);
    fill(0, ui.brightness, 5, 100);
    snprintf(words, sizeof words, "Joystick speed %d%%", ui.speed);
    set_text(ui.texts[1], words);
    fill(1, ui.speed, 10, 100);
    set_text(ui.texts[3], udp.head_mode ? "Tilting" : "Joystick");
    for (int i = 4; i < 6; i++) set_enabled(ui.cards[i], udp.state == OFT_UDP_READY);
    refresh_note(news());
}

static void build_gimbal(void) {
    const oft_settings_state_t *s = &set.values;
    ui.offered = 0;
    header("Gimbal");
    for (int i = 0; i < 3; i++) {
        bool lock = s->gimbal_valid && gimbal() != OFT_GIMBAL_FPV && i != OFT_GIMBAL_FPV;
        offer(gimbal_names[i], s->gimbal_valid && gimbal() == i, lock ? OFT_SET_TILT_LOCK : OFT_SET_GIMBAL, i, 0);
        set_enabled(ui.cards[i], lock || !udp.camera.recording);
    }
    for (int i = 0; i < 3; i++) offer(speed_names[i], s->gimbal_speed_valid && s->gimbal_speed == i, OFT_SET_GIMBAL_SPEED, i, 0);
}

static void build_holds(void) {
    header("Hold AI to change");
    for (int i = 0; i < HOLD_COUNT; i++) {
        row(i, 100 + i * 75, 68, holds[i], "", tap_hold, i);
        if (i == ui.hold_ai) set_fill(ui.cards[i], ON);
    }
}

static void build_steer(void) {
    static const char *const names[] = {"Joystick", "Tilting"};
    static const char *const how[] = {"Drag the big circle, and let go to stop.",
                                      "Hold a finger on the big circle, then tilt the remote: the camera follows. Let go to stop."};
    header("Steer by");
    for (int i = 0; i < 2; i++) {
        ui.cards[i] = button(ui.screen, EDGE, 100 + i * 170, WIDE, 162, 40, udp.head_mode == i ? ON : CARD, tap_steer, i);
        lv_obj_set_pos(text(ui.cards[i], &text30, TEXT, names[i]), 28, 18);
        lv_obj_t *label = text(ui.cards[i], &text24, udp.head_mode == i ? TEXT : DIM, how[i]);
        lv_obj_set_width(label, WIDE - 56);
        lv_obj_set_pos(label, 28, 58);
    }
}

void ui_held_ai(void) {
    if (ui.leaving || udp.state != OFT_UDP_READY) return;
    platform_tick();
    lv_display_trigger_activity(NULL);
    bool done = true;
    switch (ui.hold_ai) {
    case HOLD_MODE: if ((done = can_set())) done = oft_udp_setting(OFT_SET_MODE, photo() ? 1 : 5, 0); break;
    case HOLD_TURN: done = oft_udp_action(true); break;
    case HOLD_CENTER: done = oft_udp_action(false); break;
    case HOLD_STEER: set_steering(!udp.head_mode); break;
    }
    say(!done ? "Not available now" : ui.hold_ai == HOLD_MODE ? photo() ? "Video" : "Photo" : ui.hold_ai == HOLD_STEER ? "" : holds[ui.hold_ai]);
}

static page_t base(void) { page_t page = ui.page == APPS ? ui.under_apps : ui.page; return page >= SETTINGS ? ui.under_settings : page; }

void ui_show_settings(void) {
    if (ui.leaving) return;
    platform_tick();
    lv_display_trigger_activity(NULL);
    lv_indev_wait_release(lv_indev_get_next(NULL));
    bool open = ui.page >= SETTINGS && ui.page != APPS;
    page_t under = base();
    ui.under_settings = under;
    show(open ? under : SETTINGS);
}

// MARK: - Apps

static void pick_app(int app) {
    if (ui.leaving) return;
    ui.next_app = app;
    oft_udp_stop_interval();
    bool linked = udp.state != OFT_UDP_OFF || (ble.state != OFT_BLE_OFF && ble.state != OFT_BLE_SCANNING);
    if (!linked) { switch_app(); return; }
    ui.leaving = true;
    ui.left_at = lv_tick_get();
    oft_udp_disconnect();
}
static void build_apps(void) { apps_build(ui.screen, 1, back, pick_app); }

void ui_show_apps(void) {
    if (ui.page == APPS) return;
    platform_tick();
    lv_display_trigger_activity(NULL);
    lv_indev_wait_release(lv_indev_get_next(NULL));
    ui.under_apps = ui.page;
    show(APPS);
}

// MARK: - Pages

static void (*const builders[])(void) = {build_connect, build_live, build_menu, build_choices, build_settings, build_holds, build_steer, build_gimbal, build_apps};
static void (*const refreshers[])(void) = {refresh_connect, refresh_live, refresh_menu, refresh_choices, refresh_settings, NULL, NULL, NULL, NULL};

static void refresh_page(void) { if (refreshers[ui.page]) refreshers[ui.page](); }

static void show(page_t page) {
    let_go();
    if (ui.dragged && ui.page == SETTINGS) keep_slider(ui.dragged);
    ui.dragged = NULL;
    ui.framing = false;
    ui.page = page;
    lv_obj_t *old = ui.screen;
    ui.screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(ui.screen);
    lv_obj_set_style_bg_color(ui.screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ui.screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(ui.screen, on_swipe, LV_EVENT_GESTURE, NULL);
    builders[page]();
    refresh_page();
    lv_screen_load(ui.screen);
    if (old) lv_obj_delete_async(old);
}

void ui_poll(void) {
    oft_udp_snapshot(&udp);
    oft_ble_snapshot(&ble);
    oft_network_snapshot(&wifi);
    oft_udp_settings_snapshot(&set);
    oft_udp_interval(&run);
    oft_video_snapshot(&video);
    keep_connected();
    time_connection();
    bool ready = udp.state == OFT_UDP_READY;
    if (ready != (base() != CONNECT)) {
        lv_display_trigger_activity(NULL);
        page_t page = ready ? LIVE : CONNECT;
        if (ui.page < SETTINGS) show(page);
        else if (ui.page == APPS && ui.under_apps < SETTINGS) ui.under_apps = page;
        else ui.under_settings = page;
    }
    oft_video_visible(ui.page == LIVE);
    refresh_page();
}
static void refresh(lv_timer_t *timer) { ui_poll(); }

void ui_init(void) {
    ui.brightness = recall("brightness", 60);
    ui.speed = recall("stick_speed", SPEED);
    ui.hold_ai = recall("hold_ai", HOLD_MODE);
    if (ui.hold_ai >= HOLD_COUNT) ui.hold_ai = HOLD_MODE;
    show(CONNECT);
    lv_timer_create(refresh, 100, NULL);
}
bool ui_is_connected(void) { return udp.state == OFT_UDP_READY || run.running; }

void ui_set_battery(int percent, bool charging) {
    ui.percent = percent;
    ui.charging = charging;
}
void ui_set_battery_detail(const char *words) { snprintf(ui.detail_words, sizeof ui.detail_words, "%s", words); }
