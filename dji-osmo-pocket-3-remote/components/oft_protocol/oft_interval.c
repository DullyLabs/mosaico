#include "oft_interval.h"
bool oft_interval_press(oft_interval_t *r,int64_t now,bool photo)
{
    if(r->running){oft_interval_stop(r);return true;}
    if(!r->every_s||!photo)return false;
    *r=(oft_interval_t){.every_s=r->every_s,.total=r->total,.running=true,.due_us=now};
    return true;
}
void oft_interval_stop(oft_interval_t *r){r->running=r->pending=false;}
bool oft_interval_step(oft_interval_t *r,int64_t now,bool ready,int result)
{
    if(r->pending&&result){
        r->pending=false;
        if(result>0){r->refused=0;if(++r->taken==r->total)r->running=false;}
        else if(++r->refused==OFT_INTERVAL_TRIES)r->running=false;
    }
    if(!r->running||r->pending||!ready||now<r->due_us)return false;
    int64_t every=r->every_s*1000000LL;
    r->due_us+=((now-r->due_us)/every+1)*every;
    return r->pending=true;
}
