#pragma once
#include <stdbool.h>
#include <stdint.h>
/* A held finger drives the gimbal only while fresh touch samples and a live screen keep renewing it. */
typedef struct {bool valid;unsigned count;int x,y;int64_t at;} oft_touch_sample_t;
typedef struct {bool enabled;int x1,y1,x2,y2;int64_t at;} oft_touch_region_t;
typedef struct {bool previous_down,held,blocked,pending;int start_x,start_y;int64_t started,last_step;} oft_lease_t;
enum {OFT_LEASE_NONE,OFT_LEASE_PRESS,OFT_LEASE_HOLD,OFT_LEASE_RELEASE};
unsigned oft_touch_lease_step(oft_lease_t *l,oft_touch_sample_t s,oft_touch_region_t r,int64_t now);
