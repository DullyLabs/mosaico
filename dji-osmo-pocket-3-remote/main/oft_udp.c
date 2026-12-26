#include "oft_udp.h"
#include "../../common/device.h"
#include "oft_wifi_wire.h"
#include "oft_pocket3.h"
#include "oft_ble.h"
#include "oft_network.h"
#include "oft_motion.h"
#include "oft_video.h"
#include "oft_video_policy.h"
#include "ui.h"
#include "esp_heap_caps.h"
#include "oft_head_target.h"
#include "oft_head_servo.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <string.h>
#include <stdio.h>

static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t udp_task;
static oft_udp_snapshot_t view;
static oft_input_t latest_input;
static atomic_bool disconnect_requested,keyframe_requested,settings_refresh,head_new_press;
static atomic_int action_request=-1,mode_request=-1;
static atomic_llong shutter_request;
static oft_shutter_action_t shutter_request_action;
static oft_shutter_tx_t shutter;
static int64_t shutter_cooldown,panorama_at;
static bool shutter_write_authorized;
static oft_interval_t interval;
static bool run_photo;
static int run_result;
static oft_settings_snapshot_t settings;
static struct {oft_setting_action_t action;unsigned a,b;int64_t at;} setting_request;
static struct {bool active,acknowledged,queried;oft_setting_action_t action;unsigned a,b;uint16_t sequence,verify_sequence;int64_t at;} setting_tx;
static unsigned subscription_cursor,rejected_subscriptions;static bool own_due;
static int64_t subscription_due,setting_send_due,poll_due,untrack_due;static unsigned polls,untracks;static atomic_bool untrack;
static uint16_t subscription_sequences[OFT_SETTINGS_SUB_COUNT];
static bool keyframe_pending;
static uint16_t keyframe_sequence;
static int64_t keyframe_deadline;
static bool requested_head_hold,head_reference_valid,head_hold_blocked,head_held;
static int64_t head_input_us;
static unsigned head_orientation_epoch;
static oft_head_target_t head_target;
static uint32_t head_generation;
static oft_head_camera_t head_camera;
static oft_head_yaw_tracker_t head_camera_yaw;
static oft_head_result_t head_result;
static bool action_pending,action_is_center;
static oft_head_center_anchor_t yaw_anchor;
static unsigned nonzero_commands,zero_commands,anchor_nonzero_count,enable_count;
static float yaw_limit_shift;
static uint16_t action_sequence;
static int64_t action_deadline,action_cooldown,disconnect_ble_due;
static int sock=-1;
static oft_wifi_session_t wire;
static oft_duml_stream_t parser;
static uint8_t rx[OFT_WIFI_DATAGRAM_MAX+1];
static uint16_t duml_counter,enable_sequence,heartbeat_sequence,last_zero_transport_sequence;
static int64_t deadline,next_ack,next_presence,next_heartbeat,last_heartbeat_reply,last_packet_us;
static oft_wifi_pending_t pending_heartbeats;
static bool registered81,enabled,have_gimbal,zero_receipt_confirmed;
static uint16_t registration_seq[2];static bool seen_registration[2];
static bool arm_pending;static unsigned arm_zero_count;static int64_t arm_due,arm_settle;
static bool attempted; /* exactly one UDP session per Wi-Fi association */
static oft_control_t control;
static const char *TAG="oft_udp";

void oft_udp_wake(void){if(udp_task)xTaskNotifyGive(udp_task);}
void oft_udp_settings_snapshot(oft_settings_snapshot_t *out)
{portENTER_CRITICAL(&mux);*out=settings;if(view.state!=OFT_UDP_READY)memset(&out->values,0,sizeof(out->values));portEXIT_CRITICAL(&mux);}
bool oft_udp_setting(oft_setting_action_t c,unsigned a,unsigned b)
{
    int64_t now=esp_timer_get_time();portENTER_CRITICAL(&mux);
    bool ok=view.state==OFT_UDP_READY&&!view.action_busy&&!head_held&&(!view.shutter_busy||interval.running)&&
        (!interval.running||(c!=OFT_SET_MODE&&c!=OFT_SET_PHOTO_SIZE&&c!=OFT_SET_PHOTO_FILE&&c!=OFT_SET_TIMER))&&
        (!settings.busy||c==OFT_SET_ZOOM||c==OFT_SET_EV||c==OFT_SET_MIC||c==OFT_SET_TRACK)&&oft_settings_can_set(&settings.values,view.camera,c,a,b,now);
    if(ok)setting_request=(typeof(setting_request)){c,a,b,now};
    else {strlcpy(settings.detail,"Not available now",sizeof(settings.detail));settings.failures++;}
    portEXIT_CRITICAL(&mux);return ok;
}
void oft_udp_stop_tracking(void){atomic_store(&untrack,true);oft_udp_wake();}
void oft_udp_snapshot(oft_udp_snapshot_t *out){portENTER_CRITICAL(&mux);*out=view;portEXIT_CRITICAL(&mux);}
bool oft_udp_shutter(int64_t at)
{
    portENTER_CRITICAL(&mux);
    oft_shutter_action_t action=oft_capture_select(view.camera,at);
    if(oft_interval_press(&interval,at,view.state==OFT_UDP_READY&&action==OFT_SHUTTER_PHOTO)){portEXIT_CRITICAL(&mux);return true;}
    bool accepted=view.state==OFT_UDP_READY&&!view.shutter_busy&&(!view.settings_busy||oft_shutter_stops(action))&&action!=OFT_SHUTTER_NONE&&!atomic_load(&shutter_request);
    if(accepted){shutter_request_action=action;atomic_store(&shutter_request,(long long)at);}
    else {strlcpy(view.shutter_detail,"Not ready yet",sizeof(view.shutter_detail));view.shutter_news++;}
    portEXIT_CRITICAL(&mux);return accepted;
}
void oft_udp_interval(oft_interval_t *out){portENTER_CRITICAL(&mux);*out=interval;portEXIT_CRITICAL(&mux);}
bool oft_udp_set_interval(unsigned every_s,unsigned total)
{
    portENTER_CRITICAL(&mux);
    bool ok=!interval.running;
    if(ok){interval.every_s=every_s;interval.total=total;}
    portEXIT_CRITICAL(&mux);return ok;
}
void oft_udp_stop_interval(void){portENTER_CRITICAL(&mux);oft_interval_stop(&interval);portEXIT_CRITICAL(&mux);}
bool oft_udp_keyframe(void)
{
    oft_udp_snapshot_t s;oft_udp_snapshot(&s);int64_t now=esp_timer_get_time();
    if(s.state!=OFT_UDP_READY||s.action_busy||s.keyframe_pending||
       now-s.started_us<5000000||(s.keyframe_sent_us&&now-s.keyframe_sent_us<oft_video_request_gap_us(s.keyframe_failures)))return false;
    bool expected=false;return atomic_compare_exchange_strong(&keyframe_requested,&expected,true);
}
static atomic_llong moved_us;
bool oft_udp_moving(void){long long at=atomic_load(&moved_us);return at&&esp_timer_get_time()-at<OFT_VIDEO_SETTLE_US;}
void oft_udp_cancel_keyframe(void){atomic_store(&keyframe_requested,false);}
void oft_udp_input(const oft_input_t *in){portENTER_CRITICAL(&mux);latest_input=*in;portEXIT_CRITICAL(&mux);}
void oft_udp_disconnect(void){atomic_store(&disconnect_requested,true);oft_udp_wake();}
void oft_udp_head_mode(bool head)
{
    portENTER_CRITICAL(&mux);memset(&latest_input,0,sizeof(latest_input));requested_head_hold=false;head_input_us=0;portEXIT_CRITICAL(&mux);
    oft_motion_haptic(false);oft_motion_set_active(head);atomic_store(&mode_request,head?1:0);oft_udp_wake();
}
void oft_udp_head_hold(bool held,bool new_press)
{
    portENTER_CRITICAL(&mux);requested_head_hold=held;head_input_us=esp_timer_get_time();portEXIT_CRITICAL(&mux);
    if(new_press)atomic_store(&head_new_press,true);
}
bool oft_udp_action(bool flip)
{
    oft_udp_snapshot_t s;oft_udp_snapshot(&s);
    if(!s.live_enabled||s.state!=OFT_UDP_READY||s.action_busy||s.panorama)return false;
    int expected=-1;return atomic_compare_exchange_strong(&action_request,&expected,flip?1:0);
}
static void state(oft_udp_state_t s,const char *detail)
{
    portENTER_CRITICAL(&mux);view.state=s;strlcpy(view.detail,detail,sizeof(view.detail));portEXIT_CRITICAL(&mux);
    ESP_LOGI(TAG,"state=%u %s",s,detail);
    wake_ui();
}
static bool transmit(const uint8_t *data,size_t n)
{
    if(sock<0||!n)return false;
    ssize_t sent=send(sock,data,n,MSG_DONTWAIT);
    if(sent!=(ssize_t)n)ESP_LOGE(TAG,"send_failed bytes=%u sent=%d errno=%d",(unsigned)n,(int)sent,errno);
    return sent==(ssize_t)n;
}
/* Called only by the UDP owner, after the caller-specific policy/encoding.
   DUML transaction IDs advance only after successful socket transmission. */
