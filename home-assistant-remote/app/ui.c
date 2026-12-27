#include "ui.h"
#include "../../common/apps.h"
#include "../../common/platform.h"
#include "../../common/fonts/icons.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef enum { HOME, LIGHTS_PAGE, MAIN_PAGE, SIDE_PAGE, AIRCON, MODE_FAN, TIMER, SETTINGS, WIFI, PASSWORD, APPS } page_t;

static struct {
    page_t page, under_apps;
    lv_obj_t *screen;
    // The header, or the home's top line.
    lv_obj_t *title, *status, *power, *power_icon, *clock, *battery, *settings;
    lv_obj_t *cards[8], *texts[8], *marks[8];
    lv_obj_t *fill, *knob[3], *fans[FANS], *again;
    lv_obj_t *field;
    char network[33];
    int percent;
    char detail[64];
    bool charging, failed, detailed, night;
} ui = {.percent = -1};

static view_t v;
// Decision: a change in Settings lasts until the next 7:00 or 21:00. One that lasts is made here, with thought.
enum { USUAL_DAY = 60, USUAL_EVENING = 25, USUAL_NIGHT = 5 };    // from 7:00, 21:00 and midnight
static const settings_t usual = {.off_seconds = 15, .buzz = true};
settings_t ui_settings = {.off_seconds = 15, .buzz = true};

static void show(page_t page);

// MARK: - Colours and words

static lv_color_t mix(lv_color_t color, lv_color_t with, int percent) { return lv_color_mix(color, with, percent * 255 / 100); }

// Warm orange at 2000 K to near white at 6500 K.
static lv_color_t kelvin_color(int kelvin) {
    int t = LV_CLAMP(0, (kelvin - 2000) * 100 / 4500, 100);
    return lv_color_make(255 - 20 * t / 100, 128 + 115 * t / 100, 38 + 217 * t / 100);
}

static lv_color_t light_color(const light_t *light) {
    if (!light->colored) return kelvin_color(light->kelvin ? light->kelvin : 2700);
    return light->sat < 10 ? HEX(0xFFD60A) : lv_color_hsv_to_rgb(light->hue % 360, light->sat, 100);
}

static const uint32_t mode_colors[] = {0x8E8E93, 0xFF9F0A, 0x3D9BFF, 0x30D158, 0x0A98A8, 0x73A080};
static const char *const mode_names[] = {"Off", "Heat", "Cool", "Auto", "Dry", "Fan"};
static const char *const mode_icons[] = {ICON_POWER, ICON_FLAME, ICON_SNOW, ICON_AUTO, ICON_DROP, ICON_FAN};
static const char *const fan_names[] = {"Auto", "Quiet", "Low", "Mid", "High"};
static const char *const light_names[] = {MAIN_LIGHT_NAME, SIDE_LIGHT_NAME};

static const struct { const char *name, *icon; uint32_t color; } light_presets[] = {
    {"Daylight", ICON_SUN, 0x2E6388}, {"Evening", ICON_SUNSET, 0x8A4A33}, {"Night Light", ICON_MOON, 0x33203A}, {"Red", ICON_RED, 0x5C050A},
};
static const struct { const char *name, *icon; uint32_t color; } ac_presets[] = {
    {"Day", ICON_SUN, 0x6B3F00}, {"Sleep", ICON_MOON, 0x0F3C87}, {"Heat", ICON_FLAME, 0x7A1B18}, {"Fan", ICON_FAN, 0x0F4B35},
};

static int percent_of(const light_t *light) { return (light->bri * 100 + 127) / 255; }

static void light_text(const light_t *light, char *text, int size) {
    if (light->missing) snprintf(text, size, "Unavailable");
    else if (!light->known) snprintf(text, size, "\u2013");
    else if (!light->on) snprintf(text, size, "Off");
    else if (light->bri) snprintf(text, size, "%d%%", percent_of(light));
    else snprintf(text, size, "On");
}

static void clock_text(int64_t at, char *text, int size) {
    time_t local = at + v.home.utc_offset;
    struct tm t;
    gmtime_r(&local, &t);
    snprintf(text, size, "%02d:%02d", t.tm_hour, t.tm_min);
}
static int64_t now(void) { return time(NULL) + v.home.skew; }

// Counts the days from 7:00 to 21:00 and the nights between them: the nights are odd.
static int32_t period(void) {
    int64_t since_seven = now() + v.home.utc_offset - 7 * 3600;
    return since_seven / 86400 * 2 + (since_seven % 86400 >= 14 * 3600);
}
static bool is_night(void) { return period() % 2; }

static bool any_light_on(void) { return v.home.light[MAIN_LIGHT].on || v.home.light[SIDE_LIGHT].on; }

// A problem worth more than the state, or NULL.
static const char *problem(send_status_t status) {
    if (status == NOT_SENT) return "Not sent";
    if (v.link == REFUSED) return "Token refused";
    if (v.link == OFFLINE) return "Offline";
    return NULL;
}

static const char *lights_problem(void) {
    return problem(LV_MAX(v.light_status[MAIN_LIGHT], v.light_status[SIDE_LIGHT]));
}

static bool lights_title(char *text, int size) {
    const light_t *light = v.home.light;
    light_preset_t preset = home_showing(&v.home);
    if (preset != NO_PRESET) snprintf(text, size, "%s", light_presets[preset].name);
    else if (light[MAIN_LIGHT].missing && light[SIDE_LIGHT].missing) snprintf(text, size, "Unavailable");
    else if (!light[MAIN_LIGHT].known) snprintf(text, size, "\u2013");
    else snprintf(text, size, any_light_on() ? "On" : "Off");
    return preset != NO_PRESET;
}

