// The remote's own screens in a web page, against a pretend camera. remote.js turns the exports into buttons, a finger and a clock.
#include "../../common/apps.h"
#include "../../common/platform.h"
#include "../../common/sim/screen.h"
#include "../main/touch.h"
#include "../main/ui.h"
#include "oft_ble.h"
#include "oft_network.h"
#include "oft_udp.h"
#include "oft_video.h"
#include <emscripten.h>
#include <stdlib.h>

EM_JS(void, tell, (const char *what, double a, double b), { Module.heard(UTF8ToString(what), a, b); });

static oft_udp_snapshot_t udp;
static oft_ble_snapshot_t ble;
static oft_network_snapshot_t wifi;
static oft_settings_snapshot_t set;
static oft_interval_t interval;
static oft_button_filter_t ai;
static uint16_t picture[OFT_VIDEO_WIDTH * OFT_VIDEO_HEIGHT];
static uint32_t pictures;
static int64_t pictured, recorded_from, busy_until, mode_at;
static int speed = 30, next_mode;
static bool ai_down;
// Time for the intervalometer alone, so that ten seconds need not take ten.
static double interval_us, interval_rate = 1;

int64_t esp_timer_get_time(void) { return (int64_t)ticks() * 1000 + 1; }
void platform_tick(void) { tell("buzz", 0, 0); }
void platform_battery(void) {}
int recall(const char *name, int otherwise) { return !strcmp(name, "stick_speed") ? speed : otherwise; }
void remember(const char *name, int value) {}
void platform_switch_app(int app) {}
void apps_say(const char *words) {}
void apps_build(lv_obj_t *screen, int current, lv_event_cb_t back, void (*pick)(int app)) {}
void touch_tilt_area(const lv_area_t *area, bool enabled) {}

void oft_udp_snapshot(oft_udp_snapshot_t *out) { *out = udp; }
void oft_udp_settings_snapshot(oft_settings_snapshot_t *out) { *out = set; }
void oft_ble_snapshot(oft_ble_snapshot_t *out) { *out = ble; }
void oft_network_snapshot(oft_network_snapshot_t *out) { *out = wifi; }
void oft_udp_interval(oft_interval_t *out) { *out = interval; }
void oft_udp_disconnect(void) {}
bool oft_ble_select(unsigned i) { return true; }
void oft_ble_rescan(void) {}
void oft_video_visible(bool visible) {}
void oft_video_snapshot(oft_video_snapshot_t *out) { *out = (oft_video_snapshot_t){.ready = pictures, .width = OFT_VIDEO_WIDTH, .height = OFT_VIDEO_HEIGHT, .last_frame_us = pictured}; }
void oft_video_lock(void) {}
void oft_video_unlock(void) {}
uint32_t oft_video_latest(uint32_t after, const uint16_t **out) {
    if (pictures == after) return 0;
    *out = picture;
    return pictures;
}

void oft_udp_input(const oft_input_t *in) { tell("steer", in->active ? in->yaw : 0, in->active ? in->pitch : 0); }
void oft_udp_head_hold(bool held, bool new_press) {}
void oft_udp_head_mode(bool on) { udp.head_mode = on; }
bool oft_udp_action(bool flip) {
    if (udp.panorama) return false;
    tell(flip ? "turn" : "center", 0, 0);
    return true;
}
static void say(const char *words) { snprintf(udp.shutter_detail, sizeof udp.shutter_detail, "%s", words); udp.shutter_news++; }
bool oft_udp_shutter(int64_t at) {
    bool was = interval.running;
    if (oft_interval_press(&interval, interval_us, udp.camera.mode == OFT_CAPTURE_PHOTO)) { tell("run", !was, 0); return true; }
    if (udp.shutter_busy) return false;
    if (udp.camera.mode == OFT_CAPTURE_PHOTO) { say("Photo taken"); tell("photo", 0, 0); }
    else if (udp.camera.mode == OFT_CAPTURE_PANORAMA) { udp.panorama = udp.shutter_busy = true; busy_until = at + 4200000; tell("panorama", 0, 0); }
    else {
        udp.camera.recording = !udp.camera.recording;
        udp.camera.recorded_s = 0;
        recorded_from = at;
        tell("recording", udp.camera.recording, 0);
    }
    return true;
}
bool oft_udp_set_interval(unsigned every, unsigned total) {
    interval.every_s = every;
    interval.total = total;
    return true;
}
void oft_udp_stop_interval(void) { oft_interval_stop(&interval); }
void oft_udp_stop_tracking(void) { if (set.values.tracking) tell("untrack", 0, 0); set.values.tracking = false; }
bool oft_udp_setting(oft_setting_action_t action, unsigned a, unsigned b) {
    if (!oft_settings_can_set(&set.values, udp.camera, action, a, b, esp_timer_get_time())) return false;
    oft_settings_accepted(&set.values, action, a, b, esp_timer_get_time());
    if (action == OFT_SET_ZOOM) { set.values.lens = a; tell("zoom", a / 217., 0); }
    if (action == OFT_SET_EV) tell("exposure", ((int)a - OFT_EV_ZERO) / 3., 0);
    if (action == OFT_SET_VIDEO) { set.values.resolution = a; set.values.fps = b; }
    if (action == OFT_SET_TRACK) tell("track", (a >> 16) / 1000., (a & 0xFFFF) / 1000.);
    if (action == OFT_SET_MODE) { next_mode = a; mode_at = esp_timer_get_time() + 120000; }
    return true;
}

