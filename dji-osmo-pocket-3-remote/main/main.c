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
#include <esp_attr.h>
#include <esp_log.h>
#include <esp_pm.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <time.h>

enum {
    DIM = 25,                   // percent, at most
    DIM_MS = 60000,
    OFF_MS = 180000,            // without a camera; with one the picture stays
};

static TaskHandle_t ui_task, btn_task;
static volatile bool ai_held, boot_clicked, boot_held;

void wake_ui(void) { if (ui_task) xTaskNotifyGive(ui_task); }
static uint32_t ticks(void) { return esp_timer_get_time() / 1000; }

static void IRAM_ATTR on_btn(void *pin) {
    gpio_intr_disable((gpio_num_t)(intptr_t)pin);
    BaseType_t woken = pdFALSE;
    if (btn_task) vTaskNotifyGiveFromISR(btn_task, &woken);
    portYIELD_FROM_ISR(woken);
}

// Apart from the screens, as a redraw can outlast a quick press.
static void watch_buttons(void *unused) {
    oft_button_filter_t ai = {.blocked = true}, boot = {.blocked = true};      // held since the start, neither counts
    for (;;) {
        int64_t now = esp_timer_get_time();
        bool ai_down = !gpio_get_level(PIN_BUTTON), boot_down = !gpio_get_level(PIN_BOOT);
        switch (oft_button_step(&ai, ai_down, now)) {
        case OFT_BUTTON_CLICK: oft_udp_shutter(now); break;
        case OFT_BUTTON_HELD: ai_held = true; wake_ui(); break;
        default: break;
        }
        switch (oft_button_step(&boot, boot_down, now)) {
        case OFT_BUTTON_CLICK: boot_clicked = true; wake_ui(); break;
        case OFT_BUTTON_HELD: boot_held = true; wake_ui(); break;
        default: break;
        }
        if (!ai_down && !boot_down && !ai.down && !boot.down && !ai.pressed && !boot.pressed && !ai.blocked && !boot.blocked) {
            gpio_intr_enable(PIN_BUTTON);
            gpio_intr_enable(PIN_BOOT);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        } else vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void platform_tick(void) { board_tick(); }
void platform_switch_app(int app) {
    oft_motion_stop();
    board_switch_app(app);
}

int recall(const char *name, int otherwise) {
    nvs_handle_t nvs;
    uint8_t value = otherwise;
    if (nvs_open("oft_mosaico", NVS_READONLY, &nvs) != ESP_OK) return otherwise;
    nvs_get_u8(nvs, name, &value);
    nvs_close(nvs);
    return value;
}
void remember(const char *name, int value) {
    nvs_handle_t nvs;
    if (nvs_open("oft_mosaico", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_u8(nvs, name, value) == ESP_OK) nvs_commit(nvs);
    nvs_close(nvs);
}

static int brightness;
static void show_battery(void) {
    battery_reading_t reading = {.app = 1, .time = time(NULL), .brightness = brightness};
    int full;
    if (!board_battery(&reading, &full)) return;
    battery_saw(&reading, full);
    char words[40];
    battery_words(words, sizeof words);
    ui_set_battery(reading.percent, reading.charging);
    ui_set_battery_detail(words);
}
void platform_battery(void) { show_battery(); }

void app_main(void) {
    ui_task = xTaskGetCurrentTaskHandle();
    // Never erased here: the Home Assistant remote keeps its token and the Wi-Fi password in it.
    esp_err_t error = nvs_flash_init();
    lv_init();
    lv_tick_set_cb(ticks);
    board_init();
    rtc_gpio_deinit(PIN_BUTTON);
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PIN_BUTTON) | BIT64(PIN_BOOT), .mode = GPIO_MODE_INPUT, .pull_up_en = true, .intr_type = GPIO_INTR_LOW_LEVEL});
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_BUTTON, on_btn, (void *)(intptr_t)PIN_BUTTON);
    gpio_isr_handler_add(PIN_BOOT, on_btn, (void *)(intptr_t)PIN_BOOT);
    gpio_intr_disable(PIN_BUTTON);
    gpio_intr_disable(PIN_BOOT);
    ui_init();
    board_screen_on();
    board_brightness(brightness = ui_brightness());
    ESP_LOGW("pocket3", "first frame after %d ms", (int)ticks());
    lv_indev_t *touch = touch_start();
    show_battery();

    if (esp_pm_configure(&(esp_pm_config_t){.max_freq_mhz = 320, .min_freq_mhz = 40})) ESP_LOGE("pocket3", "the processor cannot slow down");
    if (!error) error = oft_network_start();
    if (!error) error = oft_ble_start();
    if (!error) error = oft_udp_start();
    if (!error) oft_video_start();
    oft_motion_start();
    if (error) ESP_LOGE("pocket3", "start: 0x%x", error);
    xTaskCreatePinnedToCore(watch_buttons, "buttons", 3072, NULL, 5, &btn_task, 0);

    vTaskPrioritySet(NULL, 3);          // above decoding: a late screen lets go of the gimbal
    for (;;) {
        if (battery_due(ticks(), false)) show_battery();
        if (boot_held) { boot_held = false; ui_show_apps(); }
        if (boot_clicked) { boot_clicked = false; ui_show_settings(); }
        if (ai_held) { ai_held = false; ui_held_ai(); }
        lv_indev_read(touch);
        oft_video_lock();
        ui_poll();
        uint32_t next = lv_timer_handler();
        oft_video_unlock();
        uint32_t idle = lv_display_get_inactive_time(NULL);
        int wanted = idle < DIM_MS ? ui_brightness() : LV_MIN(DIM, ui_brightness());
        if (wanted != brightness) board_brightness(brightness = wanted);
        if (idle >= OFF_MS && !ui_is_connected()) { board_screen_off(); oft_motion_stop(); board_deep_sleep(); }
        uint32_t wait = next;
        if (touch_is_active() && wait > 20) wait = 20;
        ulTaskNotifyTake(pdTRUE, LV_MAX(1, pdMS_TO_TICKS(wait)));
    }
}
