// Runs the screens on a Mac without a window, against the fake Home Assistant, driven by lines on stdin:
//   tap X Y | press X Y | move X Y | release | wait MS | shot FILE.png | calls | view
//   set M|S|A LINE | delay MS | slow MS | status CODE | silent 0|1 | hour 0-23 | network 0|1 | battery PERCENT CHARGING | drain MILLIAMPS SECONDS | readings | refuse STATUS | wifi | pause | boot | hold
#define REAL_TIME       // the requests come from threads of their own
#include "../app/ui.h"
#include "fake_ha.h"
#include "../../common/platform.h"
#include "../../common/sim/battery.h"
#include "../../common/sim/screen.h"
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static volatile bool dirty;
static void changed(void) { dirty = true; }
static void before_frame(void) { if (dirty) { dirty = false; ui_refresh(); } }

void platform_tick(void) {}
void platform_battery(void) {
    battery_reading_t reading = gauge(0);
    battery_saw(&reading, 65);
    char words[64];
    battery_words(words, sizeof words);
    ui_set_battery_detail(words);
    ui_set_battery(reading.percent, reading.charging);
}
void platform_switch_app(int app) { printf("switch app %d\n", app); }
void platform_wifi_scan(void) {
    static const char *const names[] = {"Example", "Example 5G", "Router-1234", "A neighbour with a very long name", "Guest", "Cafe"};
    ui_wifi_found(names, 6);
}
void platform_wifi_resume(void) {}
void platform_wifi_join(const char *name, const char *password) {
    printf("join %s with %s\n", name, password);
    if (strcmp(password, "wrong")) ui_go_home(); else ui_wifi_failed();
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    int port = argc > 1 ? atoi(argv[1]) : 18123;
    if (argc < 3) port = fake_ha_start(port);       // 0 is any free port; `sim PORT real` talks to whatever listens there
    ha_config_t config = {.host = "127.0.0.1", .token = "fake", .port = port};
    screen_init();
    home_init(&config, NULL, changed);
    ui_init();
    ui_set_battery(82, false);
    home_start_threads();
    home_set_network(true);
    do run(20); while (home_view().link == WAITING);
    char line[256], word[16], rest[200];
    while (fgets(line, sizeof line, stdin)) {
        int a = 0, b = 0;
        *rest = 0;
        if (sscanf(line, "%15s %199[^\n]", word, rest) < 1 || *word == '#') continue;
        sscanf(rest, "%d %d", &a, &b);
        if (screen_command(word, a, b, rest) || battery_command(word, a, b)) continue;
        if (!strcmp(word, "calls")) {
            for (int i = 0; i < 150 && !home_is_idle(); i++) run(20);        // a busy Mac sends them late
            printf("calls:\n%s", fake_ha_calls);
            *fake_ha_calls = 0;
        }
        else if (!strcmp(word, "set")) fake_ha_set(rest, rest + 2);
        else if (!strcmp(word, "delay")) fake_ha_delay_ms = a;
        else if (!strcmp(word, "slow")) fake_ha_slow_ms = a;
        else if (!strcmp(word, "status")) fake_ha_status = a;
        else if (!strcmp(word, "silent")) fake_ha_silent = a;
        else if (!strcmp(word, "hour")) fake_ha_shift = (a - 1) * 3600 - time(NULL) % 86400 + 2 * 86400 + 1800;   // always the same day
        else if (!strcmp(word, "network")) home_set_network(a);
        else if (!strcmp(word, "pause")) { home_pause(); home_set_awake(true); home_set_network(true); }
        else if (!strcmp(word, "battery")) ui_set_battery(a, b);
        else if (!strcmp(word, "readings")) { printf("readings taken %d, waiting %d\n%s", fake_ha_readings, battery_unsent_count(), fake_ha_batch); *fake_ha_batch = 0; }
        else if (!strcmp(word, "refuse")) fake_ha_refuse = a;
        else if (!strcmp(word, "wifi")) ui_show_wifi();
        else if (!strcmp(word, "home")) ui_go_home();
        else if (!strcmp(word, "boot")) { ui_show_settings(); run(40); }
        else if (!strcmp(word, "hold")) { ui_show_apps(); run(40); }
        else if (!strcmp(word, "view")) {
            view_t v = home_view();
            for (int i = 0; i < LIGHTS; i++) printf("light%d on=%d bri=%d colored=%d kelvin=%d hue=%d sat=%d missing=%d status=%d\n", i, v.home.light[i].on, v.home.light[i].bri,
                v.home.light[i].colored, v.home.light[i].kelvin, v.home.light[i].hue, v.home.light[i].sat, v.home.light[i].missing, v.light_status[i]);
            printf("ac mode=%d temp=%d fan=%d status=%d link=%d timer=%d timer_failed=%d idle=%d\n", v.home.ac.mode, v.home.ac.temp, v.home.ac.fan, v.ac_status, v.link,
                   v.home.timer_end ? (int)(v.home.timer_end - v.home.skew - time(NULL)) : 0, v.timer_failed, home_is_idle());
            printf("brightness=%d off=%d buzz=%d\n", ui_brightness(), ui_settings.off_seconds, ui_settings.buzz);
        } else { printf("unknown: %s", line); return 1; }
    }
}
