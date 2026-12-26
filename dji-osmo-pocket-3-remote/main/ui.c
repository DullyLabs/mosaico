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

enum { PICTURE_X = (SIZE - OFT_VIDEO_WIDTH) / 2, PICTURE_Y = 44, STICK = 216, KNOB = 84, SHUTTER = 100,
       NO_ZOOM = 217,                   // the lens position for 1x
       TRIES = 3, RETRY_MS = 2000, SAID_MS = 3000 };
#define ON HEX(0x1D5F8A)
#define RECORD HEX(0xE5342B)

typedef enum { CONNECT, LIVE, MENU, SIZES, RATES, APPS } page_t;

static struct {
    page_t page, under_apps;
    lv_obj_t *screen, *title, *detail, *retry;
    lv_obj_t *battery, *camera, *recording, *picture, *empty, *note, *note_text, *stick, *knob, *hint, *shutter;
    lv_obj_t *cards[9], *texts[9], *fill;
    int codes[9], count;                // what a choice page offers
    int percent, zoom;
    bool charging, zooming, active;
    // Connecting again by itself, unless told to disconnect.
    bool stay, leaving;
    int tries, next_app;
    uint32_t tried_at, left_at, said_at;
    char said[64];
    oft_input_t input;
} ui = {.percent = -1};

static oft_udp_snapshot_t udp;
static oft_ble_snapshot_t ble;
static oft_network_snapshot_t wifi;
static oft_settings_snapshot_t set;
static uint16_t *pixels;
static uint32_t shown;
static lv_image_dsc_t image;

static void show(page_t page);

static void show_if(lv_obj_t *obj, bool wanted) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == wanted) lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !wanted);
}
static bool photo(void) { return udp.camera.mode == OFT_CAPTURE_PHOTO; }
static bool can_set(void) { return udp.camera.valid && !udp.camera.recording && !udp.shutter_busy && !set.busy; }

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
    float yaw = 0, pitch = 0;
    bool down = code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING;
    if (udp.head_mode || (!down && code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST)) return;
    if (code == LV_EVENT_PRESSED) ui.input.gesture++;
    if (down) {
        lv_point_t p;
        lv_area_t a;
        lv_indev_get_point(lv_indev_active(), &p);
        lv_obj_get_coords(ui.stick, &a);
        float reach = (STICK - KNOB) / 2.0f;
        yaw = (p.x - (a.x1 + a.x2) / 2.0f) / reach;
        pitch = ((a.y1 + a.y2) / 2.0f - p.y) / reach;
        float far = sqrtf(yaw * yaw + pitch * pitch);
        if (far > 1) { yaw /= far; pitch /= far; }
        if (far < .12f) yaw = pitch = 0;
    }
    steer(yaw, pitch, down);
    lv_obj_align(ui.knob, LV_ALIGN_CENTER, yaw * (STICK - KNOB) / 2, -pitch * (STICK - KNOB) / 2);
}

// MARK: - Live

static void open_menu(lv_event_t *e) { show(MENU); }
static void tap_shutter(lv_event_t *e) { oft_udp_shutter(esp_timer_get_time()); }

static void build_live(void) {
    ui.battery = text(ui.screen, &text24, DIM, "");
    lv_obj_set_pos(ui.battery, 40, 8);
    ui.camera = text(ui.screen, &text24, DIM, "");
    lv_obj_align(ui.camera, LV_ALIGN_TOP_RIGHT, -40, 8);
    ui.recording = text(ui.screen, &text24, RECORD, "REC");
    lv_obj_align(ui.recording, LV_ALIGN_TOP_MID, 0, 8);
    ui.empty = box(ui.screen, PICTURE_X, PICTURE_Y, OFT_VIDEO_WIDTH, OFT_VIDEO_HEIGHT, 0, CARD);
    lv_obj_center(text(ui.empty, &text24, DIM, ""));
    ui.picture = lv_image_create(ui.screen);
    lv_obj_set_pos(ui.picture, PICTURE_X, PICTURE_Y);
    if (shown) lv_image_set_src(ui.picture, &image);
    ui.note = box(ui.screen, PICTURE_X, PICTURE_Y + OFT_VIDEO_HEIGHT - 38, OFT_VIDEO_WIDTH, 38, 0, lv_color_black());
    lv_obj_set_style_bg_opa(ui.note, LV_OPA_70, 0);
    lv_obj_center(ui.note_text = text(ui.note, &text24, TEXT, ""));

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
}

