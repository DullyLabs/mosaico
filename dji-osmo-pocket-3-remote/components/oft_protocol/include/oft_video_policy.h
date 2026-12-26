#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Which pictures are worth decoding, shared by scheduler and the only UDP writer. Never shorten
   control watchdogs or the ACK timeout when tuning the video cadence. */
#define OFT_VIDEO_MIN_INTERVAL_MS 800u
#define OFT_VIDEO_FRESH_INTERVAL_MS 800u
#define OFT_VIDEO_FRESH_BUDGET_MS 900u
#define OFT_VIDEO_MISSING_TIMEOUT_US 8000000LL
/* How many of the pictures after an IDR still come out fresh. */
static inline unsigned oft_video_predicted_prefix(unsigned maximum,unsigned idr_ms,unsigned p_ms,unsigned convert_ms,unsigned budget)
{
    uint64_t base=(uint64_t)(idr_ms?idr_ms:800)+(convert_ms?convert_ms:20);
    uint64_t cost=(uint64_t)(p_ms?p_ms:300)+(convert_ms?convert_ms:20);
    if(base>=budget)return 0;
    unsigned fit=(budget-base)/cost;return fit<maximum?fit:maximum;
}
static inline bool oft_video_prediction_timely(int64_t at,int64_t now,unsigned cost,unsigned budget)
{return now>=at&&now-at+(int64_t)cost*1000<=(int64_t)budget*1000;}
static inline bool oft_video_timely(int64_t at,int64_t now,bool first)
{return now>=at&&now-at<=(first?4000000:1500000);}
static inline unsigned oft_video_backoff_ms(unsigned level)
{return level>=3?30000u:(4000u<<level);}
static inline bool oft_video_admit(bool idr,bool vcl,unsigned kind,unsigned budget,bool *sync,unsigned *remaining)
{
    if(idr)return true;
    if(!budget||!*remaining||!*sync||!vcl)return false;
    if(kind!=0){*sync=false;*remaining=0;return false;} /* No B/unknown-frame sampling. */
    --*remaining;return true;
}
