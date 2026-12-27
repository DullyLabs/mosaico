#include "home.h"
#include "../../common/battery.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static const char *const light_ids[] = {MAIN_LIGHT_ID, SIDE_LIGHT_ID};
static const char *const modes[] = {"off", "heat", "cool", "heat_cool", "dry", "fan_only"};
static const char *const fans[] = {"auto", "quiet", "low", "mid", "high"};

// One small answer with everything on screen, so the radio is on once per refresh.
static const char query[] =
    "{\"template\":\"{% macro l(e) %}{{states(e)}}|{{state_attr(e,'brightness') or 0}}|{{state_attr(e,'color_mode') or '-'}}|"
    "{{state_attr(e,'color_temp_kelvin') or 0}}|{{(state_attr(e,'hs_color') or [0,0])|join('|')}}{% endmacro %}"
    "{% set a='" AC_ID "' %}{% set t='" AC_TIMER_ID "' %}"
    "M|{{l('" MAIN_LIGHT_ID "')}}\\nS|{{l('" SIDE_LIGHT_ID "')}}\\n"
    "A|{{states(a)}}|{{state_attr(a,'temperature') or 0}}|{{state_attr(a,'fan_mode') or '-'}}|"
    "{{state_attr(a,'last_on_operation') or '-'}}|{{states('" ROOM_SENSOR_ID "')}}\\n"
    "T|{{as_timestamp(state_attr(t,'finishes_at'),0)|int if is_state(t,'active') else 0}}|"
    "{{as_timestamp(now())|int}}|{{now().utcoffset().total_seconds()|int}}\"}";

enum {
    SETTLE_MS = 800,        // the aircon beeps at every signal, so quick changes go as one
    LIGHT_GAP_MS = 250,     // between a drag's sends
    ANSWER_MS = 8000,
    ARRIVE_MS = 1000,       // for a light's change to be ahead of the next one in Home Assistant
    MAX_AGE_MS = 20000,     // a device must not change long after the user asked
    ECHO_MS = 1200,         // lights report a change a moment after taking it
    POLL_MS = 10000,
    BATCH = 24,             // battery readings in one go
};
// Each light has its own thread and connection: Home Assistant answers only when the light has done it, which takes a
// Bluetooth one up to two minutes when it must reconnect. The rest is the aircon, its timer and reading.
enum { REST = LIGHTS, LANES };
enum { P_POWER = 1, P_BRI = 2, P_COLOR = 4 };

typedef struct {
    light_t base;           // as Home Assistant has it
    int pending;            // P_ flags not yet sent
    int64_t asked, sent;
} light_slot_t;

typedef struct {
    http_t http;
    bool busy;
    int64_t retry_at;
    int retries;
} lane_t;

static struct {
    ha_config_t config;
    void (*changed)(void);
    pthread_mutex_t lock;
    pthread_cond_t wake;
    view_t view;
    light_slot_t light[LIGHTS];
    lane_t lane[LANES];
    ac_t ac_base;
    bool ac_resend, ac_urgent;
    int64_t ac_asked;
    int timer_seconds;      // -1 when nothing to send
    int64_t timer_asked;
    unsigned changes;       // by the user, so that a slower read never undoes one
    bool awake, network;
    int64_t read_at;        // when to read next
    bool batch_next, batch_failed;
} s = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER, .timer_seconds = -1, .lane = {[0 ... LANES - 1] = {.http.fd = -1}}};

static int64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

static int index_of(const char *name, const char *const *names, int count, int otherwise) {
    for (int i = 0; i < count; i++) if (!strcmp(name, names[i])) return i;
    return otherwise;
}

static bool same_ac(const ac_t *a, const ac_t *b) { return a->mode == b->mode && a->temp == b->temp && a->fan == b->fan; }
static bool ac_pending(void) { return s.ac_resend || !same_ac(&s.view.home.ac, &s.ac_base); }

// MARK: - Reading

static bool gone(const char *state) { return !strcmp(state, "unavailable") || !strcmp(state, "unknown"); }

// Splits `line` at each '|' into exactly `count` fields.
static bool split(char *line, char **fields, int count) {
    int found = 0;
    for (char *field; (field = strsep(&line, "|")); found++) if (found < count) fields[found] = field;
    return found == count;
}

