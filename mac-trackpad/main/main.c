// Passes the fingers on to the Mac, and turns the screen off after a while as the home remote does.
#include "../../common/apps.h"
#include "../../common/boot.h"
#include "../../common/device.h"
#include "../../common/parts.h"
#include "../../common/platform.h"
#include "hid.h"
#include "pad.h"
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
    DIMMED_MS = 7000,                   // before the screen goes off
    HELD_MS = 120000,                   // a finger this long down is a lost release; dictation may hold one for long
    NAP_MS = 60000,                     // dark but still connected, so that the button brings it back at once
};

static TaskHandle_t ui_task;
static volatile bool pressed;
static bool finger_down;
static uint32_t down_at;
static lv_indev_t *touch;
static int brightness = -1;             // as the screen has it, -1 when it has forgotten

void wake_ui(void) { xTaskNotifyGive(ui_task); }
void IRAM_ATTR wake_ui_from_isr(void) {
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(ui_task, &woken);
    portYIELD_FROM_ISR(woken);
}
static void on_button(void *unused) { gpio_intr_disable(PIN_BUTTON); pressed = true; wake_ui_from_isr(); }
static uint32_t ticks(void) { return esp_timer_get_time() / 1000; }

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data) {
    static finger_t fingers[2];
    static int count;
    bool was_down = finger_down;
    board_touch_fingers(fingers, &count);
    finger_down = count;
    if (finger_down && !was_down) down_at = ticks();
    data->point = (lv_point_t){fingers[0].x, fingers[0].y};
    data->state = finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (ui_touch(fingers, count)) lv_display_trigger_activity(NULL);
}

static void light_screen(bool dimmed) {
    int percent = ui_brightness();
    if (dimmed) percent = LV_MAX(percent / 4, LV_MIN(percent, 3));
    if (percent != brightness) board_brightness(brightness = percent);
}

void platform_tick(void) { board_tick(); }
void platform_switch_app(int app) {
    hid_stop();
    board_switch_app(app);
    hid_resume();
    apps_say("Not installed");
}
void platform_battery(void) {
    battery_reading_t reading = {.third = 1, .app = 1, .time = time(NULL), .brightness = brightness < 0 ? ui_brightness() : brightness};
    int full;
    if (!board_battery(&reading, &full)) return;
    battery_saw(&reading, full);
    char words[40];
    battery_words(words, sizeof words);
    show_battery(reading.percent, reading.charging, words);
}
int recall(const char *name, int otherwise) {
    nvs_handle_t nvs;
    uint8_t value = otherwise;
    if (nvs_open("trackpad", NVS_READONLY, &nvs) != ESP_OK) return otherwise;
    nvs_get_u8(nvs, name, &value);
    nvs_close(nvs);
    return value;
}
void remember(const char *name, int value) {
    nvs_handle_t nvs;
    if (nvs_open("trackpad", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_u8(nvs, name, value) == ESP_OK) nvs_commit(nvs);
    nvs_close(nvs);
}

// Returns when the AI button turns the screen on again. After a minute it is deep sleep, which starts the app afresh.
static void go_to_sleep(void) {
    battery_due(ticks(), false);
    // Nothing may stay pressed on the Mac.
    pad_release();
    for (int i = 0; i < 50 && pad_send(); i++) vTaskDelay(pdMS_TO_TICKS(10));
    board_screen_off();
    while (!gpio_get_level(PIN_BUTTON)) vTaskDelay(pdMS_TO_TICKS(20));      // the press that got here
    gpio_intr_disable(PIN_TOUCH);
    gpio_intr_disable(PIN_BOOT);
    pressed = false;
    gpio_intr_enable(PIN_BUTTON);
    for (uint32_t began = ticks(), slept; !pressed && (slept = ticks() - began) < NAP_MS;) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(NAP_MS - slept) + 1);
    if (!pressed) { hid_stop(); board_deep_sleep(); }

    ui_refresh();
    board_screen_on();
    brightness = -1;
    lv_indev_wait_release(touch);           // a finger already on the glass presses nothing
    down_at = ticks();
    pressed = false;
    boot_forget();
    lv_display_trigger_activity(NULL);
    battery_due(ticks(), true);
    platform_battery();
}

void app_main(void) {
    ui_task = xTaskGetCurrentTaskHandle();
    // Never erased here: the Home Assistant remote keeps its token and the Wi-Fi password in it.
    esp_err_t error = nvs_flash_init();
    lv_init();
    lv_tick_set_cb(ticks);
    board_init();
    touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_mode(touch, LV_INDEV_MODE_EVENT);
    lv_indev_set_read_cb(touch, read_touch);
    rtc_gpio_deinit(PIN_BUTTON);
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PIN_BUTTON), .mode = GPIO_MODE_INPUT, .pull_up_en = true});
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_BUTTON, on_button, NULL);
    gpio_intr_disable(PIN_BUTTON);          // the press that woke it may still be held
    gpio_set_intr_type(PIN_BUTTON, GPIO_INTR_LOW_LEVEL);
    gpio_set_intr_type(PIN_TOUCH, GPIO_INTR_LOW_LEVEL);         // not the driver's edge, which a finger can pass unseen
    boot_start();
    ui_init();
    if (error) ui_wrong("No memory");
    else if (!hid_start()) ui_wrong("No Bluetooth");
    board_screen_on();
    light_screen(false);
    ESP_LOGW("trackpad", "first frame after %d ms, %d bytes free", (int)ticks(), (int)esp_get_free_heap_size());
    platform_battery();
    esp_pm_configure(&(esp_pm_config_t){.max_freq_mhz = 320, .min_freq_mhz = 40});
    lv_indev_wait_release(touch);

    for (;;) {
        if (battery_due(ticks(), false)) platform_battery();
        uint32_t boot_wait = boot_poll();
        lv_indev_read(touch);
        bool more = pad_send();
        ui_refresh();
        uint32_t next = lv_timer_handler();
        uint32_t idle = lv_display_get_inactive_time(NULL), off = ui_off_ms(), dim = off - DIMMED_MS;
        light_screen(idle >= dim);
        if (idle >= off || pressed || (finger_down && ticks() - down_at > HELD_MS)) {
            go_to_sleep();
            light_screen(false);
            continue;
        }
        uint32_t until = LV_MIN(next, (idle < dim ? dim : off) - idle);
        if (finger_down || more) until = LV_MIN(until, 8);
        else gpio_intr_enable(PIN_TOUCH);
        // Each is watched again only once it is up.
        if (gpio_get_level(PIN_BUTTON)) gpio_intr_enable(PIN_BUTTON); else until = LV_MIN(until, 50);
        until = LV_MIN(until, boot_wait);
        ulTaskNotifyTake(pdTRUE, LV_MAX(1, pdMS_TO_TICKS(until)));
    }
}
