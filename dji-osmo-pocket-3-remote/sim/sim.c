// Runs the Pocket 3 screens on a Mac against a pretend camera, driven by lines on stdin: those of ../../common/sim/screen.h, and
//   ble STATE CHOICES | wifi STATE | udp STATE | mode video|photo|slow|timelapse|panorama | slowed (it has shown slow motion before) | speed SIZE RATE (slow motion's, in the camera's numbers) | lapse TENTHS SECONDS | taking 0|1 (a panorama) | portrait 0|1 | square | exposure EV | recording 0|1 | tilt CALIBRATED TRACKING | limit MASK | picture | said WORDS | battery PERCENT CHARGING | drain MILLIAMPS SECONDS | track X Y W H (thousandths) | untrack | mic GAIN | muted | card SECONDS-LEFT | recorded SECONDS | hold | boot | ai (held) | button (AI pressed) | taken N
#include "../../common/platform.h"
#include "../../common/sim/battery.h"
#include "../../common/sim/screen.h"
#include "../main/ui.h"
#include "../main/touch.h"
#include "oft_ble.h"
#include "oft_network.h"
#include "oft_udp.h"
#include "oft_video.h"
#include <stdlib.h>

static oft_udp_snapshot_t udp;
static oft_ble_snapshot_t ble;
static oft_network_snapshot_t wifi;
static oft_settings_snapshot_t set;
static uint32_t pictures;
static int64_t pictured;
static bool steering;
static oft_interval_t interval;

int64_t esp_timer_get_time(void) { return (int64_t)ticks() * 1000 + 1; }
void platform_tick(void) {}
void platform_battery(void) {
    battery_reading_t reading = gauge(1);
    battery_saw(&reading, 65);
    char words[40];
    battery_words(words, sizeof words);
    ui_set_battery(reading.percent, reading.charging);
    ui_set_battery_detail(words);
}
int recall(const char *name, int otherwise) { const char *saved = getenv(name); return saved ? atoi(saved) : otherwise; }
void remember(const char *name, int value) { printf("remember %s %d\n", name, value); }
void platform_switch_app(int app) { printf("switch app %d\n", app); }
void touch_tilt_area(const lv_area_t *area, bool enabled) {}

