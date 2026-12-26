#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Which pictures are worth decoding, shared by scheduler and the only UDP writer. Never shorten
   control watchdogs or the ACK timeout when tuning the video cadence. */
#define OFT_VIDEO_MIN_INTERVAL_MS 800u
#define OFT_VIDEO_FRESH_INTERVAL_MS 2000u
#define OFT_VIDEO_BEHIND_US 700000
#define OFT_VIDEO_MISSING_TIMEOUT_US 8000000LL
static inline bool oft_video_timely(int64_t at,int64_t now,bool first)
{return now>=at&&now-at<=(first?4000000:1500000);}
static inline unsigned oft_video_backoff_ms(unsigned level)
{return level>=3?30000u:(4000u<<level);}
/* The largest w by h shape that fits the box. */
static inline void oft_video_fit(unsigned w,unsigned h,unsigned box_w,unsigned box_h,unsigned *fit_w,unsigned *fit_h)
{
    bool wide=(uint64_t)w*box_h>=(uint64_t)h*box_w;
    *fit_w=wide?box_w:(unsigned)((uint64_t)w*box_h/h);
    *fit_h=wide?(unsigned)((uint64_t)h*box_w/w):box_h;
}
/* From one picture request to the next, after this many in a row were refused or not answered. */
static inline int64_t oft_video_request_gap_us(unsigned failures)
{return 1000LL*(failures?oft_video_backoff_ms(failures-1):OFT_VIDEO_MIN_INTERVAL_MS);}
/* Whether to stop waiting for an IDR and ask again: soon when one is known to be lost, but later each time, so a bad link is not flooded. */
static inline bool oft_video_ask_again(int64_t waited_us,unsigned missed,bool lost)
{return (!missed&&waited_us>OFT_VIDEO_MISSING_TIMEOUT_US)||(lost&&missed<3&&waited_us>=(1000LL*OFT_VIDEO_MIN_INTERVAL_MS<<missed));}
static inline bool oft_video_admit(bool idr,bool vcl,unsigned kind,bool *sync)
{
    if(idr)return true;
    if(vcl&&kind!=0&&kind!=2)*sync=false;
    return vcl&&*sync;
}
static inline bool oft_video_follows(int number,int expected)
{return number==expected||(!number&&expected>=16&&!(expected&(expected-1)));}
