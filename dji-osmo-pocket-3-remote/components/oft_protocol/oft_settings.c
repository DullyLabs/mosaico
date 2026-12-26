#include "oft_settings.h"
#include <math.h>
#include <string.h>
/* Narrow normal-mode settings. OPC9c4e7334 Commands/CameraStatus/CamCap;
 * photo12/13/16/17: o-gs camera command map, validated by GET/capability before
 * any SET. No recording trigger, exposure, encoder/live-view or arbitrary PID.
 */
static const char *keys[]={"camcap_video_format","cam_video_param_v2","cam_lens_state","cam_fov",
    "cam_photo_param_new","camcap_photo_size","camcap_photo_storage_format","camcap_zoom",
    "cam_expo_param","cam_image_effect","cam_photo_param","cam_sensor_aspect_ratio","cam_lapse_param","cam_pano_params"};
static unsigned le16(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
const char *oft_settings_key(unsigned k){return k<OFT_SETTINGS_SUB_COUNT?keys[k]:NULL;}
unsigned oft_settings_fps(unsigned c){static const unsigned rates[]={0,24,25,30,48,50,60,120,240,0,100};return c<sizeof(rates)/sizeof(rates[0])?rates[c]:0;}
/* Slow motion's sizes and rates in the survey of a Pocket 3, each with its own trailer in 02/18. */
static const oft_video_pair_t slow[]={{0x10,7,0},{0x10,10,0},{0x2d,7,0},{0x0a,7,0},{0x0a,8,0}};
enum {SLOW=sizeof(slow)/sizeof(*slow)};
static bool slow_pair(unsigned res,unsigned fps){for(unsigned i=0;i<SLOW;i++)if(slow[i].resolution==res&&slow[i].fps==fps)return true;return false;}
const char *oft_settings_resolution(unsigned c)
{
    switch(c){case 0x0a:return "1080p";case 0x10:return "4K";case 0x2d:return "2.7K";
    case 0x42:return "1080p";case 0x43:return "2.7K";case 0x6c:return "3K";
    case 0x69:return "1080 sq";case 0x6a:return "2160 sq";case 0x6b:return "3K sq";default:return NULL;}
}
unsigned oft_settings_zoom_max(unsigned mode,unsigned resolution)
{
    // Official Pocket3 Video bounds. No other-body12x or implicit color/mode hop.
    if(mode==5)return resolution==0x10?200:100;
    if(mode!=1)return 100;
    switch(resolution){
    case 0x0a:case 0x42:case 0x69:return 400;
    case 0x2d:case 0x43:case 0x6a:return 300;
    case 0x10:case 0x6c:case 0x6b:return 200;
    default:return 100;}
}
bool oft_settings_item(const oft_duml_frame_t *f,oft_setting_item_t *item)
{
    if(!f||!item||f->receiver!=2||(f->sender!=0x28&&f->sender!=1)||f->cmd_set||f->cmd_id!=0x99||f->payload_size<24)return false;
    const uint8_t *p=f->payload;size_t n=f->payload_size;
    if(p[0]!=2||p[1]!=6||p[2]||p[3])return false;
    unsigned name=le16(p+13);if(!name||name>64||23u+name>n)return false;
    unsigned size=le16(p+21+name);if(size>n-23-name||le16(p+11)>n-13)return false;
    for(unsigned k=0;k<OFT_SETTINGS_SUB_COUNT;k++)if(strlen(keys[k])==name&&!memcmp(p+15,keys[k],name)){
        *item=(oft_setting_item_t){keys[k],p+23+name,size,k};return true;
    }
    return false;
}
static bool read_box(const uint8_t *p,oft_box_t *box)
{
    float v[4];uint16_t out[4];memcpy(v,p,sizeof(v));
    for(unsigned i=0;i<4;i++){if(!isfinite(v[i])||v[i]<0||v[i]>1)return false;out[i]=(uint16_t)lroundf(v[i]*1000);}
    *box=(oft_box_t){out[0],out[1],out[2],out[3]};return box->w&&box->h;
}
static bool mic_known(const uint8_t *p){return (p[17]==0x90||p[17]==0x92)&&(int8_t)p[19]>=-OFT_MIC_ZERO&&(int8_t)p[19]<=OFT_MIC_ZERO;}
static bool enum_list(const uint8_t *v,size_t n,uint8_t out[8],uint8_t *count)
{
    // Only explicit compact lists; do not scan arbitrary offsets for plausible IDs.
    if(n<5||v[0]!=1||le16(v+1)+3!=n||!v[3]||v[3]>8)return false;
    unsigned c=v[3],width=(unsigned)(n-4)/c;if((width!=1&&width!=2)||n!=4+c*width)return false;
    for(unsigned i=0;i<c;i++){if(width==2&&v[5+2*i])return false;out[i]=v[4+width*i];}
    *count=c;return true;
}
bool oft_settings_observe(oft_settings_state_t *s,const oft_duml_frame_t *f,int64_t now)
{
    oft_setting_item_t item;if(!s||!oft_settings_item(f,&item))return false;
    const uint8_t *p=item.value;size_t n=item.size;bool ok=false;
    switch(item.key){
    case OFT_SUB_VIDEO_CAP:
        s->pair_count=0;s->video_cap_valid=false;s->reference_pairs=false;
        if(n>=7&&p[0]==1&&le16(p+1)+3==n&&p[3]&&p[3]<=OFT_SETTINGS_PAIRS&&n==4u+3u*p[3]){
            for(unsigned i=0;i<p[3];i++)s->pairs[i]=(oft_video_pair_t){p[4+i*3],p[5+i*3],p[6+i*3]};
            s->pair_count=p[3];s->video_cap_valid=true;ok=true;
        }break;
    case OFT_SUB_VIDEO:if(n>=2){s->resolution=p[0];s->fps=p[1];s->video_valid=true;s->video_us=now;ok=true;}break;
    case OFT_SUB_LENS:if(n>=16){s->lens=le16(p+14);s->lens_valid=s->lens>=217&&s->lens<=868;s->lens_us=now;ok=true;}break;
    case OFT_SUB_FOV:if(n>=4){s->fov=(uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);ok=true;}break;
    case OFT_SUB_PHOTO:if(n>=5){s->photo_size=p[3];s->photo_aspect=p[4];s->photo_valid=true;s->photo_us=now;ok=true;}break;
    case OFT_SUB_PHOTO_SIZE_CAP:s->photo_size_count=0;ok=enum_list(p,n,s->photo_sizes,&s->photo_size_count);break;
    case OFT_SUB_PHOTO_FILE_CAP:s->photo_file_count=0;ok=enum_list(p,n,s->photo_files,&s->photo_file_count);break;
    case OFT_SUB_EXPOSURE:if(n>=7&&p[6]>=0x07&&p[6]<=0x19){s->ev=p[6];s->ev_valid=ok=true;}break;
    case OFT_SUB_IMAGE:if(n>=6){s->color=p[2];s->color_valid=ok=true;}break;
    case OFT_SUB_PHOTO_TIMER:if(n>=8&&p[7]<=7){s->timer=p[7];s->timer_valid=ok=true;}break;
    case OFT_SUB_ORIENTATION:if(n>=1&&p[0]<=1){s->portrait=p[0];s->portrait_valid=ok=true;}break;
    case OFT_SUB_LAPSE:if(n>=9){s->lapse_every=le16(p+1);s->lapse_for=le16(p+5)|(uint32_t)le16(p+7)<<16;s->lapse_valid=ok=true;}break;
    case OFT_SUB_PANORAMA:if(n>=1&&(p[0]==OFT_PANORAMA_WIDE||p[0]==OFT_PANORAMA_GRID)){s->panorama=p[0];s->panorama_valid=ok=true;}break;
    default:s->unknown++;return true;
    }
    s->updates++;if(!ok)s->malformed++;return true;
}
bool oft_settings_video_pair(const oft_settings_state_t *s,unsigned res,unsigned fps)
{
    if(!s||!s->video_cap_valid||!oft_settings_resolution(res)||!oft_settings_fps(fps))return false;
    for(unsigned i=0;i<s->pair_count;i++)if(s->pairs[i].resolution==res&&s->pairs[i].fps==fps&&!s->pairs[i].flags)return true;
    return false;
}
bool oft_settings_reference_pairs(oft_settings_state_t *s,unsigned mode)
{
    /* DJI's specs: every size at every rate. Used only after this body declined
       capability publication, and rebuilt when it is turned. */
    static const uint8_t wide[]={0x0a,0x2d,0x10,0x69,0x6a,0x6b},tall[]={0x42,0x43,0x6c,0x69,0x6a,0x6b};
    if(s&&mode==OFT_MODE_SLOW&&s->video_valid&&slow_pair(s->resolution,s->fps)){
        memcpy(s->pairs,slow,sizeof(slow));s->pair_count=SLOW;s->video_cap_valid=s->reference_pairs=true;return true;
    }
    if(!s||mode!=1||!s->video_valid||(s->video_cap_valid&&!s->reference_pairs)||
        !oft_settings_resolution(s->resolution)||s->fps<1||s->fps>6)return false;
    bool portrait=s->portrait_valid?s->portrait:memchr(tall,s->resolution,3)!=NULL;
    const uint8_t *sizes=portrait?tall:wide;unsigned count=portrait&&!memchr(tall+3,s->resolution,3)?3:6;
    if(s->video_cap_valid&&s->pairs[0].resolution==sizes[0]&&s->pair_count==count*6)return true;
    for(unsigned i=0;i<count*6;i++)s->pairs[i]=(oft_video_pair_t){sizes[i/6],1+i%6,0};
    s->pair_count=count*6;s->video_cap_valid=s->reference_pairs=true;return true;
}
size_t oft_settings_build(oft_setting_action_t c,unsigned a,unsigned b,uint16_t seq,uint8_t *out,size_t cap)
{
    uint8_t p[64]={0};size_t n=0;unsigned receiver=1,set=2,id=0;
    if((unsigned)c<OFT_SETTINGS_SUB_COUNT){
        if(a||b)return 0;
        size_t len=strlen(keys[c]);p[0]=2;p[1]=2;unsigned sub=0x6b00+(unsigned)c;
        /* Owner Pocket3 PCAP confirms the compact layout for current-value
           subscriptions. The longer public cam_status example is NOT a P3
           compatibility fix. No speculative alternate subscription sweep. */
        p[4]=sub;p[5]=sub>>8;p[11]=len+6;p[13]=len;memcpy(p+15,keys[c],len);n=19+len;receiver=0x28;set=0;id=0x99;
    }else switch(c){
    case OFT_SET_VIDEO:
        if(!slow_pair(a,b)&&(!oft_settings_resolution(a)||b<1||b>6))return 0;
        id=0x18;n=5;p[0]=a;p[1]=b;p[3]=b<7?0:b==8?8:4;break;
    case OFT_SET_ZOOM:if(a<217||a>868||b)return 0;id=0xb8;n=4;p[0]=0x0a;p[1]=0x4e;p[2]=a;p[3]=a>>8;break;
    case OFT_SET_MODE:if((a!=OFT_MODE_VIDEO&&a!=OFT_MODE_PHOTO&&a!=OFT_MODE_SLOW&&a!=OFT_MODE_LAPSE&&a!=OFT_MODE_PANORAMA)||b)return 0;id=0xe1;n=1;p[0]=a;break;
    case OFT_SET_PHOTO_SIZE:if(a>5||(b!=1&&b!=3))return 0;id=0x12;n=2;p[0]=a;p[1]=b;break;
    case OFT_SET_PHOTO_FILE:if((a!=1&&a!=2)||b)return 0;id=0x16;n=1;p[0]=a;break;
    case OFT_SET_EV:if(a<0x07||a>0x19||b)return 0;id=0x2e;n=1;p[0]=a;break;
    case OFT_SET_COLOR:if((a&&a!=0x3c&&a!=0x3d)||b)return 0;id=0x42;n=1;p[0]=a;break;
    case OFT_SET_TIMER:if((a&&a!=3&&a!=5&&a!=7)||b)return 0;id=0x4a;n=6;p[1]=1;p[2]=a;break;
    case OFT_SET_PANORAMA:if((a!=OFT_PANORAMA_WIDE&&a!=OFT_PANORAMA_GRID)||b)return 0;id=0x6e;n=1;p[0]=a;break;
    case OFT_SET_GIMBAL:if(a>OFT_GIMBAL_FPV||b)return 0;receiver=set=4;id=0x4c;n=2;p[0]=a==OFT_GIMBAL_FPV?1:2;p[1]=8;break;
    case OFT_SET_TILT_LOCK:if(a>1||b)return 0;receiver=set=4;id=0x50;n=4;p[1]=4;p[2]=1;p[3]=a;break;
    case OFT_SET_GIMBAL_SPEED:if(a>2||b)return 0;receiver=set=4;id=0x50;n=4;p[1]=5;p[2]=1;p[3]=a;break;
    case OFT_SET_TRACK:
        id=0xa6;n=21;
        if(a||b){
            unsigned x=a>>16,y=a&0xffff,w=b>>16,h=b&0xffff,tag=seq?seq:1;
            if(!w||!h||2*x<w||2*y<h||2*x+w>2000||2*y+h>2000)return 0;
            float v[]={x/1000.f,y/1000.f,w/1000.f,h/1000.f};
            p[0]=1;p[3]=tag;p[4]=tag>>8;memcpy(p+5,v,sizeof(v));
        }break;
    case OFT_GET_TRACK:if(a||b)return 0;id=0xa5;n=1;break;
    case OFT_GET_MIC:if(a||b)return 0;id=0xa0;break;
    case OFT_GET_PHOTO_SIZE:if(a||b)return 0;id=0x13;break;
    case OFT_GET_PHOTO_FILE:if(a||b)return 0;id=0x17;break;
    default:return 0;
    }
    return oft_duml_encode(out,cap,2,receiver,seq,0x40,set,id,p,n);
}
size_t oft_settings_build_mic(const oft_settings_state_t *s,oft_setting_action_t c,unsigned a,uint16_t seq,uint8_t *out,size_t cap)
{
    if(!s->mic_valid||a>(c==OFT_SET_MUTE?1:2*OFT_MIC_ZERO))return 0;
    uint8_t p[sizeof(s->mic_block)];memcpy(p,s->mic_block,sizeof(p));
    if(c==OFT_SET_MUTE)p[17]=a?0x92:0x90;else p[19]=(uint8_t)((int)a-OFT_MIC_ZERO);
    return oft_duml_encode(out,cap,2,1,seq,0x40,2,0x9f,p,sizeof(p));
}
bool oft_settings_allowed(const uint8_t *raw,size_t n)
{
    oft_duml_frame_t f;if(!oft_duml_decode(raw,n,&f)||f.sender!=2||f.flags!=0x40)return false;
    uint8_t expected[100];unsigned a=0,b=0;
    for(unsigned k=0;k<OFT_SETTINGS_SUB_COUNT;k++){size_t sz=oft_settings_build(k,0,0,f.sequence,expected,sizeof(expected));if(sz==n&&!memcmp(raw,expected,n))return true;}
    for(oft_setting_action_t c=OFT_SET_EV;c<=OFT_SET_GIMBAL_SPEED;c++)for(a=0;a<=100;a++){
        size_t sz=oft_settings_build(c,a,0,f.sequence,expected,sizeof(expected));if(sz==n&&!memcmp(raw,expected,n))return true;
    }
    a=0;
    if(f.cmd_set!=2||f.receiver!=1)return false;
    oft_setting_action_t c;
    switch(f.cmd_id){
    case 0x18:if(f.payload_size!=5)return false;c=OFT_SET_VIDEO;a=f.payload[0];b=f.payload[1];break;
    case 0xb8:if(f.payload_size!=4)return false;c=OFT_SET_ZOOM;a=le16(f.payload+2);break;
    case 0xe1:if(f.payload_size!=1)return false;c=OFT_SET_MODE;a=f.payload[0];break;
    case 0x12:if(f.payload_size!=2)return false;c=OFT_SET_PHOTO_SIZE;a=f.payload[0];b=f.payload[1];break;
    case 0x16:if(f.payload_size!=1)return false;c=OFT_SET_PHOTO_FILE;a=f.payload[0];break;
    case 0x6e:if(f.payload_size!=1)return false;c=OFT_SET_PANORAMA;a=f.payload[0];break;
    case 0x9f:return f.payload_size==27&&mic_known(f.payload);
    case 0xa0:c=OFT_GET_MIC;break;case 0xa5:c=OFT_GET_TRACK;break;
    case 0xa6:{
        oft_box_t box;if(f.payload_size!=21)return false;c=OFT_SET_TRACK;
        if(f.payload[0]){if(!read_box(f.payload+5,&box))return false;a=(unsigned)box.x<<16|box.y;b=(unsigned)box.w<<16|box.h;}
        break;}
    case 0x13:c=OFT_GET_PHOTO_SIZE;break;case 0x17:c=OFT_GET_PHOTO_FILE;break;
    default:return false;
    }
    size_t sz=oft_settings_build(c,a,b,f.sequence,expected,sizeof(expected));return sz==n&&!memcmp(raw,expected,n);
}
void oft_settings_accepted(oft_settings_state_t *s,oft_setting_action_t c,unsigned a,unsigned b,int64_t now)
{
    switch(c){
    case OFT_SET_EV:s->ev=a;s->ev_valid=true;break;
    case OFT_SET_COLOR:s->color=a;s->color_valid=true;break;
    case OFT_SET_TIMER:s->timer=a;s->timer_valid=true;break;
    case OFT_SET_GIMBAL:s->gimbal=a==OFT_GIMBAL_FPV?a:OFT_GIMBAL_FOLLOW;s->gimbal_valid=true;break;
    case OFT_SET_TILT_LOCK:s->tilt_locked=a;break;
    case OFT_SET_GIMBAL_SPEED:s->gimbal_speed=a;s->gimbal_speed_valid=true;break;
    case OFT_SET_PANORAMA:s->panorama=a;break;
    case OFT_SET_MIC:s->mic=(int)a-OFT_MIC_ZERO;break;
    case OFT_SET_MUTE:s->mic_muted=a;break;
    case OFT_SET_TRACK:
        s->tracking=a||b;s->track_found=false;
        if(s->tracking){s->box=(oft_box_t){a>>16,a,b>>16,b};s->box_us=s->track_asked_us=now;s->track_stopped_us=0;}
        else s->track_stopped_us=now;
        break;
    default:break;
    }
}
static bool from_camera(const oft_duml_frame_t *f,uint8_t id,bool reply)
{return f->sender==1&&f->receiver==2&&f->cmd_set==2&&f->cmd_id==id&&(reply?f->flags==0x80||f->flags==0xc0:!f->flags);}
bool oft_settings_tracked(oft_settings_state_t *s,const oft_duml_frame_t *f,int64_t now)
{
    static const uint8_t none[5];const uint8_t *p=f->payload;oft_box_t box;
    bool stopped=s->track_stopped_us&&now-s->track_stopped_us<1000000; /* what was sent before it heard */
    if(from_camera(f,0x89,false)&&f->payload_size==23&&!memcmp(p,none,5)&&read_box(p+7,&box)&&!stopped){
        s->box=box;s->box_us=now;s->tracking=s->track_found=true;
    }else if(from_camera(f,0xa5,true)&&(f->payload_size==4||f->payload_size==20)&&!p[0]){
        if(p[1]==1&&!stopped)s->tracking=s->track_found=true;
        else if(!p[1]&&s->tracking&&(s->track_found||now-s->track_asked_us>3000000)){s->tracking=false;return !s->track_found;}
    }
    return false;
}
bool oft_settings_mic(oft_settings_state_t *s,const oft_duml_frame_t *f)
{
    if(!from_camera(f,0xa0,true))return false;
    s->mic_valid=f->payload_size==1+sizeof(s->mic_block)&&!f->payload[0]&&mic_known(f->payload+1);
    if(s->mic_valid){memcpy(s->mic_block,f->payload+1,sizeof(s->mic_block));s->mic_muted=s->mic_block[17]==0x92;s->mic=(int8_t)s->mic_block[19];}
    return s->mic_valid;
}
bool oft_settings_keepalive(const uint8_t *p,size_t n)
{return n==8&&!p[0]&&p[1]==1&&p[2]==4&&p[3]==1&&p[4]<=1&&p[5]==5&&p[6]==1&&p[7]<=2;}
void oft_settings_gimbal(oft_settings_state_t *s,const oft_duml_frame_t *f)
{
    if(f->sender!=4||f->receiver!=2||f->cmd_set!=4)return;
    if(f->cmd_id==5&&f->payload_size==49){
        unsigned mode=f->payload[6]>>6;s->gimbal_valid=mode==1||mode==2;s->gimbal=mode==1?OFT_GIMBAL_FPV:OFT_GIMBAL_FOLLOW;
    }else if(f->cmd_id==0x50&&oft_settings_keepalive(f->payload,f->payload_size)){
        s->tilt_locked=f->payload[4];s->gimbal_speed=f->payload[7];s->gimbal_speed_valid=true;
    }
}
/* The survey's slow motion had colors at 4K 120 fps and none at 1080p 240 fps; it did not look at the others. */
bool oft_settings_slow_color(const oft_settings_state_t *s){return s->video_valid&&s->resolution==0x10&&s->fps==7;}
bool oft_settings_can_set(const oft_settings_state_t *s,oft_camera_state_t cam,oft_setting_action_t c,unsigned a,unsigned b,int64_t now)
{
    if(!s||!cam.valid||(cam.recording&&c!=OFT_SET_ZOOM&&c!=OFT_SET_EV&&(c<OFT_SET_TILT_LOCK||OFT_SETS_MIC(c)||c==OFT_SET_PANORAMA))||cam.transition||cam.playback||now<cam.updated_us||now-cam.updated_us>2000000)return false;
    /* Decision: only numbers a Pocket 3 has been seen to use. The survey names no number for slow motion, so it waits until this camera has reported it. */
    if(c==OFT_SET_MODE)return !b&&(a==OFT_MODE_VIDEO||a==OFT_MODE_PHOTO||a==OFT_MODE_LAPSE||a==OFT_MODE_PANORAMA||(a==OFT_MODE_SLOW&&s->slow_seen));
    if(c==OFT_SET_PANORAMA)return cam.mode==OFT_CAPTURE_PANORAMA&&s->panorama_valid&&(a==OFT_PANORAMA_WIDE||a==OFT_PANORAMA_GRID)&&!b;
    if(c==OFT_SET_TRACK&&cam.mode!=OFT_CAPTURE_VIDEO&&cam.mode!=OFT_CAPTURE_PHOTO)return false; /* https://www.dji.com/osmo-pocket-3/faq */
    if(c==OFT_SET_VIDEO)return cam.mode==(b<7?OFT_CAPTURE_VIDEO:OFT_CAPTURE_SLOW)&&s->video_valid&&oft_settings_video_pair(s,a,b);
    if(c==OFT_SET_ZOOM){unsigned resolution=cam.mode==OFT_CAPTURE_PHOTO?(s->photo_valid&&s->photo_aspect==1?0x10:0):s->resolution;
        return (s->video_valid||cam.mode==OFT_CAPTURE_PHOTO)&&s->lens_valid&&a>=217&&a<=217*oft_settings_zoom_max(cam.raw_mode,resolution)/100&&!b;}
    if(c==OFT_SET_COLOR)return cam.mode==OFT_CAPTURE_VIDEO||(cam.mode==OFT_CAPTURE_SLOW&&oft_settings_slow_color(s));
    if(c==OFT_SET_TIMER)return cam.mode==OFT_CAPTURE_PHOTO;
    if(OFT_SETS_MIC(c))return oft_capture_films(cam.mode)&&s->mic_valid&&a<=(c==OFT_SET_MUTE?1:2*OFT_MIC_ZERO)&&!b;
    if(c>=OFT_SET_EV&&c<=OFT_SET_TRACK)return true;
    // P3 GET13 returned size0/default and aspect3. Keep size unchanged; only
    // its supported still aspects1(16:9) /3(square), not arbitrary size buckets.
    if(c==OFT_SET_PHOTO_SIZE&&cam.mode==OFT_CAPTURE_PHOTO&&s->photo_valid&&a==s->photo_size&&(b==1||b==3))return true;
    // Official P3 JPEG/JPEG+DNG profile, gated by successful legacy GET17.
    if(c==OFT_SET_PHOTO_FILE&&cam.mode==OFT_CAPTURE_PHOTO&&s->photo_file_valid&&!b&&(a==1||a==2)&&(s->photo_file==1||s->photo_file==2))return true;
    return false;
}
