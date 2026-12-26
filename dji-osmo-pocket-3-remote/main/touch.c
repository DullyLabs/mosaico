#include "touch.h"
#include "../../common/device.h"
#include "oft_motion.h"
#include "oft_touch_lease.h"
#include "oft_udp.h"
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static oft_touch_sample_t latest;
static oft_touch_region_t area;
static TaskHandle_t sampler;

void wake_ui_from_isr(void) {
    BaseType_t woken = pdFALSE;
    if (sampler) vTaskNotifyGiveFromISR(sampler, &woken);
    portYIELD_FROM_ISR(woken);
}

void touch_tilt_area(const lv_area_t *a, bool enabled) {
    portENTER_CRITICAL(&lock);
    area = (oft_touch_region_t){enabled, a->x1, a->y1, a->x2, a->y2, esp_timer_get_time()};
    portEXIT_CRITICAL(&lock);
}

static void sample(void *unused) {
    oft_lease_t lease = {0};
    TickType_t tick = xTaskGetTickCount();
    gpio_intr_enable(PIN_TOUCH);
    for (;; xTaskDelayUntil(&tick, pdMS_TO_TICKS(20))) {
        // Without an interrupt there is no news, and an old touch must not pass for a new one.
        bool news = ulTaskNotifyTake(pdTRUE, 0);
        int fingers = 0, x = 0, y = 0;
        if (news) {
            // On again before the read, so that a report during it is not lost.
            gpio_intr_enable(PIN_TOUCH);
            news = board_touch_read(&fingers, &x, &y);
        }
        int64_t now = esp_timer_get_time();
        portENTER_CRITICAL(&lock);
        if (news) {
            // A release keeps the place, which is where LVGL clicks.
            latest = (oft_touch_sample_t){true, fingers, fingers ? x : latest.x, fingers ? y : latest.y, now};
        }
        oft_touch_sample_t s = latest;
        oft_touch_region_t r = area;
        portEXIT_CRITICAL(&lock);

        oft_udp_snapshot_t udp;
        oft_udp_snapshot(&udp);
        if (!udp.head_mode || udp.state != OFT_UDP_READY || udp.action_busy || udp.settings_busy || !udp.head_sensor_ready) r.enabled = false;
        unsigned action = oft_touch_lease_step(&lease, s, r, now);
        if (action == OFT_LEASE_RELEASE) { oft_udp_head_hold(false, false); oft_motion_head_ack(false); }
        else if (news && action != OFT_LEASE_NONE) {
            oft_udp_head_hold(true, action == OFT_LEASE_PRESS);
            if (action == OFT_LEASE_PRESS) oft_motion_head_ack(true);
        }
    }
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data) {
    static bool blocked;
    portENTER_CRITICAL(&lock);
    oft_touch_sample_t s = latest;
    portEXIT_CRITICAL(&lock);
    bool fresh = s.valid && esp_timer_get_time() - s.at < 100000;
    // Two fingers, or a panel gone quiet: cancelled rather than clicked, until the finger lifts.
    if (!fresh || s.count > 1) {
        bool pressed = lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED;
        if (pressed || (fresh && s.count)) blocked = true;
        if (pressed) lv_indev_wait_release(indev);
    }
    if (fresh && !s.count) blocked = false;
    data->state = fresh && s.count == 1 && !blocked ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->point = (lv_point_t){s.x, s.y};
}

lv_indev_t *touch_start(void) {
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_touch);
    lv_timer_set_period(lv_indev_get_read_timer(indev), 20);
    xTaskCreatePinnedToCoreWithCaps(sample, "touch", 4096, NULL, 5, &sampler, 0, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA);
    return indev;
}