void oft_udp_snapshot(oft_udp_snapshot_t *out) { *out = udp; }
void oft_udp_settings_snapshot(oft_settings_snapshot_t *out) { *out = set; }
void oft_ble_snapshot(oft_ble_snapshot_t *out) { *out = ble; }
void oft_network_snapshot(oft_network_snapshot_t *out) { *out = wifi; }
void oft_udp_input(const oft_input_t *in) {
    if (in->active || steering) printf("steer %.2f %.2f %s\n", in->yaw, in->pitch, in->active ? "on" : "off");
    steering = in->active;
}
void oft_udp_head_hold(bool held, bool new_press) {}
void oft_udp_head_mode(bool on) { printf("tilt mode %d\n", on); udp.head_mode = on; }
bool oft_udp_action(bool flip) { if (udp.panorama) return false; printf(flip ? "turn 180\n" : "center\n"); return true; }
bool oft_udp_shutter(int64_t at) {
    bool was = interval.running;
    if (oft_interval_press(&interval, at, udp.state == OFT_UDP_READY && udp.camera.mode == OFT_CAPTURE_PHOTO)) printf(was ? "run stops\n" : "run starts\n");
    else printf("shutter\n");
    return true;
}
void oft_udp_interval(oft_interval_t *out) { *out = interval; }
bool oft_udp_set_interval(unsigned every, unsigned total) {
    printf("interval %u %u\n", every, total);
    interval.every_s = every;
    interval.total = total;
    return true;
}
void oft_udp_stop_interval(void) {
    if (interval.running) printf("run stops\n");
    oft_interval_stop(&interval);
}
void oft_udp_disconnect(void) { printf("disconnect\n"); udp.state = OFT_UDP_OFF; ble.state = OFT_BLE_IDLE; }
bool oft_ble_select(unsigned i) { printf("select %u\n", i); return true; }
void oft_ble_rescan(void) { printf("scan\n"); }
void oft_udp_stop_tracking(void) { if (set.values.tracking) printf("stop tracking\n"); set.values.tracking = false; }
bool oft_udp_setting(oft_setting_action_t action, unsigned a, unsigned b) {
    bool ok = oft_settings_can_set(&set.values, udp.camera, action, a, b, esp_timer_get_time());
    printf("set %d %u %u%s\n", action, a, b, ok ? "" : " REFUSED");
    if (ok && action == OFT_SET_ZOOM) set.values.lens = a;
    if (!ok) { strcpy(set.detail, "Not available now"); set.failures++; }
    if (ok) oft_settings_accepted(&set.values, action, a, b, esp_timer_get_time());
    if (ok && action == OFT_SET_VIDEO) { set.values.resolution = a; set.values.fps = b; }
    return ok;
}
void oft_video_visible(bool visible) {}
void oft_video_snapshot(oft_video_snapshot_t *out) { *out = (oft_video_snapshot_t){.ready = pictures, .width = set.values.portrait ? 111 : 352, .height = 198, .last_frame_us = pictured}; }
void oft_video_lock(void) {}
void oft_video_unlock(void) {}
uint32_t oft_video_latest(uint32_t after, const uint16_t **out) {
    static uint16_t buf[OFT_VIDEO_WIDTH * OFT_VIDEO_HEIGHT];
    static bool filled;
    if (pictures == after) return 0;
    if (!filled) {
        filled = true;
        for (int y = 0; y < OFT_VIDEO_HEIGHT; y++) for (int x = 0; x < OFT_VIDEO_WIDTH; x++)
            buf[y * OFT_VIDEO_WIDTH + x] = y < 110 ? (8 + y / 10) << 11 | (30 + y / 5) << 5 | 26 : (6 + (x + y) / 40) << 11 | 22 << 5 | 6;
    }
    *out = buf;
    return pictures;
}

static void before_frame(void) {
    // A camera that keeps reporting.
    udp.camera.updated_us = udp.battery_updated_us = esp_timer_get_time();
}

