#pragma once
#include "oft_duml.h"
#include "oft_capture.h"
#define OFT_SETTINGS_PAIRS 64
typedef enum {
    OFT_SUB_VIDEO_CAP,OFT_SUB_VIDEO,OFT_SUB_LENS,OFT_SUB_FOV,
    OFT_SUB_PHOTO,OFT_SUB_PHOTO_SIZE_CAP,OFT_SUB_PHOTO_FILE_CAP,OFT_SUB_ZOOM_CAP,
    OFT_SUB_EXPOSURE,OFT_SUB_IMAGE,OFT_SUB_PHOTO_TIMER,OFT_SUB_ORIENTATION,
    OFT_SUB_LAPSE,OFT_SUB_PANORAMA, /* asked for in those modes only */
    OFT_SETTINGS_SUB_COUNT,
    OFT_SET_VIDEO=20,OFT_SET_ZOOM,OFT_SET_MODE,OFT_SET_PHOTO_SIZE,OFT_SET_PHOTO_FILE,
    OFT_GET_PHOTO_SIZE,OFT_GET_PHOTO_FILE,
    /* Done once the camera accepts them; the three from OFT_SET_GIMBAL on go to the gimbal. */
    OFT_SET_EV,OFT_SET_COLOR,OFT_SET_TIMER,OFT_SET_GIMBAL,OFT_SET_TILT_LOCK,OFT_SET_GIMBAL_SPEED,
    OFT_SET_TRACK, /* a is x<<16|y and b is w<<16|h of an oft_box_t; 0 and 0 stops */
    OFT_SET_MIC,   /* a is the gain in dB from OFT_MIC_ZERO */
    OFT_SET_MUTE,  /* a is 1 to mute */
    OFT_GET_TRACK,OFT_GET_MIC,
    OFT_SET_PANORAMA /* a is one of the two below */
} oft_setting_action_t;
#define OFT_EV_ZERO 0x10
#define OFT_MIC_ZERO 12
#define OFT_SETS_MIC(c) ((c)==OFT_SET_MIC||(c)==OFT_SET_MUTE)
enum {OFT_PANORAMA_WIDE=5,OFT_PANORAMA_GRID=7}; /* 180 degrees, or 3 by 3 */
enum {OFT_GIMBAL_FOLLOW,OFT_GIMBAL_TILT_LOCKED,OFT_GIMBAL_FPV};
typedef struct {uint8_t resolution,fps,flags;} oft_video_pair_t;
/* A place on the picture, in thousandths of it: the middle and the size. */
typedef struct {uint16_t x,y,w,h;} oft_box_t;
typedef struct {
    oft_video_pair_t pairs[OFT_SETTINGS_PAIRS];uint8_t pair_count,resolution,fps;
    bool video_valid,lens_valid,photo_valid,photo_file_valid,video_cap_valid,reference_pairs;
    uint16_t lens;uint32_t fov;uint8_t photo_size,photo_aspect,photo_file;
    uint8_t photo_sizes[8],photo_files[8],photo_size_count,photo_file_count;
    bool ev_valid,color_valid,timer_valid,gimbal_valid,gimbal_speed_valid,tilt_locked,portrait_valid,portrait;
    uint8_t ev,color,timer,gimbal,gimbal_speed; /* EV in thirds from OFT_EV_ZERO */
    /* Tracking is found once the camera says so, and box_us is when it last saw the subject. */
    bool tracking,track_found;oft_box_t box;int64_t box_us,track_asked_us,track_stopped_us;
    bool mic_valid,mic_muted;int8_t mic;uint8_t mic_block[27];
    /* What a timelapse does, in tenths of a second and seconds; 0 s is until stopped. */
    bool lapse_valid,panorama_valid;uint8_t panorama;uint16_t lapse_every;uint32_t lapse_for;
    bool slow_seen; /* this camera has shown that OFT_MODE_SLOW is its slow motion */
    unsigned updates,unknown,malformed;
    int64_t video_us,lens_us,photo_us,photo_file_us;
} oft_settings_state_t;
typedef struct {const char *name;const uint8_t *value;size_t size;unsigned key;} oft_setting_item_t;
const char *oft_settings_key(unsigned key);
bool oft_settings_item(const oft_duml_frame_t *frame,oft_setting_item_t *item);
bool oft_settings_observe(oft_settings_state_t *state,const oft_duml_frame_t *frame,int64_t now);
bool oft_settings_video_pair(const oft_settings_state_t *state,unsigned resolution,unsigned fps);
bool oft_settings_reference_pairs(oft_settings_state_t *state,unsigned camera_mode);
unsigned oft_settings_fps(unsigned code);
const char *oft_settings_resolution(unsigned code);
unsigned oft_settings_zoom_max(unsigned mode,unsigned resolution);
size_t oft_settings_build(oft_setting_action_t action,unsigned a,unsigned b,uint16_t sequence,uint8_t *out,size_t capacity);
void oft_settings_accepted(oft_settings_state_t *state,oft_setting_action_t action,unsigned a,unsigned b,int64_t now);
/* The camera's own reports of what it tracks. True when it never found what it was asked to. */
bool oft_settings_tracked(oft_settings_state_t *state,const oft_duml_frame_t *frame,int64_t now);
/* The gain is one byte of a block that must go back otherwise as the camera gave it. */
bool oft_settings_mic(oft_settings_state_t *state,const oft_duml_frame_t *frame);
size_t oft_settings_build_mic(const oft_settings_state_t *state,oft_setting_action_t action,unsigned a,uint16_t sequence,uint8_t *out,size_t capacity);
/* The gimbal's own reports: its mode in 04/05, its tilt lock and speed in the keepalive's reply. */
void oft_settings_gimbal(oft_settings_state_t *state,const oft_duml_frame_t *frame);
bool oft_settings_keepalive(const uint8_t *payload,size_t size);
bool oft_settings_allowed(const uint8_t *raw,size_t size);
bool oft_settings_slow_color(const oft_settings_state_t *state);
bool oft_settings_can_set(const oft_settings_state_t *state,oft_camera_state_t camera,oft_setting_action_t action,unsigned a,unsigned b,int64_t now);
