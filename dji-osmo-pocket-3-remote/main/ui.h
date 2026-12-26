// The Pocket 3 remote's screens: the picture with a joystick, the camera's settings, and connecting.
#pragma once
#include <stdbool.h>

void ui_init(void);
void ui_set_battery(int percent, bool charging);
// Stops the gimbal, lets go of the camera, then restarts into the Home Assistant remote.
void ui_leave(void);
// Connected, or on the way there without having to be asked again.
bool ui_is_connected(void);
