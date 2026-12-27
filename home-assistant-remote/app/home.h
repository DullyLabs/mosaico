// The home: what Home Assistant last said, what the user changed since, and sending it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifndef HOME_CONFIG
#define HOME_CONFIG "../home_config.h"
#endif

enum { MAIN_LIGHT, SIDE_LIGHT, LIGHTS };
typedef enum { AC_OFF, AC_HEAT, AC_COOL, AC_AUTO, AC_DRY, AC_FAN, AC_MODES } ac_mode_t;
typedef enum { FAN_AUTO, FAN_QUIET, FAN_LOW, FAN_MID, FAN_HIGH, FANS } ac_fan_t;
typedef enum { DAYLIGHT, EVENING, NIGHT_LIGHT, RED, LIGHT_PRESETS, NO_PRESET = -1 } light_preset_t;
typedef enum { AC_DAY, AC_SLEEP, AC_HEATING, AC_DRY_OUT, AC_PRESETS } ac_preset_t;
typedef enum { SENT, SENDING, NOT_SENT } send_status_t;
typedef enum { WAITING, ONLINE, OFFLINE, REFUSED } link_t;

enum { MIN_KELVIN = 2127, MAX_KELVIN = 6535, MIN_TEMP = 18, MAX_TEMP = 30 };

typedef struct {
    bool known, missing, on, colored;   // colored: shows hue and sat, else kelvin
    int16_t bri, kelvin, hue, sat;      // bri 0 to 255, 0 when not known
} light_t;

#include HOME_CONFIG

typedef struct {
    bool known, missing;
    int8_t mode, last_on, fan, temp;
} ac_t;

typedef struct {
    light_t light[LIGHTS];
    ac_t ac;
    int16_t room10;                     // tenths of a degree, 0 when not known
    int64_t timer_end;                  // 0 when no off timer runs
    int32_t skew, utc_offset;           // Home Assistant's clock less ours
    bool readings_refused;              // the token is not an administrator's
} home_t;

typedef struct {
    home_t home;
    send_status_t light_status[LIGHTS], ac_status;
    ac_t ac_unsent;                     // what Send Again sends after a failure
    bool timer_failed;
    link_t link;
} view_t;

typedef struct { char host[64], token[256]; int port; } ha_config_t;

// `saved` is what the last session ended with, or NULL. `changed` runs on any thread.
void home_init(const ha_config_t *config, const home_t *saved, void (*changed)(void));
void home_start_threads(void);
// Whether to keep reading the home while nothing changes.
void home_set_awake(bool awake);
// The network came up or went away.
void home_set_network(bool up);
bool home_is_idle(void);
// Before sleep: hangs up and undoes what was never sent.
void home_pause(void);
view_t home_view(void);

void home_light_power(int light, bool on);
void home_light_bri(int light, int bri);
void home_light_kelvin(int light, int kelvin);
void home_light_hue(int light, int hue);
void home_lights_power(bool on);
void home_lights_preset(light_preset_t preset);
void home_ac_power(bool on);
void home_ac_temp(int steps);
void home_ac_mode(ac_mode_t mode);
void home_ac_fan(ac_fan_t fan);
void home_ac_preset(ac_preset_t preset);
void home_ac_resend(void);
void home_timer(int seconds);           // 0 cancels

light_preset_t home_showing(const home_t *home);
static inline bool ac_is_on(const ac_t *ac) { return ac->known && !ac->missing && ac->mode != AC_OFF; }
static inline bool ac_uses_temp(const ac_t *ac) { return ac->mode != AC_DRY && ac->mode != AC_FAN; }

// http.c: the status code, NOT_CONNECTED when nothing was sent, NO_ANSWER, or HUNG_UP when `enough` said to stop waiting for it.
enum { NOT_CONNECTED = -1, NO_ANSWER = -2, HUNG_UP = -3 };
typedef struct { int fd; char head[1024]; } http_t;     // `fd` is -1 while closed
int http_post(http_t *http, const ha_config_t *config, bool (*enough)(int lane), int lane, int answer_ms, const char *path, const char *body, char *answer, int size);
void http_close(http_t *http);
