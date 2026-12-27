#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {OFT_VIDEO_WIDTH=352,OFT_VIDEO_HEIGHT=198};
typedef struct {
    bool ready;
    uint16_t width,height; /* of the picture, which is centered in the frame */
    unsigned decode_errors;
    int64_t last_frame_us;
} oft_video_snapshot_t;
void oft_video_start(void);
void oft_video_feed(const uint8_t *data,size_t size,int64_t now_us);
void oft_video_on_moving(void);
void oft_video_reset(void);
void oft_video_snapshot(oft_video_snapshot_t *out);
void oft_video_visible(bool visible);
/* Returns the generation and zero-copy pointer to the published RGB565 frame
   if newer than `after`, else 0. Caller must hold oft_video_lock() while LVGL
   reads the returned buffer. */
uint32_t oft_video_latest(uint32_t after,const uint16_t **pixels);
void oft_video_lock(void);
void oft_video_unlock(void);
#ifdef __cplusplus
}
#endif
