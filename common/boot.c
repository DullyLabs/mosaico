#include "boot.h"
#include "device.h"
#include <driver/gpio.h>
#include <esp_attr.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <lvgl.h>

// Its contacts bounce, so what follows a press or a release too soon is still the same one.
enum { BOUNCE_MS = 30, APART_MS = 200 };

static volatile bool fired;
static bool waits;                      // for it to be let go or held long enough
static uint32_t since, up_at, ended;    // `up_at` is 0 while it is down

__attribute__((weak)) void boot_pressed(void) { ui_show_settings(); }
__attribute__((weak)) void boot_held(void) { ui_show_apps(); }

// Only a level wakes the chip from light sleep, so the interrupt turns itself off until BOOT is up again.
static void IRAM_ATTR on_boot(void *loop) {
    BaseType_t woken = pdFALSE;
    gpio_intr_disable(PIN_BOOT);
    fired = true;
    vTaskNotifyGiveFromISR(loop, &woken);
    portYIELD_FROM_ISR(woken);
}

void boot_forget(void) { fired = waits = false; }

void boot_start(void) {
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PIN_BOOT), .mode = GPIO_MODE_INPUT, .pull_up_en = true});
    gpio_isr_handler_add(PIN_BOOT, on_boot, xTaskGetCurrentTaskHandle());
    gpio_intr_disable(PIN_BOOT);
    gpio_set_intr_type(PIN_BOOT, GPIO_INTR_LOW_LEVEL);
}

uint32_t boot_poll(void) {
    bool down = !gpio_get_level(PIN_BOOT);
    uint32_t at = esp_timer_get_time() / 1000;
    if (fired) {
        fired = false;
        if (!waits && at - ended > APART_MS) {
            waits = true;
            since = at;
            up_at = 0;
            lv_display_trigger_activity(NULL);
        }
    } else if (down && !waits) ended = at;
    if (down) up_at = 0; else if (!up_at) up_at = at;
    if (waits && (down ? at - since >= HOLD_MS : at - up_at >= BOUNCE_MS)) {
        waits = false;
        ended = at;
        lv_indev_wait_release(lv_indev_get_next(NULL));     // a finger on the glass must not press what the new screen puts under it
        if ((down ? at : up_at) - since >= HOLD_MS) boot_held(); else boot_pressed();
    }
    if (!down) gpio_intr_enable(PIN_BOOT);
    return waits ? 20 : down ? 50 : UINT32_MAX;
}