static void set_mode(const char *name) {
    static const struct { const char *name; oft_capture_mode_t mode; int raw; } modes[] = {
        {"video", OFT_CAPTURE_VIDEO, OFT_MODE_VIDEO}, {"photo", OFT_CAPTURE_PHOTO, OFT_MODE_PHOTO}, {"slow", OFT_CAPTURE_SLOW, OFT_MODE_SLOW},
        {"timelapse", OFT_CAPTURE_LAPSE, OFT_MODE_LAPSE}, {"panorama", OFT_CAPTURE_PANORAMA, OFT_MODE_PANORAMA}};
    for (int i = 0; i < 5; i++) if (!strcmp(name, modes[i].name)) { udp.camera.mode = modes[i].mode; udp.camera.raw_mode = modes[i].raw; }
    udp.camera.valid = true;
}
static void set_speed(int size, int rate) {
    set.values.resolution = size;
    set.values.fps = rate;
    set.values.video_cap_valid = false;
    set.values.slow_seen = true;
    oft_settings_reference_pairs(&set.values, OFT_MODE_SLOW);
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    screen_init();
    udp.battery_valid = udp.head_sensor_calibrated = true;
    udp.battery = 91;
    set_mode("video");
    set.values = (oft_settings_state_t){.resolution = 0x10, .fps = 3, .video_valid = true, .lens_valid = true, .lens = 217,
                                        .photo_valid = true, .photo_aspect = 1, .photo_file_valid = true, .photo_file = 1,
                                        .ev_valid = true, .ev = OFT_EV_ZERO, .color_valid = true, .timer_valid = true, .gimbal_valid = true, .gimbal_speed_valid = true, .gimbal_speed = 1,
                                        .panorama_valid = true, .panorama = OFT_PANORAMA_WIDE, .lapse_valid = true, .lapse_every = 20, .lapse_for = 300};
    oft_settings_reference_pairs(&set.values, 1);
    ui_init();
    ui_set_battery(82, false);
    char line[256], word[16], rest[200];
    while (fgets(line, sizeof line, stdin)) {
        int a = 0, b = 0;
        *rest = 0;
        if (sscanf(line, "%15s %199[^\n]", word, rest) < 1 || *word == '#') continue;
        sscanf(rest, "%d %d", &a, &b);
        if (screen_command(word, a, b, rest) || battery_command(word, a, b)) continue;
        else if (!strcmp(word, "ble")) {
            ble.state = a;
            ble.choice_count = b;
            for (int i = 0; i < b; i++) {
                snprintf(ble.choices[i].name, sizeof ble.choices[i].name, "OsmoPocket3-000%d", i);
                ble.choices[i].address[0] = 0xA0 + i;
            }
        } else if (!strcmp(word, "udp")) { udp.state = a; udp.live_enabled = a == OFT_UDP_READY; strcpy(udp.detail, "UDP receive timeout"); }
        else if (!strcmp(word, "wifi")) wifi.state = a;
        else if (!strcmp(word, "mode")) { set_mode(rest); if (!strcmp(rest, "slow")) set_speed(0x10, 7); }
        else if (!strcmp(word, "speed")) set_speed(a, b);
        else if (!strcmp(word, "taking")) udp.panorama = udp.shutter_busy = a;
        else if (!strcmp(word, "slowed")) set.values.slow_seen = true;
        else if (!strcmp(word, "lapse")) { set.values.lapse_every = a; set.values.lapse_for = b; }
        else if (!strcmp(word, "portrait")) {
            set.values.portrait_valid = true;
            set.values.portrait = a;
            set.values.resolution = a ? 0x6c : 0x10;
            oft_settings_reference_pairs(&set.values, 1);
        } else if (!strcmp(word, "square")) set.values.photo_aspect = 3;
        else if (!strcmp(word, "exposure")) set.values.ev = a;
        else if (!strcmp(word, "track")) {
            int w = 0, h = 0;
            sscanf(rest, "%*d %*d %d %d", &w, &h);
            set.values.tracking = true;
            set.values.box = (oft_box_t){a, b, w, h};
            set.values.box_us = esp_timer_get_time();
        } else if (!strcmp(word, "untrack")) set.values.tracking = false;
        else if (!strcmp(word, "mic")) { set.values.mic_valid = true; set.values.mic = a; }
        else if (!strcmp(word, "muted")) set.values.mic_muted = true;
        else if (!strcmp(word, "card")) { udp.camera.card = true; udp.camera.left_s = a; }
        else if (!strcmp(word, "recorded")) udp.camera.recorded_s = a;
        else if (!strcmp(word, "recording")) udp.camera.recording = a;
        else if (!strcmp(word, "tilt")) { udp.head_sensor_calibrated = a; udp.head_tracking = b; }
        else if (!strcmp(word, "limit")) udp.head_limit_mask = a;
        else if (!strcmp(word, "picture")) { pictures++; pictured = esp_timer_get_time(); }
        else if (!strcmp(word, "said")) { snprintf(udp.shutter_detail, sizeof udp.shutter_detail, "%s", rest); udp.shutter_news++; }
        else if (!strcmp(word, "button")) { oft_udp_shutter(esp_timer_get_time()); run(40); }
        else if (!strcmp(word, "taken")) interval.taken = a;
        else if (!strcmp(word, "hold")) { ui_show_apps(); run(40); }
        else if (!strcmp(word, "boot")) { ui_show_settings(); run(40); }
        else if (!strcmp(word, "ai")) { ui_held_ai(); run(40); }
        else if (!strcmp(word, "battery")) ui_set_battery(a, b);
        else { printf("unknown: %s", line); return 1; }
    }
}
