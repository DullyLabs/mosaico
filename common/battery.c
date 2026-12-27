#include "battery.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#else
#define RTC_DATA_ATTR
#endif

enum { EVERY_MS = 30000, APART_S = 600,                 // after a sleep this long it is worth one more
       KEPT = BATTERY_BYTES / sizeof(battery_reading_t), PER_SECTOR = 4096 / sizeof(battery_reading_t),
       WINDOW_S = 900, LEAST_S = 240, MOST_S = 7200,
       LEAST_MAH = 4,                                   // the gauge counts whole mAh, so less says little
       PAUSE_S = 3600 };                                // a sleep this long uses charge of its own

RTC_DATA_ATTR static uint32_t awake_ms = BATTERY_UNKNOWN * 1000;    // since the last saved reading
static uint32_t counted_at, due_ms = EVERY_MS;
static battery_reading_t now;
static int full;
// The next reading's number, which is also its place, and the first that was not accepted. Kept in deep sleep, so that waking needn't look for them.
RTC_DATA_ATTR static bool loaded;
RTC_DATA_ATTR static _Atomic uint32_t next, first;

bool battery_due(uint32_t ticks, bool slept) {
    if (!slept) awake_ms += ticks - counted_at;
    counted_at = ticks;
    if (awake_ms < due_ms) return false;
    due_ms = awake_ms + EVERY_MS;           // also when the gauge doesn't answer
    return true;
}

// MARK: - Flash

static uint8_t check_of(battery_reading_t r) {
    r.unsent = 1;
    r.check = 0;
    uint8_t sum = 0x5A;
    for (int i = 0; i < (int)sizeof r; i++) sum = sum * 31 + ((uint8_t *)&r)[i];
    return sum;
}
static int place(uint32_t number) { return number % KEPT * sizeof(battery_reading_t); }
static bool get(int slot, battery_reading_t *r) {
    return battery_read(slot * sizeof *r, r, sizeof *r) && r->check == check_of(*r) && r->number % KEPT == slot;
}
static bool get_number(uint32_t number, battery_reading_t *r) { return get(number % KEPT, r) && r->number == number; }
static bool blank(uint32_t number) {
    uint8_t bytes[sizeof(battery_reading_t)];
    if (!battery_read(place(number), bytes, sizeof bytes)) return false;
    for (int i = 0; i < (int)sizeof bytes; i++) if (bytes[i] != 0xFF) return false;
    return true;
}

static void load(void) {
    loaded = true;
    battery_reading_t r;
    int64_t newest = -1;
    for (int slot = 0; slot < KEPT; slot += PER_SECTOR) if (get(slot, &r) && r.number > newest) newest = r.number;
    if (newest < 0) return;
    for (int slot = newest % KEPT, end = slot + PER_SECTOR; slot < end; slot++) if (get(slot, &r) && r.number > newest) newest = r.number;
    uint32_t from = newest + 1;
    while (from && newest + 1 - from < KEPT && (!get_number(from - 1, &r) || r.unsent)) from--;
    first = from;
    // Power off can cut a write short: that place is left alone.
    uint32_t to = newest + 1;
    while (to % PER_SECTOR && !blank(to)) to++;
    next = to;
}

static void save(void) {
    now.number = next;
    now.awake = awake_ms / 1000 < BATTERY_UNKNOWN ? awake_ms / 1000 : BATTERY_UNKNOWN;
    now.unsent = 1;
    now.check = check_of(now);
    if (next % PER_SECTOR == 0 && !battery_erase(place(next))) return;
    if (!battery_write(place(next), &now, sizeof now)) return;
    next++;
    awake_ms = 0;
    due_ms = EVERY_MS;
}

void battery_saw(const battery_reading_t *reading, int whole) {
    if (!loaded) load();
    now = *reading;
    full = whole;
    battery_reading_t last;
    if (awake_ms >= EVERY_MS || !next || !get_number(next - 1, &last) || now.time - last.time >= APART_S) save();
}

int battery_unsent_count(void) { return next - first; }

int battery_unsent(battery_reading_t *readings, int most) {
    uint32_t end = next, from = first;
    int count = 0;
    if (end - from > KEPT) from = end - KEPT;
    for (; from < end && count < most; from++) if (get_number(from, &readings[count])) count++;
    if (!count) first = end;
    return count;
}

void battery_accepted(uint32_t number) {
    battery_reading_t r;
    first = number + 1;
    if (!get_number(number, &r)) return;
    r.unsent = 0;                           // flash can clear a bit without erasing
    battery_write(place(number), &r, sizeof r);
}

// MARK: - Time left

// Minutes until empty or full, from how the charge changed over the last minutes of the same use; -1 while that says too little.
static int minutes(void) {
    battery_reading_t last, old, before;
    if (!next || !get_number(next - 1, &last) || battery_app(&last) != battery_app(&now) || last.charging != now.charging) return -1;
    int seconds = 0, change = 0;
    for (old = last; (seconds < WINDOW_S || change < LEAST_MAH) && seconds < MOST_S && old.number && old.awake != BATTERY_UNKNOWN; old = before) {
        if (!get_number(old.number - 1, &before) || battery_app(&before) != battery_app(&now) || before.charging != now.charging) break;
        uint32_t apart = old.time - before.time;    // huge when the clock was set or lost
        if (apart > PAUSE_S) break;
        // Charged while asleep, or unplugged for a while: more than the gauge's own wavering.
        if (now.charging ? before.left > old.left + 1 : before.left + 1 < old.left) break;
        // It charges asleep too; what is left is counted in time of use.
        seconds += now.charging ? apart : old.awake;
        change = now.charging ? last.left - before.left : before.left - last.left;
    }
    int rest = now.charging ? full - now.left : now.left;
    if (seconds < LEAST_S || change < LEAST_MAH || rest < 0) return -1;
    return (rest * seconds / change + 30) / 60;
}

bool battery_words(char *words, int size) {
    int left = minutes(), n = snprintf(words, size, "%dmA", now.milliamps);
    if (left < 0) return false;
    n += snprintf(words + n, size - n, now.charging ? " \u00B7 full in " : " \u00B7 ");
    n += left < 100 ? snprintf(words + n, size - n, "%dm", left) : snprintf(words + n, size - n, "%dh%02d", left / 60, left % 60);
    if (!now.charging) snprintf(words + n, size - n, " left");
    return true;
}
