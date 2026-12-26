#pragma once
#include "oft_duml.h"
#include <stdbool.h>
typedef enum {OFT_CAPTURE_UNKNOWN,OFT_CAPTURE_PHOTO,OFT_CAPTURE_VIDEO,OFT_CAPTURE_SLOW,OFT_CAPTURE_LAPSE,OFT_CAPTURE_PANORAMA} oft_capture_mode_t;
/* The camera's own numbers for them. It publishes no list, and a guessed one froze another DJI camera: add only what a Pocket 3 capture shows. */
enum {OFT_MODE_SLOW=0,OFT_MODE_VIDEO=1,OFT_MODE_LAPSE=2,OFT_MODE_PHOTO=5,OFT_MODE_PANORAMA=0x0c};
typedef struct {
    oft_capture_mode_t mode;bool valid,recording,transition,playback;
    uint8_t raw_mode;uint32_t flags;int64_t updated_us;
    bool card;uint32_t left_s;uint16_t recorded_s; /* what fits on the card, and how long it has recorded */
} oft_camera_state_t;
/* In the order of the commands in oft_pocket3.h. */
typedef enum {OFT_SHUTTER_NONE,OFT_SHUTTER_PHOTO,OFT_SHUTTER_START,OFT_SHUTTER_STOP,OFT_SHUTTER_PANORAMA,OFT_SHUTTER_LAPSE_START,OFT_SHUTTER_LAPSE_STOP} oft_shutter_action_t;
static inline bool oft_shutter_stops(oft_shutter_action_t a){return a==OFT_SHUTTER_STOP||a==OFT_SHUTTER_LAPSE_STOP;}
static inline bool oft_shutter_still(oft_shutter_action_t a){return a==OFT_SHUTTER_PHOTO||a==OFT_SHUTTER_PANORAMA;}
static inline bool oft_capture_films(oft_capture_mode_t m){return m==OFT_CAPTURE_VIDEO||m==OFT_CAPTURE_SLOW;}
bool oft_capture_status(const oft_duml_frame_t *frame,int64_t now,oft_camera_state_t *out);
oft_shutter_action_t oft_capture_select(oft_camera_state_t state,int64_t now);
typedef enum {OFT_BUTTON_NONE,OFT_BUTTON_CLICK,OFT_BUTTON_HELD} oft_button_event_t;
typedef struct {bool down,pressed,blocked;int64_t changed_us,since_us;} oft_button_filter_t;
oft_button_event_t oft_button_step(oft_button_filter_t *filter,bool down,int64_t now);
typedef struct {oft_shutter_action_t action;uint16_t sequence;int64_t sent_us;bool pending,acknowledged;int result;} oft_shutter_tx_t;
void oft_shutter_begin(oft_shutter_tx_t *tx,oft_shutter_action_t action,uint16_t seq,int64_t now);
bool oft_shutter_reply(oft_shutter_tx_t *tx,const oft_duml_frame_t *frame);
void oft_shutter_observe(oft_shutter_tx_t *tx,oft_camera_state_t state,int64_t now);
