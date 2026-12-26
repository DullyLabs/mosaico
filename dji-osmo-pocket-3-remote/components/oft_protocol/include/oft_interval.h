#pragma once
#include <stdbool.h>
#include <stdint.h>
#define OFT_INTERVAL_TRIES 5
typedef struct {unsigned every_s,total,taken,refused;bool running,pending;int64_t due_us;} oft_interval_t;
bool oft_interval_press(oft_interval_t *run,int64_t now,bool photo);
void oft_interval_stop(oft_interval_t *run);
bool oft_interval_step(oft_interval_t *run,int64_t now,bool ready,int result);
