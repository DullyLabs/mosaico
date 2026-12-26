// The list of apps that holding BOOT opens, the same in every app.
#pragma once
#include "parts.h"

// `current` is this app's place in the list, which is in the order of the ota partitions.
void apps_build(lv_obj_t *screen, int current, lv_event_cb_t back, void (*pick)(int app));
void apps_say(const char *words);       // beside the app picked last
