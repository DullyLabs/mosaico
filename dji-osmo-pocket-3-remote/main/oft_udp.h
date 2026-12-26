#pragma once
#include "esp_err.h"
#include "oft_control.h"
#include "oft_capture.h"
#include "oft_interval.h"
#include "oft_settings.h"
typedef struct {oft_settings_state_t values;bool busy;unsigned failures;char detail[80];} oft_settings_snapshot_t;
void oft_udp_settings_snapshot(oft_settings_snapshot_t *out);
void oft_udp_stop_tracking(void); /* whatever else is under way */
bool oft_udp_setting(oft_setting_action_t action,unsigned a,unsigned b);
typedef enum {OFT_UDP_OFF,OFT_UDP_HANDSHAKE,OFT_UDP_REGISTER,OFT_UDP_ENABLE,OFT_UDP_READY,OFT_UDP_FAULT,OFT_UDP_ARMING} oft_udp_state_t;
typedef struct {
    oft_udp_state_t state;char detail[64];
    /* keyframe_replies equals keyframe_requests once the last was accepted. Failures are those in a row since, for keyframe_reason. */
    unsigned keyframe_requests,keyframe_replies,keyframe_failures;char keyframe_reason[24];
    int64_t keyframe_sent_us;bool keyframe_pending;
    int64_t started_us;
    bool battery_valid;uint8_t battery;int64_t battery_updated_us;
    bool live_enabled,action_busy,settings_busy;
    oft_camera_state_t camera;bool shutter_busy;
    bool panorama; /* being taken: the camera turns itself, so nothing else may */
    char shutter_detail[64];unsigned shutter_news; /* goes up with each one */
    bool head_mode,head_sensor_ready,head_sensor_calibrated,head_tracking;
    unsigned head_limit_mask;
} oft_udp_snapshot_t;
esp_err_t oft_udp_start(void);
void oft_udp_wake(void);
void oft_udp_snapshot(oft_udp_snapshot_t *out);
bool oft_udp_moving(void);
void oft_udp_input(const oft_input_t *input);
void oft_udp_disconnect(void);
bool oft_udp_action(bool flip);
bool oft_udp_shutter(int64_t physical_press_us);
void oft_udp_interval(oft_interval_t *out);
bool oft_udp_set_interval(unsigned every_s,unsigned total);
void oft_udp_stop_interval(void);
void oft_udp_head_mode(bool head_mode);
void oft_udp_head_hold(bool held,bool new_press);
/* Only queues a typed request; the existing UDP owner remains the only writer. */
bool oft_udp_keyframe(void);
void oft_udp_cancel_keyframe(void);
