#include "oft_touch_lease.h"
/* Only fresh hardware samples renew the lease. A read/UI fault requires a real
   release before another press. PRESS_LOCK allows motion outside the rectangle
   after an initial hit; it never turns a stale cached coordinate into input. */
unsigned oft_touch_lease_step(oft_lease_t *l,oft_touch_sample_t s,oft_touch_region_t r,int64_t now)
{
    bool gap=l->last_step&&(now<l->last_step||now-l->last_step>=100000);
    l->last_step=now;
    bool fresh=s.valid&&now>=s.at&&now-s.at<100000;
    if(fresh&&s.count==0){
        bool held=l->held;*l=(oft_lease_t){0};return held?OFT_LEASE_RELEASE:OFT_LEASE_NONE;
    }
    bool ui=r.enabled&&now>=r.at&&now-r.at<250000;
    if(!fresh||s.count!=1||!ui||gap){
        bool held=l->held;
        if(held||l->previous_down||(fresh&&s.count)){l->blocked=true;l->previous_down=true;}
        l->held=false;l->pending=false;
        return held?OFT_LEASE_RELEASE:OFT_LEASE_NONE;
    }
    bool down=!l->previous_down;l->previous_down=true;
    if(!l->held&&down&&!l->blocked&&s.x>=r.x1&&s.x<=r.x2&&s.y>=r.y1&&s.y<=r.y2){
        l->pending=true;l->started=now;l->start_x=s.x;l->start_y=s.y;
    }
    if(l->pending){
        int dx=s.x-l->start_x,dy=s.y-l->start_y;
        if(s.x<r.x1||s.x>r.x2||s.y<r.y1||s.y>r.y2||dx*dx+dy*dy>24*24){l->pending=false;l->blocked=true;}
        else if(s.at>=l->started+1000000){l->pending=false;l->held=true;return OFT_LEASE_PRESS;}
    }
    return l->held?OFT_LEASE_HOLD:OFT_LEASE_NONE;
}