// What just happened, for a moment, or what is wrong for as long as it is.
static const char *live_note(const oft_video_snapshot_t *video) {
    if (strcmp(ui.said, udp.shutter_detail)) {
        snprintf(ui.said, sizeof ui.said, "%s", udp.shutter_detail);
        ui.said_at = lv_tick_get();
    }
    if (*ui.said && lv_tick_elaps(ui.said_at) < SAID_MS) return ui.said;
    if (udp.head_mode && udp.head_limit_mask) return "As far as it turns";
    if (shown && esp_timer_get_time() - video->last_frame_us > 5000000) return "Old picture";
    return "";
}

static void refresh_live(void) {
    char words[32];
    snprintf(words, sizeof words, ui.percent < 0 ? "" : ui.charging ? "Charging %d%%" : "Remote %d%%", ui.percent);
    set_text(ui.battery, words);
    set_text_color(ui.battery, ui.percent >= 0 && ui.percent <= 15 && !ui.charging ? BAD : DIM);
    int64_t now = esp_timer_get_time();
    int camera = udp.battery_valid && now - udp.battery_updated_us < 5000000 ? udp.battery : ble.battery_valid ? ble.battery : -1;
    snprintf(words, sizeof words, camera < 0 ? "" : "Camera %d%%", camera);
    set_text(ui.camera, words);
    set_text_color(ui.camera, camera >= 0 && camera <= 15 ? BAD : DIM);

    bool fresh = udp.camera.valid && now - udp.camera.updated_us < 2000000, recording = fresh && udp.camera.recording;
    show_if(ui.recording, recording);
    int size = recording ? 40 : 74;
    if (lv_obj_get_width(ui.shutter) != size) {
        lv_obj_set_size(ui.shutter, size, size);
        lv_obj_set_style_radius(ui.shutter, recording ? 8 : 37, 0);
    }
    set_fill(ui.shutter, fresh && photo() ? TEXT : RECORD);
    set_enabled(lv_obj_get_parent(ui.shutter), fresh && !udp.shutter_busy);

    oft_video_snapshot_t video;
    oft_video_snapshot(&video);
    if (video.ready && !pixels) pixels = malloc(OFT_VIDEO_WIDTH * OFT_VIDEO_HEIGHT * 2);
    uint32_t next = pixels ? oft_video_copy(pixels, OFT_VIDEO_WIDTH * OFT_VIDEO_HEIGHT * 2, shown) : 0;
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
    const char *note = live_note(&video);
    set_text(ui.note_text, note);
    show_if(ui.note, *note);

    show_if(ui.knob, !udp.head_mode);
    show_if(ui.hint, udp.head_mode);
    set_text(ui.hint, !udp.head_sensor_calibrated ? "Keep the remote still" : udp.head_tracking ? "Tilt to aim" : "Hold here, then tilt");
    set_fill(ui.stick, udp.head_tracking ? ON : CARD);
    lv_area_t area;
    lv_obj_get_coords(ui.stick, &area);
    touch_tilt_area(&area, udp.head_mode && !udp.action_busy);
}

// MARK: - Menu

static void back(lv_event_t *e) { if (!ui.leaving) show(ui.page == APPS ? ui.under_apps : ui.page == MENU ? LIVE : MENU); }
static void on_swipe(lv_event_t *e) {
    if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_RIGHT || ui.page < MENU) return;
    lv_indev_wait_release(lv_indev_active());
    back(NULL);
}

