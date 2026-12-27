// The recorder and the time left, against flash and a gauge that are pretend. Prints a line per check.
#include "../battery.c"
#include "battery.h"
#include <stdlib.h>

static int app, failed, reads;
static bool dead;
void platform_battery(void) {
    reads++;
    if (dead) return;
    battery_reading_t r = gauge(app);
    battery_saw(&r, 65);
}
static void check(const char *name, bool ok) { failed += !ok; printf("%s %s\n", ok ? "ok  " : "FAIL", name); }

static void restart(bool power_lost) {
    next = first = 0;
    loaded = false;
    counted_at = used_s * 1000;
    due_ms = EVERY_MS;
    if (power_lost) awake_ms = BATTERY_UNKNOWN * 1000;      // a deep sleep keeps it
}
static void new_board(void) { battery_erase(0); memset(stored, 0xFF, sizeof stored); charge = 53; app = 0; restart(true); }
static void drain(int milliamps, int seconds) { battery_command("drain", milliamps, seconds); }
static void asleep(int seconds) { used_s += seconds; battery_due(used_s * 1000, true); }
static bool near(int got, double want) { return got > want * .75 && got < want * 1.34; }

int main(void) {
    battery_reading_t r[KEPT], last;
    char words[64];
    new_board();
    platform_battery();
    drain(-100, 300);
    check("the first reading at once, then one every 30 s", next == 11 && get_number(10, &last) && last.awake == 30 && last.left == 44);
    check("a stored reading holds what the gauge said", get_number(0, r) && r->milliamps == -100 && r->millivolts == 3800 && r->left == 53 && r->percent == 81 && r->app == 0 && !r->charging && r->brightness == 60 && r->time == 1800000000 + used_s - 300 && r->awake == BATTERY_UNKNOWN);

    new_board();
    platform_battery();
    for (int i = 0; i < 20; i++) { drain(-100, 15); asleep(60); platform_battery(); }
    check("time asleep doesn't count: 20 uses of 15 s are 10 readings", next == 11);
    asleep(700);
    platform_battery();
    check("and one more after a longer sleep", next == 12 && get_number(11, &last) && last.awake < 30);

    new_board();
    dead = true;
    drain(-100, 300);
    check("a gauge that doesn't answer is asked every 30 s, not without pause", reads < 100 && !next);
    reads = 0;
    drain(-100, 300);
    check("and still no more", reads == 10);
    dead = false;

    new_board();
    drain(-100, 30 * 40);
    check("nothing is lost over a power-off", (restart(true), platform_battery(), battery_unsent(r, KEPT) == 41 && r[0].number == 0 && r[40].number == 40));
    battery_accepted(23);
    check("the accepted ones are not sent again", battery_unsent(r, KEPT) == 17 && r[0].number == 24);
    restart(true);
    platform_battery();
    check("nor after a power-off", battery_unsent(r, KEPT) == 18 && r[0].number == 24);
    battery_accepted(41);
    restart(false);
    asleep(700);
    platform_battery();
    check("nor when all were accepted", battery_unsent(r, KEPT) == 1 && r[0].number == 42);

    uint32_t torn = next;
    battery_write(place(torn), "\x07\x01", 2);
    restart(true);
    platform_battery();
    check("a write cut short is passed over", next == torn + 2 && battery_unsent(r, KEPT) == 2 && r[1].number == torn + 1);
    restart(true);
    platform_battery();
    check("and stays passed over", next == torn + 3 && battery_unsent(r, KEPT) == 3);

    new_board();
    srand(1);
    for (int i = 0; i < BATTERY_BYTES; i++) stored[i] = rand() >> 8;
    platform_battery();
    drain(-100, 30 * 300);
    check("what was in the flash before is not a reading", next < KEPT * 2 && battery_unsent(r, KEPT) == 301);

    new_board();
    drain(-1, 30 * (KEPT * 2 + 700));
    int kept = battery_unsent(r, KEPT);
    check("full, it drops the oldest", kept > KEPT - PER_SECTOR - 1 && kept <= KEPT && r[kept - 1].number == next - 1 && r[0].number == next - kept);
    uint32_t before = next;
    restart(true);
    platform_battery();
    check("and carries on from there after a power-off", next == before + 1);

    new_board();
    platform_battery();
    drain(-100, 210);
    check("no time left until there is enough to go by", !battery_words(words, sizeof words) && !strcmp(words, "-100mA"));
    drain(-100, 400);
    check("then the time by how fast the charge falls", battery_words(words, sizeof words) && near(minutes(), charge / 100 * 60) && strstr(words, " min left"));
    current = -20;
    platform_battery();
    check("whatever the gauge says the current is at that moment", near(minutes(), charge / 100 * 60));
    app = 1;
    drain(-150, 60);
    check("each app has its own", minutes() == -1);
    drain(-150, 420);
    check("so the camera remote says less", near(minutes(), charge / 150 * 60));
    drain(80, 60);
    check("none right after plugging in", !battery_words(words, sizeof words));
    drain(80, 600);
    check("then the time until full", battery_words(words, sizeof words) && near(minutes(), (65 - charge) / 80 * 60) && strstr(words, "mA \u00B7 full in "));
    restart(true);
    platform_battery();
    check("none right after a power-off", minutes() == -1);

    new_board();
    platform_battery();
    for (int i = 0; i < 60; i++) { drain(-100, 15); asleep(300); platform_battery(); }
    check("short uses add up, and count as time of use", near(minutes(), charge / 100 * 60));
    asleep(9 * 3600);
    charge -= 2;
    platform_battery();
    check("a night asleep doesn't", minutes() == -1);
    new_board();
    platform_battery();
    drain(-72, 1000);
    asleep(1800);
    charge = 55;
    platform_battery();
    drain(-72, 100);
    check("a charge while asleep starts it over", minutes() == -1);
    drain(-72, 400);
    check("and then it is right again", near(minutes(), charge / 72 * 60));
    new_board();
    drain(-4, 3000);
    battery_words(words, sizeof words);
    check("a slow drain waits for 4 mAh", !strcmp(words, "-4mA"));
    drain(-9, 5000);
    battery_words(words, sizeof words);
    check("hours are written as hours", strchr(words, 'h') != NULL);
    return failed;
}
