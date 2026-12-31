// ESP-Mosaico V1.2: pins and start-up values from Espressif's board package (github.com/esp-mosaico/esp-mosaico-bsp).
#include "device.h"
#include <bq27220.h>
#include <driver/gpio.h>
#include <driver/i2c_master.h>
#include <driver/ledc.h>
#include <driver/spi_master.h>
#include <driver/rtc_io.h>
#include <esp_check.h>
#include <esp_heap_caps.h>
#include <esp_lcd_co5300.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_touch_cst9220.h>
#include <esp_ota_ops.h>
#include <esp_rom_sys.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <i2c_bus.h>
#include <lvgl.h>

enum { SIZE = 480, LINES = 24, PIN_SDA = 56, PIN_SCL = 3, PIN_MOTOR = 8, PIN_RAIL = 60, PIN_LCD_CS = 50,
       PIN_LCD_CLK = 42, PIN_LCD_D0 = 36, PIN_LCD_D1 = 51, PIN_LCD_D2 = 35, PIN_LCD_D3 = 9, PIN_LCD_RST = 44 };
#define LCD_HOST SPI3_HOST

static esp_lcd_panel_handle_t panel;
static esp_lcd_touch_handle_t touch;
static i2c_master_bus_handle_t bus;
static bq27220_handle_t gauge;
static esp_timer_handle_t motor_off;
static StaticSemaphore_t flush_done_buf;
static SemaphoreHandle_t flush_done;
static int64_t awake_us;           // when the panel had left its sleep, or 0

// The rail is active low. Ramped, so that the screen's inrush doesn't pull the small battery down.
static void rail_on(void) {
    ledc_timer_config(&(ledc_timer_config_t){.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT, .timer_num = LEDC_TIMER_1,
                                             .freq_hz = 100000, .clk_cfg = LEDC_AUTO_CLK});
    ledc_channel_config(&(ledc_channel_config_t){.gpio_num = PIN_RAIL, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_1,
                                                 .timer_sel = LEDC_TIMER_1, .duty = 255});
    for (int duty = 255; duty >= 0; duty -= 17) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, duty);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
        esp_rom_delay_us(1000);
    }
    ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0);
    // A plain output from here on, or the PWM would keep the chip from sleeping.
    gpio_reset_pin(PIN_RAIL);
    gpio_set_level(PIN_RAIL, 0);
    gpio_set_direction(PIN_RAIL, GPIO_MODE_OUTPUT);
}

static bool flushed(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *display) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(flush_done, &woken);
    return woken == pdTRUE;
}

static void flush_wait(lv_display_t *display) {
    xSemaphoreTake(flush_done, portMAX_DELAY);
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    if (esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, pixels) != ESP_OK) {
        xSemaphoreGive(flush_done);
    }
}

// The panel takes columns in fours and lines in pairs.
static void round_area(lv_event_t *e) {
    lv_area_t *area = lv_event_get_invalidated_area(e);
    area->x1 &= ~3; area->x2 |= 3;
    area->y1 &= ~1; area->y2 |= 1;
}

// Espressif's values. The CO5300 needs 120 ms after Sleep Out before it shows anything, which `board_screen_on` waits for once it has drawn.
// Outside any function, as the driver reads them again at every wake.
static const co5300_lcd_init_cmd_t commands[] = {
    {0x11, NULL, 0, 20}, {0xFE, (uint8_t[]){0x20}, 1, 0}, {0x19, (uint8_t[]){0x10}, 1, 0}, {0x1C, (uint8_t[]){0xA0}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0}, {0xC4, (uint8_t[]){0x80}, 1, 0}, {0x3A, (uint8_t[]){0x55}, 1, 0}, {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0x00}, 1, 0}, {0x63, (uint8_t[]){0xFF}, 1, 0},
};

static void screen_init(void) {
    spi_bus_config_t spi = CO5300_PANEL_BUS_QSPI_CONFIG(PIN_LCD_CLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3, SIZE * LINES * 2);
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &spi, SPI_DMA_CH_AUTO));

    flush_done = xSemaphoreCreateBinaryStatic(&flush_done_buf);
    lv_display_t *display = lv_display_create(SIZE, SIZE);
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t io_config = CO5300_PANEL_IO_QSPI_CONFIG(PIN_LCD_CS, flushed, display);
    io_config.flags.psram_dma_direct = true;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io));
#if CONFIG_SPIRAM
    // The radios and the video need the internal memory.
    enum { DRAWN_IN = MALLOC_CAP_DMA | MALLOC_CAP_SPIRAM };
#else
    enum { DRAWN_IN = MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL };
#endif
    co5300_vendor_config_t vendor = {.init_cmds = commands, .init_cmds_size = sizeof commands / sizeof *commands, .flags.use_qspi_interface = true};
    esp_lcd_panel_dev_config_t config = {.reset_gpio_num = PIN_LCD_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16, .vendor_config = &vendor};
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(io, &config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    awake_us = esp_timer_get_time();

    int bytes = SIZE * LINES * 2;
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565_SWAPPED);
    lv_display_set_buffers(display, heap_caps_malloc(bytes, DRAWN_IN), heap_caps_malloc(bytes, DRAWN_IN), bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    lv_display_set_flush_wait_cb(display, flush_wait);
    lv_display_add_event_cb(display, round_area, LV_EVENT_INVALIDATE_AREA, NULL);
}

static void on_touch(esp_lcd_touch_handle_t handle) { gpio_intr_disable(PIN_TOUCH); wake_ui_from_isr(); }

static void touch_init(void) {
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_CST9220_CONFIG();
    io_config.scl_speed_hz = 400000;
    io_config.transaction_timeout_ms = 100;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(bus, &io_config, &io));
    // It may still be in the sleep `board_deep_sleep` put it in, and the driver doesn't expect that.
    for (int i = 0; i < 3 && esp_lcd_panel_io_tx_param(io, 0xD1, (uint8_t[]){0x09}, 1); i++) vTaskDelay(pdMS_TO_TICKS(10));
    vTaskDelay(pdMS_TO_TICKS(10));
    esp_lcd_touch_config_t config = {.x_max = SIZE - 1, .y_max = SIZE - 1, .rst_gpio_num = GPIO_NUM_NC, .int_gpio_num = PIN_TOUCH, .interrupt_callback = on_touch};
    if (esp_lcd_touch_new_i2c_cst9220(io, &config, &touch)) touch = NULL;
}

static void end_tick(void *unused) { gpio_set_level(PIN_MOTOR, 0); }
void board_tick(void) {
    gpio_set_level(PIN_MOTOR, 1);
    esp_timer_stop(motor_off);
    esp_timer_start_once(motor_off, 15000);
}

void board_init(void) {
    gpio_hold_dis(PIN_RAIL);
    rail_on();
    gpio_config(&(gpio_config_t){.pin_bit_mask = BIT64(PIN_MOTOR), .mode = GPIO_MODE_OUTPUT});
    esp_timer_create(&(esp_timer_create_args_t){.callback = end_tick}, &motor_off);
    i2c_master_bus_config_t i2c = {.i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL, .clk_source = I2C_CLK_SRC_DEFAULT,
                                   .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true};
    ESP_ERROR_CHECK(i2c_new_master_bus(&i2c, &bus));
    screen_init();
    touch_init();
    // Light sleep would let go of every pin: the screen's power and reset among them.
    static const uint8_t kept[] = {PIN_RAIL, PIN_MOTOR, PIN_LCD_CS, PIN_LCD_RST, PIN_LCD_CLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3, PIN_SDA, PIN_SCL};
    for (int i = 0; i < sizeof kept; i++) gpio_sleep_sel_dis(kept[i]);
}

void board_brightness(int percent) { esp_lcd_panel_co5300_set_brightness(panel, percent); }

void board_screen_off(void) {
    esp_lcd_panel_disp_on_off(panel, false);
    esp_lcd_panel_disp_sleep(panel, true);
    awake_us = 0;
}

void board_screen_on(void) {
    // The driver sleeps the panel so deeply that it forgets its picture.
    esp_lcd_panel_disp_sleep(panel, false);
    if (!awake_us) awake_us = esp_timer_get_time();
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    int64_t left = awake_us + 120000 - esp_timer_get_time();
    if (left > 0) vTaskDelay(pdMS_TO_TICKS(left / 1000) + 2);
    esp_lcd_panel_disp_on_off(panel, true);
}

bool board_touch_fingers(finger_t fingers[2], int *count) {
    esp_lcd_touch_point_data_t points[2];
    uint8_t found = 0;
    esp_err_t error = touch ? esp_lcd_touch_read_data(touch) : ESP_FAIL;
    if (touch) esp_lcd_touch_get_data(touch, points, &found, 2);
    for (int i = 0; i < found; i++) fingers[i] = (finger_t){points[i].track_id, points[i].x, points[i].y};
    *count = found;
    return !error;
}
bool board_touch_read(int *fingers, int *x, int *y) {
    finger_t found[2];
    bool news = board_touch_fingers(found, fingers);
    if (*fingers) { *x = found[0].x; *y = found[0].y; }
    return news;
}

i2c_master_bus_handle_t board_i2c(void) { return bus; }

