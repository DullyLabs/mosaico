// Starts the screen, the radios and the live preview, then runs the screens.
#include "../../common/device.h"
#include "../../common/platform.h"
#include "oft_ble.h"
#include "oft_capture.h"
#include "oft_motion.h"
#include "oft_network.h"
#include "oft_udp.h"
#include "oft_video.h"
#include "touch.h"
#include "ui.h"
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>

enum {
    BRIGHT = 60, DIM = 25,      // percent
    DIM_MS = 60000,
    OFF_MS = 180000,            // without a camera; with one the picture stays
    BATTERY_MS = 10000,
};

static volatile bool boot_held;

static uint32_t ticks(void) { return esp_timer_get_time() / 1000; }

// Apart from the screens, as a redraw can outlast a quick press.
static void watch_buttons(void *unused) {
    // Held since the start, neither counts.
    oft_button_filter_t filter = {.blocked = true};
    bool counted = true;
    int64_t boot_up = 0;
    for (;; vTaskDelay(pdMS_TO_TICKS(10))) {
        int64_t now = esp_timer_get_time();
        if (oft_button_step(&filter, !gpio_get_level(PIN_BUTTON), now)) oft_udp_shutter(now);
        if (gpio_get_level(PIN_BOOT)) { boot_up = now; counted = false; }
        else if (!counted && now - boot_up >= HOLD_MS * 1000) counted = boot_held = true;
    }
}

void platform_tick(void) { board_tick(); }
void platform_switch_app(int app) {
    oft_motion_stop();
    board_switch_app(app);
}

static void show_battery(void) {
    int percent, milliamps, microamp_hours;
    if (board_battery(&percent, &milliamps, &microamp_hours)) ui_set_battery(percent, milliamps > 0);
}

void app_main(void) {
    // Never erased here: the Home Assistant remote keeps its token and the Wi-Fi password in it.
    esp_err_t error = nvs_flash_init();
    lv_init();
    lv_tick_set_cb(ticks);
    board_init();
    rtc_gpio_deinit(PIN_BUTTON);
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PIN_BUTTON) | BIT64(PIN_BOOT), .mode = GPIO_MODE_INPUT, .pull_up_en = true});
    ui_init();
    board_screen_on();
    board_brightness(BRIGHT);
    ESP_LOGW("pocket3", "first frame after %d ms", (int)ticks());
    touch_start();
    show_battery();

    if (!error) error = oft_network_start();
    if (!error) error = oft_ble_start();
    if (!error) error = oft_udp_start();
    if (!error) oft_video_start();
    oft_motion_start();
    if (error) ESP_LOGE("pocket3", "start: 0x%x", error);
    xTaskCreatePinnedToCore(watch_buttons, "buttons", 3072, NULL, 5, NULL, 0);

    vTaskPrioritySet(NULL, 3);          // above decoding: a late screen lets go of the gimbal
    bool dimmed = false;
    for (uint32_t battery_at = ticks();;) {
        if (boot_held) { boot_held = false; ui_show_apps(); }
        uint32_t next = lv_timer_handler(), idle = lv_display_get_inactive_time(NULL);
        if ((idle < DIM_MS) == dimmed) { dimmed = idle >= DIM_MS; board_brightness(dimmed ? DIM : BRIGHT); }
        if (idle >= OFF_MS && !ui_is_connected()) { board_screen_off(); oft_motion_stop(); board_deep_sleep(); }
        if (ticks() - battery_at > BATTERY_MS) { battery_at = ticks(); show_battery(); }
        // A tick is 10 ms here, and less would not wait at all.
        vTaskDelay(LV_MAX(1, pdMS_TO_TICKS(LV_MIN(next, 20))));
    }
}
