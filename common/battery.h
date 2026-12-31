// The battery: readings saved to flash, how long it still lasts, and what a tap on it says.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t number : 24, awake : 8;        // `awake` seconds of use since the one before, or BATTERY_UNKNOWN
    uint32_t time;                          // Unix time, or seconds since power-on while that is not known
    int16_t milliamps;                      // below 0 while it drains
    uint16_t millivolts : 14, third : 1, unsent : 1;     // `third`: adds 2 to `app`
    uint8_t left;                           // mAh
    uint8_t percent : 7, charging : 1;
    uint8_t brightness : 7, app : 1;        // 0 the home remote, 1 the Pocket 3 remote; with `third`, 3 the trackpad
    uint8_t check;
} battery_reading_t;
_Static_assert(sizeof(battery_reading_t) == 16, "as stored");
enum { BATTERY_UNKNOWN = 255, BATTERY_BYTES = 0x10000 };

static inline int battery_app(const battery_reading_t *reading) { return reading->third * 2 + reading->app; }

// Counts the time in use, unless the board `slept` since the last call. Whether to read the gauge now: about every 30 s of use.
bool battery_due(uint32_t ticks, bool slept);
// Takes what the gauge said and saves it when it is time. `full` is the whole charge in mAh.
void battery_saw(const battery_reading_t *reading, int full);
// E.g. "-61mA · 38m left". False while the time is not known.
bool battery_words(char *words, int size);

// The oldest readings Home Assistant hasn't accepted, on any thread.
int battery_unsent(battery_reading_t *readings, int most);
int battery_unsent_count(void);
void battery_accepted(uint32_t number);     // and all before it

// board.c or the simulator does these: flash that is erased 4096 bytes at a time.
bool battery_read(int at, void *data, int size);
bool battery_write(int at, const void *data, int size);
bool battery_erase(int at);
