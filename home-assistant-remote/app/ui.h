// The screens: Home, Lights, one light, Aircon, Mode & Fan, Off Timer, Settings, Wi-Fi and the apps.
#pragma once
#include "home.h"

// Draws the first screen on the default LVGL display.
void ui_init(void);
// Shows the home as it is now. Call on LVGL's thread after `changed`.
void ui_refresh(void);
void ui_go_home(void);                  // under the list of apps while that is open
// Turns off the lights and the aircon, and shows it on Home. Does nothing during Wi-Fi setup.
void ui_all_off(void);
void ui_show_apps(void);

typedef struct { int32_t period; uint8_t brightness, off_seconds, buzz; } settings_t;   // brightness in percent, 0 for the usual one
extern settings_t ui_settings;
int ui_brightness(void);                // for the time it is now, in percent
// `percent` is -1 when not known.
void ui_set_battery(int percent, bool charging);
// What a tap on the battery shows, to measure the real drain, e.g. "-61mA · slept 9h -2mAh".
void ui_set_battery_detail(const char *words);
bool ui_is_setting_up(void);

// Wi-Fi setup: list what is near, then `ui_wifi_failed` or a call of `ui_go_home`.
void ui_show_wifi(void);
void ui_wifi_found(const char *const *names, int count);
void ui_wifi_failed(void);

// Called by the screens; the device or the simulator does them.
void platform_wifi_scan(void);
void platform_wifi_resume(void);        // back to the network that was joined before
void platform_wifi_join(const char *name, const char *password);
