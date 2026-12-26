#pragma once
#include "esp_err.h"
#include "oft_orientation.h"
#include <stdint.h>
typedef struct {
    bool imu_ok,bias_ready,motor_on,orientation_ready;
    unsigned orientation_epoch;
    oft_quat_t orientation;
    int64_t sample_us;
} oft_motion_snapshot_t;
esp_err_t oft_motion_start(void);
void oft_motion_stop(void);     /* before deep sleep or a restart into the other app */
void oft_motion_set_active(bool active);
void oft_motion_snapshot(oft_motion_snapshot_t *out);
/* Leased output: refresh while a validated live limit exists; false stops now. */
void oft_motion_haptic(bool on);
/* Two 50ms pulses with 50ms gap; release cancels immediately. */
void oft_motion_head_ack(bool start);
