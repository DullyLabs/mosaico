#include "oft_capture.h"
#include <string.h>
/* OPC CameraStatus.swift: 02/80 flags@0, recording bit7, playback bit30,
   shooting mode@57. Unknown modes are never interpreted as video by default. */
static oft_capture_mode_t mode_of(uint8_t raw)
{
    switch(raw){
    case OFT_MODE_SLOW:return OFT_CAPTURE_SLOW;case OFT_MODE_VIDEO:return OFT_CAPTURE_VIDEO;case OFT_MODE_LAPSE:return OFT_CAPTURE_LAPSE;
    case OFT_MODE_PHOTO:return OFT_CAPTURE_PHOTO;case OFT_MODE_PANORAMA:return OFT_CAPTURE_PANORAMA;default:return OFT_CAPTURE_UNKNOWN;}
}
static uint32_t read32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
bool oft_capture_status(const oft_duml_frame_t *f,int64_t now,oft_camera_state_t *out)
{
    if(!f||!out||f->sender!=1||f->receiver!=2||f->cmd_set!=2||f->cmd_id!=0x80||f->flags!=0||f->payload_size<58)return false;
    const uint8_t *p=f->payload;uint32_t flags=read32(p),total=read32(p+5),left=read32(p+17);
    *out=(oft_camera_state_t){.raw_mode=p[57],.flags=flags,.updated_us=now,
        .recording=(flags&0x80)!=0,.transition=(flags&0xc0)==0x40,.playback=(flags&0x40000000)!=0,
        .card=total&&total!=0xffffffff&&left!=0xffff&&left!=0xffffffff,.left_s=left,.recorded_s=(uint16_t)(p[29]|p[30]<<8)};
    out->mode=mode_of(p[57]);
    out->valid=out->mode!=OFT_CAPTURE_UNKNOWN&&!out->playback;
    return true;
}
oft_shutter_action_t oft_capture_select(oft_camera_state_t s,int64_t now)
{
    if(!s.valid||s.playback||s.transition||now<s.updated_us||now-s.updated_us>2000000)return OFT_SHUTTER_NONE;
    if(oft_capture_films(s.mode))return s.recording?OFT_SHUTTER_STOP:OFT_SHUTTER_START;
    if(s.mode==OFT_CAPTURE_LAPSE)return s.recording?OFT_SHUTTER_LAPSE_STOP:OFT_SHUTTER_LAPSE_START;
    return s.recording?OFT_SHUTTER_NONE:s.mode==OFT_CAPTURE_PHOTO?OFT_SHUTTER_PHOTO:OFT_SHUTTER_PANORAMA;
}
oft_button_event_t oft_button_step(oft_button_filter_t *s,bool down,int64_t now)
{
    if(down!=s->down){s->down=down;s->changed_us=now;return OFT_BUTTON_NONE;}
    if(now<s->changed_us||now-s->changed_us<(down?5000:40000))return OFT_BUTTON_NONE;
    if(!down){bool click=s->pressed;s->pressed=s->blocked=false;return click?OFT_BUTTON_CLICK:OFT_BUTTON_NONE;}
    if(s->blocked)return OFT_BUTTON_NONE;
    if(!s->pressed){s->pressed=true;s->since_us=s->changed_us;}
    if(now-s->since_us<500000)return OFT_BUTTON_NONE;
    s->pressed=false;s->blocked=true;return OFT_BUTTON_HELD;
}
void oft_shutter_begin(oft_shutter_tx_t *t,oft_shutter_action_t action,uint16_t seq,int64_t now)
{*t=(oft_shutter_tx_t){.action=action,.sequence=seq,.sent_us=now,.pending=action!=OFT_SHUTTER_NONE};}
bool oft_shutter_reply(oft_shutter_tx_t *t,const oft_duml_frame_t *f)
{
    if(!t->pending||!f||f->sender!=1||f->receiver!=2||f->cmd_set!=2||
       f->cmd_id!=(t->action==OFT_SHUTTER_START||t->action==OFT_SHUTTER_STOP?2:1)||f->sequence!=t->sequence||(f->flags!=0x80&&f->flags!=0xc0))return false;
    if(f->payload_size!=1||f->payload[0]){t->result=-2;t->pending=false;return true;}
    t->acknowledged=true;
    if(oft_shutter_still(t->action)){t->pending=false;t->result=1;} // Accepted, not proof of an SD file.
    return true;
}
void oft_shutter_observe(oft_shutter_tx_t *t,oft_camera_state_t s,int64_t now)
{
    if(!t->pending)return;
    if(t->acknowledged&&s.valid&&!s.transition&&s.updated_us>t->sent_us&&
        (oft_capture_films(s.mode)||s.mode==OFT_CAPTURE_LAPSE)&&s.recording==!oft_shutter_stops(t->action)){
        t->pending=false;t->result=1;return;
    }
    int64_t patience=t->acknowledged&&t->action==OFT_SHUTTER_LAPSE_START?8000000:4000000; /* a timelapse takes about 5 s to start on a Nano */
    if(now<t->sent_us||now-t->sent_us>=patience){t->pending=false;t->result=-1;}
}