static void lights_detail(char *text, int size) {
    char main[16], side[16];
    light_text(&v.home.light[MAIN_LIGHT], main, sizeof main);
    light_text(&v.home.light[SIDE_LIGHT], side, sizeof side);
    if (v.home.light[MAIN_LIGHT].missing != v.home.light[SIDE_LIGHT].missing) {
        int gone = v.home.light[MAIN_LIGHT].missing ? MAIN_LIGHT : SIDE_LIGHT;
        snprintf(text, size, "%s unavailable", light_names[gone]);
    } else snprintf(text, size, MAIN_LIGHT_NAME " %s \u00B7 " SIDE_LIGHT_NAME " %s", main, side);
}

static void ac_detail(char *text, int size, bool with_state) {
    const ac_t *ac = &v.home.ac;
    char end[8];
    int n = 0;
    text[0] = 0;
    if (ac->missing) n = snprintf(text, size, "Unavailable");
    else if (v.timer_failed) n = snprintf(text, size, "Timer not set");
    else if (v.home.timer_end && ac_is_on(ac)) { clock_text(v.home.timer_end + 30, end, sizeof end); n = snprintf(text, size, "Off at %s", end); }
    else if (with_state) n = snprintf(text, size, "%s", mode_names[ac->mode]);
    if (v.home.room10 && n < size) snprintf(text + n, size - n, "%sRoom %d°", n ? " \u00B7 " : "", (v.home.room10 + 5) / 10);
}

// MARK: - Building blocks

// An icon over a word, centred.
static lv_obj_t *icon_button(int slot, int x, int y, int w, int h, int radius, lv_color_t color, const char *icon, const char *name,
                             lv_event_cb_t tapped) {
    lv_obj_t *obj = button(ui.screen, x, y, w, h, radius, color, tapped, slot);
    lv_obj_set_style_border_color(obj, TEXT, 0);
    ui.marks[slot] = text(obj, &icons40, TEXT, icon);
    ui.texts[slot] = text(obj, &text24, TEXT, name);
    lv_obj_align(ui.marks[slot], LV_ALIGN_CENTER, 0, -16);
    lv_obj_align(ui.texts[slot], LV_ALIGN_CENTER, 0, 24);
    return ui.cards[slot] = obj;
}

static void open_page(lv_event_t *e) { show((page_t)(intptr_t)lv_event_get_user_data(e)); }

// A word and a value that opens another page.
static void link_button(int slot, int x, int y, int w, int h, const char *name, page_t page) {
    lv_obj_t *obj = button(ui.screen, x, y, w, h, h / 2, CARD, open_page, page);
    lv_obj_align(text(obj, &text24, TEXT, name), LV_ALIGN_LEFT_MID, 28, -15);
    ui.texts[slot] = text(obj, &text24, DIM, "");
    lv_obj_align(ui.texts[slot], LV_ALIGN_LEFT_MID, 28, 15);
    lv_obj_align(text(obj, &icons40, DIM, ICON_NEXT), LV_ALIGN_RIGHT_MID, -12, 0);
    ui.cards[slot] = obj;
}

static const page_t parents[] = {HOME, HOME, LIGHTS_PAGE, LIGHTS_PAGE, HOME, AIRCON, AIRCON, HOME, HOME, WIFI};
static void go_back(lv_event_t *e) {
    if (ui.page == APPS && ui.under_apps != WIFI) return show(ui.under_apps);
    if (ui.page == APPS || ui.page == PASSWORD) return ui_show_wifi();
    if (ui.page == WIFI) platform_wifi_resume();
    show(parents[ui.page]);
}

static void on_swipe(lv_event_t *e) {
    if (lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_RIGHT || ui.page == HOME) return;
    lv_indev_wait_release(lv_indev_active());
    go_back(NULL);
}

static void set_power(lv_obj_t *power, lv_obj_t *icon, bool on, lv_color_t tint) {
    set_fill(power, on ? tint : HEX(0x323236));
    set_text_color(icon, on && lv_color_luminance(tint) > 90 ? HEX(0x101010) : TEXT);
}

static lv_obj_t *power_button(lv_obj_t *parent, int size, lv_event_cb_t tapped, lv_obj_t **icon) {
    lv_obj_t *power = button(parent, 0, 0, size, size, LV_RADIUS_CIRCLE, HEX(0x323236), tapped, 0);
    *icon = text(power, size > 90 ? &icons56 : &icons40, TEXT, ICON_POWER);
    lv_obj_center(*icon);
    return power;
}

