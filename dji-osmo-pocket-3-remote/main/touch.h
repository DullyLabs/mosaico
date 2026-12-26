#pragma once
#include <lvgl.h>
#include <stdbool.h>
// Reads the panel in a task of its own, so that a slow redraw never lets go of the gimbal, and feeds LVGL from it.
lv_indev_t *touch_start(void);
bool touch_is_active(void);
// Where a finger held for a second aims the camera by tilting. The screens renew it all the time; it ends by itself.
void touch_tilt_area(const lv_area_t *area, bool enabled);
