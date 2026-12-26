#pragma once
#include <stdbool.h>

bool wifi_has_saved(void);
bool wifi_start(void);                  // false when no network was ever joined
void wifi_stop(void);
void wifi_poll(void);                   // hands scan results and failures to the screens