// Parses a non-negative decimal string rounded to `scale` (1 or 10) without pulling in strtod/soft-float.
static int parse_fixed(const char *s, int scale) {
    int whole = 0, frac = 0, div = 1;
    while (*s >= '0' && *s <= '9') whole = whole * 10 + *s++ - '0';
    if (*s == '.') {
        for (s++; *s >= '0' && *s <= '9'; s++) if (div < 1000) { frac = frac * 10 + *s - '0'; div *= 10; }
    }
    return whole * scale + (frac * scale * 2 + div) / (div * 2);
}

static bool parse_light(char *line, light_t *light) {
    char *f[7];
    if (!split(line, f, 7)) return false;
    *light = (light_t){.known = true, .missing = gone(f[1]), .on = !strcmp(f[1], "on"), .bri = atoi(f[2]),
                       .colored = !strcmp(f[3], "hs") || !strcmp(f[3], "xy") || !strncmp(f[3], "rgb", 3),
                       .kelvin = atoi(f[4]), .hue = parse_fixed(f[5], 1), .sat = parse_fixed(f[6], 1)};
    return true;
}

static bool parse_home(char *text, home_t *home) {
    int found = 0;
    for (char *line; (line = strsep(&text, "\n"));) {
        char *f[6];
        switch (*line) {
        case 'M': if (parse_light(line, &home->light[MAIN_LIGHT])) found |= 1; break;
        case 'S': if (parse_light(line, &home->light[SIDE_LIGHT])) found |= 2; break;
        case 'A':
            if (!split(line, f, 6)) break;
            home->ac = (ac_t){.known = true, .missing = gone(f[1]), .mode = index_of(f[1], modes, AC_MODES, AC_OFF), .temp = parse_fixed(f[2], 1),
                              .fan = index_of(f[3], fans, FANS, FAN_AUTO), .last_on = index_of(f[4], modes, AC_MODES, AC_AUTO)};
            home->room10 = gone(f[5]) ? 0 : parse_fixed(f[5], 10);
            found |= 4;
            break;
        case 'T':
            if (!split(line, f, 4)) break;
            home->timer_end = atoll(f[1]);
            home->skew = atoll(f[2]) - time(NULL);
            home->utc_offset = atoi(f[3]);
            found |= 8;
            break;
        }
    }
    return found == 15;
}

static int64_t backoff(int lane) { return now_ms() + (s.lane[lane].retries < 4 ? 500 << s.lane[lane].retries++ : 8000); }

// Whether to stop waiting for the answer: Home Assistant finishes what it has, in order, so neither sleep nor a light's
// newer change has to wait for it to say so.
static bool enough(int lane) {
    pthread_mutex_lock(&s.lock);
    bool is = (!s.awake && !s.network) || (lane != REST && s.light[lane].pending && now_ms() - s.light[lane].sent > ARRIVE_MS);
    pthread_mutex_unlock(&s.lock);
    return is;
}

// Asks with the lock open, so that a slow answer never holds up the screen.
static int post(int lane, int answer_ms, const char *path, const char *body, char *answer, int size) {
    s.lane[lane].busy = true;
    pthread_mutex_unlock(&s.lock);
    int status = http_post(&s.lane[lane].http, &s.config, enough, lane, answer_ms, path, body, answer, size);
    pthread_mutex_lock(&s.lock);
    s.lane[lane].busy = false;
    return status;
}

static void read_home(void) {
    char answer[384];
    unsigned changes = s.changes;
    int status = post(REST, ANSWER_MS, "/api/template", query, answer, sizeof answer);
    home_t home = {0};
    bool ok = status == 200 && parse_home(answer, &home);
    if (!ok) {
        s.view.link = status == 401 || status == 403 ? REFUSED : OFFLINE;
        s.read_at = backoff(REST);
        return;
    }
    s.lane[REST].retries = 0;
    s.view.link = ONLINE;
    s.read_at = now_ms() + POLL_MS;
    s.batch_next = !s.batch_failed && !s.view.home.readings_refused && battery_unsent_count() >= BATCH;
    home_t *shown = &s.view.home;
    shown->room10 = home.room10;
    shown->skew = home.skew;
    shown->utc_offset = home.utc_offset;
    // The user changed something while this was on its way: what it says may be out of date.
    if (changes != s.changes) { s.read_at = now_ms() + ECHO_MS; return; }
    for (int i = 0; i < LIGHTS; i++) if (!s.light[i].pending && !s.lane[i].busy) {
        shown->light[i] = s.light[i].base = home.light[i];
        s.view.light_status[i] = SENT;
    }
    // A failed aircon change stays marked: the aircon still hasn't had it, and Send Again needs it.
    if (!ac_pending()) shown->ac = s.ac_base = home.ac;
    if (s.timer_seconds < 0) { shown->timer_end = home.timer_end; s.view.timer_failed = false; }
}

