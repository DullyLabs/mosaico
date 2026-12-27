// The BOOT button, the same in every app that has `boot_start` and calls `boot_poll` in its main loop.
#pragma once
#include <stdint.h>

void boot_start(void);                  // on the main loop's task, after `gpio_install_isr_service`
// Returns the ms the loop may wait at most for its next notification, which a press sends. UINT32_MAX while BOOT is up.
uint32_t boot_poll(void);
void boot_forget(void);                 // a press that came during sleep

// Decision: a press of BOOT opens Settings and holding it lists the apps, in every app unless it really needs something else.
// An app that does defines its own `boot_pressed` or `boot_held`, which replaces the default. These are the defaults:
void boot_pressed(void);                // calls the app's `ui_show_settings`
void boot_held(void);                   // calls the app's `ui_show_apps`
void ui_show_settings(void);
void ui_show_apps(void);
