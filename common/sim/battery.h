// A Mosaico's battery on a Mac: a gauge that counts whole mAh, and flash that only clears bits until it is erased. Include it once.
#pragma once
#include "../battery.h"
#include "../platform.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint8_t stored[BATTERY_BYTES];
static bool stored_ready;
static uint8_t *flash_at(int at) {
    if (!stored_ready) { stored_ready = true; memset(stored, 0xFF, sizeof stored); }
    return stored + at;
}
bool battery_read(int at, void *data, int size) { memcpy(data, flash_at(at), size); return true; }
bool battery_write(int at, const void *data, int size) {
    for (int i = 0; i < size; i++) flash_at(at)[i] &= ((const uint8_t *)data)[i];
    return true;
}
bool battery_erase(int at) { memset(flash_at(at), 0xFF, 4096); return true; }

static double charge = 53;
static int current = -100, used_s;
static battery_reading_t gauge(int app) {
    return (battery_reading_t){.time = 1800000000 + used_s, .app = app == 1, .third = app == 2, .milliamps = current, .millivolts = 3800, .left = charge, .percent = charge / 65 * 100, .charging = current > 0, .brightness = 60};
}
// Whether the line was: drain MILLIAMPS SECONDS, the current being below 0 while it drains.
static bool battery_command(const char *word, int milliamps, int seconds) {
    if (strcmp(word, "drain")) return false;
    current = milliamps;
    for (int i = 0; i < seconds; i++) {
        used_s++;
        charge += milliamps / 3600.0;
        if (battery_due(used_s * 1000, false)) platform_battery();
    }
    return true;
}
