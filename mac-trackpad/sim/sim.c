// Runs the screens on a Mac against a pretend Mac, driven by lines on stdin: those of ../../common/sim/screen.h, and
//   mac new|away|ready | busy REPORTS | second X Y | second up | boot | apps | battery PERCENT CHARGING | drain MILLIAMPS SECONDS
#include "../../common/platform.h"
#include "../../common/sim/battery.h"
#include "../../common/sim/screen.h"
#include "../main/hid.h"
#include "../main/pad.h"
#include "../main/ui.h"
#include <stdlib.h>

static hid_state_t state = HID_READY;
static finger_t second;
static bool second_down;
static int busy;

void platform_tick(void) { printf("buzz\n"); }
void platform_battery(void) {
    battery_reading_t reading = gauge(3);
    battery_saw(&reading, 65);
    char words[40];
    battery_words(words, sizeof words);
    show_battery(reading.percent, reading.charging, words);
}
void platform_switch_app(int app) { printf("switch app %d\n", app); }
int recall(const char *name, int otherwise) { const char *saved = getenv(name); return saved ? atoi(saved) : otherwise; }
void remember(const char *name, int value) { printf("remember %s %d\n", name, value); }
hid_state_t hid_state(void) { return state; }
bool hid_mouse(int buttons, int dx, int dy, int wheel, int pan) {
    if (busy && busy--) return false;
    printf("mouse %d %d %d %d %d\n", buttons, dx, dy, wheel, pan);
    return true;
}
bool hid_dictate(bool pressed) { printf("dictate %d\n", pressed); return true; }

// As main.c does on every turn of its loop. A finger lifted while the other stays keeps its number.
static void before_frame(void) {
    finger_t fingers[2];
    int count = 0;
    if (down) fingers[count++] = (finger_t){1, finger.x, finger.y};
    if (second_down) fingers[count++] = second;
    ui_touch(fingers, count);
    pad_send();
    ui_refresh();
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    screen_init();
    ui_init();
    show_battery(82, false, "");
    run(20);
    char line[256], word[16], rest[200];
    while (fgets(line, sizeof line, stdin)) {
        int a = 0, b = 0;
        *rest = 0;
        if (sscanf(line, "%15s %199[^\n]", word, rest) < 1) continue;
        int numbers = sscanf(rest, "%d %d", &a, &b);
        if (screen_command(word, a, b, rest) || battery_command(word, a, b)) continue;
        if (!strcmp(word, "mac")) state = *rest == 'n' ? HID_NEW : *rest == 'a' ? HID_AWAY : HID_READY;
        else if (!strcmp(word, "busy")) busy = a;
        else if (!strcmp(word, "second")) { second_down = numbers == 2; if (second_down) second = (finger_t){2, a, b}; }
        else if (!strcmp(word, "boot")) ui_show_settings();
        else if (!strcmp(word, "apps")) ui_show_apps();
        else if (!strcmp(word, "battery")) show_battery(a, b, "");
        else { printf("unknown: %s", line); return 1; }
        run(20);
    }
}
