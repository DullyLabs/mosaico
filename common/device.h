#pragma once
#include "battery.h"
#include <stdbool.h>

// Wakes the main loop from any task, or from an interrupt.
void wake_ui(void);
void wake_ui_from_isr(void);

// board.c
enum { PIN_TOUCH = 6, PIN_BUTTON = 7, PIN_BOOT = 61,
       HOLD_MS = 500 };                 // BOOT down this long lists the apps
void board_init(void);                  // the screen stays dark until `board_brightness`
void board_brightness(int percent);
void board_screen_off(void);
void board_screen_on(void);              // after drawing what changed
typedef struct { int id, x, y; } finger_t;
bool board_touch_fingers(finger_t fingers[2], int *count);     // as below, with each finger's own number while it stays down
bool board_touch_read(int *fingers, int *x, int *y);  // whether the panel had news; without any, the last touch stands
void board_deep_sleep(void);            // until the AI button; never returns
void board_switch_app(int app);         // restarts into the one in ota partition `app`; returns only if it is empty
void board_tick(void);                  // one short buzz
struct i2c_master_bus_t *board_i2c(void);
bool board_battery(battery_reading_t *reading, int *full);    // the gauge's part of it; false when it doesn't answer