// MARK: - Sending

static int call(int lane, const char *service, const char *body) {
    char path[64], ignored[8];
    snprintf(path, sizeof path, "/api/services/%s", service);
    // A light's answer may be long in coming, and asking again would only queue the same behind it.
    int status = post(lane, lane == REST ? ANSWER_MS : MAX_AGE_MS, path, body, ignored, sizeof ignored);
    if (status == HUNG_UP) status = 200;
    if (status == 200) {
        s.lane[lane].retries = 0;
        s.view.link = ONLINE;
        s.read_at = now_ms() + ECHO_MS;
        s.changes++;            // a read begun before this may still say the old
        pthread_cond_broadcast(&s.wake);
    }
    return status;
}

// Right after reading the home, so on a radio and a connection that are open already. As an event, which keeps each
// reading's own time: Home Assistant can't be given a past state.
static void send_readings(void) {
    enum { SIZE = 1536 };
    s.batch_next = false;
    battery_reading_t r[BATCH];
    int count = battery_unsent(r, BATCH), n;
    char *body = count ? malloc(SIZE) : NULL, ignored[8];
    if (!body) return;
    n = snprintf(body, SIZE, "{\"clock\":%lld,\"readings\":[", (long long)time(NULL));
    for (int i = 0; i < count; i++)
        n += snprintf(body + n, SIZE - n, "%s[%u,%lu,%d,%d,%d,%d,%d,%d,%d,%d]", i ? "," : "", (unsigned)r[i].number, (unsigned long)r[i].time, battery_app(&r[i]),
                      r[i].milliamps, r[i].millivolts, r[i].left, r[i].percent, r[i].charging, r[i].brightness, r[i].awake);
    snprintf(body + n, SIZE - n, "]}");
    int status = post(REST, ANSWER_MS, "/api/events/mosaico_battery", body, ignored, sizeof ignored);
    if (status == 200) battery_accepted(r[count - 1].number);
    else s.batch_failed = true;             // until the screen is next turned on
    // Home Assistant counts each of these as a failed login, so not again until the next power-on.
    if (status == 401 || status == 403) s.view.home.readings_refused = true;
    free(body);
}

// Worth another go: Home Assistant may answer next time.
static bool may_retry(int status, int64_t asked) { return (status < 0 || status >= 500) && now_ms() - asked < MAX_AGE_MS; }

static void send_light(int i) {
    light_slot_t *slot = &s.light[i];
    light_t want = s.view.home.light[i];
    int flags = slot->pending;
    int64_t asked = slot->asked;
    slot->pending = 0;
    slot->sent = now_ms();
    char body[160];
    int n = snprintf(body, sizeof body, "{\"entity_id\":\"%s\"", light_ids[i]);
    if (want.on && flags & P_BRI) n += snprintf(body + n, sizeof body - n, ",\"brightness\":%d", want.bri);
    if (want.on && flags & P_COLOR) {
        if (want.colored) n += snprintf(body + n, sizeof body - n, ",\"hs_color\":[%d,%d]", want.hue, want.sat);
        else n += snprintf(body + n, sizeof body - n, ",\"color_temp_kelvin\":%d", want.kelvin);
    }
    snprintf(body + n, sizeof body - n, "}");
    int status = call(i, want.on ? "light/turn_on" : "light/turn_off", body);
    if (status == 200) {
        slot->base = want;
        if (!slot->pending) s.view.light_status[i] = SENT;
    } else if (slot->asked != asked || may_retry(status, asked)) {
        slot->pending |= flags;
        s.lane[i].retry_at = backoff(i);
    } else {
        s.view.home.light[i] = slot->base;
        s.view.light_status[i] = NOT_SENT;
        s.read_at = 0;
        pthread_cond_broadcast(&s.wake);
    }
}

