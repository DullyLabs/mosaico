// What fingers on the trackpad mean: one moves, two scroll, a tap clicks. The rest are held like real buttons, together with any of these.
#pragma once
#include "../../common/device.h"

typedef enum { NOWHERE, PAD, LEFT, RIGHT, DICTATE, ZONES } zone_t;

void pad_touch(const finger_t *fingers, int count, uint32_t at, zone_t (*zone_at)(int x, int y));
void pad_release(void);                 // as if every finger left; one that is still there does nothing until it has
bool pad_held(zone_t zone);
void pad_speed(int times);
bool pad_send(void);                    // true while something is left to send: call it again soon