static void header(const char *title, lv_event_cb_t power) {
    lv_obj_t *back = button(ui.screen, 4, 0, 100, 96, 48, lv_color_black(), go_back, 0);
    lv_obj_t *disc = box(back, 10, 10, 76, 76, LV_RADIUS_CIRCLE, CARD);
    lv_obj_align(text(disc, &icons40, TEXT, ICON_BACK), LV_ALIGN_CENTER, -2, 0);
    int width = power ? 268 : 350;
    ui.title = text(ui.screen, &text30, TEXT, title);
    lv_obj_set_pos(ui.title, 108, 14);
    ui.status = text(ui.screen, &text24, DIM, "");
    lv_obj_set_pos(ui.status, 108, 48);
    lv_obj_t *labels[] = {ui.title, ui.status};
    for (int i = 0; i < 2; i++) {
        lv_label_set_long_mode(labels[i], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(labels[i], width, i ? 30 : 38);
    }
    if (!power) return;
    ui.power = power_button(ui.screen, 80, power, &ui.power_icon);
    lv_obj_set_pos(ui.power, SIZE - 80 - 14, 8);
}

static void set_status(const char *problem, const char *words) {
    set_text(ui.status, problem ? problem : words);
    set_text_color(ui.status, problem ? BAD : DIM);
}

// MARK: - Home

static void tap_lights_power(lv_event_t *e) { home_lights_power(!any_light_on()); }
static void tap_ac_power(lv_event_t *e) { home_ac_power(!ac_is_on(&v.home.ac)); }

// Decision: from 9 pm to 7 am the lights offer Night Light and Red, as on the watch: a bright one hit by mistake hurts at night.
static light_preset_t light_choice(int i) { return (ui.night ? NIGHT_LIGHT : DAYLIGHT) + i; }
static ac_preset_t ac_choice(int i) { return i ? AC_HEATING : ui.night ? AC_SLEEP : AC_DAY; }
static void tap_choice(lv_event_t *e) {
    int i = (intptr_t)lv_event_get_user_data(e);
    if (i < 2) home_lights_preset(light_choice(i)); else home_ac_preset(ac_choice(i - 2));
}

static void home_card(int slot, int y, page_t page, const char *name, lv_event_cb_t power) {
    lv_obj_t *card = ui.cards[slot] = button(ui.screen, EDGE, y, WIDE, 210, 52, CARD, open_page, page);
    lv_obj_set_pos(text(card, &text24, DIM, name), 32, 14);
    ui.texts[slot] = text(card, &text44, TEXT, "");
    lv_obj_set_pos(ui.texts[slot], 32, 38);
    ui.texts[slot + 2] = text(card, &text24, DIM, "");
    lv_obj_set_pos(ui.texts[slot + 2], 32, 90);
    lv_obj_align(ui.marks[slot] = power_button(card, 100, power, &ui.marks[slot + 2]), LV_ALIGN_TOP_RIGHT, -20, 16);
    for (int i = slot * 2; i < slot * 2 + 2; i++) {
        lv_obj_t *choice = ui.cards[4 + i] = button(card, 10 + i % 2 * 226, 128, 218, 72, 36, CARD, tap_choice, i);
        lv_obj_set_style_border_color(choice, TEXT, 0);
        lv_obj_set_style_pad_all(choice, 4, 0);
        ui.marks[4 + i] = text(choice, &icons40, TEXT, "");
        ui.texts[4 + i] = text(choice, &text24, TEXT, "");
        lv_obj_align(ui.marks[4 + i], LV_ALIGN_LEFT_MID, 16, 0);
        lv_obj_align(ui.texts[4 + i], LV_ALIGN_LEFT_MID, 66, 0);
    }
}

static void refresh_choices(void) {
    ui.night = !v.home.utc_offset || is_night();
    light_preset_t showing = home_showing(&v.home);
    for (int i = 0; i < 4; i++) {
        int light = light_choice(i % 2), ac = ac_choice(i % 2);
        set_text(ui.marks[4 + i], i < 2 ? light_presets[light].icon : ac_presets[ac].icon);
        set_text(ui.texts[4 + i], i < 2 ? light_presets[light].name : ac_presets[ac].name);
        set_fill(ui.cards[4 + i], HEX(i < 2 ? light_presets[light].color : ac_presets[ac].color));
        set_ring(ui.cards[4 + i], i < 2 && light == (int)showing);
    }
}

static void tap_clock(lv_event_t *e) { if (v.link == OFFLINE) ui_show_wifi(); }
static void tap_battery(lv_event_t *e) { ui.detailed = !ui.detailed; if (ui.detailed) platform_battery(); ui_refresh(); }

static void build_home(void) {
    button(ui.screen, 0, 0, 186, 46, 0, lv_color_black(), tap_clock, 0);
    button(ui.screen, 294, 0, 186, 46, 0, lv_color_black(), tap_battery, 0);
    ui.settings = button(ui.screen, 186, 0, 108, 46, 0, lv_color_black(), open_page, SETTINGS);
    lv_obj_align(text(ui.settings, &text24, DIM, "Settings"), LV_ALIGN_TOP_MID, 0, 10);
    ui.clock = text(ui.screen, &text24, DIM, "");
    lv_obj_set_pos(ui.clock, 40, 10);
    ui.battery = text(ui.screen, &text24, DIM, "");
    lv_obj_align(ui.battery, LV_ALIGN_TOP_RIGHT, -40, 10);
    home_card(0, 46, LIGHTS_PAGE, "Lights", tap_lights_power);
    home_card(1, 264, AIRCON, "Aircon", tap_ac_power);
}

static void refresh_home(void) {
    char words[64];
    // Offline, the clock makes way for the door to the Wi-Fi list.
    if (v.home.utc_offset) clock_text(now(), words, sizeof words); else *words = 0;
    set_text(ui.clock, v.link == OFFLINE ? "Set up Wi-Fi" : words);
    set_text_color(ui.clock, v.link == OFFLINE ? TEXT : DIM);
    lv_obj_set_flag(ui.settings, LV_OBJ_FLAG_HIDDEN, ui.detailed);
    if (ui.detailed) snprintf(words, sizeof words, "%s", ui.detail);
    else snprintf(words, sizeof words, ui.percent < 0 ? "" : ui.charging ? "Charging %d%%" : "%d%%", ui.percent);
    set_text(ui.battery, words);
    set_text_color(ui.battery, ui.percent >= 0 && ui.percent <= 15 && !ui.charging ? BAD : DIM);

    refresh_choices();
    const light_t *light = v.home.light;
    bool on = any_light_on();
    lv_color_t tint = light_color(&light[light[MAIN_LIGHT].on ? MAIN_LIGHT : SIDE_LIGHT]);
    lights_title(words, sizeof words);
    set_text(ui.texts[0], words);
    lights_detail(words, sizeof words);
    const char *bad = lights_problem();
    set_text(ui.texts[2], bad ? bad : words);
    set_text_color(ui.texts[2], bad ? BAD : DIM);
    set_fill(ui.cards[0], on ? mix(tint, CARD, 18) : CARD);
    set_power(ui.marks[0], ui.marks[2], on, tint);

    const ac_t *ac = &v.home.ac;
    tint = HEX(mode_colors[ac->mode]);
    on = ac_is_on(ac);
    if (!ac->known || ac->missing) snprintf(words, sizeof words, ac->missing ? "Unavailable" : "\u2013");
    else if (on && ac_uses_temp(ac)) snprintf(words, sizeof words, "%s %d°", mode_names[ac->mode], ac->temp);
    else snprintf(words, sizeof words, "%s", mode_names[ac->mode]);
    set_text(ui.texts[1], words);
    ac_detail(words, sizeof words, false);
    bad = problem(v.ac_status);
    set_text(ui.texts[3], bad ? bad : words);
    set_text_color(ui.texts[3], bad || v.timer_failed ? BAD : DIM);
    set_fill(ui.cards[1], on ? mix(tint, CARD, 18) : CARD);
    set_power(ui.marks[1], ui.marks[3], on, tint);
}

// MARK: - Lights

static void tap_light_preset(lv_event_t *e) { home_lights_preset((light_preset_t)(intptr_t)lv_event_get_user_data(e)); }

static void build_lights(void) {
    header("Lights", tap_lights_power);
    for (int i = 0; i < LIGHT_PRESETS; i++)
        icon_button(i, EDGE + i % 2 * 236, TOP + i / 2 * 140, 228, 132, 36, HEX(light_presets[i].color), light_presets[i].icon, light_presets[i].name, tap_light_preset);
    link_button(4, EDGE, 380, 228, 92, MAIN_LIGHT_NAME, MAIN_PAGE);
    link_button(5, 244, 380, 228, 92, SIDE_LIGHT_NAME, SIDE_PAGE);
}

static void refresh_lights(void) {
    char words[64];
    light_preset_t preset = home_showing(&v.home);
    lights_title(words, sizeof words);
    set_status(lights_problem(), words);
    set_power(ui.power, ui.power_icon, any_light_on(), light_color(&v.home.light[v.home.light[MAIN_LIGHT].on ? MAIN_LIGHT : SIDE_LIGHT]));
    for (int i = 0; i < LIGHT_PRESETS; i++) set_ring(ui.cards[i], i == preset);
    for (int i = 0; i < LIGHTS; i++) {
        light_text(&v.home.light[i], words, sizeof words);
        set_text(ui.texts[4 + i], words);
    }
}

// MARK: - One light

enum { TRACK_H = 76, KNOB = 22 };
static int light_shown(void) { return ui.page == MAIN_PAGE ? MAIN_LIGHT : SIDE_LIGHT; }
static void tap_light_power(lv_event_t *e) { home_light_power(light_shown(), !v.home.light[light_shown()].on); }

static void place_knob(int i, int permille) {
    bool hide = permille < 0;
    if (lv_obj_has_flag(ui.knob[i], LV_OBJ_FLAG_HIDDEN) != hide) lv_obj_set_flag(ui.knob[i], LV_OBJ_FLAG_HIDDEN, hide);
    if (hide) return;
    int x = 10 + permille * (WIDE - KNOB - 20) / 1000;
    if (lv_obj_get_style_x(ui.knob[i], 0) != x) lv_obj_set_x(ui.knob[i], x);
}

static int finger_permille(void) {
    lv_point_t point;
    lv_indev_get_point(lv_indev_active(), &point);
    return LV_CLAMP(0, (point.x - EDGE - 10 - KNOB / 2) * 1000 / (WIDE - KNOB - 20), 1000);
}

static void drag_light(lv_event_t *e) {
    int i = (intptr_t)lv_event_get_user_data(e), light = light_shown(), at = finger_permille();
    const light_t *shown = &v.home.light[light];
    // In steps the hand can feel, so a drag sends few requests.
    if (i == 0) {
        int bri = LV_MAX(3, (at + 10) / 20 * 20 * 255 / 1000);
        if (!shown->on || shown->bri != bri) home_light_bri(light, bri);
    } else if (i == 1) {
        int kelvin = (MIN_KELVIN + at * (MAX_KELVIN - MIN_KELVIN) / 1000 + 50) / 100 * 100;
        kelvin = LV_CLAMP(MIN_KELVIN, kelvin, MAX_KELVIN);
        if (!shown->on || shown->colored || shown->kelvin != kelvin) home_light_kelvin(light, kelvin);
    } else {
        int hue = at * 360 / 1000 / 5 * 5;
        if (!shown->on || !shown->colored || shown->hue != hue || shown->sat != 100) home_light_hue(light, hue);
    }
    ui_refresh();
}

static void track(int i, const char *name, const lv_grad_dsc_t *gradient, lv_event_cb_t dragged) {
    int y = TOP + i * 125;
    lv_obj_set_pos(text(ui.screen, &text24, DIM, name), 28, y);
    ui.texts[i] = text(ui.screen, &text24, TEXT, "");
    lv_obj_align(ui.texts[i], LV_ALIGN_TOP_RIGHT, -28, y);
    lv_obj_t *track = box(ui.screen, EDGE, y + 34, WIDE, TRACK_H, TRACK_H / 2, CARD);
    if (gradient) lv_obj_set_style_bg_grad(track, gradient, 0);
    else ui.fill = box(track, 0, 0, 0, TRACK_H, TRACK_H / 2, CARD);
    lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
    // A drag here is never a swipe back.
    lv_obj_remove_flag(track, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(track, on_press, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(track, dragged, LV_EVENT_PRESSING, (void *)(intptr_t)i);
    if (!gradient) return;
    ui.knob[i] = box(track, 0, 10, KNOB, TRACK_H - 20, KNOB / 2, lv_color_white());
    lv_obj_set_style_border_color(ui.knob[i], lv_color_black(), 0);
    lv_obj_set_style_border_width(ui.knob[i], 3, 0);
}

static lv_grad_dsc_t gradients[2];
static bool grads_ready;

static void set_gradient(lv_grad_dsc_t *gradient, const lv_color_t *colors, int count) {
    *gradient = (lv_grad_dsc_t){0};
    gradient->dir = LV_GRAD_DIR_HOR;
    gradient->stops_count = count;
    for (int i = 0; i < count; i++) gradient->stops[i] = (lv_grad_stop_t){.color = colors[i], .opa = LV_OPA_COVER, .frac = 255 * i / (count - 1)};
}

static void build_light(void) {
    header(light_names[light_shown()], tap_light_power);
    if (!grads_ready) {
        grads_ready = true;
        // Dimmed: full colours would light a third of the panel.
        set_gradient(&gradients[0], (lv_color_t[]){mix(kelvin_color(2000), lv_color_black(), 60), mix(kelvin_color(4000), lv_color_black(), 60),
                                                   mix(kelvin_color(6500), lv_color_black(), 60)}, 3);
        lv_color_t hues[7];
        for (int i = 0; i < 7; i++) hues[i] = lv_color_hsv_to_rgb(i * 60 % 360, 90, 62);
        set_gradient(&gradients[1], hues, 7);
    }
    static const char *const names[] = {"Brightness", "Warmth", "Colour"};
    for (int i = 0; i < 3; i++) track(i, names[i], i ? &gradients[i - 1] : NULL, drag_light);
}

static void refresh_light(void) {
    const light_t *light = &v.home.light[light_shown()];
    char words[24];
    light_text(light, words, sizeof words);
    set_status(problem(v.light_status[light_shown()]), words);
    set_power(ui.power, ui.power_icon, light->on, light_color(light));
    set_text(ui.texts[0], light->on && light->bri ? words : "");
    set_width(ui.fill, light->on && light->bri ? TRACK_H + light->bri * (WIDE - TRACK_H) / 255 : 0);
    set_fill(ui.fill, mix(light_color(light), CARD, 45));
    bool white = light->on && !light->colored && light->kelvin;
    snprintf(words, sizeof words, white ? "%dK" : "", light->kelvin);
    set_text(ui.texts[1], words);
    place_knob(1, white ? LV_CLAMP(0, (light->kelvin - MIN_KELVIN) * 1000 / (MAX_KELVIN - MIN_KELVIN), 1000) : -1);
    place_knob(2, light->on && light->colored && light->sat >= 10 ? light->hue * 1000 / 360 : -1);
}

// MARK: - Aircon

static void tap_step(lv_event_t *e) { home_ac_temp((int)(intptr_t)lv_event_get_user_data(e)); ui_refresh(); }
static void tap_ac_preset(lv_event_t *e) { home_ac_preset((ac_preset_t)(intptr_t)lv_event_get_user_data(e)); }

static lv_obj_t *step_button(int x, const char *icon, int steps) {
    lv_obj_t *obj = button(ui.screen, x, 118, 112, 112, LV_RADIUS_CIRCLE, CARD, NULL, 0);
    lv_obj_add_event_cb(obj, tap_step, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)steps);
    lv_obj_add_event_cb(obj, tap_step, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)steps);
    lv_obj_add_event_cb(obj, tap_step, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)steps);
    lv_obj_center(text(obj, &icons56, TEXT, icon));
    return obj;
}

