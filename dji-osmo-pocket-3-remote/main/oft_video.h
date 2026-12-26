#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {OFT_VIDEO_WIDTH=352,OFT_VIDEO_HEIGHT=198};
typedef struct {
    unsigned packets,queue_drops,units,assembly_drops,invalid,attempts;
    unsigned width,height,decode_ms;int decoder_result;
    bool available,busy,ready;
    uint32_t nal_mask;size_t au_bytes;
    char detail[64];
    char codec_error[192];unsigned decode_input_bytes,copy_errors;
    unsigned decoded_frames,decode_errors,au_queue_drops;
    unsigned queued_units,queued_bytes,convert_ms,queue_age_ms,fps_milli;
    uint32_t generation;int64_t last_frame_us;
    uint32_t last_idr_generation;int64_t last_idr_source_us,last_idr_frame_us;
    unsigned decoded_predicted_frames;
    unsigned output_age_ms,deadline_drops;
    unsigned last_idr_decode_ms,p_decode_ms;
    unsigned direct_outputs,drained_outputs,timestamp_mismatches;
    unsigned stack_free;
    int64_t last_source_us;unsigned source_age_ms;
    bool sparse_live;unsigned refresh_interval_ms,refresh_completed,refresh_failures;
    unsigned refresh_recoveries;
    bool refresh_recovering;unsigned retry_after_ms;
    int64_t lost_idr_source_us;unsigned lost_idrs;
} oft_video_snapshot_t;
void oft_video_start(void);
void oft_video_feed(const uint8_t *data,size_t size,int64_t now_us);
void oft_video_snapshot(oft_video_snapshot_t *out);
void oft_video_visible(bool visible);
/* Copies a coherent published frame into GUI-owned storage. No LVGL calls in
   decoder/receiver tasks. Returns zero if unchanged/unavailable. */
uint32_t oft_video_copy(uint16_t *destination,size_t bytes,uint32_t after);
#ifdef __cplusplus
}
#endif
