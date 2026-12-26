#include "oft_settings.h"
#include "unity.h"
#include <math.h>
#include <string.h>
#include "fixtures/pocket3_settings.h"
static oft_duml_frame_t named_frame(unsigned key,const uint8_t *value,size_t n,uint8_t *p)
{
    size_t len=strlen(oft_settings_key(key));memset(p,0,300);p[0]=2;p[1]=6;
    unsigned total=(unsigned)(10+len+n);p[11]=total;p[12]=total>>8;p[13]=len;
    memcpy(p+15,oft_settings_key(key),len);p[21+len]=n;p[22+len]=n>>8;memcpy(p+23+len,value,n);
    return(oft_duml_frame_t){.sender=0x28,.receiver=2,.cmd_id=0x99,.payload=p,.payload_size=23+len+n};
}
static void test_settings_wire_allowlist(void)
{
    uint8_t raw[100];oft_duml_frame_t f;size_t n=oft_settings_build(OFT_SET_VIDEO,0x10,3,7,raw,sizeof(raw));
    TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&f));
    const uint8_t payload[]={0x10,3,0,0,0};TEST_ASSERT_EQUAL_MEMORY(payload,f.payload,5);
    TEST_ASSERT_EQUAL_UINT8(1,f.receiver);TEST_ASSERT_EQUAL_UINT8(0x18,f.cmd_id);
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_VIDEO,0xff,3,1,raw,sizeof(raw)));
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_VIDEO,0x10,8,1,raw,sizeof(raw)));
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_MODE,0x1a,0,1,raw,sizeof(raw)));
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_ZOOM,2604,0,1,raw,sizeof(raw)));
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(999,0,0,1,raw,sizeof(raw)));
    n=oft_settings_build(OFT_SET_ZOOM,434,0,1,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));
    raw[n-1]^=1;TEST_ASSERT_FALSE(oft_settings_allowed(raw,n));
}
static void test_settings_capabilities_not_cartesian(void)
{
    uint8_t p[300],v[]={1,10,0,3,0x10,3,0,0x0a,6,0,0xff,7,0};oft_settings_state_t s={0};
    oft_duml_frame_t f=named_frame(OFT_SUB_VIDEO_CAP,v,sizeof(v),p);
    TEST_ASSERT_TRUE(oft_settings_observe(&s,&f,100));TEST_ASSERT_EQUAL_UINT(3,s.pair_count);
    TEST_ASSERT_EQUAL_UINT(0xff,s.pairs[2].resolution);
    TEST_ASSERT_TRUE(oft_settings_video_pair(&s,0x10,3));TEST_ASSERT_FALSE(oft_settings_video_pair(&s,0x10,6));
    TEST_ASSERT_FALSE(oft_settings_video_pair(&s,0xff,7));
    f.payload_size--;TEST_ASSERT_FALSE(oft_settings_observe(&s,&f,200));
}
static void test_settings_named_bounds(void)
{
    uint8_t p[300],v[]={0x10,3};oft_setting_item_t item;
    oft_duml_frame_t f=named_frame(OFT_SUB_VIDEO,v,sizeof(v),p);
    TEST_ASSERT_TRUE(oft_settings_item(&f,&item));TEST_ASSERT_EQUAL_UINT(2,item.size);
    p[13]=255;TEST_ASSERT_FALSE(oft_settings_item(&f,&item));
    f=named_frame(OFT_SUB_VIDEO,v,sizeof(v),p);f.sender=7;TEST_ASSERT_FALSE(oft_settings_item(&f,&item));
    f.sender=0x28;f.payload_size=22;TEST_ASSERT_FALSE(oft_settings_item(&f,&item));
}
static void test_settings_mode_record_and_zoom_gates(void)
{
    oft_camera_state_t cam={.mode=OFT_CAPTURE_VIDEO,.raw_mode=1,.valid=true,.updated_us=100};
    oft_settings_state_t s={.video_cap_valid=true,.pair_count=1,.pairs={{0x10,3,0}},.video_valid=true,.resolution=0x10,.lens_valid=true,.lens=217};
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x10,3,100));
    cam.recording=true;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x10,3,100));
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_ZOOM,434,0,100));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_ZOOM,435,0,100));
    cam.recording=false;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x10,3,2000101));
    s.video_cap_valid=false;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x10,3,100));
    s.fps=3;TEST_ASSERT_FALSE(oft_settings_reference_pairs(&s,5));TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));
    TEST_ASSERT_TRUE(s.reference_pairs);TEST_ASSERT_EQUAL_UINT(36,s.pair_count);TEST_ASSERT_FALSE(oft_settings_video_pair(&s,0x10,8));
    TEST_ASSERT_EQUAL_UINT(300,oft_settings_zoom_max(1,0x2d));TEST_ASSERT_EQUAL_UINT(100,oft_settings_zoom_max(0,0x10));
}
static void test_settings_follow_the_orientation(void)
{
    uint8_t p[300],turned=1;oft_settings_state_t s={.video_valid=true,.resolution=0x10,.fps=3,.lens_valid=true};
    TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));TEST_ASSERT_TRUE(oft_settings_video_pair(&s,0x6b,6));TEST_ASSERT_FALSE(oft_settings_video_pair(&s,0x42,3));
    oft_duml_frame_t f=named_frame(OFT_SUB_ORIENTATION,&turned,1,p);oft_settings_observe(&s,&f,1);s.resolution=0x6c;
    TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));TEST_ASSERT_EQUAL_UINT(18,s.pair_count);
    TEST_ASSERT_TRUE(oft_settings_video_pair(&s,0x42,6));TEST_ASSERT_FALSE(oft_settings_video_pair(&s,0x10,3));
    s.resolution=0x6a;TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));TEST_ASSERT_TRUE(oft_settings_video_pair(&s,0x6a,6));
    s.resolution=0x6c;TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));TEST_ASSERT_EQUAL_UINT(18,s.pair_count);
    oft_camera_state_t cam={.mode=OFT_CAPTURE_VIDEO,.raw_mode=1,.valid=true,.updated_us=100};
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x43,5,100));TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_ZOOM,434,0,100));
    turned=0;f=named_frame(OFT_SUB_ORIENTATION,&turned,1,p);oft_settings_observe(&s,&f,1);
    TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));TEST_ASSERT_TRUE(oft_settings_video_pair(&s,0x10,3));
    s=(oft_settings_state_t){.video_valid=true,.resolution=0x43,.fps=6};                 /* a camera that does not say */
    TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,1));TEST_ASSERT_TRUE(oft_settings_video_pair(&s,0x42,1));
    s=(oft_settings_state_t){.video_valid=true,.resolution=0x10,.fps=7};TEST_ASSERT_FALSE(oft_settings_reference_pairs(&s,1));
}
static void test_settings_shooting_modes(void)
{
    uint8_t raw[100],p[300];oft_duml_frame_t f;size_t n;
    for(unsigned mode=0;mode<256;mode++){ /* a guessed one froze another DJI camera */
        n=oft_settings_build(OFT_SET_MODE,mode,0,1,raw,sizeof(raw));bool known=mode<=2||mode==5||mode==0x0c;
        TEST_ASSERT_EQUAL(known,n>0);if(n)TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));
    }
    static const uint8_t slow[][5]={{0x10,10,0,4,0},{0x10,7,0,4,0},{0x2d,7,0,4,0},{0x0a,7,0,4,0},{0x0a,8,0,8,0}}; /* as DJI's app sent them */
    oft_settings_state_t s={.video_valid=true,.resolution=0x10,.fps=7};
    oft_camera_state_t cam={.mode=OFT_CAPTURE_SLOW,.raw_mode=OFT_MODE_SLOW,.valid=true,.updated_us=100};
    TEST_ASSERT_TRUE(oft_settings_reference_pairs(&s,OFT_MODE_SLOW));TEST_ASSERT_EQUAL_UINT(5,s.pair_count);
    for(unsigned i=0;i<5;i++){
        n=oft_settings_build(OFT_SET_VIDEO,slow[i][0],slow[i][1],1,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&f));
        TEST_ASSERT_EQUAL_MEMORY(slow[i],f.payload,5);TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,slow[i][0],slow[i][1],100));
    }
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_VIDEO,0x2d,10,1,raw,sizeof(raw)));TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_VIDEO,0x2d,8,1,raw,sizeof(raw)));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x10,3,100));TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_TRACK,500u<<16|400,200u<<16|300,100));
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0x3c,0,100));s.fps=10;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0x3c,0,100));
    s.fps=3;s.video_cap_valid=false;TEST_ASSERT_FALSE(oft_settings_reference_pairs(&s,OFT_MODE_SLOW)); /* still the last mode's */
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_MODE,OFT_MODE_SLOW,0,100));s.slow_seen=true;TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_MODE,OFT_MODE_SLOW,0,100));
    cam.mode=OFT_CAPTURE_LAPSE;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_VIDEO,0x10,3,100));TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0,0,100));
    uint8_t lapse[21]={3,20,0,20,0,0x50,0x46},wide[]={7,0,0};f=named_frame(OFT_SUB_LAPSE,lapse,sizeof(lapse),p);oft_settings_observe(&s,&f,1);
    TEST_ASSERT_TRUE(s.lapse_valid);TEST_ASSERT_EQUAL_UINT(20,s.lapse_every);TEST_ASSERT_EQUAL_UINT(18000,s.lapse_for);
    cam.mode=OFT_CAPTURE_PANORAMA;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_PANORAMA,5,0,100));
    f=named_frame(OFT_SUB_PANORAMA,wide,sizeof(wide),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.panorama_valid&&s.panorama==OFT_PANORAMA_GRID);
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_PANORAMA,5,0,100));cam.recording=true;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_PANORAMA,5,0,100));
    n=oft_settings_build(OFT_SET_PANORAMA,5,0,1,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));oft_duml_decode(raw,n,&f);TEST_ASSERT_EQUAL_UINT8(0x6e,f.cmd_id);
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_PANORAMA,6,0,1,raw,sizeof(raw)));
}
static void test_settings_photo_and_unknown_values(void)
{
    uint8_t p[300],v[]={1,5,0,2,1,0,2,0};oft_settings_state_t s={0};
    oft_duml_frame_t f=named_frame(OFT_SUB_PHOTO_FILE_CAP,v,sizeof(v),p);
    TEST_ASSERT_TRUE(oft_settings_observe(&s,&f,100));TEST_ASSERT_EQUAL_UINT(2,s.photo_file_count);
    oft_camera_state_t cam={.mode=OFT_CAPTURE_PHOTO,.raw_mode=5,.valid=true,.updated_us=100};
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_PHOTO_FILE,2,0,100));s.photo_file_valid=true;s.photo_file=1;
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_PHOTO_FILE,2,0,100));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_PHOTO_FILE,0,0,100));
    s.photo_valid=true;s.photo_size=0;s.photo_aspect=3;
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_PHOTO_SIZE,0,1,100));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_PHOTO_SIZE,4,1,100));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_PHOTO_SIZE,0,2,100));
    uint8_t lens[16]={0};lens[14]=0xff;lens[15]=0xff;f=named_frame(OFT_SUB_LENS,lens,sizeof(lens),p);
    oft_settings_observe(&s,&f,100);TEST_ASSERT_FALSE(s.lens_valid);TEST_ASSERT_EQUAL_UINT(65535,s.lens);
}
static unsigned nibble(char c){return c<='9'?(unsigned)(c-'0'):(unsigned)(c-'a'+10);}
static void test_settings_owner_capture(void)
{
    uint8_t raw[100];oft_settings_state_t s={0};oft_duml_frame_t f;
    const char *frames[]={pocket3_lens_frame,pocket3_video_frame};
    for(unsigned k=0;k<2;k++){
        size_t n=strlen(frames[k])/2;TEST_ASSERT_TRUE(n<=sizeof(raw));
        for(size_t i=0;i<n;i++)raw[i]=(uint8_t)((nibble(frames[k][2*i])<<4)|nibble(frames[k][2*i+1]));
        TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&f));TEST_ASSERT_TRUE(oft_settings_observe(&s,&f,100+k));
    }
    TEST_ASSERT_TRUE(s.lens_valid);TEST_ASSERT_EQUAL_UINT(217,s.lens);
    TEST_ASSERT_TRUE(s.video_valid);TEST_ASSERT_EQUAL_HEX8(0x10,s.resolution);TEST_ASSERT_EQUAL_UINT(6,s.fps);
}
static void test_settings_camera_controls(void)
{
    static const struct {oft_setting_action_t c;unsigned a;uint8_t receiver,set,id,size,payload[6];} known[]={
        {OFT_SET_EV,0x13,1,2,0x2e,1,{0x13}},
        {OFT_SET_COLOR,0x3d,1,2,0x42,1,{0x3d}},{OFT_SET_TIMER,5,1,2,0x4a,6,{0,1,5}},
        {OFT_SET_GIMBAL,OFT_GIMBAL_TILT_LOCKED,4,4,0x4c,2,{2,8}},{OFT_SET_GIMBAL,OFT_GIMBAL_FPV,4,4,0x4c,2,{1,8}},
        {OFT_SET_TILT_LOCK,1,4,4,0x50,4,{0,4,1,1}},{OFT_SET_GIMBAL_SPEED,2,4,4,0x50,4,{0,5,1,2}}};
    uint8_t raw[100];oft_duml_frame_t f;
    for(unsigned i=0;i<sizeof(known)/sizeof(*known);i++){
        size_t n=oft_settings_build(known[i].c,known[i].a,0,9,raw,sizeof(raw));
        TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&f));
        TEST_ASSERT_EQUAL_UINT8(known[i].receiver,f.receiver);TEST_ASSERT_EQUAL_UINT8(known[i].set,f.cmd_set);TEST_ASSERT_EQUAL_UINT8(known[i].id,f.cmd_id);
        TEST_ASSERT_EQUAL_UINT(known[i].size,f.payload_size);TEST_ASSERT_EQUAL_MEMORY(known[i].payload,f.payload,known[i].size);
    }
    static const struct {oft_setting_action_t c;unsigned a,b;} wrong[]={{OFT_SET_EV,6,0},{OFT_SET_EV,26,0},
        {OFT_SET_COLOR,1,0},{OFT_SET_TIMER,4,0},{OFT_SET_GIMBAL,3,0},{OFT_SET_TILT_LOCK,2,0},{OFT_SET_GIMBAL_SPEED,3,0},{OFT_SET_EV,16,1}};
    for(unsigned i=0;i<sizeof(wrong)/sizeof(*wrong);i++)TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(wrong[i].c,wrong[i].a,wrong[i].b,1,raw,sizeof(raw)));
    oft_camera_state_t cam={.mode=OFT_CAPTURE_VIDEO,.raw_mode=1,.valid=true,.recording=true,.updated_us=100};oft_settings_state_t s={0};
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_EV,0x10,0,100));TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_TILT_LOCK,1,0,100));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_GIMBAL,0,0,100)); /* it recenters, which would swing the shot */
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0,0,100));
    cam.recording=false;TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0,0,100));TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_TIMER,3,0,100));
}
static void test_settings_camera_reports(void)
{
    uint8_t p[300],exposure[24]={0},image[8]={0,0,0x3c},timer[8]={0};oft_settings_state_t s={0};
    exposure[6]=0x13;timer[7]=3;
    oft_duml_frame_t f=named_frame(OFT_SUB_EXPOSURE,exposure,sizeof(exposure),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.ev_valid&&s.ev==0x13);
    f=named_frame(OFT_SUB_IMAGE,image,sizeof(image),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.color_valid&&s.color==0x3c);
    f=named_frame(OFT_SUB_PHOTO_TIMER,timer,sizeof(timer),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.timer_valid&&s.timer==3);
    // A tilt lock or a speed set on the camera is no reason to hang up.
    uint8_t alive[]={0,1,4,1,1,5,1,2};f=(oft_duml_frame_t){.sender=4,.receiver=2,.cmd_set=4,.cmd_id=0x50,.payload=alive,.payload_size=8};
    TEST_ASSERT_TRUE(oft_settings_keepalive(alive,8));oft_settings_gimbal(&s,&f);TEST_ASSERT_TRUE(s.tilt_locked&&s.gimbal_speed==2);
    alive[7]=3;TEST_ASSERT_FALSE(oft_settings_keepalive(alive,8));alive[7]=1;alive[0]=1;TEST_ASSERT_FALSE(oft_settings_keepalive(alive,8));
    uint8_t pose[49]={0};pose[6]=0x40;f.cmd_id=5;f.payload=pose;f.payload_size=49;oft_settings_gimbal(&s,&f);TEST_ASSERT_EQUAL_UINT(OFT_GIMBAL_FPV,s.gimbal);
}
static void test_settings_tracking(void)
{
    /* The frame OpenPocket got a Pocket 3 to follow a face with, in this app's thousandths. */
    unsigned a=525u<<16|425,b=140u<<16|270;uint8_t raw[100];oft_duml_frame_t f;
    size_t n=oft_settings_build(OFT_SET_TRACK,a,b,0x1234,raw,sizeof(raw));
    TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&f));
    float want[]={.525f,.425f,.14f,.27f};const uint8_t head[]={1,0,0,0x34,0x12},none[21]={0};
    TEST_ASSERT_EQUAL_UINT8(0xa6,f.cmd_id);TEST_ASSERT_EQUAL_UINT(21,f.payload_size);
    TEST_ASSERT_EQUAL_MEMORY(head,f.payload,5);TEST_ASSERT_EQUAL_MEMORY(want,f.payload+5,16);
    n=oft_settings_build(OFT_SET_TRACK,0,0,5,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));
    oft_duml_decode(raw,n,&f);TEST_ASSERT_EQUAL_UINT(21,f.payload_size);TEST_ASSERT_EQUAL_MEMORY(none,f.payload,21);
    n=oft_settings_build(OFT_SET_TRACK,a,b,0,raw,sizeof(raw));oft_duml_decode(raw,n,&f);TEST_ASSERT_EQUAL_UINT8(1,f.payload[3]);
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_TRACK,50u<<16|500,140u<<16|270,1,raw,sizeof(raw)));  /* off the left */
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_TRACK,500u<<16|900,140u<<16|270,1,raw,sizeof(raw))); /* off the bottom */
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(OFT_SET_TRACK,a,0,1,raw,sizeof(raw)));
    n=oft_settings_build(OFT_GET_TRACK,0,0,1,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));
    oft_camera_state_t cam={.mode=OFT_CAPTURE_VIDEO,.raw_mode=1,.valid=true,.recording=true,.updated_us=100};oft_settings_state_t s={0};
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_TRACK,a,b,100));
}
static void test_settings_what_is_tracked(void)
{
    oft_settings_state_t s={0};uint8_t push[23]={0},is[]={0,1,9,0};float box[]={.7f,.5f,.2f,.3f};memcpy(push+7,box,16);
    oft_duml_frame_t seen={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=0x89,.payload=push,.payload_size=23},
        state={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=0xa5,.flags=0x80,.payload=is,.payload_size=4};
    const int64_t s1=1000000;
    oft_settings_accepted(&s,OFT_SET_TRACK,500u<<16|400,200u<<16|300,10*s1);
    TEST_ASSERT_TRUE(s.tracking);TEST_ASSERT_EQUAL_UINT(400,s.box.y);TEST_ASSERT_EQUAL_UINT(200,s.box.w);
    is[1]=0;TEST_ASSERT_FALSE(oft_settings_tracked(&s,&state,11*s1));TEST_ASSERT_TRUE(s.tracking);   /* still looking */
    TEST_ASSERT_FALSE(oft_settings_tracked(&s,&seen,12*s1));TEST_ASSERT_EQUAL_UINT(700,s.box.x);TEST_ASSERT_TRUE(s.box_us==12*s1);
    TEST_ASSERT_FALSE(oft_settings_tracked(&s,&state,13*s1));TEST_ASSERT_FALSE(s.tracking);          /* ended on the camera */
    oft_settings_accepted(&s,OFT_SET_TRACK,500u<<16|400,200u<<16|300,20*s1);
    TEST_ASSERT_TRUE(oft_settings_tracked(&s,&state,24*s1));TEST_ASSERT_FALSE(s.tracking);           /* never found */
    is[1]=1;oft_settings_tracked(&s,&state,25*s1);TEST_ASSERT_TRUE(s.tracking);                      /* begun on the camera */
    oft_settings_accepted(&s,OFT_SET_TRACK,0,0,30*s1);TEST_ASSERT_FALSE(s.tracking);
    oft_settings_tracked(&s,&seen,30*s1+500000);oft_settings_tracked(&s,&state,30*s1+500000);TEST_ASSERT_FALSE(s.tracking); /* on its way before the stop */
    box[2]=0;memcpy(push+7,box,16);oft_settings_tracked(&s,&seen,40*s1);TEST_ASSERT_FALSE(s.tracking);
    box[2]=NAN;memcpy(push+7,box,16);oft_settings_tracked(&s,&seen,40*s1);TEST_ASSERT_FALSE(s.tracking);
}
static void test_settings_microphone(void)
{
    /* What a Pocket 3 with a DJI Mic 2 answered OpenPocket. */
    uint8_t heard[28]={0,0xc0,4,0x1d,5,0,0,0,0,16,0,0,0,0,1,1,1,50,0x90,0,0,0,0,0x90},raw[100];
    oft_duml_frame_t f={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=0xa0,.flags=0x80,.payload=heard,.payload_size=28},out;oft_settings_state_t s={0};
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build_mic(&s,OFT_SET_MIC,12,1,raw,sizeof(raw)));   /* never a block of its own */
    TEST_ASSERT_TRUE(oft_settings_mic(&s,&f));TEST_ASSERT_TRUE(s.mic==0&&!s.mic_muted);
    size_t n=oft_settings_build_mic(&s,OFT_SET_MIC,9,7,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&out));
    uint8_t want[27];memcpy(want,heard+1,27);want[19]=(uint8_t)-3;
    TEST_ASSERT_EQUAL_UINT8(0x9f,out.cmd_id);TEST_ASSERT_EQUAL_UINT(27,out.payload_size);TEST_ASSERT_EQUAL_MEMORY(want,out.payload,27);
    TEST_ASSERT_EQUAL_UINT(0,oft_settings_build_mic(&s,OFT_SET_MIC,25,7,raw,sizeof(raw)));
    n=oft_settings_build_mic(&s,OFT_SET_MUTE,1,7,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&out));
    memcpy(want,heard+1,27);want[17]=0x92;TEST_ASSERT_EQUAL_MEMORY(want,out.payload,27);TEST_ASSERT_EQUAL_UINT(0,oft_settings_build_mic(&s,OFT_SET_MUTE,2,7,raw,sizeof(raw)));
    oft_camera_state_t cam={.mode=OFT_CAPTURE_VIDEO,.raw_mode=1,.valid=true,.updated_us=100};
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_MUTE,1,0,100));TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_MUTE,2,0,100));
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_MIC,24,0,100));cam.recording=true;TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_MIC,24,0,100));
    heard[18]=0x92;TEST_ASSERT_TRUE(oft_settings_mic(&s,&f));TEST_ASSERT_TRUE(s.mic_muted);
    heard[18]=0xff;TEST_ASSERT_FALSE(oft_settings_mic(&s,&f));TEST_ASSERT_FALSE(s.mic_valid);   /* another layout: hands off */
    heard[18]=0x90;f.payload_size=27;TEST_ASSERT_FALSE(oft_settings_mic(&s,&f));
}
void oft_settings_selftests(void)
{RUN_TEST(test_settings_shooting_modes);RUN_TEST(test_settings_tracking);RUN_TEST(test_settings_what_is_tracked);RUN_TEST(test_settings_microphone);RUN_TEST(test_settings_camera_controls);RUN_TEST(test_settings_follow_the_orientation);RUN_TEST(test_settings_camera_reports);RUN_TEST(test_settings_wire_allowlist);RUN_TEST(test_settings_capabilities_not_cartesian);RUN_TEST(test_settings_named_bounds);RUN_TEST(test_settings_mode_record_and_zoom_gates);RUN_TEST(test_settings_photo_and_unknown_values);RUN_TEST(test_settings_owner_capture);}