static bool send_duml(const uint8_t *raw,size_t n)
{
    uint8_t packet[128];
    size_t count=oft_wifi_wrap(&wire,raw,n,packet,sizeof(packet));
    if(!transmit(packet,count))return false;
    duml_counter++;
    return true;
}
static bool profile(oft_p3_command_t cmd,int yaw,int pitch,uint16_t *seq_out)
{
    if(cmd>=OFT_P3_PHOTO&&!shutter_write_authorized)return false;
    uint8_t raw[100];
    uint16_t seq=duml_counter;
    size_t n=oft_p3_build(cmd,seq,yaw,pitch,raw,sizeof(raw));
    /* Enable ACK gates controls, including the neutral arming/stop writes. */
    if(!n||!oft_p3_allowed(raw,n,false,enabled))return false;
    if(!send_duml(raw,n))return false;
    if(seq_out)*seq_out=seq;
    if(cmd==OFT_P3_STICK){
        if(yaw||pitch)nonzero_commands++;
        else {zero_commands++;zero_receipt_confirmed=false;last_zero_transport_sequence=wire.last_sent;}
    }
    return true;
}
static bool setting_send(oft_setting_action_t c,unsigned a,unsigned b,uint16_t *seq)
{
    uint8_t raw[100];uint16_t id=duml_counter;
    size_t n=OFT_SETS_MIC(c)?oft_settings_build_mic(&settings.values,c,a,id,raw,sizeof(raw)):oft_settings_build(c,a,b,id,raw,sizeof(raw));
    if(!n||!oft_settings_allowed(raw,n)||!enabled||view.state!=OFT_UDP_READY)return false;
    if(!send_duml(raw,n))return false;
    if(seq)*seq=id;
    if((unsigned)c<OFT_SETTINGS_SUB_COUNT)subscription_sequences[c]=id;
    return true;
}
static void setting_complete(bool success,const char *detail)
{
    setting_tx.active=false;
    portENTER_CRITICAL(&mux);settings.busy=false;view.settings_busy=false;
    if(!success){setting_request.at=0;settings.failures++;}
    strlcpy(settings.detail,detail,sizeof(settings.detail));portEXIT_CRITICAL(&mux);
    wake_ui();
}
static void setting_observed(int64_t now)
{
    if(!setting_tx.active||!setting_tx.acknowledged)return;
    const oft_settings_state_t *s=&settings.values;bool same=false;
    switch(setting_tx.action){
    case OFT_SET_VIDEO:same=s->video_valid&&s->video_us>=setting_tx.at&&s->resolution==setting_tx.a&&s->fps==setting_tx.b;break;
    case OFT_SET_ZOOM:same=s->lens_valid&&s->lens_us>=setting_tx.at&&s->lens==setting_tx.a;break;
    case OFT_SET_MODE:same=view.camera.valid&&view.camera.updated_us>=setting_tx.at&&view.camera.raw_mode==setting_tx.a;break;
    case OFT_SET_PHOTO_SIZE:same=s->photo_valid&&s->photo_us>=setting_tx.at&&s->photo_size==setting_tx.a&&s->photo_aspect==setting_tx.b;break;
    case OFT_SET_PHOTO_FILE:same=s->photo_file_valid&&s->photo_file_us>=setting_tx.at&&s->photo_file==setting_tx.a;break;
    default:break;
    }
    if(same)setting_complete(true,"");
    else if(now-setting_tx.at>5000000)setting_complete(false,"Not confirmed");
}
static bool setting_start(oft_setting_action_t c,unsigned a,unsigned b,int64_t now)
{
    uint16_t seq;setting_send_due=now+100000; // <=10Hz, one pending SET, latest slider input only
    /* Gain and mute go into the camera's newest block, so that is read first. */
    if(!(OFT_SETS_MIC(c)?setting_send(OFT_GET_MIC,0,0,&seq):setting_send(c,a,b,&seq)))return false;
    if(c==OFT_SET_TRACK)untracks=0;
    if(c==OFT_SET_GIMBAL)action_cooldown=now+2000000; // it recenters, as an action does
    setting_tx=(typeof(setting_tx)){.active=true,.action=c,.a=a,.b=b,.sequence=seq,.at=now};
    portENTER_CRITICAL(&mux);settings.busy=true;view.settings_busy=true;settings.detail[0]=0;portEXIT_CRITICAL(&mux);return true;
}
static bool answers(const oft_duml_frame_t *f,uint8_t id,uint16_t seq)
{return f->sender==1&&f->receiver==2&&f->cmd_set==2&&f->cmd_id==id&&f->sequence==seq&&(f->flags==0x80||f->flags==0xc0);}
static void mic_received(const oft_duml_frame_t *f)
{
    if(!setting_tx.queried&&answers(f,0xa0,setting_tx.sequence)){
        setting_tx.queried=true;
        if(!settings.values.mic_valid)setting_complete(false,"The Pocket 3 refused");
        else if(!setting_send(setting_tx.action,setting_tx.a,0,&setting_tx.verify_sequence))setting_complete(false,"Not sent");
    }else if(setting_tx.queried&&answers(f,0x9f,setting_tx.verify_sequence)){
        if(!f->payload_size||f->payload[0]){setting_complete(false,"The Pocket 3 refused");return;}
        portENTER_CRITICAL(&mux);oft_settings_accepted(&settings.values,setting_tx.action,setting_tx.a,0,0);portEXIT_CRITICAL(&mux);
        setting_complete(true,"");
    }
}
static void settings_received(const oft_duml_frame_t *f,int64_t now)
{
    portENTER_CRITICAL(&mux);
    bool nothing=oft_settings_tracked(&settings.values,f,now);oft_settings_mic(&settings.values,f);
    if(nothing){settings.failures++;strlcpy(settings.detail,"Nothing to track there",sizeof(settings.detail));}
    portEXIT_CRITICAL(&mux);
    if(answers(f,0xa0,f->sequence)&&!settings.values.mic_valid){
        static bool told;if(!told)ESP_LOG_BUFFER_HEX_LEVEL(TAG,f->payload,f->payload_size,ESP_LOG_WARN); /* a microphone it does not know */
        told=true;
    }
    if(!f->cmd_set&&f->cmd_id==0x99){
        if(f->sender==0x28&&f->receiver==2&&(f->flags==0x80||f->flags==0xc0)&&f->payload_size){
            for(unsigned i=0;i<OFT_SETTINGS_SUB_COUNT;i++)if(f->sequence==subscription_sequences[i]&&f->payload[0])rejected_subscriptions|=1u<<i;
        }
        portENTER_CRITICAL(&mux);oft_settings_observe(&settings.values,f,now);portEXIT_CRITICAL(&mux);
    }
    if(setting_tx.active&&OFT_SETS_MIC(setting_tx.action)){mic_received(f);return;}
    if(setting_tx.active&&f->receiver==2&&(f->flags==0x80||f->flags==0xc0)){
        uint8_t raw[100];oft_duml_frame_t wanted;size_t n=oft_settings_build(setting_tx.action,setting_tx.a,setting_tx.b,setting_tx.sequence,raw,sizeof(raw));
        if(!n||!oft_duml_decode(raw,n,&wanted)||f->sender!=wanted.receiver||f->cmd_set!=wanted.cmd_set)return;
        bool expected=f->cmd_id==wanted.cmd_id&&f->sequence==setting_tx.sequence;
        bool verify=setting_tx.queried&&f->sequence==setting_tx.verify_sequence&&
            f->cmd_id==(setting_tx.action==OFT_SET_PHOTO_SIZE?0x13:0x17);
        if(expected||verify){
            if(!f->payload_size||f->payload[0]){setting_complete(false,"The Pocket 3 refused");return;}
            if(setting_tx.action>=OFT_SET_EV){
                portENTER_CRITICAL(&mux);oft_settings_accepted(&settings.values,setting_tx.action,setting_tx.a,setting_tx.b,now);portEXIT_CRITICAL(&mux);
                bool tilt=setting_tx.action==OFT_SET_GIMBAL&&setting_tx.a!=OFT_GIMBAL_FPV;unsigned locked=setting_tx.a==OFT_GIMBAL_TILT_LOCKED;
                setting_complete(true,"");
                if(tilt&&!setting_start(OFT_SET_TILT_LOCK,locked,0,now))setting_complete(false,"Not sent");
                return;
            }
            bool size_reply=f->cmd_id==0x13,file_reply=f->cmd_id==0x17;
            if(size_reply||file_reply){
                if(f->payload_size!=(size_reply?3u:2u)){setting_complete(false,"Photo settings not read");return;}
                portENTER_CRITICAL(&mux);
                if(size_reply){settings.values.photo_size=f->payload[1];settings.values.photo_aspect=f->payload[2];settings.values.photo_valid=true;settings.values.photo_us=now;}
                else {settings.values.photo_file=f->payload[1];settings.values.photo_file_valid=true;settings.values.photo_file_us=now;}
                portEXIT_CRITICAL(&mux);
                if(setting_tx.action==OFT_GET_PHOTO_SIZE||setting_tx.action==OFT_GET_PHOTO_FILE){setting_complete(true,"");return;}
            }else setting_tx.acknowledged=true;
        }
    }
    setting_observed(now);
}
/* Apart from the other settings, as a stop must not wait for them. */
static bool stop_tracking(int64_t now)
{
    bool asked=setting_tx.active&&setting_tx.action==OFT_SET_TRACK;
    portENTER_CRITICAL(&mux);
    bool queued=setting_request.at&&setting_request.action==OFT_SET_TRACK,any=asked||queued||settings.values.tracking;
    if(queued)setting_request.at=0;
    if(any)oft_settings_accepted(&settings.values,OFT_SET_TRACK,0,0,now);
    portEXIT_CRITICAL(&mux);
    if(asked)setting_complete(true,"");
    return any;
}
static void settings_tick(int64_t now)
{
    if(view.state!=OFT_UDP_READY){setting_tx.active=false;portENTER_CRITICAL(&mux);setting_request.at=0;settings.busy=false;view.settings_busy=false;portEXIT_CRITICAL(&mux);return;}
    if(atomic_exchange(&untrack,false)&&stop_tracking(now)){untracks=3;untrack_due=now;}
    if(untracks&&now>=untrack_due){untracks--;untrack_due=now+200000;setting_send(OFT_SET_TRACK,0,0,NULL);} /* one could get lost */
    if(now>=poll_due){ /* both can change on the camera itself */
        poll_due=now+1000000;setting_send(OFT_GET_TRACK,0,0,NULL);
        if(!setting_tx.active&&oft_capture_films(view.camera.mode)&&!(polls++%5))setting_send(OFT_GET_MIC,0,0,NULL);
    }
    if(atomic_exchange(&settings_refresh,false)){subscription_cursor=0;subscription_due=now;own_due=true;}
    if((rejected_subscriptions&(1u<<OFT_SUB_VIDEO_CAP))&&oft_capture_films(view.camera.mode)){
        portENTER_CRITICAL(&mux);oft_settings_reference_pairs(&settings.values,view.camera.raw_mode);portEXIT_CRITICAL(&mux);
    }
    if(setting_tx.active){
        if(now-setting_tx.at>5000000){setting_complete(false,"No answer");return;}
        if(setting_tx.acknowledged&&!setting_tx.queried&&(setting_tx.action==OFT_SET_PHOTO_SIZE||setting_tx.action==OFT_SET_PHOTO_FILE)){
            setting_tx.queried=true;
            if(!setting_send(setting_tx.action==OFT_SET_PHOTO_SIZE?OFT_GET_PHOTO_SIZE:OFT_GET_PHOTO_FILE,0,0,&setting_tx.verify_sequence))setting_complete(false,"Not sent");
        }else if(setting_tx.acknowledged&&!setting_tx.queried&&(setting_tx.action==OFT_SET_VIDEO||setting_tx.action==OFT_SET_ZOOM)){
            setting_tx.queried=true;
            if(!setting_send(setting_tx.action==OFT_SET_VIDEO?OFT_SUB_VIDEO:OFT_SUB_LENS,0,0,NULL))setting_complete(false,"Not sent");
        }
        setting_observed(now);return;
    }
    if(now<setting_send_due)return;
    if(shutter.pending||now<shutter_cooldown||atomic_load(&shutter_request))return;
    portENTER_CRITICAL(&mux);typeof(setting_request) request=setting_request;setting_request.at=0;portEXIT_CRITICAL(&mux);
    if(request.at){
        if(now<request.at||now-request.at>2000000||view.action_busy||head_held||
            !oft_settings_can_set(&settings.values,view.camera,request.action,request.a,request.b,now))return;
        if(!setting_start(request.action,request.a,request.b,now))setting_complete(false,"Not sent");
        return;
    }
    unsigned own=view.camera.mode==OFT_CAPTURE_LAPSE?OFT_SUB_LAPSE:view.camera.mode==OFT_CAPTURE_PANORAMA?OFT_SUB_PANORAMA:OFT_SETTINGS_SUB_COUNT;
    if(own_due&&now>=subscription_due){
        own_due=false;
        if(own<OFT_SETTINGS_SUB_COUNT){subscription_due=now+250000;setting_send(own,0,0,NULL);return;}
    }
    while(subscription_cursor==OFT_SUB_LAPSE||subscription_cursor==OFT_SUB_PANORAMA)subscription_cursor++;
    if(subscription_cursor<OFT_SETTINGS_SUB_COUNT+2&&now>=subscription_due){
        if(subscription_cursor>=OFT_SETTINGS_SUB_COUNT&&view.camera.mode!=OFT_CAPTURE_PHOTO){subscription_cursor=OFT_SETTINGS_SUB_COUNT+2;return;}
        unsigned index=subscription_cursor++;subscription_due=now+250000;
        oft_setting_action_t c=index<OFT_SETTINGS_SUB_COUNT?index:index==OFT_SETTINGS_SUB_COUNT?OFT_GET_PHOTO_SIZE:OFT_GET_PHOTO_FILE;
        uint16_t seq;if(!setting_send(c,0,0,&seq))return;
        if(index>=OFT_SETTINGS_SUB_COUNT){setting_tx=(typeof(setting_tx)){.active=true,.action=c,.sequence=seq,.at=now};portENTER_CRITICAL(&mux);settings.busy=true;view.settings_busy=true;portEXIT_CRITICAL(&mux);}
    }
}
static bool send_shutter(oft_shutter_action_t action,int64_t now)
{
    oft_p3_command_t cmd=OFT_P3_PHOTO+(action-OFT_SHUTTER_PHOTO);
    uint16_t seq;shutter_write_authorized=true;bool sent=profile(cmd,0,0,&seq);shutter_write_authorized=false;
    if(sent){oft_shutter_begin(&shutter,action,seq,now);shutter_cooldown=now+750000;run_photo=false;if(action==OFT_SHUTTER_PANORAMA)panorama_at=now;}
    return sent;
}
static void interval_tick(int64_t now)
{
    portENTER_CRITICAL(&mux);
    if(view.camera.mode!=OFT_CAPTURE_PHOTO&&view.camera.mode!=OFT_CAPTURE_UNKNOWN)oft_interval_stop(&interval);
    bool running=interval.running;
    bool take=oft_interval_step(&interval,now,view.state==OFT_UDP_READY&&!settings.busy&&!shutter.pending&&now>=shutter_cooldown&&
        oft_capture_select(view.camera,now)==OFT_SHUTTER_PHOTO,run_result);
    bool gave_up=running&&!interval.running&&interval.refused>=OFT_INTERVAL_TRIES;
    if(gave_up){strlcpy(view.shutter_detail,"Stopped: check the Pocket 3",sizeof(view.shutter_detail));view.shutter_news++;}
    portEXIT_CRITICAL(&mux);
    run_result=0;
    if(gave_up)wake_ui();
    if(!take)return;
    if(send_shutter(OFT_SHUTTER_PHOTO,now))run_photo=true;
    else run_result=-1;
}
static bool control_send(int y,int p,void *unused)
{(void)unused;return profile(OFT_P3_STICK,y,p,NULL);}
static void close_session(bool fault,const char *detail)
{
    if(control.stop_required){
        oft_control_stop(&control,true,esp_timer_get_time(),control_send,NULL);
        /* Keep the final redundant neutral write before closing the socket. */
        if(!profile(OFT_P3_STICK,0,0,NULL))fault=true;
    }
    enabled=false;memset(&pending_heartbeats,0,sizeof(pending_heartbeats));
    keyframe_pending=false;atomic_store(&keyframe_requested,false);
    action_pending=arm_pending=false;yaw_anchor.pending=false;atomic_store(&action_request,-1);
    head_reference_valid=false;head_hold_blocked=true;head_held=false;oft_motion_haptic(false);
    oft_head_target_cancel(&head_target);head_camera.valid=false;head_camera_yaw.valid=false;head_result=(oft_head_result_t){0};
    if(sock>=0){close(sock);sock=-1;}
    portENTER_CRITICAL(&mux);
    memset(&latest_input,0,sizeof(latest_input));requested_head_hold=false;
    view.keyframe_pending=false;view.head_limit_mask=0;view.live_enabled=false;view.action_busy=false;
    portEXIT_CRITICAL(&mux);
    state(fault?OFT_UDP_FAULT:OFT_UDP_OFF,detail);
}
static void keyframe_failed(const char *reason)
{
    keyframe_pending=false;
    portENTER_CRITICAL(&mux);view.keyframe_pending=false;view.keyframe_failures++;strlcpy(view.keyframe_reason,reason,sizeof(view.keyframe_reason));portEXIT_CRITICAL(&mux);
}
static bool reply(const oft_duml_frame_t *f,uint8_t sender,uint8_t set,uint8_t id,uint16_t seq)
{return f->sender==sender&&f->receiver==2&&f->cmd_set==set&&f->cmd_id==id&&f->sequence==seq&&(f->flags==0x80||f->flags==0xc0);}
static void frame_received(const oft_duml_frame_t *f,void *unused)
{
    (void)unused;if(view.state==OFT_UDP_FAULT||view.state==OFT_UDP_OFF)return;
    int64_t now=esp_timer_get_time();
    oft_camera_state_t camera;
    if(oft_capture_status(f,now,&camera)){
        bool mode_changed=camera.raw_mode!=view.camera.raw_mode||!view.camera.updated_us;
        portENTER_CRITICAL(&mux);view.camera=camera;portEXIT_CRITICAL(&mux);
        if(mode_changed){
            portENTER_CRITICAL(&mux);
            settings.values.video_cap_valid=settings.values.video_valid=settings.values.lens_valid=false;
            settings.values.photo_valid=settings.values.photo_file_valid=settings.values.lapse_valid=settings.values.panorama_valid=false;
            settings.values.photo_size_count=settings.values.photo_file_count=0;
            portEXIT_CRITICAL(&mux);
            atomic_store(&settings_refresh,true);
            wake_ui();
        }
    }
    oft_shutter_reply(&shutter,f);
    settings_received(f,now);
    /* Only slow motion has these rates, so its number is certain. */
    if(!settings.values.slow_seen&&view.camera.raw_mode==OFT_MODE_SLOW&&view.camera.valid&&settings.values.video_valid&&settings.values.fps>6){
        portENTER_CRITICAL(&mux);settings.values.slow_seen=true;portEXIT_CRITICAL(&mux);remember("slow_seen",1);
    }
    portENTER_CRITICAL(&mux);oft_settings_gimbal(&settings.values,f);portEXIT_CRITICAL(&mux);
    uint8_t battery;int16_t candidates[3];float camera_yaw,camera_pitch;
    if(oft_p3_head_feedback(f,&camera_yaw,&camera_pitch)){
        float unwrapped;bool seed=!head_camera_yaw.valid;
        if(oft_head_yaw_update(&head_camera_yaw,camera_yaw,now,&unwrapped)){
            if(seed){unwrapped=oft_p3_head_yaw_seed(camera_yaw);head_camera_yaw.continuous=unwrapped;}
            head_camera=(oft_head_camera_t){unwrapped,camera_pitch,now,true};
        }else{
            head_camera.valid=false;oft_head_target_cancel(&head_target);head_hold_blocked=true;
        }
    }
    if(oft_p3_battery(f,&battery)){portENTER_CRITICAL(&mux);view.battery_valid=true;view.battery=battery;view.battery_updated_us=now;portEXIT_CRITICAL(&mux);}
    if(oft_p3_gimbal_candidates(f,candidates))have_gimbal=true;
    if(f->sender==0x48&&f->receiver==2&&f->cmd_set==0&&(f->cmd_id==0x81||f->cmd_id==0x82)&&f->flags==0x40){
        unsigned index=f->cmd_id-0x81;
        if(seen_registration[index]&&registration_seq[index]==f->sequence)return;
        if(index&&!registered81){close_session(true,"Registration82 before81");return;}
        uint8_t raw[100];size_t n=oft_p3_registration_reply(f,raw,sizeof(raw));
        if(!n){close_session(true,"Unexpected registration payload");return;}
        if(!send_duml(raw,n)){close_session(true,"Registration send failed");return;}
        seen_registration[index]=true;registration_seq[index]=f->sequence;
        if(!index)registered81=true;
        else if(!enable_count){
            enable_count++;
            if(!profile(OFT_P3_ENABLE,0,0,&enable_sequence)){close_session(true,"Enable-once send failed");return;}
            state(OFT_UDP_ENABLE,"Waiting for normal-view enable ACK");deadline=now+5000000;
        }
    }
    if(keyframe_pending&&reply(f,0x41,9,0xa8,keyframe_sequence)){
        if(f->payload_size==1&&!f->payload[0]){
            keyframe_pending=false;
            portENTER_CRITICAL(&mux);view.keyframe_pending=false;view.keyframe_replies=view.keyframe_requests;view.keyframe_failures=0;portEXIT_CRITICAL(&mux);
        }else{
            char reason[24];snprintf(reason,sizeof(reason),"refused (%02X)",f->payload_size?f->payload[0]:0);
            keyframe_failed(reason);
        }
    }
    if(view.state==OFT_UDP_ENABLE&&reply(f,0x41,9,0xa8,enable_sequence)){
        if(f->payload_size!=1||f->payload[0]){close_session(true,"Normal-view enable rejected");return;}
        enabled=true;deadline=now+5000000;next_heartbeat=0;
        state(OFT_UDP_ENABLE,"Enabled; checking control keepalive");
    }
    if(reply(f,4,4,0x50,f->sequence)&&oft_wifi_pending_take(&pending_heartbeats,f->sequence)){
        if(!oft_settings_keepalive(f->payload,f->payload_size)){close_session(true,"Unexpected control keepalive response");return;}
        last_heartbeat_reply=now;
        if(view.state==OFT_UDP_ENABLE){
            arm_pending=true;arm_zero_count=0;arm_due=now;arm_settle=0;deadline=arm_due+2500000;
            state(OFT_UDP_ARMING,"Preparing controls; release the joystick");
        }
    }
    if(action_pending&&reply(f,4,4,0x4c,action_sequence)){
        if(!f->payload_size||f->payload[0]){close_session(true,"Gimbal action rejected");return;}
        action_pending=false;action_cooldown=now+2000000;
        if(action_is_center){oft_head_center_begin(&yaw_anchor,now);anchor_nonzero_count=nonzero_commands;}
    }
}
static void open_session(const char *ip)
{
    bool slow=recall("slow_seen",0);
    portENTER_CRITICAL(&mux);memset(&settings,0,sizeof(settings));settings.values.slow_seen=slow;setting_request.at=0;portEXIT_CRITICAL(&mux);
    memset(&setting_tx,0,sizeof(setting_tx));subscription_cursor=0;subscription_due=0;own_due=true;setting_send_due=poll_due=0;polls=untracks=0;atomic_store(&untrack,false);rejected_subscriptions=0;
    memset(subscription_sequences,0,sizeof(subscription_sequences));atomic_store(&settings_refresh,false);
    shutter=(oft_shutter_tx_t){0};shutter_cooldown=panorama_at=0;atomic_store(&shutter_request,0);
    memset(&wire,0,sizeof(wire));memset(&parser,0,sizeof(parser));oft_control_init(&control);
    portENTER_CRITICAL(&mux);
    control.blocked_gesture=latest_input.gesture;control.have_blocked_gesture=true;
    bool head_mode=view.head_mode;memset(&view,0,sizeof(view));view.head_mode=head_mode;view.started_us=esp_timer_get_time();
    memset(&latest_input,0,sizeof(latest_input));
    portEXIT_CRITICAL(&mux);
    action_pending=arm_pending=false;action_cooldown=0;yaw_anchor.pending=false;yaw_limit_shift=0;
    nonzero_commands=zero_commands=enable_count=0;have_gimbal=zero_receipt_confirmed=false;last_packet_us=0;
    head_camera.valid=false;head_camera_yaw.valid=false;head_result=(oft_head_result_t){0};
    head_reference_valid=false;head_hold_blocked=true;head_held=false;oft_head_target_cancel(&head_target);
    atomic_store(&head_new_press,false);
    duml_counter=0;registered81=enabled=false;memset(seen_registration,0,sizeof(seen_registration));
    memset(&pending_heartbeats,0,sizeof(pending_heartbeats));last_heartbeat_reply=0;
    uint16_t id=(uint16_t)(esp_random()%65535+1),seed=(uint16_t)(esp_random()&0xfff8);
    oft_wifi_init(&wire,id,seed);
    sock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(sock<0){close_session(true,"UDP socket allocation failed");return;}
    struct sockaddr_in local={.sin_family=AF_INET,.sin_port=0},peer={.sin_family=AF_INET,.sin_port=htons(9004)};
    if(inet_pton(AF_INET,ip,&local.sin_addr)!=1||inet_pton(AF_INET,"192.168.2.1",&peer.sin_addr)!=1||
        bind(sock,(struct sockaddr*)&local,sizeof(local))||connect(sock,(struct sockaddr*)&peer,sizeof(peer))||fcntl(sock,F_SETFL,O_NONBLOCK)<0){
        close_session(true,"UDP ephemeral bind/connect failed");return;
    }
    uint8_t packet[64];size_t n=oft_wifi_handshake(&wire,packet,sizeof(packet));
    if(!transmit(packet,n)){close_session(true,"Handshake send failed");return;}
    state(OFT_UDP_HANDSHAKE,"UDP handshake");deadline=esp_timer_get_time()+3000000;
}
static void receive_packet(const uint8_t *p,size_t n)
{
    oft_wifi_packet_t v;
    if(!oft_wifi_parse_session(&wire,p,n,&v))return;
    int64_t now=esp_timer_get_time();
    last_packet_us=now;
    if(view.state==OFT_UDP_HANDSHAKE){
        if(!oft_wifi_handshake_accepted(&v))return;
        state(OFT_UDP_REGISTER,"Registering application");deadline=now+5000000;next_ack=now;next_presence=now+1000000;
        if(!profile(OFT_P3_OPEN,0,0,NULL)||!profile(OFT_P3_PRESENCE,0,0,NULL))close_session(true,"Application open failed");
        return;
    }
    if(v.type==0)return; /* delayed duplicate handshake response */
    if(!oft_wifi_observe(&wire,&v))return;
    if(v.type==1&&zero_commands&&(uint16_t)(wire.peer-last_zero_transport_sequence)<0x8000)zero_receipt_confirmed=true;
    oft_duml_frame_t direct;
    if(oft_wifi_direct_duml(&v,&direct)){frame_received(&direct,NULL);return;}
    if(v.type==2){oft_video_feed(p,n,now);return;}
    if(v.type==1||v.type==3){
        size_t offset=v.type==1?34:8;
        memset(&parser,0,sizeof(parser));oft_duml_feed(&parser,p+offset,n-offset,frame_received,NULL);
    }
}
static void timers(int64_t now)
{
    if(view.state<OFT_UDP_REGISTER||view.state==OFT_UDP_FAULT)return;
    if(wire.have_status&&now>=next_ack){
        uint8_t packet[40];size_t n=oft_wifi_ack(&wire,packet,sizeof(packet));
        if(!transmit(packet,n)){close_session(true,"Flow ACK failed");return;}
        next_ack+=25000;if(next_ack<=now)next_ack=now+25000;
    }
    if(now>=next_presence){
        next_presence=now+1000000;if(!profile(OFT_P3_PRESENCE,0,0,NULL)){close_session(true,"APP presence failed");return;}
    }
    if(enabled&&now>=next_heartbeat){
        if(!profile(OFT_P3_CONTROL_HEARTBEAT,0,0,&heartbeat_sequence)){close_session(true,"Control keepalive send failed");return;}
        oft_wifi_pending_add(&pending_heartbeats,heartbeat_sequence);next_heartbeat=now+1000000;
        if(!last_heartbeat_reply)last_heartbeat_reply=now;
    }
    if(enabled&&now-last_heartbeat_reply>3000000){close_session(true,"Control keepalive timeout");return;}
    if(last_packet_us&&now-last_packet_us>3000000){close_session(true,"UDP receive timeout");return;}
    if(action_pending&&now>=action_deadline){close_session(true,"Gimbal action ACK timeout");return;}
    if(keyframe_pending&&now>=keyframe_deadline)keyframe_failed("not answered");
    if(atomic_exchange(&keyframe_requested,false)&&view.state==OFT_UDP_READY&&!action_pending&&!keyframe_pending&&
       now-view.started_us>=5000000&&(!view.keyframe_sent_us||now-view.keyframe_sent_us>=oft_video_request_gap_us(view.keyframe_failures))){
        bool sent=profile(OFT_P3_ENABLE,0,0,&keyframe_sequence);
        portENTER_CRITICAL(&mux);view.keyframe_requests++;view.keyframe_sent_us=now;view.keyframe_pending=sent;portEXIT_CRITICAL(&mux);
        keyframe_pending=sent;keyframe_deadline=now+3000000;
        if(!sent)keyframe_failed("not sent");
    }
    if(arm_pending){
        if(arm_zero_count<3&&now>=arm_due){
            if(!profile(OFT_P3_STICK,0,0,NULL)){close_session(true,"Initial center send failed");return;}
            arm_zero_count++;arm_due=now+50000;if(arm_zero_count==3)arm_settle=now+500000;
        }else if(arm_zero_count==3&&now>=arm_settle&&zero_receipt_confirmed&&have_gimbal){
            arm_pending=false;deadline=0;
            portENTER_CRITICAL(&mux);
            control.blocked_gesture=latest_input.gesture;control.have_blocked_gesture=true;
            memset(&latest_input,0,sizeof(latest_input));control.state=OFT_CONTROL_ARMED;
            view.live_enabled=true;
            portEXIT_CRITICAL(&mux);
            state(OFT_UDP_READY,"LIVE ready / release to stop");
        }
    }
}
static void manager(void *unused)
{
    (void)unused;
    for(;;){
        oft_network_snapshot_t wifi;oft_network_snapshot(&wifi);oft_ble_snapshot_t ble;oft_ble_snapshot(&ble);
        if(view.state!=OFT_UDP_READY){
            atomic_store(&shutter_request,0);shutter.pending=false;run_result=0;
            portENTER_CRITICAL(&mux);interval.pending=false;portEXIT_CRITICAL(&mux);
        }
        bool gate=wifi.state==OFT_NETWORK_CONNECTED&&ble.state==OFT_BLE_READY&&ble.pairing_status==1;
        if(!gate){
            if(sock>=0)close_session(view.state==OFT_UDP_READY,"Network/BLE unavailable");
            attempted=false;
            if(view.state==OFT_UDP_FAULT&&ble.state<OFT_BLE_READY)state(OFT_UDP_OFF,"");
        }else if(!attempted){attempted=true;open_session(wifi.ip);}
        if(atomic_exchange(&disconnect_requested,false)){
            if(stop_tracking(esp_timer_get_time())||untracks)for(int i=0;i<2;i++)setting_send(OFT_SET_TRACK,0,0,NULL);
            close_session(false,"Stopping before disconnect");attempted=true;
            /* Leave the STA up briefly so queued center datagrams are not
               immediately flushed by esp_wifi_stop. */
            disconnect_ble_due=esp_timer_get_time()+300000;
        }
        if(disconnect_ble_due&&esp_timer_get_time()>=disconnect_ble_due){disconnect_ble_due=0;oft_ble_disconnect();}
        int mode=atomic_exchange(&mode_request,-1);
        if(mode>=0){
            oft_control_stop(&control,false,esp_timer_get_time(),control_send,NULL);
            head_reference_valid=false;head_hold_blocked=false;head_held=false;oft_motion_haptic(false);
            oft_head_target_cancel(&head_target);head_result=(oft_head_result_t){0};
            portENTER_CRITICAL(&mux);view.head_mode=mode==1;view.head_limit_mask=0;memset(&latest_input,0,sizeof(latest_input));portEXIT_CRITICAL(&mux);
            if(control.state==OFT_CONTROL_FAULT)close_session(true,"Cannot stop before mode change");
            else oft_control_init(&control); /* cleared only AFTER successful stop */
        }
        if(yaw_anchor.pending){
            float center,shift;
            if(oft_head_center_sample(&yaw_anchor,head_camera,nonzero_commands==anchor_nonzero_count,esp_timer_get_time(),&center)&&
               oft_p3_head_center_shift(center,&shift))yaw_limit_shift=shift;
        }
        if(view.head_mode){
            oft_motion_snapshot_t motion;oft_motion_snapshot(&motion);
            bool wanted;int64_t at;
            portENTER_CRITICAL(&mux);wanted=requested_head_hold;at=head_input_us;portEXIT_CRITICAL(&mux);
            int64_t head_now=esp_timer_get_time();
            oft_head_bounds_t bounds=oft_p3_head_bounds();
            bounds.yaw_min+=yaw_limit_shift;bounds.yaw_max+=yaw_limit_shift;
            bool in_profile=head_camera.valid&&head_camera.yaw>=bounds.yaw_min-3&&head_camera.yaw<=bounds.yaw_max+3&&
                head_camera.pitch>=bounds.pitch_min-3&&head_camera.pitch<=bounds.pitch_max+3;
            bool ready=motion.imu_ok&&motion.bias_ready&&motion.orientation_ready&&head_now>=motion.sample_us&&head_now-motion.sample_us<100000;
            if(atomic_exchange(&head_new_press,false)){
                head_hold_blocked=false;head_reference_valid=false;oft_head_target_init(&head_target);
                head_generation++;
            }
            if(wanted&&(!ready||head_now-at>=250000||yaw_anchor.pending))head_hold_blocked=true;
            if(head_reference_valid&&head_orientation_epoch!=motion.orientation_epoch)head_hold_blocked=true;
            bool held=wanted&&!head_hold_blocked&&ready&&!action_pending;
            if(held&&!head_reference_valid){head_reference_valid=true;head_orientation_epoch=motion.orientation_epoch;}
            if(!held)head_reference_valid=false;
            head_result=oft_head_target_step(&head_target,held,at,motion.orientation,motion.sample_us,
                (view.state==OFT_UDP_READY&&in_profile?head_camera:(oft_head_camera_t){0}),bounds,head_now);
            if(head_result.release_required){oft_head_target_cancel(&head_target);head_hold_blocked=true;head_result.active=false;}
            unsigned limits=oft_head_limit_status(head_camera,bounds,head_now,view.state==OFT_UDP_READY&&in_profile&&!action_pending);
            oft_motion_haptic(limits!=0);
            head_held=held;
            portENTER_CRITICAL(&mux);
            view.head_sensor_ready=ready;view.head_sensor_calibrated=motion.bias_ready;
            view.head_tracking=head_result.active;view.head_limit_mask=limits;
            portEXIT_CRITICAL(&mux);
        }
        for(unsigned batch=0;batch<64&&sock>=0;batch++){
            ssize_t n=recv(sock,rx,sizeof(rx),MSG_DONTWAIT);
            if(n<0){if(errno!=EAGAIN&&errno!=EWOULDBLOCK)close_session(true,"UDP receive failed");break;}
            receive_packet(rx,(size_t)n);timers(esp_timer_get_time());
        }
        if(sock>=0){
            int64_t now=esp_timer_get_time();timers(now);
            portENTER_CRITICAL(&mux);long long press=atomic_exchange(&shutter_request,0);oft_shutter_action_t pressed_action=shutter_request_action;portEXIT_CRITICAL(&mux);
            if(press&&view.state==OFT_UDP_READY&&!shutter.pending&&now>=shutter_cooldown&&now>=press&&now-press<500000){
                oft_shutter_action_t action=oft_capture_select(view.camera,now);
                if(action!=OFT_SHUTTER_NONE&&action==pressed_action&&(!settings.busy||oft_shutter_stops(action))){
                    bool sent=send_shutter(action,now);
                    portENTER_CRITICAL(&mux);strlcpy(view.shutter_detail,sent?"":"Not sent",sizeof(view.shutter_detail));view.shutter_news++;portEXIT_CRITICAL(&mux);
                }
            }
            oft_shutter_observe(&shutter,view.camera,now);
            if(shutter.result){
                int result=shutter.result;shutter.result=0;
                if(result<0)panorama_at=0;
                const char *detail=result==-1?"No answer: check the Pocket 3":result<0?"The Pocket 3 refused":shutter.action!=OFT_SHUTTER_PHOTO?"":settings.values.timer?"Photo timer started":"Photo taken";
                if(run_photo){run_result=result<0?-1:1;detail="";run_photo=false;}
                portENTER_CRITICAL(&mux);strlcpy(view.shutter_detail,detail,sizeof(view.shutter_detail));view.shutter_news++;portEXIT_CRITICAL(&mux);
                wake_ui();
            }
            interval_tick(now);
            if(deadline&&now>=deadline)close_session(true,"UDP startup response timeout");
            if(view.state==OFT_UDP_READY){
                oft_input_t input;portENTER_CRITICAL(&mux);input=latest_input;portEXIT_CRITICAL(&mux);
                if(view.head_mode){
                    if(!oft_head_servo_input(head_result,oft_head_servo_default(),0x80000000u|head_generation,now,&input)){
                        head_hold_blocked=true;oft_head_target_cancel(&head_target);
                        input=(oft_input_t){.timestamp_us=now};
                    }
                }
                /* Sample time after the cross-core snapshot: a newer GUI
                   event must not look like a future timestamp and false-fault. */
                int64_t input_now=esp_timer_get_time();
                if(input.active||action_pending||now<action_cooldown||setting_tx.active||settings.values.tracking)atomic_store(&moved_us,input_now);
                bool link_fresh=last_packet_us&&input_now-last_packet_us<=300000;
                oft_control_tick(&control,&input,!action_pending&&link_fresh,input_now,control_send,NULL);
                if(control.state==OFT_CONTROL_FAULT)close_session(true,"Input/link watchdog or send fault");
                int action=atomic_exchange(&action_request,-1);
                if(action>=0&&!action_pending&&now>=action_cooldown&&view.state==OFT_UDP_READY){
                    head_reference_valid=false;head_hold_blocked=true;head_held=false;
                    oft_motion_haptic(false);
                    oft_head_target_cancel(&head_target);head_result.active=false;
                    oft_control_stop(&control,false,now,control_send,NULL);
                    if(control.state==OFT_CONTROL_FAULT){close_session(true,"Cannot stop before action");continue;}
                    if(!profile(action?OFT_P3_FLIP:OFT_P3_RECENTER,0,0,&action_sequence)){close_session(true,"Action send failed");continue;}
                    control.zeros_due=0;action_is_center=action==0;yaw_anchor.pending=false;
                    action_pending=true;action_deadline=now+1500000;action_cooldown=now+2000000;
                }
            }
        }
        int64_t now=esp_timer_get_time();
        settings_tick(now);
        portENTER_CRITICAL(&mux);
        /* 5 s, and longer while the camera says it is taking pictures. Those bits are known from a Nano, so they never hold it for over a minute. */
        view.panorama=panorama_at&&view.camera.mode==OFT_CAPTURE_PANORAMA&&now-panorama_at<((view.camera.flags&0x38)?60000000:5000000);
        if(!view.panorama&&!shutter.pending)panorama_at=0;
        view.shutter_busy=shutter.pending||now<shutter_cooldown||view.panorama;
        view.action_busy=action_pending||yaw_anchor.pending||now<action_cooldown;
        portEXIT_CRITICAL(&mux);
        if(sock>=0){
            int64_t wait_us=10000;
            if(wire.have_status&&next_ack>now&&next_ack-now<wait_us)wait_us=next_ack-now;
            fd_set reads;FD_ZERO(&reads);FD_SET(sock,&reads);
            struct timeval timeout={.tv_sec=0,.tv_usec=(long)wait_us};
            if(select(sock+1,&reads,NULL,NULL,&timeout)<0&&errno!=EINTR)close_session(true,"UDP wait failed");
        }else if(disconnect_ble_due){
            int64_t rem_ms=(disconnect_ble_due-now+999)/1000;
            ulTaskNotifyTake(pdTRUE,rem_ms<=0?0:pdMS_TO_TICKS((uint32_t)rem_ms)+1);
        }else ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    }
}
esp_err_t oft_udp_start(void)
{
    /* On S31, requiring DMA excludes LP RAM for the control writer's stack. */
    return xTaskCreateWithCaps(manager,"oft_udp",6144,NULL,5,&udp_task,
        MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)==pdPASS?ESP_OK:ESP_ERR_NO_MEM;
}
