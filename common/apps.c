#include "apps.h"

static const char *const names[] = {
    "Home",
    "Pocket 3",
    "Trackpad",
#if __has_include("../lantern/name.h")
#include "../lantern/name.h"
#endif
};
static lv_obj_t *said;
static void (*picked)(int app);

void apps_say(const char *words) { set_text(said, words); }

static void tap_app(lv_event_t *e) {
    said = lv_obj_get_child(lv_event_get_target_obj(e), 1);
    apps_say("Switching\u2026");
    lv_refr_now(NULL);
    picked((intptr_t)lv_event_get_user_data(e));
}

void apps_build(lv_obj_t *screen, int current, lv_event_cb_t back, void (*pick)(int app)) {
    picked = pick;
    lv_obj_align(text(screen, &text30, TEXT, "Apps"), LV_ALIGN_TOP_MID, 0, 36);
    int pitch = LV_MIN(118, (SIZE - TOP) / (int)(sizeof names / sizeof *names));
    for (int i = 0; i < sizeof names / sizeof *names; i++) {
        lv_obj_t *row = button(screen, EDGE, TOP + i * pitch, WIDE, pitch - 8, 40, CARD, i == current ? back : tap_app, i);
        lv_obj_align(text(row, &text44, TEXT, names[i]), LV_ALIGN_LEFT_MID, 28, 0);
        lv_obj_align(text(row, &text24, DIM, ""), LV_ALIGN_RIGHT_MID, -28, 0);
        lv_obj_set_style_border_color(row, TEXT, 0);
        lv_obj_set_style_pad_all(row, 4, 0);
        set_ring(row, i == current);
    }
}
