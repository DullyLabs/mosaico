#include "oft_udp.h"
#include "oft_wifi_wire.h"
#include "oft_pocket3.h"
#include "oft_ble.h"
#include "oft_network.h"
#include "oft_motion.h"
#include "oft_video.h"
#include "oft_video_policy.h"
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
#include <math.h>

static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static oft_udp_snapshot_t view;
static oft_input_t latest_input;
static atomic_bool stop_requested;
static atomic_bool disconnect_requested;
static atomic_int action_request=-1;
static atomic_int mode_request=-1;
static atomic_bool keyframe_requested;
static atomic_llong shutter_request;
static oft_shutter_action_t shutter_request_action;
static oft_shutter_tx_t shutter;
static int64_t shutter_cooldown;
static bool shutter_write_authorized;
static oft_settings_snapshot_t settings;
static struct {oft_setting_action_t action;unsigned a,b;int64_t at;} setting_request;
static struct {bool active,acknowledged,queried;oft_setting_action_t action;unsigned a,b;uint16_t sequence,verify_sequence;int64_t at;} setting_tx;
static atomic_bool settings_refresh;
static unsigned subscription_cursor;
static int64_t subscription_due;
static int64_t setting_send_due;
static uint16_t subscription_sequences[OFT_SETTINGS_SUB_COUNT];static unsigned rejected_subscriptions;
static bool keyframe_pending;
static uint16_t keyframe_sequence;
static int64_t keyframe_deadline;
static bool requested_head_hold,head_reference_valid,head_hold_blocked;
static int64_t head_input_us;
static unsigned head_orientation_epoch;
static oft_head_target_t head_target;
static atomic_bool head_new_press;
static uint32_t head_generation;
static oft_head_camera_t head_camera;
static oft_head_yaw_tracker_t head_camera_yaw;
static oft_head_result_t head_result;
static unsigned head_log_status=~0u;
static bool action_pending;
static bool action_is_center;
static oft_head_center_anchor_t yaw_anchor;
static unsigned anchor_nonzero_count;
static float yaw_limit_shift;
static uint16_t action_sequence;
static int64_t action_deadline,action_cooldown;
static int64_t disconnect_ble_due;
static int sock=-1;
static oft_wifi_session_t wire;
static oft_duml_stream_t parser;
static uint8_t rx[OFT_WIFI_DATAGRAM_MAX+1];
static uint16_t duml_counter,enable_sequence,heartbeat_sequence;
static uint16_t last_zero_transport_sequence;
static int64_t deadline,next_ack,next_presence,next_heartbeat,last_heartbeat_reply;
static oft_wifi_pending_t pending_heartbeats;
static bool registered81,enabled;
static uint16_t registration_seq[2];static bool seen_registration[2];
static bool arm_pending;static unsigned arm_zero_count;static int64_t arm_due,arm_settle;
static bool attempted; /* exactly one UDP session per Wi-Fi association */
static oft_control_t control;
static const char *TAG="oft_udp";
void oft_udp_settings_snapshot(oft_settings_snapshot_t *out)
{portENTER_CRITICAL(&mux);*out=settings;if(view.state!=OFT_UDP_READY)memset(&out->values,0,sizeof(out->values));portEXIT_CRITICAL(&mux);}
void oft_udp_settings_refresh(void){atomic_store(&settings_refresh,true);}
bool oft_udp_setting(oft_setting_action_t c,unsigned a,unsigned b)
{
    int64_t now=esp_timer_get_time();portENTER_CRITICAL(&mux);
    bool ok=view.state==OFT_UDP_READY&&!view.action_busy&&!view.head_held&&!view.shutter_busy&&
        (!settings.busy||c==OFT_SET_ZOOM)&&oft_settings_can_set(&settings.values,view.camera,c,a,b,now);
    if(ok)setting_request=(typeof(setting_request)){c,a,b,now};
    else strlcpy(settings.detail,"Not available now",sizeof(settings.detail));
    portEXIT_CRITICAL(&mux);return ok;
}
void oft_udp_snapshot(oft_udp_snapshot_t *out){portENTER_CRITICAL(&mux);*out=view;portEXIT_CRITICAL(&mux);}
bool oft_udp_shutter(int64_t at)
{
    portENTER_CRITICAL(&mux);
    oft_shutter_action_t action=oft_capture_select(view.camera,at);
    bool accepted=view.state==OFT_UDP_READY&&!view.shutter_busy&&(!view.settings_busy||action==OFT_SHUTTER_STOP)&&action!=OFT_SHUTTER_NONE&&!atomic_load(&shutter_request);
    if(accepted){shutter_request_action=action;atomic_store(&shutter_request,(long long)at);}
    else strlcpy(view.shutter_detail,"Not ready yet",sizeof(view.shutter_detail));
    portEXIT_CRITICAL(&mux);return accepted;
}
bool oft_udp_keyframe(void)
{
    oft_udp_snapshot_t s;oft_udp_snapshot(&s);int64_t now=esp_timer_get_time();
    if(s.state!=OFT_UDP_READY||s.action_busy||s.keyframe_pending||
       now-s.started_us<5000000||(s.keyframe_sent_us&&now-s.keyframe_sent_us<oft_video_request_gap_us(s.keyframe_failures)))return false;
    bool expected=false;return atomic_compare_exchange_strong(&keyframe_requested,&expected,true);
}
void oft_udp_cancel_keyframe(void){atomic_store(&keyframe_requested,false);}
void oft_udp_input(const oft_input_t *in){portENTER_CRITICAL(&mux);latest_input=*in;portEXIT_CRITICAL(&mux);}
void oft_udp_stop(void){atomic_store(&stop_requested,true);}
void oft_udp_disconnect(void){atomic_store(&disconnect_requested,true);}
void oft_udp_head_mode(bool head)
{
    portENTER_CRITICAL(&mux);memset(&latest_input,0,sizeof(latest_input));requested_head_hold=false;head_input_us=0;portEXIT_CRITICAL(&mux);
    oft_motion_haptic(false);atomic_store(&mode_request,head?1:0);
}
void oft_udp_head_hold(bool held,bool new_press)
{
    portENTER_CRITICAL(&mux);requested_head_hold=held;head_input_us=esp_timer_get_time();portEXIT_CRITICAL(&mux);
    if(new_press)atomic_store(&head_new_press,true);
    /* Release stops camera motion. A fresh measured soft-limit indication may
       remain while HEAD is selected; mode exit/disconnect always stops haptics. */
}
bool oft_udp_action(bool flip)
{
    oft_udp_snapshot_t s;oft_udp_snapshot(&s);
    if(!s.live_enabled||s.state!=OFT_UDP_READY||s.action_busy)return false;
    int expected=-1;return atomic_compare_exchange_strong(&action_request,&expected,flip?1:0);
}
static void state(oft_udp_state_t s,const char *detail)
{
    portENTER_CRITICAL(&mux);view.state=s;strlcpy(view.detail,detail,sizeof(view.detail));portEXIT_CRITICAL(&mux);
    ESP_LOGI(TAG,"state=%u %s",s,detail);
}
static bool transmit(const uint8_t *data,size_t n)
{
    if(sock<0||!n)return false;
    ssize_t sent=send(sock,data,n,MSG_DONTWAIT);
    if(sent!=(ssize_t)n)ESP_LOGE(TAG,"send_failed bytes=%u sent=%d errno=%d internal_free=%u largest=%u",
        (unsigned)n,(int)sent,errno,(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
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
    portENTER_CRITICAL(&mux);view.commands++;
    if(cmd==OFT_P3_STICK){
        if(yaw||pitch)view.nonzero_commands++;
        else {view.zero_commands++;view.zero_receipt_confirmed=false;last_zero_transport_sequence=wire.last_sent;}
    }
    portEXIT_CRITICAL(&mux);
    return true;
}
static bool setting_send(oft_setting_action_t c,unsigned a,unsigned b,uint16_t *seq)
{
    uint8_t raw[100];uint16_t id=duml_counter;
    size_t n=oft_settings_build(c,a,b,id,raw,sizeof(raw));
    if(!n||!oft_settings_allowed(raw,n)||!enabled||view.state!=OFT_UDP_READY)return false;
    if(!send_duml(raw,n))return false;
    if(seq)*seq=id;
    if((unsigned)c<OFT_SETTINGS_SUB_COUNT)subscription_sequences[c]=id;
    portENTER_CRITICAL(&mux);view.commands++;settings.sent++;portEXIT_CRITICAL(&mux);return true;
}
static void setting_complete(bool success,const char *detail)
{
    setting_tx.active=false;
    portENTER_CRITICAL(&mux);settings.busy=false;view.settings_busy=false;
    if(success)settings.confirmed++;else {settings.errors++;setting_request.at=0;}
    strlcpy(settings.detail,detail,sizeof(settings.detail));portEXIT_CRITICAL(&mux);
    ESP_LOGI(TAG,"settings result=%d action=%u %s",success,setting_tx.action,detail);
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
static void settings_received(const oft_duml_frame_t *f,int64_t now)
{
    if(!f->cmd_set&&f->cmd_id==0x99){
        if(f->sender==0x28&&f->receiver==2&&(f->flags==0x80||f->flags==0xc0)&&f->payload_size){
            for(unsigned i=0;i<OFT_SETTINGS_SUB_COUNT;i++)if(f->sequence==subscription_sequences[i]&&f->payload[0]){
                rejected_subscriptions|=1u<<i;ESP_LOGI(TAG,"settings subscription=%s status=%u",oft_settings_key(i),f->payload[0]);
            }
        }
        portENTER_CRITICAL(&mux);oft_settings_observe(&settings.values,f,now);portEXIT_CRITICAL(&mux);
    }
    if(setting_tx.active&&f->sender==1&&f->receiver==2&&f->cmd_set==2&&(f->flags==0x80||f->flags==0xc0)){
        uint8_t raw[100];oft_duml_frame_t wanted;size_t n=oft_settings_build(setting_tx.action,setting_tx.a,setting_tx.b,setting_tx.sequence,raw,sizeof(raw));
        bool expected=n&&oft_duml_decode(raw,n,&wanted)&&f->cmd_id==wanted.cmd_id&&f->sequence==setting_tx.sequence;
        bool verify=setting_tx.queried&&f->sequence==setting_tx.verify_sequence&&
            f->cmd_id==(setting_tx.action==OFT_SET_PHOTO_SIZE?0x13:0x17);
        if(expected||verify){
            if(!f->payload_size||f->payload[0]){setting_complete(false,"The Pocket 3 refused");return;}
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
static void settings_tick(int64_t now)
{
    if(view.state!=OFT_UDP_READY){setting_tx.active=false;portENTER_CRITICAL(&mux);setting_request.at=0;settings.busy=false;view.settings_busy=false;portEXIT_CRITICAL(&mux);return;}
    if(atomic_exchange(&settings_refresh,false)){subscription_cursor=0;subscription_due=now;}
    if((rejected_subscriptions&(1u<<OFT_SUB_VIDEO_CAP))&&view.camera.raw_mode==1){
        portENTER_CRITICAL(&mux);bool added=oft_settings_reference_pairs(&settings.values,view.camera.raw_mode);
        if(added){strlcpy(settings.detail,"",sizeof(settings.detail));}portEXIT_CRITICAL(&mux);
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
        if(now<request.at||now-request.at>2000000||view.action_busy||view.head_held||view.shutter_busy||
            !oft_settings_can_set(&settings.values,view.camera,request.action,request.a,request.b,now))return;
        uint16_t seq;
        setting_send_due=now+100000; // <=10Hz, one pending SET, latest slider input only
        if(!setting_send(request.action,request.a,request.b,&seq)){setting_complete(false,"Not sent");return;}
        setting_tx=(typeof(setting_tx)){.active=true,.action=request.action,.a=request.a,.b=request.b,.sequence=seq,.at=now};
        portENTER_CRITICAL(&mux);settings.busy=true;view.settings_busy=true;strlcpy(settings.detail,"",sizeof(settings.detail));portEXIT_CRITICAL(&mux);return;
    }
    if(subscription_cursor<OFT_SETTINGS_SUB_COUNT+2&&now>=subscription_due){
        if(subscription_cursor>=OFT_SETTINGS_SUB_COUNT&&view.camera.mode!=OFT_CAPTURE_PHOTO){subscription_cursor=OFT_SETTINGS_SUB_COUNT+2;return;}
        unsigned index=subscription_cursor++;subscription_due=now+250000;
        oft_setting_action_t c=index<OFT_SETTINGS_SUB_COUNT?index:index==OFT_SETTINGS_SUB_COUNT?OFT_GET_PHOTO_SIZE:OFT_GET_PHOTO_FILE;
        uint16_t seq;if(!setting_send(c,0,0,&seq))return;
        if(index>=OFT_SETTINGS_SUB_COUNT){setting_tx=(typeof(setting_tx)){.active=true,.action=c,.sequence=seq,.at=now};portENTER_CRITICAL(&mux);settings.busy=true;view.settings_busy=true;portEXIT_CRITICAL(&mux);}
    }
}
static bool control_send(int y,int p,void *unused)
{(void)unused;return profile(OFT_P3_STICK,y,p,NULL);}
static void close_session(bool fault,const char *detail)
{
    if(control.stop_required){
        oft_control_stop(&control,true,esp_timer_get_time(),control_send,NULL);
        /* Keep the final redundant neutral write before closing the socket. */
        if(!profile(OFT_P3_STICK,0,0,NULL)){portENTER_CRITICAL(&mux);view.control_failures++;portEXIT_CRITICAL(&mux);fault=true;}
    }
    enabled=false;memset(&pending_heartbeats,0,sizeof(pending_heartbeats));
    keyframe_pending=false;atomic_store(&keyframe_requested,false);
    portENTER_CRITICAL(&mux);view.keyframe_pending=false;portEXIT_CRITICAL(&mux);
    action_pending=arm_pending=false;yaw_anchor.pending=false;atomic_store(&action_request,-1);
    head_reference_valid=false;head_hold_blocked=true;oft_motion_haptic(false);
    oft_head_target_cancel(&head_target);head_camera.valid=false;head_camera_yaw.valid=false;head_result=(oft_head_result_t){0};
    portENTER_CRITICAL(&mux);view.head_limit_mask=0;portEXIT_CRITICAL(&mux);
    if(sock>=0){close(sock);sock=-1;}
    portENTER_CRITICAL(&mux);memset(&latest_input,0,sizeof(latest_input));requested_head_hold=false;view.head_held=false;view.live_enabled=false;view.action_busy=false;view.control_state=fault?OFT_CONTROL_FAULT:OFT_CONTROL_DISABLED;portEXIT_CRITICAL(&mux);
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
    oft_camera_state_t camera;
    if(oft_capture_status(f,esp_timer_get_time(),&camera)){
        bool mode_changed=camera.raw_mode!=view.camera.raw_mode||!view.camera.updated_us;
        bool changed=camera.raw_mode!=view.camera.raw_mode||camera.recording!=view.camera.recording||!view.camera.updated_us;
        portENTER_CRITICAL(&mux);view.camera=camera;portEXIT_CRITICAL(&mux);
        if(mode_changed){portENTER_CRITICAL(&mux);settings.values.video_cap_valid=false;settings.values.video_valid=false;settings.values.lens_valid=false;settings.values.photo_valid=false;settings.values.photo_file_valid=false;settings.values.photo_size_count=0;settings.values.photo_file_count=0;portEXIT_CRITICAL(&mux);atomic_store(&settings_refresh,true);}
        if(changed){ESP_LOGI(TAG,"camera mode=%u known=%d rec=%d flags=%08lx bytes=%u",camera.raw_mode,camera.valid,camera.recording,(unsigned long)camera.flags,(unsigned)f->payload_size);}
    }
    oft_shutter_reply(&shutter,f);
    settings_received(f,esp_timer_get_time());
    uint8_t battery;int16_t candidates[3];
    float camera_yaw,camera_pitch;
    if(oft_p3_head_feedback(f,&camera_yaw,&camera_pitch)){
        int64_t at=esp_timer_get_time();float unwrapped;bool seed=!head_camera_yaw.valid;
        if(oft_head_yaw_update(&head_camera_yaw,camera_yaw,at,&unwrapped)){
            if(seed){unwrapped=oft_p3_head_yaw_seed(camera_yaw);head_camera_yaw.continuous=unwrapped;}
            head_camera=(oft_head_camera_t){unwrapped,camera_pitch,at,true};
        }
        else{
            head_camera.valid=false;oft_head_target_cancel(&head_target);head_hold_blocked=true;
        }
    }
    portENTER_CRITICAL(&mux);view.frames++;
    if(oft_p3_battery(f,&battery)){view.battery_valid=true;view.battery=battery;view.battery_updated_us=esp_timer_get_time();}
    if(oft_p3_gimbal_candidates(f,candidates))view.have_gimbal=true;
    portEXIT_CRITICAL(&mux);
    if(f->sender==0x48&&f->receiver==2&&f->cmd_set==0&&(f->cmd_id==0x81||f->cmd_id==0x82)&&f->flags==0x40){
        unsigned index=f->cmd_id-0x81;
        if(seen_registration[index]&&registration_seq[index]==f->sequence)return;
        if(index&&!registered81){close_session(true,"Registration82 before81");return;}
        uint8_t raw[100];size_t n=oft_p3_registration_reply(f,raw,sizeof(raw));
        if(!n){close_session(true,"Unexpected registration payload");return;}
        if(!send_duml(raw,n)){close_session(true,"Registration send failed");return;}
        seen_registration[index]=true;registration_seq[index]=f->sequence;
        portENTER_CRITICAL(&mux);view.registrations++;portEXIT_CRITICAL(&mux);
        if(!index)registered81=true;
        else if(!view.enable_count){
            portENTER_CRITICAL(&mux);view.enable_count++;portEXIT_CRITICAL(&mux);
            if(!profile(OFT_P3_ENABLE,0,0,&enable_sequence)){close_session(true,"Enable-once send failed");return;}
            state(OFT_UDP_ENABLE,"Waiting for normal-view enable ACK");deadline=esp_timer_get_time()+5000000;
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
        enabled=true;deadline=esp_timer_get_time()+5000000;next_heartbeat=0;
        state(OFT_UDP_ENABLE,"Enabled; checking control keepalive");
    }
    if(reply(f,4,4,0x50,f->sequence)&&oft_wifi_pending_take(&pending_heartbeats,f->sequence)){
        static const uint8_t expected[]={0,1,4,1,0,5,1,1};
        if(f->payload_size!=sizeof(expected)||memcmp(f->payload,expected,sizeof(expected))){close_session(true,"Unexpected control keepalive response");return;}
        last_heartbeat_reply=esp_timer_get_time();
        portENTER_CRITICAL(&mux);view.heartbeat_replies++;portEXIT_CRITICAL(&mux);
        if(view.state==OFT_UDP_ENABLE){
            arm_pending=true;arm_zero_count=0;arm_due=esp_timer_get_time();arm_settle=0;deadline=arm_due+2500000;
            state(OFT_UDP_ARMING,"Preparing controls; release the joystick");
        }
    }
    if(action_pending&&reply(f,4,4,0x4c,action_sequence)){
        /* Match the validated Python action policy: status byte0 is success;
           preserve/log additional response bytes rather than assuming length1. */
        if(!f->payload_size||f->payload[0]){close_session(true,"Gimbal action rejected");return;}
        action_pending=false;action_cooldown=esp_timer_get_time()+2000000;
        if(action_is_center){oft_head_center_begin(&yaw_anchor,esp_timer_get_time());anchor_nonzero_count=view.nonzero_commands;}
        ESP_LOGI(TAG,"action ACK matched seq=%u payload_bytes=%u",f->sequence,(unsigned)f->payload_size);
    }
}
static void open_session(const char *ip)
{
    portENTER_CRITICAL(&mux);memset(&settings,0,sizeof(settings));setting_request.at=0;portEXIT_CRITICAL(&mux);
    memset(&setting_tx,0,sizeof(setting_tx));subscription_cursor=0;subscription_due=0;setting_send_due=0;rejected_subscriptions=0;memset(subscription_sequences,0,sizeof(subscription_sequences));atomic_store(&settings_refresh,false);
    shutter=(oft_shutter_tx_t){0};shutter_cooldown=0;atomic_store(&shutter_request,0);
    portENTER_CRITICAL(&mux);view.camera=(oft_camera_state_t){0};view.shutter_busy=false;view.shutter_detail[0]=0;portEXIT_CRITICAL(&mux);
    memset(&wire,0,sizeof(wire));memset(&parser,0,sizeof(parser));oft_control_init(&control);
    portENTER_CRITICAL(&mux);
    control.blocked_gesture=latest_input.gesture;
    control.have_blocked_gesture=true;
    portEXIT_CRITICAL(&mux);
    action_pending=arm_pending=false;action_cooldown=0;
    yaw_anchor.pending=false;yaw_limit_shift=0;
    head_camera.valid=false;head_camera_yaw.valid=false;head_result=(oft_head_result_t){0};
    head_reference_valid=false;head_hold_blocked=true;oft_head_target_cancel(&head_target);
    atomic_store(&head_new_press,false);
    duml_counter=0;registered81=enabled=false;memset(seen_registration,0,sizeof(seen_registration));
    memset(&pending_heartbeats,0,sizeof(pending_heartbeats));last_heartbeat_reply=0;
    portENTER_CRITICAL(&mux);bool head_mode=view.head_mode;memset(&view,0,sizeof(view));view.head_mode=head_mode;view.started_us=esp_timer_get_time();memset(&latest_input,0,sizeof(latest_input));portEXIT_CRITICAL(&mux);
    uint16_t id=(uint16_t)(esp_random()%65535+1),seed=(uint16_t)(esp_random()&0xfff8);
    oft_wifi_init(&wire,id,seed);
    sock=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if(sock<0){close_session(true,"UDP socket allocation failed");return;}
    struct sockaddr_in local={.sin_family=AF_INET,.sin_port=0},peer={.sin_family=AF_INET,.sin_port=htons(9004)};
    if(inet_pton(AF_INET,ip,&local.sin_addr)!=1||inet_pton(AF_INET,"192.168.2.1",&peer.sin_addr)!=1||
        bind(sock,(struct sockaddr*)&local,sizeof(local))||connect(sock,(struct sockaddr*)&peer,sizeof(peer))||fcntl(sock,F_SETFL,O_NONBLOCK)<0){
        close_session(true,"UDP ephemeral bind/connect failed");return;
    }
    socklen_t size=sizeof(local);
    if(getsockname(sock,(struct sockaddr*)&local,&size)){close_session(true,"UDP port read failed");return;}
    portENTER_CRITICAL(&mux);view.local_port=ntohs(local.sin_port);portEXIT_CRITICAL(&mux);
    uint8_t packet[64];size_t n=oft_wifi_handshake(&wire,packet,sizeof(packet));
    if(!transmit(packet,n)){close_session(true,"Handshake send failed");return;}
    state(OFT_UDP_HANDSHAKE,"UDP handshake");deadline=esp_timer_get_time()+3000000;
}
static void receive_packet(const uint8_t *p,size_t n)
{
    oft_wifi_packet_t v;
    if(!oft_wifi_parse_session(&wire,p,n,&v)){portENTER_CRITICAL(&mux);view.invalid_packets++;portEXIT_CRITICAL(&mux);return;}
    int64_t now=esp_timer_get_time();
    portENTER_CRITICAL(&mux);view.packets++;view.bytes+=n;view.last_packet_us=now;portEXIT_CRITICAL(&mux);
    if(view.state==OFT_UDP_HANDSHAKE){
        if(!oft_wifi_handshake_accepted(&v))return;
        state(OFT_UDP_REGISTER,"Registering application");deadline=now+5000000;next_ack=now;next_presence=now+1000000;
        if(!profile(OFT_P3_OPEN,0,0,NULL)||!profile(OFT_P3_PRESENCE,0,0,NULL))close_session(true,"Application open failed");
        return;
    }
    if(v.type==0)return; /* delayed duplicate handshake response */
    if(!oft_wifi_observe(&wire,&v)){
        portENTER_CRITICAL(&mux);view.ambiguous_status++;portEXIT_CRITICAL(&mux);return;
    }
    if(v.type==1&&view.zero_commands&&(uint16_t)(wire.peer-last_zero_transport_sequence)<0x8000){
        portENTER_CRITICAL(&mux);view.zero_receipt_confirmed=true;portEXIT_CRITICAL(&mux);
    }
    oft_duml_frame_t direct;
    if(oft_wifi_direct_duml(&v,&direct)){
        frame_received(&direct,NULL);return;
    }
    if(v.type==2){portENTER_CRITICAL(&mux);view.media_packets++;portEXIT_CRITICAL(&mux);oft_video_feed(p,n,now);return;}
    if(v.type==1||v.type==3){
        /* WhType03 is a device response, not an operator WhType05 envelope.
           The Python reference resynchronizes over the packet, not offset20. */
        size_t offset=v.type==1?34:8;
        /* Packet-local resync, no media AU allocation; status trailers may
           contain padding and are deliberately not interpreted as commands. */
        memset(&parser,0,sizeof(parser));oft_duml_feed(&parser,p+offset,n-offset,frame_received,NULL);
    }
}
static void timers(int64_t now)
{
    if(view.state<OFT_UDP_REGISTER||view.state==OFT_UDP_FAULT)return;
    if(wire.have_status&&now>=next_ack){
        uint8_t packet[40];size_t n=oft_wifi_ack(&wire,packet,sizeof(packet));
        if(!transmit(packet,n)){close_session(true,"Flow ACK failed");return;}
        portENTER_CRITICAL(&mux);
        if(view.last_ack_us&&now-view.last_ack_us>view.max_ack_gap_us)view.max_ack_gap_us=(uint32_t)(now-view.last_ack_us);
        view.last_ack_us=now;view.acks++;portEXIT_CRITICAL(&mux);
        next_ack+=25000;if(next_ack<=now)next_ack=now+25000;
    }
    if(now>=next_presence){
        next_presence=now+1000000;if(!profile(OFT_P3_PRESENCE,0,0,NULL)){close_session(true,"APP presence failed");return;}
    }
    if(enabled&&now>=next_heartbeat){
        if(!profile(OFT_P3_CONTROL_HEARTBEAT,0,0,&heartbeat_sequence)){close_session(true,"Control keepalive send failed");return;}
        oft_wifi_pending_add(&pending_heartbeats,heartbeat_sequence);next_heartbeat=now+1000000;
        portENTER_CRITICAL(&mux);view.heartbeat_sent++;portEXIT_CRITICAL(&mux);
        if(!last_heartbeat_reply)last_heartbeat_reply=now;
    }
    if(enabled&&now-last_heartbeat_reply>3000000){close_session(true,"Control keepalive timeout");return;}
    if(view.last_packet_us&&now-view.last_packet_us>3000000){close_session(true,"UDP receive timeout");return;}
    if(action_pending&&now>=action_deadline){close_session(true,"Gimbal action ACK timeout");return;}
    if(keyframe_pending&&now>=keyframe_deadline){
        keyframe_failed("not answered");
    }
    if(atomic_exchange(&keyframe_requested,false)&&view.state==OFT_UDP_READY&&!action_pending&&!keyframe_pending&&
       now-view.started_us>=5000000&&(!view.keyframe_sent_us||now-view.keyframe_sent_us>=oft_video_request_gap_us(view.keyframe_failures))){
        bool sent=profile(OFT_P3_ENABLE,0,0,&keyframe_sequence);
        portENTER_CRITICAL(&mux);view.keyframe_requests++;view.keyframe_sent_us=now;view.keyframe_pending=sent;
        portEXIT_CRITICAL(&mux);keyframe_pending=sent;keyframe_deadline=now+3000000;
        if(!sent)keyframe_failed("not sent");
    }
    if(arm_pending){
        if(arm_zero_count<3&&now>=arm_due){
            if(!profile(OFT_P3_STICK,0,0,NULL)){close_session(true,"Initial center send failed");return;}
            arm_zero_count++;arm_due=now+50000;if(arm_zero_count==3)arm_settle=now+500000;
        }else if(arm_zero_count==3&&now>=arm_settle&&view.zero_receipt_confirmed&&view.have_gimbal){
            arm_pending=false;deadline=0;
            portENTER_CRITICAL(&mux);
            control.blocked_gesture=latest_input.gesture;control.have_blocked_gesture=true;
            memset(&latest_input,0,sizeof(latest_input));control.state=OFT_CONTROL_ARMED;
            view.live_enabled=true;view.control_state=OFT_CONTROL_ARMED;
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
        if(view.state!=OFT_UDP_READY){atomic_store(&shutter_request,0);shutter.pending=false;}
        bool gate=wifi.state==OFT_NETWORK_CONNECTED&&ble.state==OFT_BLE_READY&&ble.pairing_status==1;
        if(!gate){
            if(sock>=0)close_session(view.state==OFT_UDP_READY,"Network/BLE unavailable");
            attempted=false;
            if(view.state==OFT_UDP_FAULT&&ble.state<OFT_BLE_READY)state(OFT_UDP_OFF,"");
        }else if(!attempted){attempted=true;open_session(wifi.ip);}
        if(atomic_exchange(&stop_requested,false)){close_session(false,"Control/session stopped");attempted=true;}
        if(atomic_exchange(&disconnect_requested,false)){
            close_session(false,"Stopping before disconnect");attempted=true;
            /* Leave the STA up briefly so queued center datagrams are not
               immediately flushed by esp_wifi_stop. This is not a physical
               stop guarantee if the radio itself has already failed. */
            disconnect_ble_due=esp_timer_get_time()+300000;
        }
        if(disconnect_ble_due&&esp_timer_get_time()>=disconnect_ble_due){disconnect_ble_due=0;oft_ble_disconnect();}
        int mode=atomic_exchange(&mode_request,-1);
        if(mode>=0){
            oft_control_stop(&control,false,esp_timer_get_time(),control_send,NULL);
            head_reference_valid=false;head_hold_blocked=false;oft_motion_haptic(false);
            oft_head_target_cancel(&head_target);head_result=(oft_head_result_t){0};
            portENTER_CRITICAL(&mux);view.head_mode=mode==1;view.head_held=false;view.head_limit_mask=0;memset(&latest_input,0,sizeof(latest_input));portEXIT_CRITICAL(&mux);
            if(control.state==OFT_CONTROL_FAULT)close_session(true,"Cannot stop before mode change");
            else oft_control_init(&control); /* cleared only AFTER successful stop */
        }
        if(yaw_anchor.pending){
            float center,shift;
            if(oft_head_center_sample(&yaw_anchor,head_camera,view.nonzero_commands==anchor_nonzero_count,esp_timer_get_time(),&center)){
                bool aligned=oft_p3_head_center_shift(center,&shift);
                if(aligned)yaw_limit_shift=shift;
                portENTER_CRITICAL(&mux);view.head_yaw_aligned=aligned;view.head_yaw_shift=yaw_limit_shift;portEXIT_CRITICAL(&mux);
                ESP_LOGI(TAG,"yaw_center_anchor us=%lld center=%.3f shift=%.3f accepted=%d",(long long)esp_timer_get_time(),(double)center,(double)yaw_limit_shift,aligned);
            }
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
            bool new_press=atomic_exchange(&head_new_press,false);
            if(new_press){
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
            float yaw=head_result.active?head_target.direction.yaw:0,pitch=head_result.active?head_target.direction.pitch:0;
            if(head_result.release_required){
                oft_head_target_cancel(&head_target);head_hold_blocked=true;head_result.active=false;
            }
            unsigned limits=oft_head_limit_status(head_camera,bounds,head_now,view.state==OFT_UDP_READY&&in_profile&&!action_pending);
            oft_motion_haptic(limits!=0);
            unsigned status=wanted|(held<<1)|(ready<<2)|(head_result.active<<3)|(head_hold_blocked<<5)|(limits<<6);
            if(status!=head_log_status||new_press){
                const char *reason=!wanted?"released":!ready?"imu_not_ready":head_now-at>=250000?"input_timeout":
                    action_pending||yaw_anchor.pending?"action_or_center_alignment":head_hold_blocked?"feedback_or_repress_required":limits?"soft_limit":"tracking";
                ESP_LOGI(TAG,"head_event us=%lld generation=%u wanted=%d tracking=%d reason=%s relative=%.2f,%.2f target=%.2f,%.2f camera=%.2f,%.2f input_age_us=%lld imu_age_us=%lld camera_age_us=%lld",
                    (long long)head_now,(unsigned)head_generation,wanted,head_result.active,reason,(double)yaw,(double)pitch,
                    (double)head_result.target_yaw,(double)head_result.target_pitch,(double)head_camera.yaw,(double)head_camera.pitch,
                    (long long)(head_now-at),(long long)(head_now-motion.sample_us),(long long)(head_now-head_camera.timestamp_us));
                head_log_status=status;
            }
            portENTER_CRITICAL(&mux);view.head_held=held;view.head_sensor_ready=ready;view.head_release_required=head_hold_blocked;
            view.head_sensor_calibrated=motion.bias_ready;
            view.head_yaw_held=head_result.active&&head_target.direction.near_vertical;
            view.head_yaw_deg=yaw;view.head_pitch_deg=pitch;view.head_tracking=head_result.active;
            view.head_limit_mask=limits;
            view.head_camera_yaw=head_camera.yaw;view.head_camera_pitch=head_camera.pitch;
            view.head_target_yaw=head_result.target_yaw;view.head_target_pitch=head_result.target_pitch;portEXIT_CRITICAL(&mux);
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
                if(action!=OFT_SHUTTER_NONE&&action==pressed_action&&(!settings.busy||action==OFT_SHUTTER_STOP)){
                    oft_p3_command_t cmd=action==OFT_SHUTTER_PHOTO?OFT_P3_PHOTO:action==OFT_SHUTTER_START?OFT_P3_RECORD_START:OFT_P3_RECORD_STOP;
                    uint16_t seq;shutter_write_authorized=true;bool sent=profile(cmd,0,0,&seq);shutter_write_authorized=false;
                    if(sent){oft_shutter_begin(&shutter,action,seq,now);shutter_cooldown=now+750000;}
                    portENTER_CRITICAL(&mux);view.shutter_sent+=sent;view.shutter_errors+=!sent;
                    strlcpy(view.shutter_detail,sent?"":"Not sent",sizeof(view.shutter_detail));portEXIT_CRITICAL(&mux);
                }
            }
            oft_shutter_observe(&shutter,view.camera,now);
            if(shutter.result){
                int result=shutter.result;shutter.result=0;
                const char *detail=result==-1?"No answer: check the Pocket 3":result<0?"The Pocket 3 refused":shutter.action==OFT_SHUTTER_PHOTO?"Photo taken":shutter.action==OFT_SHUTTER_START?"":"";
                portENTER_CRITICAL(&mux);view.shutter_errors+=result<0;strlcpy(view.shutter_detail,detail,sizeof(view.shutter_detail));portEXIT_CRITICAL(&mux);
                ESP_LOGI(TAG,"shutter result=%d action=%u %s",result,shutter.action,detail);
            }
            if(deadline&&now>=deadline)close_session(true,"UDP startup response timeout");
            if(view.state==OFT_UDP_READY){
                oft_input_t input;portENTER_CRITICAL(&mux);input=latest_input;portEXIT_CRITICAL(&mux);
                if(view.head_mode){
                    if(!oft_head_servo_input(head_result,oft_head_servo_default(),
                        0x80000000u|head_generation,now,&input)){
                        head_hold_blocked=true;oft_head_target_cancel(&head_target);
                        input=(oft_input_t){.timestamp_us=now};
                    }
                }
                /* Sample time after the cross-core snapshot: a newer GUI
                   event must not look like a future timestamp and false-fault. */
                int64_t input_now=esp_timer_get_time();
                bool link_fresh=view.last_packet_us&&input_now-view.last_packet_us<=300000;
                oft_control_tick(&control,&input,!action_pending&&link_fresh,input_now,control_send,NULL);
                portENTER_CRITICAL(&mux);view.control_state=control.state;portEXIT_CRITICAL(&mux);
                if(control.state==OFT_CONTROL_FAULT)close_session(true,"Input/link watchdog or send fault");
                int action=atomic_exchange(&action_request,-1);
                if(action>=0&&!action_pending&&now>=action_cooldown&&view.state==OFT_UDP_READY){
                    head_reference_valid=false;head_hold_blocked=true;
                    oft_motion_haptic(false);
                    oft_head_target_cancel(&head_target);head_result.active=false;
                    portENTER_CRITICAL(&mux);view.head_held=false;portEXIT_CRITICAL(&mux);
                    oft_control_stop(&control,false,now,control_send,NULL);
                    if(control.state==OFT_CONTROL_FAULT){close_session(true,"Cannot stop before action");continue;}
                    if(!profile(action?OFT_P3_FLIP:OFT_P3_RECENTER,0,0,&action_sequence)){close_session(true,"Action send failed");continue;}
                    action_is_center=action==0;yaw_anchor.pending=false;
                    action_pending=true;action_deadline=now+1500000;action_cooldown=now+2000000;
                    portENTER_CRITICAL(&mux);view.action_count++;portEXIT_CRITICAL(&mux);
                }
            }
        }
        settings_tick(esp_timer_get_time());
        portENTER_CRITICAL(&mux);view.stack_free=uxTaskGetStackHighWaterMark(NULL);view.shutter_busy=shutter.pending||esp_timer_get_time()<shutter_cooldown;portEXIT_CRITICAL(&mux);
        portENTER_CRITICAL(&mux);view.action_busy=action_pending||yaw_anchor.pending||esp_timer_get_time()<action_cooldown;portEXIT_CRITICAL(&mux);
        if(sock>=0){
            /* Wake for packets immediately; avoid a fixed 10ms accumulation
               window in the default six-datagram lwIP inbox. */
            int64_t wait_us=10000,now=esp_timer_get_time();
            if(wire.have_status&&next_ack>now&&next_ack-now<wait_us)wait_us=next_ack-now;
            fd_set reads;FD_ZERO(&reads);FD_SET(sock,&reads);
            struct timeval timeout={.tv_sec=0,.tv_usec=(long)wait_us};
            if(select(sock+1,&reads,NULL,NULL,&timeout)<0&&errno!=EINTR)close_session(true,"UDP wait failed");
        }else vTaskDelay(1);
    }
}
esp_err_t oft_udp_start(void)
{
    /* On S31, requiring DMA excludes LP RAM for the control writer's stack. */
    return xTaskCreateWithCaps(manager,"oft_udp",6144,NULL,5,NULL,
        MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_DMA)==pdPASS?ESP_OK:ESP_ERR_NO_MEM;
}