// Sends the first of the fewest signals that end in what is shown: each carries the aircon's whole state and makes it
// beep, and while it is off a new temperature or fan speed sends nothing.
static void send_ac(void) {
    ac_t want = s.view.home.ac, base = s.ac_base;
    int64_t asked = s.ac_asked;
    bool resend = s.ac_resend;
    bool on = want.mode != AC_OFF, new_mode = want.mode != base.mode || resend, new_fan = want.fan != base.fan;
    char body[128];
    const char *service;
    ac_t after = base;
    if (new_fan && (on || !(new_mode || want.temp != base.temp))) {
        // Fan first, before what turns it on.
        service = "climate/set_fan_mode";
        snprintf(body, sizeof body, "{\"entity_id\":\"" AC_ID "\",\"fan_mode\":\"%s\"}", fans[want.fan]);
        after.fan = want.fan;
    } else if (new_mode && !on) {
        service = "climate/set_hvac_mode";
        snprintf(body, sizeof body, "{\"entity_id\":\"" AC_ID "\",\"hvac_mode\":\"off\"}");
        after.mode = AC_OFF;
    } else {
        service = "climate/set_temperature";
        int n = snprintf(body, sizeof body, "{\"entity_id\":\"" AC_ID "\",\"temperature\":%d", want.temp);
        if (new_mode) n += snprintf(body + n, sizeof body - n, ",\"hvac_mode\":\"%s\"", modes[want.mode]);
        snprintf(body + n, sizeof body - n, "}");
        after.temp = want.temp;
        after.mode = want.mode;
    }
    bool resent = resend && after.mode == want.mode && !(new_fan && on);
    int status = call(REST, service, body);
    if (status == 200) {
        s.ac_base = after;
        if (resent) s.ac_resend = false;
        if (!ac_pending()) { s.view.ac_status = SENT; s.ac_urgent = false; }
    } else if (s.ac_asked != asked || may_retry(status, asked)) {
        s.lane[REST].retry_at = backoff(REST);
    } else {
        s.view.ac_unsent = s.view.home.ac;
        s.view.home.ac = s.ac_base;
        s.view.ac_status = NOT_SENT;
        s.ac_resend = s.ac_urgent = false;
        s.read_at = 0;
    }
}