static void build_aircon(void) {
    header("Aircon", tap_ac_power);
    ui.cards[7] = step_button(20, ICON_MINUS, -1);
    ui.cards[6] = step_button(SIZE - 132, ICON_ADD, 1);
    ui.texts[6] = text(ui.screen, &digits108, TEXT, "");
    // The degree sign hangs, so the digits are what is centred.
    lv_obj_align(ui.texts[6], LV_ALIGN_TOP_MID, 12, 122);
    ui.texts[7] = text(ui.screen, &text44, TEXT, "");
    lv_obj_align(ui.texts[7], LV_ALIGN_TOP_MID, 0, 150);
    for (int i = 0; i < AC_PRESETS; i++)
        icon_button(i, EDGE + i * 118, 258, 110, 110, 34, HEX(ac_presets[i].color), ac_presets[i].icon, ac_presets[i].name, tap_ac_preset);
    link_button(4, EDGE, 380, 228, 92, "Mode & Fan", MODE_FAN);
    link_button(5, 244, 380, 228, 92, "Off Timer", TIMER);
}

static void refresh_aircon(void) {
    const ac_t *ac = &v.home.ac;
    char words[64], end[8];
    bool on = ac_is_on(ac), has_temp = ac->known && ac_uses_temp(ac);
    ac_detail(words, sizeof words, true);
    set_status(problem(v.ac_status), words);
    set_power(ui.power, ui.power_icon, on, HEX(mode_colors[ac->mode]));
    snprintf(words, sizeof words, ac->known ? "%d°" : "\u2013", ac->temp);
    set_text(ui.texts[6], has_temp || !ac->known ? words : "");
    set_text(ui.texts[7], has_temp || !ac->known ? "" : mode_names[ac->mode]);
    set_text_color(ui.texts[6], on ? TEXT : DIM);
    set_enabled(ui.cards[7], has_temp && ac->temp > MIN_TEMP);
    set_enabled(ui.cards[6], has_temp && ac->temp < MAX_TEMP);
    snprintf(words, sizeof words, "%s \u00B7 %s", mode_names[ac->mode], fan_names[ac->fan]);
    set_text(ui.texts[4], on && ac->mode == AC_DRY ? "Dry" : on ? words : "Off");
    bool runs = v.home.timer_end && on;
    if (runs) clock_text(v.home.timer_end + 30, end, sizeof end);
    set_text(ui.texts[5], runs ? end : "Off");
    set_enabled(ui.cards[5], on);
}