void board_deep_sleep(void) {
    // Its power stays on, unlike the screen's.
    if (touch) esp_lcd_touch_enter_sleep(touch);
    // Floating, as a driven pin would leak into the unpowered panel.
    static const uint8_t lcd[] = {PIN_LCD_CS, PIN_LCD_RST, PIN_LCD_CLK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3};
    for (int i = 0; i < sizeof lcd; i++) {
        gpio_reset_pin(lcd[i]);
        gpio_set_pull_mode(lcd[i], GPIO_FLOATING);
    }
    gpio_set_level(PIN_RAIL, 1);
    gpio_hold_en(PIN_RAIL);
    rtc_gpio_pullup_en(PIN_BUTTON);
    rtc_gpio_pulldown_dis(PIN_BUTTON);
    // Touch is asleep too: the button on the back wakes it.
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_ext1_wakeup_io(BIT64(PIN_BUTTON), ESP_EXT1_WAKEUP_ANY_LOW);
    esp_deep_sleep_start();
}

// Decision: two apps with a restart between them, not one: the two are never needed at once.
void board_switch_app(int app) {
    // It refuses an empty partition. The choice outlives a power-off.
    if (esp_ota_set_boot_partition(esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0 + app, NULL)) != ESP_OK) return;
    // Held through the restart, it could start install mode.
    while (!gpio_get_level(PIN_BOOT)) vTaskDelay(1);
    esp_restart();
}

bool board_battery(battery_reading_t *reading, int *full) {
    // Decision: 65 mAh, as the V1.2 schematic says; Espressif's code has both 65 and 80. One full unplugged run must confirm it.
    // The rest is Espressif's profile for this cell, which the gauge loses whenever the battery runs flat: not in deep sleep, and checking takes 0.1 s.
    static const parameter_cedv_t cell = {
        .full_charge_cap = 65, .design_cap = 65, .near_full = 5, .self_discharge_rate = 20, .EDV0 = 3000, .EDV1 = 3410, .EDV2 = 3530, .EMF = 3670,
        .C0 = 115, .R0 = 968, .T0 = 4547, .R1 = 4764, .TC = 11, .DOD0 = 4147, .DOD10 = 4002, .DOD20 = 3969, .DOD30 = 3938, .DOD40 = 3880,
        .DOD50 = 3824, .DOD60 = 3794, .DOD70 = 3753, .DOD80 = 3677, .DOD90 = 3574, .DOD100 = 3490,
    };
    static const gauging_config_t gauging = {.CCT = true, .SC = true, .FCC_LIM = true, .FC_FOR_VDQ = true, .IGNORE_SD = true};
    static bool tried;
    if (!tried && i2c_master_probe(bus, 0x55, 50) == ESP_OK) {
        i2c_config_t shared = {.mode = I2C_MODE_MASTER, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL, .sda_pullup_en = true, .scl_pullup_en = true, .master.clk_speed = 400000};
        i2c_bus_handle_t handle = i2c_bus_create(I2C_NUM_0, &shared);
        if (handle) gauge = bq27220_create(&(bq27220_config_t){.i2c_bus = handle, .cfg = &gauging, .cedv = &cell, .skip_profile_init = esp_reset_reason() == ESP_RST_DEEPSLEEP});
        if (gauge) bq27220_seal(gauge);
    }
    tried = true;
    if (!gauge) return false;
    // A failed read says 0, so any 0 is read again.
    int volts = bq27220_get_voltage(gauge), percent = bq27220_get_state_of_charge(gauge), left = bq27220_get_remaining_capacity(gauge);
    int milliamps = bq27220_get_current(gauge);
    if (!percent) percent = bq27220_get_state_of_charge(gauge);
    if (!left) left = bq27220_get_remaining_capacity(gauge);
    if (!milliamps) milliamps = bq27220_get_current(gauge);
    if (volts < 2500 || volts > 5000 || percent > 100 || left > 255 || (!percent && left > 3) || (!left && percent > 3) || (!percent && volts > 3750)) return false;
    reading->millivolts = volts;
    reading->percent = percent;
    reading->left = left;
    reading->milliamps = milliamps;
    reading->charging = milliamps > 0;
    *full = reading->charging ? bq27220_get_full_charge_capacity(gauge) : 0;
    return true;
}

static const esp_partition_t *readings(void) {
    static const esp_partition_t *found;
    if (!found) found = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "battery");
    return found;
}
bool battery_read(int at, void *data, int size) { return readings() && !esp_partition_read(readings(), at, data, size); }
bool battery_write(int at, const void *data, int size) { return readings() && !esp_partition_write(readings(), at, data, size); }
bool battery_erase(int at) { return readings() && !esp_partition_erase_range(readings(), at, 4096); }