static void send_timer(void) {
    int seconds = s.timer_seconds;
    int64_t asked = s.timer_asked;
    char body[96];
    if (seconds) snprintf(body, sizeof body, "{\"entity_id\":\"" AC_TIMER_ID "\",\"duration\":\"%d:%02d:%02d\"}", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else snprintf(body, sizeof body, "{\"entity_id\":\"" AC_TIMER_ID "\"}");
    int status = call(REST, seconds ? "timer/start" : "timer/cancel", body);
    // Never started twice: only what surely never arrived goes again.
    if (status == NOT_CONNECTED && now_ms() - s.timer_asked < MAX_AGE_MS) { s.lane[REST].retry_at = backoff(REST); return; }
    if (s.timer_asked != asked && s.timer_seconds != seconds) return;
    s.timer_seconds = -1;
    s.view.timer_failed = status != 200;
    if (status != 200) { s.view.home.timer_end = 0; s.read_at = now_ms() + 3000; }
}

// MARK: - Loop

// Undoes the lane's changes asked for by `then` and still not sent.
static bool give_up(int lane, int64_t then) {
    bool any = false;
    if (lane != REST) {
        if (!s.light[lane].pending || s.light[lane].asked > then) return false;
        s.light[lane].pending = 0;
        s.view.home.light[lane] = s.light[lane].base;
        s.view.light_status[lane] = NOT_SENT;
        return true;
    }
    if (ac_pending() && s.ac_asked <= then) {
        s.view.ac_unsent = s.view.home.ac;
        s.view.home.ac = s.ac_base;
        s.view.ac_status = NOT_SENT;
        s.ac_resend = s.ac_urgent = false;
        any = true;
    }
    if (s.timer_seconds >= 0 && s.timer_asked <= then) {
        s.timer_seconds = -1;
        s.view.home.timer_end = 0;
        s.view.timer_failed = any = true;
    }
    return any;
}

static bool idle(int lane) { return !s.lane[lane].busy && (lane != REST ? !s.light[lane].pending : !ac_pending() && s.timer_seconds < 0); }

// Does what is due and returns the milliseconds until more is.
static int step(int lane) {
    int64_t now = now_ms();
    if (give_up(lane, now - MAX_AGE_MS) && s.changed) s.changed();
    if (!s.network) return idle(lane) ? 60000 : 1000;
    int64_t next = INT64_MAX;
#define DUE(at) ({ int64_t due = (at) > s.lane[lane].retry_at ? (at) : s.lane[lane].retry_at; if (due < next) next = due; due <= now; })
    bool did = true;
    if (lane != REST) {
        if (s.light[lane].pending && DUE(s.light[lane].sent + LIGHT_GAP_MS)) send_light(lane); else did = false;
    } else if (s.timer_seconds >= 0 && DUE(0)) send_timer();
    else if (ac_pending() && DUE(s.ac_urgent ? 0 : s.ac_asked + SETTLE_MS)) send_ac();
    else if (s.awake && s.batch_next) send_readings();
    else if (s.awake && s.read_at <= now) read_home();
    else did = false;
    if (did) { if (s.changed) s.changed(); return 0; }
    if (lane == REST && s.awake && s.read_at < next) next = s.read_at;
    // Soon enough to give up in time.
    if (next > now + 1000 && !idle(lane)) return 1000;
    return next - now > 60000 ? 60000 : next - now;
}

static void *run(void *lane) {
    pthread_mutex_lock(&s.lock);
    for (;;) {
        int wait = step((intptr_t)lane);
        if (!wait) continue;
        struct timeval t;
        gettimeofday(&t, NULL);
        int64_t us = t.tv_usec + wait * 1000LL;
        struct timespec until = {.tv_sec = t.tv_sec + us / 1000000, .tv_nsec = us % 1000000 * 1000};
        pthread_cond_timedwait(&s.wake, &s.lock, &until);
    }
    return NULL;
}

void home_init(const ha_config_t *config, const home_t *saved, void (*changed)(void)) {
    s.config = *config;
    s.changed = changed;
    s.awake = true;
    if (!saved) return;
    s.view.home = *saved;
    for (int i = 0; i < LIGHTS; i++) s.light[i].base = saved->light[i];
    s.ac_base = saved->ac;
}

void home_start_threads(void) {
    pthread_t thread;
    for (int i = 0; i < LANES; i++) pthread_create(&thread, NULL, run, (void *)(intptr_t)i);
}

// Every change from outside goes through here: `body` runs locked, then the threads wake.
#define LOCKED(...) do { pthread_mutex_lock(&s.lock); __VA_ARGS__; pthread_cond_broadcast(&s.wake); pthread_mutex_unlock(&s.lock); } while (0)

void home_set_awake(bool awake) { LOCKED(s.awake = awake; s.batch_next = s.batch_failed = false; if (awake) s.read_at = 0); }

void home_set_network(bool up) {
    LOCKED(s.network = up; if (up) { for (int i = 0; i < LANES; i++) s.lane[i].retries = s.lane[i].retry_at = 0; s.read_at = 0; } else s.view.link = OFFLINE);
    if (s.changed) s.changed();
}

bool home_is_idle(void) {
    bool is = true;
    pthread_mutex_lock(&s.lock);
    for (int i = 0; i < LANES; i++) is = is && idle(i);
    pthread_mutex_unlock(&s.lock);
    return is;
}

void home_pause(void) {
    for (bool busy = true; busy; usleep(20000)) {
        LOCKED(
            s.awake = s.network = false;
            busy = false;
            for (int i = 0; i < LANES; i++) busy = busy || s.lane[i].busy;
            if (!busy) { for (int i = 0; i < LANES; i++) give_up(i, now_ms()); s.view.link = WAITING; }
        );
    }
    for (int i = 0; i < LANES; i++) http_close(&s.lane[i].http);
}

view_t home_view(void) {
    pthread_mutex_lock(&s.lock);
    view_t view = s.view;
    pthread_mutex_unlock(&s.lock);
    return view;
}

// MARK: - The user's changes

// Shows it at once: the next tap goes by what is on the screen.
static void asked(int lane) {
    s.changes++;
    s.lane[lane].retry_at = s.lane[lane].retries = 0;
    if (s.changed) s.changed();
}

// A light that can't be reached is still asked, but not shown as changed.
static void ask_light(int i, light_t want, int flags) {
    light_slot_t *slot = &s.light[i];
    if (slot->base.missing) want.missing = true;
    s.view.home.light[i] = want;
    slot->pending = want.on ? slot->pending | flags | P_POWER : P_POWER;
    slot->asked = now_ms();
    s.view.light_status[i] = SENDING;
    asked(i);
}

#define CHANGE_LIGHT(i, flags, ...) LOCKED(light_t l = s.view.home.light[i]; __VA_ARGS__; ask_light(i, l, flags))

void home_light_power(int i, bool on) { CHANGE_LIGHT(i, 0, l.on = on); }
void home_light_bri(int i, int bri) { CHANGE_LIGHT(i, P_BRI, l.on = true; l.bri = bri); }
void home_light_kelvin(int i, int kelvin) { CHANGE_LIGHT(i, P_COLOR, l.on = true; l.colored = false; l.kelvin = kelvin); }
void home_light_hue(int i, int hue) { CHANGE_LIGHT(i, P_COLOR, l.on = true; l.colored = true; l.hue = hue; l.sat = 100); }

void home_lights_power(bool on) {
    for (int i = 0; i < LIGHTS; i++) if (s.view.home.light[i].on != on) home_light_power(i, on);
}

static const light_t presets[] = {LIGHT_PRESET_VALUES};

void home_lights_preset(light_preset_t preset) {
    // Decision: Daylight is the main light alone at full white; the others light both.
    for (int i = 0; i < LIGHTS; i++) {
        if (i == SIDE_LIGHT && preset == DAYLIGHT) { home_light_power(SIDE_LIGHT, false); continue; }
        light_t want = presets[preset];
        want.known = true;
        LOCKED(ask_light(i, want, P_BRI | P_COLOR));
    }
}

// Give or take the rounding lights report back.
static bool shows(const light_t *light, const light_t *preset) {
    if (!light->on || light->missing || abs(light->bri - preset->bri) > 4 || light->colored != preset->colored) return false;
    if (!light->colored) return abs(light->kelvin - preset->kelvin) <= 60;
    int apart = abs(light->hue - preset->hue);
    if (apart > 180) apart = 360 - apart;
    return abs(light->sat - preset->sat) <= 6 && (preset->sat == 0 || apart <= 6);
}

light_preset_t home_showing(const home_t *home) {
    for (int p = 0; p < LIGHT_PRESETS; p++) {
        const light_t *side = &home->light[SIDE_LIGHT];
        if (shows(&home->light[MAIN_LIGHT], &presets[p]) && (p == DAYLIGHT ? !side->on : shows(side, &presets[p]))) return p;
    }
    return NO_PRESET;
}

static void ask_ac(ac_t want, bool urgent, bool resend) {
    if (want.mode != AC_OFF) want.last_on = want.mode;
    s.view.home.ac = want;
    s.ac_resend = s.ac_resend || resend;
    s.ac_urgent = ac_pending() && (s.ac_urgent || urgent);
    s.ac_asked = now_ms();
    s.view.ac_status = ac_pending() ? SENDING : SENT;
    asked(REST);
}

#define CHANGE_AC(urgent, ...) LOCKED(ac_t a = s.view.home.ac; __VA_ARGS__; if (a.known) ask_ac(a, urgent, false))

void home_ac_power(bool on) { CHANGE_AC(true, a.mode = on ? (a.last_on ? a.last_on : AC_AUTO) : AC_OFF); }
void home_ac_mode(ac_mode_t mode) { CHANGE_AC(false, a.mode = mode); }
void home_ac_fan(ac_fan_t fan) { CHANGE_AC(false, a.fan = fan); }
void home_ac_temp(int steps) {
    CHANGE_AC(false, a.temp += steps; if (a.temp < MIN_TEMP) a.temp = MIN_TEMP; if (a.temp > MAX_TEMP) a.temp = MAX_TEMP);
}

void home_ac_resend(void) {
    LOCKED(ac_t want = s.view.ac_status == NOT_SENT ? s.view.ac_unsent : s.view.home.ac; if (want.known) ask_ac(want, true, true));
}

void home_ac_preset(ac_preset_t preset) {
    bool leaves_fan = false, known;
    LOCKED(
        ac_t want = s.view.home.ac;
        known = want.known;
        leaves_fan = want.mode == AC_FAN && preset != AC_DRY_OUT;
        // Decision: Day and Sleep run in Auto, so the aircon picks heating or cooling itself.
        switch (preset) {
        case AC_DAY: want.mode = AC_AUTO; want.temp = DAY_TEMP; break;
        case AC_SLEEP: want.mode = AC_AUTO; want.temp = SLEEP_TEMP; want.fan = FAN_LOW; break;
        case AC_HEATING: want.mode = AC_HEAT; want.temp = HEAT_TEMP; break;
        default: want.mode = AC_FAN; want.fan = FAN_LOW; break;
        }
        // Sent even if nothing changed: the aircon may have missed it.
        if (known) ask_ac(want, false, same_ac(&want, &s.ac_base)));
    if (!known) return;
    // Dries the inside of the aircon after cooling.
    if (preset == AC_DRY_OUT) home_timer(15 * 60);
    else if (leaves_fan) home_timer(0);
}

void home_timer(int seconds) {
    LOCKED(
        s.timer_seconds = seconds;
        s.timer_asked = now_ms();
        s.view.timer_failed = false;
        s.view.home.timer_end = seconds ? time(NULL) + s.view.home.skew + seconds : 0;
        asked(REST));
}