// MARK: - Mode & Fan

static const ac_mode_t mode_order[] = {AC_HEAT, AC_COOL, AC_AUTO, AC_DRY};
static void tap_mode(lv_event_t *e) { home_ac_mode(mode_order[(intptr_t)lv_event_get_user_data(e)]); }
static void tap_fan(lv_event_t *e) { home_ac_fan((ac_fan_t)(intptr_t)lv_event_get_user_data(e)); }
static void tap_again(lv_event_t *e) { home_ac_resend(); }

static void build_mode_fan(void) {
    header("Mode & Fan", tap_ac_power);
    for (int i = 0; i < 4; i++) icon_button(i, EDGE + i * 118, TOP, 110, 116, 34, CARD, mode_icons[mode_order[i]], mode_names[mode_order[i]], tap_mode);
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Fan"), 28, 228);
    for (int i = 0; i < FANS; i++) {
        lv_obj_t *obj = ui.fans[i] = button(ui.screen, EDGE + i * 94, 262, 88, 88, 30, CARD, tap_fan, i);
        lv_obj_center(text(obj, &text24, TEXT, fan_names[i]));
    }
    ui.again = button(ui.screen, EDGE, 380, WIDE, 92, 46, CARD, tap_again, 0);
    lv_obj_center(text(ui.again, &text30, TEXT, "Send Again"));
}