static void set_mode(int raw) {
    static const int kinds[][2] = {{OFT_MODE_VIDEO, OFT_CAPTURE_VIDEO}, {OFT_MODE_PHOTO, OFT_CAPTURE_PHOTO}, {OFT_MODE_SLOW, OFT_CAPTURE_SLOW}, {OFT_MODE_LAPSE, OFT_CAPTURE_LAPSE}, {OFT_MODE_PANORAMA, OFT_CAPTURE_PANORAMA}};
    for (int i = 0; i < 5; i++) if (kinds[i][0] == raw) udp.camera.mode = kinds[i][1];
    udp.camera.raw_mode = raw;
    if (raw == OFT_MODE_SLOW) {
        set.values.resolution = 0x10;
        set.values.fps = 7;
        set.values.video_cap_valid = false;
        oft_settings_reference_pairs(&set.values, OFT_MODE_SLOW);
    } else if (raw == OFT_MODE_VIDEO) {
        set.values.resolution = 0x10;
        set.values.fps = 3;
        oft_settings_reference_pairs(&set.values, OFT_MODE_VIDEO);
    }
    tell("mode", raw, 0);
}

static void before_frame(void) {
    int64_t now = esp_timer_get_time();
    udp.camera.updated_us = udp.battery_updated_us = now;
    if (set.values.tracking) set.values.box_us = now;
    if (mode_at && now >= mode_at) { mode_at = 0; set_mode(next_mode); }
    if (udp.camera.recording) udp.camera.recorded_s = (now - recorded_from) / 1000000;
    if (busy_until && now >= busy_until) { busy_until = 0; udp.panorama = udp.shutter_busy = false; say("Panorama taken"); }
    switch (oft_button_step(&ai, ai_down, now)) {
    case OFT_BUTTON_CLICK: oft_udp_shutter(now); break;
    case OFT_BUTTON_HELD: ui_held_ai(); break;
    default: break;
    }
    // Steps are 2 ms; each photo comes out at once.
    interval_us += 2000 * interval_rate;
    if (oft_interval_step(&interval, interval_us, true, 0)) {
        oft_interval_step(&interval, interval_us, true, 1);
        tell("photo", interval.taken, interval.total);
    }
}

EMSCRIPTEN_KEEPALIVE void start(int raw_mode, int stick_speed) {
    speed = stick_speed;
    screen_init();
    udp.state = OFT_UDP_READY;
    udp.live_enabled = udp.battery_valid = udp.head_sensor_calibrated = true;
    udp.battery = 91;
    udp.camera.valid = udp.camera.card = true;
    udp.camera.left_s = 14216;
    ble.state = OFT_BLE_READY;
    set.values = (oft_settings_state_t){.resolution = 0x10, .fps = 3, .video_valid = true, .lens_valid = true, .lens = 217,
                                        .photo_valid = true, .photo_aspect = 1, .photo_file_valid = true, .photo_file = 1,
                                        .ev_valid = true, .ev = OFT_EV_ZERO, .color_valid = true, .timer_valid = true, .gimbal_valid = true, .gimbal_speed_valid = true, .gimbal_speed = 1,
                                        .panorama_valid = true, .panorama = OFT_PANORAMA_WIDE, .lapse_valid = true, .lapse_every = 20, .lapse_for = 300, .slow_seen = true};
    oft_settings_reference_pairs(&set.values, OFT_MODE_VIDEO);
    set_mode(raw_mode);
    ui_init();
    ui_poll();
    show_battery(82, false, "");
}
EMSCRIPTEN_KEEPALIVE uint16_t *screen(void) { return frame; }
EMSCRIPTEN_KEEPALIVE uint16_t *camera_picture(void) { return picture; }
EMSCRIPTEN_KEEPALIVE void picture_ready(void) { pictures++; pictured = esp_timer_get_time(); }
// Whether anything on the screen changed.
EMSCRIPTEN_KEEPALIVE int advance(int ms) { drawn = 0; run(ms); return drawn > 0; }
EMSCRIPTEN_KEEPALIVE void finger_at(int x, int y, int pressed) { finger = (lv_point_t){x, y}; down = pressed; lv_indev_read(touch); }
EMSCRIPTEN_KEEPALIVE void hold_ai(int pressed) { ai_down = pressed; }
EMSCRIPTEN_KEEPALIVE void press_boot(void) { ui_show_settings(); }
EMSCRIPTEN_KEEPALIVE void interval_speed(double rate) { interval_rate = rate; }
EMSCRIPTEN_KEEPALIVE void tilting(int tracking) { udp.head_tracking = tracking; }
EMSCRIPTEN_KEEPALIVE void tracked(double x, double y, double w, double h) { set.values.tracking = true; set.values.box = (oft_box_t){x * 1000, y * 1000, w * 1000, h * 1000}; }
