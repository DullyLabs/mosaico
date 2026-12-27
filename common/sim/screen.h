// A Mosaico's screen and finger on a Mac, without a window. Include it once, and define `before_frame`. Time is made up and waits for nothing, unless REAL_TIME is defined.
#pragma once
#include <lvgl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static void before_frame(void);

enum { SIZE = 480, CORNER = 56 };
static uint16_t frame[SIZE * SIZE];
static _Alignas(4) uint16_t draw[SIZE * SIZE];
static long drawn;
static lv_point_t finger;
static bool down;
static lv_indev_t *touch;

#ifdef REAL_TIME
static uint32_t ticks(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void pass(int ms) { usleep(ms * 1000); }
#else
static uint32_t made_up = 100000;
static uint32_t ticks(void) { return made_up; }
static void pass(int ms) { made_up += ms; }
#endif

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    int w = lv_area_get_width(area);
    for (int y = area->y1; y <= area->y2; y++) memcpy(&frame[y * SIZE + area->x1], pixels + (y - area->y1) * w * 2, w * 2);
    drawn += (long)w * lv_area_get_height(area);
    lv_display_flush_ready(display);
}
static void read_finger(lv_indev_t *indev, lv_indev_data_t *data) {
    data->point = finger;
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void run(int ms) {
    for (uint32_t end = ticks() + ms; (int32_t)(end - ticks()) > 0; pass(2)) {
        before_frame();
        lv_timer_handler();
    }
}

static void put32(uint8_t *at, uint32_t n) { for (int i = 0; i < 4; i++) at[i] = n >> (24 - 8 * i); }
static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t length) {
    uint8_t word[4];
    put32(word, length); fwrite(word, 1, 4, f);
    fwrite(type, 1, 4, f); fwrite(data, 1, length, f);
    put32(word, crc32(crc32(0, (const uint8_t *)type, 4), data, length)); fwrite(word, 1, 4, f);
}

// Also prints the light the panel gives, against all white, and warns of pixels the round corners would hide.
static void shot(const char *name) {
    static uint8_t raw[SIZE * (SIZE * 3 + 1)], packed[SIZE * SIZE * 4];
    double light = 0;
    int hidden = 0;
    for (int y = 0; y < SIZE; y++) for (int x = 0; x < SIZE; x++) {
        uint16_t p = frame[y * SIZE + x];
        uint8_t rgb[] = {(p >> 11) * 255 / 31, (p >> 5 & 63) * 255 / 63, (p & 31) * 255 / 31};
        for (int c = 0; c < 3; c++) light += pow(rgb[c] / 255.0, 2.2);
        int cx = x < CORNER ? CORNER - x : x >= SIZE - CORNER ? x - (SIZE - CORNER - 1) : 0;
        int cy = y < CORNER ? CORNER - y : y >= SIZE - CORNER ? y - (SIZE - CORNER - 1) : 0;
        bool out = cx && cy && cx * cx + cy * cy > CORNER * CORNER;
        if (out && p) hidden++;
        memcpy(&raw[y * (SIZE * 3 + 1) + 1 + x * 3], out ? (uint8_t[]){70, 70, 74} : rgb, 3);
    }
    uLongf length = sizeof packed;
    compress(packed, &length, raw, sizeof raw);
    FILE *f = fopen(name, "wb");
    uint8_t head[13] = {[8] = 8, [9] = 2};
    put32(head, SIZE); put32(head + 4, SIZE);
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    chunk(f, "IHDR", head, 13); chunk(f, "IDAT", packed, length); chunk(f, "IEND", head, 0);
    fclose(f);
    printf("shot %s light %.1f%% drawn %ld px%s", name, light / 3 / SIZE / SIZE * 100, drawn, hidden ? "" : "\n");
    if (hidden) printf(" HIDDEN BY CORNERS %d px\n", hidden);
    drawn = 0;
}

static void screen_init(void) {
    lv_init();
    lv_tick_set_cb(ticks);
    lv_display_t *display = lv_display_create(SIZE, SIZE);
    lv_display_set_buffers(display, draw, NULL, sizeof draw, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, read_finger);
}

static void touch_screen(bool pressed, int ms) { down = pressed; lv_indev_read(touch); run(ms); }

// Whether the line was one of these: tap X Y | press X Y | move X Y | release | wait MS | shot FILE.png
static bool screen_command(const char *word, int a, int b, const char *rest) {
    if (!strcmp(word, "tap")) { finger = (lv_point_t){a, b}; touch_screen(true, 50); touch_screen(false, 50); }
    else if (!strcmp(word, "press")) { finger = (lv_point_t){a, b}; touch_screen(true, 40); }
    else if (!strcmp(word, "move")) { finger = (lv_point_t){a, b}; touch_screen(down, 25); }
    else if (!strcmp(word, "release")) touch_screen(false, 40);
    else if (!strcmp(word, "wait")) run(a);
    else if (!strcmp(word, "shot")) { run(30); shot(rest); }
    else return false;
    return true;
}
