// The screens: the trackpad with its buttons, and the settings.
#pragma once
#include "../../common/device.h"
#include <lvgl.h>

void ui_init(void);
void ui_wrong(const char *wrong);
void ui_refresh(void);                  // after the connection or a finger changed
bool ui_touch(const finger_t *fingers, int count);      // whether a finger is on something of the trackpad's
void ui_show_settings(void);            // or back from them
void ui_show_apps(void);
int ui_brightness(void);                // percent
int ui_off_ms(void);

// main.c or the simulator does these.
int recall(const char *name, int otherwise);    // small numbers that survive a power-off
void remember(const char *name, int value);