static void header(const char *title) {
    lv_obj_t *obj = button(ui.screen, 4, 0, 100, 96, 48, lv_color_black(), back, 0);
    lv_obj_t *disc = box(obj, 10, 10, 76, 76, LV_RADIUS_CIRCLE, CARD);
    lv_obj_align(text(disc, &icons40, TEXT, ICON_BACK), LV_ALIGN_CENTER, -2, 0);
    ui.title = text(ui.screen, &text30, TEXT, title);
    lv_obj_set_pos(ui.title, 108, 14);
    ui.detail = text(ui.screen, &text24, DIM, "");
    lv_obj_set_pos(ui.detail, 108, 48);
}

static int widest_zoom(void) {
    int size = photo() ? set.values.photo_valid && set.values.photo_aspect == 1 ? 0x10 : 0 : set.values.resolution;
    return NO_ZOOM * (int)oft_settings_zoom_max(udp.camera.raw_mode, size) / 100;
}

static void tap_mode(lv_event_t *e) { oft_udp_setting(OFT_SET_MODE, (intptr_t)lv_event_get_user_data(e), 0); }
static void tap_open(lv_event_t *e) { show((page_t)(intptr_t)lv_event_get_user_data(e)); }
static void tap_turn(lv_event_t *e) { if (oft_udp_action((intptr_t)lv_event_get_user_data(e))) show(LIVE); }
static void tap_tilt(lv_event_t *e) { oft_udp_head_mode(!udp.head_mode); show(LIVE); }
static void tap_disconnect(lv_event_t *e) { ui.stay = true; oft_udp_disconnect(); }

static void drag_zoom(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) ui.zooming = false;
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    int widest = widest_zoom();
    if (widest <= NO_ZOOM || !set.values.lens_valid) return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int zoom = NO_ZOOM + LV_CLAMP(0, p.x - EDGE - 32, WIDE - 64) * (widest - NO_ZOOM) / (WIDE - 64);
    if (!ui.zooming || abs(zoom - ui.zoom) >= 4) oft_udp_setting(OFT_SET_ZOOM, zoom, 0);
    ui.zoom = zoom;
    ui.zooming = true;
}

static lv_obj_t *cell(int slot, int x, int y, int w, int h, const char *name, lv_event_cb_t tapped, intptr_t data) {
    ui.cards[slot] = button(ui.screen, x, y, w, h, h / 2, CARD, tapped, data);
    lv_obj_center(ui.texts[slot] = text(ui.cards[slot], &text24, TEXT, name));
    return ui.cards[slot];
}