static void refresh_mode_fan(void) {
    const ac_t *ac = &v.home.ac;
    bool on = ac_is_on(ac);
    lv_color_t tint = mix(HEX(mode_colors[ac->mode]), lv_color_black(), on ? 62 : 40);
    char words[64];
    ac_detail(words, sizeof words, true);
    set_status(problem(v.ac_status), words);
    set_power(ui.power, ui.power_icon, on, HEX(mode_colors[ac->mode]));
    for (int i = 0; i < 4; i++) set_fill(ui.cards[i], ac->mode == mode_order[i] ? tint : CARD);
    for (int i = 0; i < FANS; i++) {
        set_fill(ui.fans[i], ac->fan == i && ac->mode != AC_DRY ? tint : CARD);
        set_enabled(ui.fans[i], ac->mode != AC_DRY);
    }
    set_fill(ui.again, v.ac_status == NOT_SENT ? mix(BAD, lv_color_black(), 60) : CARD);
}

// MARK: - Off timer

static const struct { const char *name; int minutes; } timers[] = {{"30 min", 30}, {"1 hour", 60}, {"2 hours", 120}, {"4 hours", 240}, {"6 hours", 360}, {"8 hours", 480}};
static void tap_timer(lv_event_t *e) {
    int minutes = (intptr_t)lv_event_get_user_data(e);
    home_timer(minutes * 60);
    show(AIRCON);
}

static void build_timer(void) {
    header("Off Timer", NULL);
    for (int i = 0; i < 6; i++) {
        lv_obj_t *obj = button(ui.screen, EDGE + i % 3 * 157, TOP + i / 3 * 140, 150, 132, 36, CARD, tap_timer, timers[i].minutes);
        lv_obj_align(text(obj, &text30, TEXT, timers[i].name), LV_ALIGN_CENTER, 0, -18);
        ui.texts[i] = text(obj, &text24, DIM, "");
        lv_obj_align(ui.texts[i], LV_ALIGN_CENTER, 0, 22);
    }
    ui.cards[0] = button(ui.screen, EDGE, 380, WIDE, 92, 46, CARD, tap_timer, 0);
    lv_obj_center(text(ui.cards[0], &text30, BAD, "Cancel Timer"));
}

