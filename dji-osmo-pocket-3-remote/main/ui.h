// The Pocket 3 remote's screens: the picture with a joystick, the camera's settings, and connecting.
#pragma once
#include <stdbool.h>

void ui_init(void);
void ui_poll(void);
void ui_set_battery(int percent, bool charging);
void ui_set_battery_detail(const char *words);          // what a tap on it shows, e.g. "-95mA · 38 min left"
// Stops the gimbal and lists the apps.
void ui_show_apps(void);
// The app's own settings, or back from them.
void ui_show_settings(void);
// AI held down: does what Settings says.
void ui_held_ai(void);
int ui_brightness(void);                // percent
// Connected, or on the way there without having to be asked again, or with a run of photos waiting for the camera.
bool ui_is_connected(void);

// main.c or the simulator does these: small numbers that survive a power-off.
int recall(const char *name, int otherwise);
void remember(const char *name, int value);