static void build_menu(void) {
    header("Camera");
    cell(0, EDGE, 100, 228, 64, "Video", tap_mode, 1);
    cell(1, 244, 100, 228, 64, "Photo", tap_mode, 5);
    lv_obj_t *track = ui.cards[2] = box(ui.screen, EDGE, 172, WIDE, 64, 32, CARD);
    lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(track, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_opa(track, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(track, on_press, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(track, drag_zoom, LV_EVENT_ALL, NULL);
    ui.fill = box(track, 0, 0, 0, 64, 32, ON);
    lv_obj_center(ui.texts[2] = text(track, &text24, TEXT, ""));
    cell(3, EDGE, 244, 228, 72, "", tap_open, SIZES);
    cell(4, 244, 244, 228, 72, "", tap_open, RATES);
    cell(5, EDGE, 324, 149, 68, "Center", tap_turn, false);
    cell(6, 165, 324, 150, 68, "Turn 180°", tap_turn, true);
    cell(7, 323, 324, 149, 68, "", tap_tilt, 0);
    cell(8, EDGE, 400, WIDE, 68, "Disconnect", tap_disconnect, 0);
}

static const char *shape_name(int aspect) { return aspect == 1 ? "16:9" : "Square"; }
static const char *file_name(int file) { return file == 1 ? "JPEG" : "RAW + JPEG"; }

static void refresh_menu(void) {
    char words[32];
    const oft_settings_state_t *s = &set.values;
    bool can = can_set();
    set_text(ui.detail, set.busy ? "Setting\u2026" : udp.camera.recording ? "Recording" : set.detail);
    for (int i = 0; i < 2; i++) {
        set_fill(ui.cards[i], udp.camera.valid && photo() == i ? ON : CARD);
        set_enabled(ui.cards[i], can);
    }
    int widest = widest_zoom(), zoom = ui.zooming ? ui.zoom : s->lens;
    bool zooms = widest > NO_ZOOM && s->lens_valid;
    snprintf(words, sizeof words, zooms ? "Zoom %d.%dx" : "No zoom", zoom / NO_ZOOM, zoom % NO_ZOOM * 10 / NO_ZOOM);
    set_text(ui.texts[2], words);
    set_enabled(ui.cards[2], zooms);
    lv_obj_set_width(ui.fill, zooms ? 64 + LV_CLAMP(0, zoom - NO_ZOOM, widest - NO_ZOOM) * (WIDE - 64) / (widest - NO_ZOOM) : 0);

    bool sized = photo() ? s->photo_valid : s->video_valid && oft_settings_resolution(s->resolution), rated = photo() ? s->photo_file_valid : s->video_valid;
    set_text(ui.texts[3], !sized ? "Size" : photo() ? shape_name(s->photo_aspect) : oft_settings_resolution(s->resolution));
    snprintf(words, sizeof words, "%u fps", oft_settings_fps(s->fps));
    set_text(ui.texts[4], !rated ? photo() ? "File" : "Speed" : photo() ? file_name(s->photo_file) : words);
    set_enabled(ui.cards[3], can && sized && (photo() || s->pair_count));
    set_enabled(ui.cards[4], can && rated && (photo() || s->pair_count));
    set_enabled(ui.cards[5], !udp.action_busy);
    set_enabled(ui.cards[6], !udp.action_busy);
    set_text(ui.texts[7], udp.head_mode ? "Joystick" : "Tilt");
}

// MARK: - A size, or a speed

static void tap_choice(lv_event_t *e) {
    int code = ui.codes[(intptr_t)lv_event_get_user_data(e)];
    const oft_settings_state_t *s = &set.values;
    if (photo()) {
        if (ui.page == SIZES) oft_udp_setting(OFT_SET_PHOTO_SIZE, s->photo_size, code);
        else oft_udp_setting(OFT_SET_PHOTO_FILE, code, 0);
    } else if (ui.page == RATES) oft_udp_setting(OFT_SET_VIDEO, s->resolution, code);
    else {
        int rate = s->fps;
        for (int i = 6; i && !oft_settings_video_pair(s, code, rate); i--) rate = i;
        oft_udp_setting(OFT_SET_VIDEO, code, rate);
    }
    show(MENU);
}

static void offer(int code, bool now, const char *name) {
    for (int i = 0; i < ui.count; i++) if (ui.codes[i] == code) return;
    if (ui.count == 9) return;
    int i = ui.count++;
    ui.codes[i] = code;
    cell(i, EDGE + i % 3 * 157, TOP + i / 3 * 124, 150, 116, name, tap_choice, i);
    lv_obj_set_style_radius(ui.cards[i], 36, 0);
    if (now) set_fill(ui.cards[i], ON);
}

static void build_choices(void) {
    const oft_settings_state_t *s = &set.values;
    ui.count = 0;
    if (photo()) {
        header(ui.page == SIZES ? "Shape" : "File");
        // 3 is square, in the camera's own numbers.
        if (ui.page == SIZES) for (int i = 1; i <= 3; i += 2) offer(i, s->photo_aspect == i, shape_name(i));
        else for (int i = 1; i <= 2; i++) offer(i, s->photo_file == i, file_name(i));
        return;
    }
    header(ui.page == SIZES ? "Size" : "Speed");
    if (ui.page == SIZES) {
        for (int i = 0; i < s->pair_count; i++) {
            int size = s->pairs[i].resolution;
            if (oft_settings_video_pair(s, size, s->pairs[i].fps)) offer(size, s->resolution == size, oft_settings_resolution(size));
        }
    } else for (int i = 1; i <= 6; i++) {
        char words[16];
        snprintf(words, sizeof words, "%u fps", oft_settings_fps(i));
        if (oft_settings_video_pair(s, s->resolution, i)) offer(i, s->fps == i, words);
    }
}

// MARK: - Connecting

static void tap_camera(lv_event_t *e) { oft_ble_select((intptr_t)lv_event_get_user_data(e)); }
static void tap_retry(lv_event_t *e) {
    ui.stay = false;
    ui.tries = 0;
    ui.tried_at = lv_tick_get() - RETRY_MS;
}

static void build_connect(void) {
    ui.battery = text(ui.screen, &text24, DIM, "");
    lv_obj_set_pos(ui.battery, 40, 8);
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

static void refresh_connect(void) {
    char words[64];
    bool gave_up = failed() && (ui.stay || ui.tries >= TRIES), choosing = ble.state == OFT_BLE_SCANNING && ble.choice_count;
    snprintf(words, sizeof words, ui.percent < 0 ? "" : ui.charging ? "Charging %d%%" : "Remote %d%%", ui.percent);
    set_text(ui.battery, words);
    // Decision: said on every connect, not only after a failure: on 5.8 GHz the Mosaico cannot see the camera, and it looked stuck.
    const char *title = "Connecting\u2026", *detail = "If it stays here, set the Pocket 3's Wi-Fi Frequency to 2.4 GHz";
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

// Tries again by itself: the camera drops the link whenever it sleeps.
static void keep_connected(void) {
    if (ui.leaving) {
        bool off = ble.state == OFT_BLE_OFF || ble.state == OFT_BLE_IDLE || ble.state == OFT_BLE_FAULT;
        if (lv_tick_elaps(ui.left_at) < 1500 && (!off || lv_tick_elaps(ui.left_at) < 400)) return;
        platform_switch_app(ui.next_app);
        ui.leaving = false;
        apps_say("Not installed");
    }
    if (udp.state == OFT_UDP_READY) { ui.tries = 0; return; }
    if (!failed() || ui.stay || ui.tries >= TRIES || lv_tick_elaps(ui.tried_at) < RETRY_MS) return;
    ui.tried_at = lv_tick_get();
    if (ble.state == OFT_BLE_READY) oft_udp_disconnect();
    else { ui.tries++; oft_ble_rescan(); }
}

// MARK: - Apps

static void pick_app(int app) {
    if (ui.leaving) return;
    ui.next_app = app;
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

static void (*const builders[])(void) = {build_connect, build_live, build_menu, build_choices, build_choices, build_apps};
static void (*const refreshers[])(void) = {refresh_connect, refresh_live, refresh_menu};

static void refresh_page(void) { if (ui.page < SIZES) refreshers[ui.page](); }

static void show(page_t page) {
    let_go();
    ui.page = page;
    ui.zooming = false;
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

static void refresh(lv_timer_t *timer) {
    oft_udp_snapshot(&udp);
    oft_ble_snapshot(&ble);
    oft_network_snapshot(&wifi);
    oft_udp_settings_snapshot(&set);
    keep_connected();
    bool ready = udp.state == OFT_UDP_READY, listing = ui.page == APPS;
    if (ready != ((listing ? ui.under_apps : ui.page) != CONNECT)) {
        lv_display_trigger_activity(NULL);
        page_t page = ready ? LIVE : CONNECT;
        if (listing) ui.under_apps = page; else show(page);
    }
    oft_video_visible(ui.page == LIVE);
    refresh_page();
}

void ui_init(void) {
    show(CONNECT);
    lv_timer_create(refresh, 100, NULL);
}
bool ui_is_connected(void) { return udp.state == OFT_UDP_READY; }

void ui_set_battery(int percent, bool charging) {
    ui.percent = percent;
    ui.charging = charging;
}