static void refresh_timer(void) {
    char words[24], end[8];
    for (int i = 0; i < 6; i++) { clock_text(now() + timers[i].minutes * 60, words, sizeof words); set_text(ui.texts[i], words); }
    if (v.home.timer_end) clock_text(v.home.timer_end + 30, end, sizeof end);
    snprintf(words, sizeof words, v.home.timer_end ? "Off at %s" : "Not set", end);
    set_status(problem(SENT), words);
    lv_obj_set_flag(ui.cards[0], LV_OBJ_FLAG_HIDDEN, !v.home.timer_end);
}

// MARK: - Settings

enum { MIN_DAY = 5, MIN_NIGHT = 1 };    // still readable
static const struct { const char *name; int seconds; } off_times[] = {{"15 s", 15}, {"30 s", 30}, {"1 min", 60}, {"2 min", 120}};

// Decision: dim by the clock, not by whether the lights are off, which is often so in a sunny room.
// Just switched on, it can't know the time until Home Assistant tells it, so it stays dim, but not to set up Wi-Fi.
static int usual_brightness(void) {
    if (!v.home.utc_offset) return ui_is_setting_up() ? USUAL_DAY : USUAL_NIGHT;
    int hour = (now() + v.home.utc_offset) / 3600 % 24;
    return hour < 7 ? USUAL_NIGHT : hour < 21 ? USUAL_DAY : USUAL_EVENING;
}
int ui_brightness(void) { return ui_settings.brightness ? ui_settings.brightness : usual_brightness(); }

static void drag_brightness(lv_event_t *e) {
    int percent = LV_MAX(usual_brightness() == USUAL_DAY ? MIN_DAY : MIN_NIGHT, (finger_permille() + 25) / 50 * 5);
    if (percent == ui_brightness()) return;
    ui_settings.brightness = percent;
    ui_refresh();
}
static void tap_off_time(lv_event_t *e) {
    ui_settings.off_seconds = (intptr_t)lv_event_get_user_data(e);
    ui_refresh();
}
static void tap_buzz(lv_event_t *e) {
    ui_settings.buzz = !ui_settings.buzz;
    platform_tick();
    ui_refresh();
}

static void build_settings(void) {
    header("Settings", NULL);
    track(0, "Brightness", NULL, drag_brightness);
    set_fill(ui.fill, HEX(0x6A6A72));
    lv_obj_set_pos(text(ui.screen, &text24, DIM, "Screen off after"), 28, 228);
    for (int i = 0; i < 4; i++) {
        ui.cards[i] = button(ui.screen, EDGE + i * 118, 262, 110, 88, 34, CARD, tap_off_time, off_times[i].seconds);
        lv_obj_center(text(ui.cards[i], &text24, TEXT, off_times[i].name));
    }
    ui.cards[4] = button(ui.screen, EDGE, 380, WIDE, 92, 46, CARD, tap_buzz, 0);
    lv_obj_align(text(ui.cards[4], &text30, TEXT, "Vibration"), LV_ALIGN_LEFT_MID, 32, 0);
    ui.texts[4] = text(ui.cards[4], &text30, DIM, "");
    lv_obj_align(ui.texts[4], LV_ALIGN_RIGHT_MID, -32, 0);
}

static void refresh_settings(void) {
    char words[16];
    snprintf(words, sizeof words, "%d%%", ui_brightness());
    set_text(ui.texts[0], words);
    set_status(NULL, !v.home.utc_offset ? "" : is_night() ? "Back to normal at 07:00" : "Back to normal at 21:00");
    set_width(ui.fill, TRACK_H + ui_brightness() * (WIDE - TRACK_H) / 100);
    for (int i = 0; i < 4; i++) set_fill(ui.cards[i], ui_settings.off_seconds == off_times[i].seconds ? HEX(0x55555C) : CARD);
    set_text(ui.texts[4], ui_settings.buzz ? "On" : "Off");
}

// MARK: - Wi-Fi

static void tap_network(lv_event_t *e) {
    snprintf(ui.network, sizeof ui.network, "%s", lv_label_get_text(lv_obj_get_child(lv_event_get_target_obj(e), 0)));
    ui.failed = false;
    show(PASSWORD);
}
static void tap_scan(lv_event_t *e) { set_text(ui.status, "Looking\u2026"); platform_wifi_scan(); }

static void build_wifi(void) {
    header("Wi-Fi", NULL);
    set_text(ui.status, "Looking\u2026");
    lv_obj_t *again = button(ui.screen, SIZE - 94, 8, 80, 80, LV_RADIUS_CIRCLE, CARD, tap_scan, 0);
    lv_obj_center(text(again, &icons40, TEXT, ICON_AGAIN));
    ui.field = box(ui.screen, EDGE, TOP, WIDE, SIZE - TOP - EDGE, 40, lv_color_black());
    lv_obj_add_flag(ui.field, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(ui.field, LV_DIR_VER);
}

static void join(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CANCEL) return go_back(NULL);
    ui.failed = false;
    set_status(NULL, "Joining\u2026");
    platform_wifi_join(ui.network, lv_textarea_get_text(ui.field));
}

#define BOTTOM(other) other, " ", LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK, ""
static const char *const lower_keys[] = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n", "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
                                         "ABC", "z", "x", "c", "v", "b", "n", "m", ".", "\n", BOTTOM("1#")};
static const char *const upper_keys[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n", "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
                                         "abc", "Z", "X", "C", "V", "B", "N", "M", ".", "\n", BOTTOM("1#")};
static const char *const symbol_keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n", "-", "_", ".", ",", ":", ";", "/", "\\", "|", "~", "\n",
                                          "!", "?", "@", "#", "$", "%", "^", "&", "*", "+", "\n", "=", "(", ")", "[", "]", "{", "}", "<", ">", "\"", "'", "`", "\n", BOTTOM("abc")};
