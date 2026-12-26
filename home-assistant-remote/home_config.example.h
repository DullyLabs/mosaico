// A made-up home, which the simulator and the emulator use. Copy this to home_config.h, which git ignores, and fill in yours.
#pragma once

#define HA_HOST "192.168.1.2"
#define MAIN_LIGHT_ID "light.desk"
#define MAIN_LIGHT_NAME "Desk"
#define SIDE_LIGHT_ID "light.shelf"
#define SIDE_LIGHT_NAME "Shelf"
#define AC_ID "climate.example"
#define AC_TIMER_ID "timer.example_off"           // a timer helper; an automation of yours turns the aircon off when it ends
#define ROOM_SENSOR_ID "sensor.example_temperature"        // temperature

// What each preset sets. Daylight is the main light alone.
#define LIGHT_PRESET_VALUES \
    [DAYLIGHT] = {.on = true, .bri = 255, .colored = true, .hue = 180, .sat = 0}, \
    [EVENING] = {.on = true, .bri = 138, .kelvin = 2267}, \
    [NIGHT_LIGHT] = {.on = true, .bri = 5, .colored = true, .hue = 21, .sat = 100}, \
    [RED] = {.on = true, .bri = 5, .colored = true, .hue = 0, .sat = 100},
enum { DAY_TEMP = 25, SLEEP_TEMP = 23, HEAT_TEMP = 24 };
