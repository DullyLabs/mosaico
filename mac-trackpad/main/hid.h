// A Bluetooth mouse and keyboard, which any Mac takes without extra software.
#pragma once
#include <stdbool.h>

enum { LEFT_BUTTON = 1, RIGHT_BUTTON = 2 };
typedef enum { HID_NEW, HID_AWAY, HID_READY } hid_state_t;      // never paired, paired but not connected, connected

bool hid_start(void);
void hid_stop(void);                    // lets go of the Mac, before a sleep or a restart
void hid_resume(void);                  // when that did not happen
hid_state_t hid_state(void);
// Both return false when nothing was sent, as Bluetooth is busy or not connected: try again.
bool hid_mouse(int buttons, int dx, int dy, int wheel, int pan);
bool hid_dictate(bool down);            // the right Command key