static const lv_buttonmatrix_ctrl_t letter_widths[] = {2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 5, 2, 2};
static const lv_buttonmatrix_ctrl_t symbol_widths[] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
                                                       1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 5, 2, 2};

static void build_password(void) {
    header(ui.network, NULL);
    set_status(ui.failed ? "Could not join" : NULL, "Password");
    ui.field = lv_textarea_create(ui.screen);
    lv_obj_remove_style_all(ui.field);
    lv_textarea_set_one_line(ui.field, true);
    lv_obj_set_pos(ui.field, EDGE, TOP);
    lv_obj_set_size(ui.field, WIDE, 72);
    lv_obj_set_style_bg_color(ui.field, CARD, 0);
    lv_obj_set_style_bg_opa(ui.field, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ui.field, 24, 0);
    lv_obj_set_style_pad_hor(ui.field, 24, 0);
    lv_obj_set_style_pad_ver(ui.field, 17, 0);
    lv_obj_set_style_text_font(ui.field, &text30, 0);
    lv_obj_set_style_text_color(ui.field, TEXT, 0);
    lv_obj_set_style_border_color(ui.field, TEXT, LV_PART_CURSOR);
    lv_obj_set_style_border_side(ui.field, LV_BORDER_SIDE_LEFT, LV_PART_CURSOR);
    lv_obj_set_style_border_width(ui.field, 2, LV_PART_CURSOR);
    lv_obj_add_state(ui.field, LV_STATE_FOCUSED);
    lv_obj_t *keys = lv_keyboard_create(ui.screen);
    lv_obj_remove_style_all(keys);
    lv_obj_set_size(keys, SIZE, 288);
    lv_obj_align(keys, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_pad_hor(keys, 6, 0);
    lv_obj_set_style_pad_gap(keys, 6, 0);
    lv_obj_set_style_text_font(keys, &text24, LV_PART_ITEMS);
    lv_obj_set_style_text_color(keys, TEXT, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keys, HEX(0x2A2A2E), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(keys, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keys, HEX(0x6A6A72), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_radius(keys, 12, LV_PART_ITEMS);
    lv_keyboard_set_map(keys, LV_KEYBOARD_MODE_TEXT_LOWER, lower_keys, letter_widths);
    lv_keyboard_set_map(keys, LV_KEYBOARD_MODE_TEXT_UPPER, upper_keys, letter_widths);
    lv_keyboard_set_map(keys, LV_KEYBOARD_MODE_SPECIAL, symbol_keys, symbol_widths);
    lv_keyboard_set_mode(keys, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_textarea(keys, ui.field);
    lv_obj_add_event_cb(keys, join, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(keys, join, LV_EVENT_CANCEL, NULL);
}

void ui_show_wifi(void) { show(WIFI); platform_wifi_scan(); }

void ui_wifi_found(const char *const *names, int count) {
    if (ui.page != WIFI) return;
    lv_obj_clean(ui.field);
    set_text(ui.status, count ? "Choose your network" : "None found");
    for (int i = 0; i < count; i++) {
        lv_obj_t *row = button(ui.field, 0, i * 84, WIDE, 76, 38, CARD, tap_network, 0);
        lv_obj_t *name = text(row, &text30, TEXT, names[i]);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(name, 380, 40);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 32, 0);
    }
}

void ui_wifi_failed(void) {
    ui.failed = true;
    if (ui.page == PASSWORD) set_status("Could not join", "");
}

// MARK: - Apps

static void pick_app(int app) {
    platform_switch_app(app);
    apps_say("Not installed");
}
static void build_apps(void) { apps_build(ui.screen, 0, go_back, pick_app); }

void ui_show_apps(void) {
    if (ui.page == APPS) return;
    platform_tick();
    ui.under_apps = ui.page;
    show(APPS);
}

// MARK: - Pages

static void (*const builders[])(void) = {build_home, build_lights, build_light, build_light, build_aircon, build_mode_fan, build_timer, build_settings, build_wifi, build_password, build_apps};
static void (*const refreshers[])(void) = {refresh_home, refresh_lights, refresh_light, refresh_light, refresh_aircon, refresh_mode_fan, refresh_timer, refresh_settings};

static void show(page_t page) {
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

void ui_init(void) { show(HOME); }
void ui_go_home(void) { if (ui.page == APPS) ui.under_apps = HOME; else show(HOME); }

void ui_refresh(void) {
    v = home_view();
    if (v.home.utc_offset && ui_settings.period != period()) {
        if (ui_settings.period) ui_settings = usual;    // 0: just switched on, and changed before it knew the time
        ui_settings.period = period();
    }
    if (ui.page < (page_t)(sizeof refreshers / sizeof *refreshers)) refreshers[ui.page]();
}

void ui_set_battery_detail(const char *words) { snprintf(ui.detail, sizeof ui.detail, "%s", words); }
void ui_show_settings(void) {
    if (ui_is_setting_up()) return;
    platform_tick();
    show(SETTINGS);
}
bool ui_is_setting_up(void) {
    page_t page = ui.page == APPS ? ui.under_apps : ui.page;
    return page == WIFI || page == PASSWORD;
}

void ui_set_battery(int percent, bool charging) {
    ui.percent = percent;
    ui.charging = charging;
    if (ui.page == HOME) ui_refresh();
}
