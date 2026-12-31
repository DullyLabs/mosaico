#include "pad.h"
#include "hid.h"
#include <stdlib.h>

enum { STILL = 10,                      // a finger that moved less has not moved
       TAP_MS = 220, SCROLL_STEP = 16 };

static struct { bool down, moved; zone_t zone; int id, x, y; uint32_t since; } held[2];
static bool waiting;                    // for the glass to be empty
static bool scrolled;                   // until the pad is empty, so that the finger which leaves last moves nothing
static int speed = 2, dx, dy, scroll_x, scroll_y, click;     // `click` counts down: 2 press, 1 let go
static int buttons;
static bool dictating;

static int clamp(int value, int most) { return value > most ? most : value < -most ? -most : value; }
static int on_pad(void) { return (held[0].down && held[0].zone == PAD) + (held[1].down && held[1].zone == PAD); }
bool pad_held(zone_t zone) { return (held[0].down && held[0].zone == zone) || (held[1].down && held[1].zone == zone); }
void pad_speed(int times) { speed = times; }

static void lift(int i, uint32_t at) {
    if (held[i].zone == PAD) {
        if (!held[i].moved && !scrolled && at - held[i].since < TAP_MS) click = 2;
        if (on_pad() == 1) scrolled = false;
    }
    held[i].down = false;
}

void pad_touch(const finger_t *fingers, int count, uint32_t at, zone_t (*zone_at)(int x, int y)) {
    if (!count) waiting = false;
    if (waiting) return;
    for (int i = 0; i < 2; i++) {
        bool there = false;
        for (int f = 0; f < count; f++) there |= fingers[f].id == held[i].id;
        if (held[i].down && !there) lift(i, at);
    }
    for (int f = 0; f < count; f++) {
        int i = held[0].down && held[0].id == fingers[f].id ? 0 : held[1].down && held[1].id == fingers[f].id ? 1 : -1;
        int x = fingers[f].x, y = fingers[f].y;
        if (i < 0) {
            i = held[0].down;
            if (held[i].down) continue;
            held[i].down = true; held[i].moved = false; held[i].zone = zone_at(x, y); held[i].id = fingers[f].id; held[i].x = x; held[i].y = y; held[i].since = at;
            if (on_pad() == 2) scrolled = true;
            continue;
        }
        int mx = x - held[i].x, my = y - held[i].y;
        if (held[i].zone != PAD || (!held[i].moved && abs(mx) < STILL && abs(my) < STILL)) continue;
        // The first step only says that it moves, or the pointer would jump.
        if (held[i].moved) {
            if (on_pad() == 2) { scroll_x += mx; scroll_y += my; }
            else if (!scrolled) { dx += mx * speed; dy += my * speed; }
        }
        held[i].moved = true;
        held[i].x = x;
        held[i].y = y;
    }
}
void pad_release(void) { waiting = true; held[0].down = held[1].down = scrolled = false; click = 0; }

bool pad_send(void) {
    if (hid_state() != HID_READY) {
        dx = dy = scroll_x = scroll_y = click = buttons = 0;
        dictating = false;
        return false;
    }
    bool dictate = pad_held(DICTATE);
    if (dictate != dictating && hid_dictate(dictate)) dictating = dictate;
    int wanted = (pad_held(LEFT) || click == 2 ? LEFT_BUTTON : 0) | (pad_held(RIGHT) ? RIGHT_BUTTON : 0);
    // Two fingers move twice as far together. The content follows them, as the Mac's natural scrolling has it.
    int wheel = clamp(-scroll_y / (2 * SCROLL_STEP), 127), pan = clamp(scroll_x / (2 * SCROLL_STEP), 127), x = clamp(dx, 32767), y = clamp(dy, 32767);
    if ((wanted != buttons || wheel || pan || x || y) && hid_mouse(wanted, x, y, wheel, pan)) {
        buttons = wanted;
        dx -= x; dy -= y;
        scroll_y += wheel * 2 * SCROLL_STEP;
        scroll_x -= pan * 2 * SCROLL_STEP;
    }
    if (click && wanted == buttons) click--;
    return click || dictate != dictating || wanted != buttons || dx || dy;
}
