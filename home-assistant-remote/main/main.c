// Powers the screens: awake for seconds, light sleep for a minute, then deep sleep.
#include "../../common/device.h"
#include "../../common/platform.h"
#include "../app/ui.h"
#include "wifi.h"
#if CONFIG_FAKE_HOME
#include "../sim/fake_ha.h"
#endif
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_attr.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_pm.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lvgl.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <pthread.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

enum {
    DIMMED_MS = 7000,                   // before the screen goes off
    TYPING_MS = 120000,                 // before the screen goes off during Wi-Fi setup
    FINISH_MS = 2500,                   // for changes still on their way
    HELD_MS = 30000,                    // a finger this long down is a lost release
    NAP_S = 60,                         // in light sleep, where the button wakes it at once
};

RTC_DATA_ATTR static home_t saved;
RTC_DATA_ATTR static settings_t kept;
RTC_DATA_ATTR static struct { time_t at; int left; } slept;
static TaskHandle_t ui_task;
static volatile bool dirty, pressed, boot_pressed;
static bool boot_waits;                 // for BOOT to be let go or held long enough
static bool setting_up;
static int finger_x, finger_y;
static bool finger_down;
static uint32_t down_at;
static lv_indev_t *touch;

void wake_ui(void) { xTaskNotifyGive(ui_task); }
void IRAM_ATTR wake_ui_from_isr(void) {
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(ui_task, &woken);
    portYIELD_FROM_ISR(woken);
}
// Only a level wakes the chip from light sleep, so each interrupt turns itself off until `watch_pins`.
static void on_button(void *unused) { gpio_intr_disable(PIN_BUTTON); pressed = true; wake_ui_from_isr(); }
static void on_boot(void *unused) { gpio_intr_disable(PIN_BOOT); boot_pressed = true; wake_ui_from_isr(); }
static void home_changed(void) { dirty = true; wake_ui(); }
static uint32_t ticks(void) { return esp_timer_get_time() / 1000; }

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data) {
    bool was_down = finger_down;
    int fingers;
    board_touch_read(&fingers, &finger_x, &finger_y);
    finger_down = fingers;
    if (finger_down && !was_down) down_at = ticks();
    data->point = (lv_point_t){finger_x, finger_y};
    data->state = finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// Whether both buttons are watched again: not while one is still down. Nor is the touch while a finger is.
static bool watch_pins(void) {
    bool up = gpio_get_level(PIN_BUTTON), boot_up = gpio_get_level(PIN_BOOT);
    if (up) gpio_intr_enable(PIN_BUTTON);
    if (boot_up) gpio_intr_enable(PIN_BOOT);
    if (!finger_down) gpio_intr_enable(PIN_TOUCH);
    return up && boot_up;
}

// Decision: a press of BOOT opens Settings and holding it lists the apps.
static void read_boot(void) {
    static uint32_t since, up_at, ended;    // `up_at` is 0 while it is down
    // Its contacts bounce, so what follows a press or a release too soon is still the same one.
    enum { BOUNCE_MS = 30, APART_MS = 200 };
    bool down = !gpio_get_level(PIN_BOOT);
    uint32_t at = ticks();
    if (boot_pressed) {
        boot_pressed = false;
        if (!boot_waits && at - ended > APART_MS) {
            boot_waits = true;
            since = at;
            up_at = 0;
            lv_display_trigger_activity(NULL);
        }
    } else if (down && !boot_waits) ended = at;
    if (down) up_at = 0; else if (!up_at) up_at = at;
    if (!boot_waits || (down ? at - since < HOLD_MS : at - up_at < BOUNCE_MS)) return;
    boot_waits = false;
    ended = at;
    lv_indev_wait_release(touch);           // a finger on the glass must not press what the new screen puts under it
    if ((down ? at : up_at) - since >= HOLD_MS) ui_show_apps(); else ui_show_settings();
}

static int brightness = -1;             // as the screen has it, -1 when it has forgotten
static void light_screen(bool dimmed) {
    int percent = ui_brightness();
    if (dimmed) percent = LV_MAX(percent / 4, LV_MIN(percent, 3));
    if (percent != brightness) board_brightness(brightness = percent);
}

void platform_tick(void) { if (ui_settings.buzz) board_tick(); }

static void finish_changes(void) {
    for (int waited = 0; !home_is_idle() && waited < FINISH_MS; waited += 50) vTaskDelay(pdMS_TO_TICKS(50));
}
void platform_switch_app(int app) {
    finish_changes();
    // The clock runs on through the restart, and the camera remote has no other way to know the time.
    int skew = home_view().home.skew;
    if (skew) settimeofday(&(struct timeval){.tv_sec = time(NULL) + skew}, NULL);
    board_switch_app(app);
    if (skew) settimeofday(&(struct timeval){.tv_sec = time(NULL) - skew}, NULL);
}

static void show_battery(void) {
    battery_reading_t reading = {.app = 0, .time = time(NULL) + home_view().home.skew, .brightness = brightness < 0 ? ui_brightness() : brightness};
    int full;
    if (!board_battery(&reading, &full)) return;
    battery_saw(&reading, full);
    // Worked out once, on waking from deep sleep.
    static char asleep[32];
    int hours = slept.at ? (time(NULL) - slept.at) / 3600 : 0;
    slept.at = 0;
    if (hours) snprintf(asleep, sizeof asleep, " \u00B7 slept %dh -%dmAh", hours, slept.left - reading.left);
    char detail[64];
    if (!battery_words(detail, sizeof detail)) strcat(detail, asleep);
    ui_set_battery_detail(detail);
    ui_set_battery(reading.percent, reading.charging);
}
void platform_battery(void) { show_battery(); }

static ha_config_t load_config(void) {
    ha_config_t config = {.host = HA_HOST, .port = 8123};
#if CONFIG_FAKE_HOME
    fake_ha_shift = 1800000000;             // a home that knows the time, which the emulator doesn't
    fake_ha_start(8123);
    snprintf(config.host, sizeof config.host, "127.0.0.1");
#else
    nvs_handle_t nvs;
    if (nvs_open("ha", NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_str(nvs, "token", config.token, &(size_t){sizeof config.token});
        nvs_close(nvs);
    }
#endif
    return config;
}

static void sleep_deep(void) {
    battery_reading_t reading;
    slept.at = board_battery(&reading, &(int){0}) ? time(NULL) : 0;
    slept.left = reading.left;
    board_deep_sleep();
}

static void go_to_sleep(void) {
    battery_due(ticks(), false);
    board_screen_off();
    home_set_awake(false);
    finish_changes();
    home_pause();
    saved = home_view().home;
    kept = ui_settings;
    if (ui_is_setting_up()) ui_go_home();
    wifi_stop();
    // The press that got here must end first, or it would wake it again.
    while (!gpio_get_level(PIN_BUTTON)) vTaskDelay(pdMS_TO_TICKS(20));

    // It still wakes it, but must not call `on_button` for that.
    gpio_intr_disable(PIN_BUTTON);
    // Decision: a dark screen ignores BOOT and touch, as asked: a stray brush woke it and pressed things.
    gpio_intr_disable(PIN_TOUCH);
    gpio_wakeup_disable(PIN_TOUCH);
    gpio_intr_disable(PIN_BOOT);
    gpio_wakeup_disable(PIN_BOOT);
    esp_sleep_enable_timer_wakeup(NAP_S * 1000000ULL);
    // It refuses to sleep when the button is pressed at that very moment.
    bool by_hand = esp_light_sleep_start() != ESP_OK || (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_GPIO));
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    if (!by_hand) sleep_deep();

    wifi_start();
    home_set_awake(true);
    ui_refresh();
    board_screen_on();
    brightness = -1;
    // A finger already on the glass presses nothing.
    lv_indev_wait_release(touch);
    down_at = ticks();
    gpio_wakeup_enable(PIN_TOUCH, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable(PIN_BOOT, GPIO_INTR_LOW_LEVEL);
    pressed = boot_pressed = boot_waits = false;
    lv_display_trigger_activity(NULL);
    battery_due(ticks(), true);
    show_battery();
}

static void *start_wifi(void *unused) { setting_up = !wifi_start(); return NULL; }

void app_main(void) {
    ui_task = xTaskGetCurrentTaskHandle();
    bool woke = esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_EXT1);
    if (nvs_flash_init() != ESP_OK) { nvs_flash_erase(); nvs_flash_init(); }
    ESP_ERROR_CHECK(esp_netif_init());
    ha_config_t config = load_config();
    home_init(&config, woke ? &saved : NULL, home_changed);
    if (woke) ui_settings = kept;
    // Beside the screen's start-up, which is mostly waiting.
    setting_up = !wifi_has_saved();
    pthread_t wifi;
    pthread_create(&wifi, NULL, start_wifi, NULL);
    home_start_threads();

    lv_init();
    lv_tick_set_cb(ticks);
    board_init();
    touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_mode(touch, LV_INDEV_MODE_EVENT);
    lv_indev_set_read_cb(touch, read_touch);
    rtc_gpio_deinit(PIN_BUTTON);
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PIN_BUTTON) | BIT64(PIN_BOOT), .mode = GPIO_MODE_INPUT, .pull_up_en = true});
    // The touch driver has done this already, unless the touch chip was not found.
    gpio_install_isr_service(0);
    gpio_isr_handler_add(PIN_BUTTON, on_button, NULL);
    gpio_intr_disable(PIN_BUTTON);          // the press that woke it may still be held
    gpio_isr_handler_add(PIN_BOOT, on_boot, NULL);
    gpio_intr_disable(PIN_BOOT);
    gpio_wakeup_enable(PIN_BUTTON, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable(PIN_BOOT, GPIO_INTR_LOW_LEVEL);
    gpio_wakeup_enable(PIN_TOUCH, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();

    // Not before `board_init` has marked the pins that must hold: sleep would cut the screen off as it starts.
    esp_pm_configure(&(esp_pm_config_t){.max_freq_mhz = 320, .min_freq_mhz = 40, .light_sleep_enable = true});
    ui_init();
    if (setting_up) { pthread_join(wifi, NULL); ui_show_wifi(); }
    board_screen_on();
    light_screen(false);
    ESP_LOGW("home", "first frame after %d ms, %d bytes free", (int)ticks(), (int)esp_get_free_heap_size());
    if (!setting_up) pthread_join(wifi, NULL);
    show_battery();
    lv_indev_wait_release(touch);           // a finger already on the glass presses nothing

    for (;;) {
        uint32_t began = ticks();
        if (dirty) { dirty = false; ui_refresh(); }
        // Only when something else has woken it: this never does.
        if (battery_due(ticks(), false)) show_battery();
        wifi_poll();
        read_boot();
        lv_indev_read(touch);
        uint32_t next = lv_timer_handler();
        uint32_t idle = lv_display_get_inactive_time(NULL), off = ui_is_setting_up() ? TYPING_MS : ui_settings.off_seconds * 1000, dim = off - DIMMED_MS;
        light_screen(idle >= dim);
        if (idle >= off || pressed || (finger_down && ticks() - down_at > HELD_MS)) {
            pressed = false;
            go_to_sleep();
            light_screen(false);
            continue;
        }
        // Nothing moves on its own, so the chip sleeps until a touch, an answer or the next dimming.
        uint32_t until = (idle < dim ? dim : off) - idle;
        uint32_t took = ticks() - began;
        if (finger_down) until = LV_MIN(until, took < 16 ? 16 - took : 1);     // 60 frames a second
        if (next < until) until = next;
        if (!watch_pins() && until > 50) until = 50;
        if (boot_waits && until > 20) until = 20;
        ulTaskNotifyTake(pdTRUE, LV_MAX(1, pdMS_TO_TICKS(until)));
    }
}
