#include "oft_settings.h"
#include "unity.h"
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
        {OFT_SET_EV,0x13,1,2,0x2e,1,{0x13}},{OFT_SET_WARMTH,0,1,2,0x2c,5,{0}},{OFT_SET_WARMTH,56,1,2,0x2c,5,{6,56}},
        {OFT_SET_COLOR,0x3d,1,2,0x42,1,{0x3d}},{OFT_SET_FOCUS,2,1,2,0x24,1,{2}},{OFT_SET_TIMER,5,1,2,0x4a,6,{0,1,5}},
        {OFT_SET_GIMBAL,OFT_GIMBAL_TILT_LOCKED,4,4,0x4c,2,{2,8}},{OFT_SET_GIMBAL,OFT_GIMBAL_FPV,4,4,0x4c,2,{1,8}},
        {OFT_SET_TILT_LOCK,1,4,4,0x50,4,{0,4,1,1}},{OFT_SET_GIMBAL_SPEED,2,4,4,0x50,4,{0,5,1,2}}};
    uint8_t raw[100];oft_duml_frame_t f;
    for(unsigned i=0;i<sizeof(known)/sizeof(*known);i++){
        size_t n=oft_settings_build(known[i].c,known[i].a,0,9,raw,sizeof(raw));
        TEST_ASSERT_TRUE(oft_settings_allowed(raw,n));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&f));
        TEST_ASSERT_EQUAL_UINT8(known[i].receiver,f.receiver);TEST_ASSERT_EQUAL_UINT8(known[i].set,f.cmd_set);TEST_ASSERT_EQUAL_UINT8(known[i].id,f.cmd_id);
        TEST_ASSERT_EQUAL_UINT(known[i].size,f.payload_size);TEST_ASSERT_EQUAL_MEMORY(known[i].payload,f.payload,known[i].size);
    }
    static const struct {oft_setting_action_t c;unsigned a,b;} wrong[]={{OFT_SET_EV,6,0},{OFT_SET_EV,26,0},{OFT_SET_WARMTH,19,0},{OFT_SET_WARMTH,101,0},
        {OFT_SET_COLOR,1,0},{OFT_SET_FOCUS,0,0},{OFT_SET_TIMER,4,0},{OFT_SET_GIMBAL,3,0},{OFT_SET_TILT_LOCK,2,0},{OFT_SET_GIMBAL_SPEED,3,0},{OFT_SET_EV,16,1}};
    for(unsigned i=0;i<sizeof(wrong)/sizeof(*wrong);i++)TEST_ASSERT_EQUAL_UINT(0,oft_settings_build(wrong[i].c,wrong[i].a,wrong[i].b,1,raw,sizeof(raw)));
    oft_camera_state_t cam={.mode=OFT_CAPTURE_VIDEO,.raw_mode=1,.valid=true,.recording=true,.updated_us=100};oft_settings_state_t s={0};
    TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_EV,0x10,0,100));TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_TILT_LOCK,1,0,100));
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_GIMBAL,0,0,100)); /* it may recenter, which would swing the shot */
    TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0,0,100));TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_WARMTH,0,0,100));
    cam.recording=false;TEST_ASSERT_TRUE(oft_settings_can_set(&s,cam,OFT_SET_COLOR,0,0,100));TEST_ASSERT_FALSE(oft_settings_can_set(&s,cam,OFT_SET_TIMER,3,0,100));
}
static void test_settings_camera_reports(void)
{
    uint8_t p[300],exposure[24]={0},image[8]={0,0,0x3c,0,6,56},timer[8]={0};oft_settings_state_t s={0};
    exposure[6]=0x13;timer[7]=3;
    oft_duml_frame_t f=named_frame(OFT_SUB_EXPOSURE,exposure,sizeof(exposure),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.ev_valid&&s.ev==0x13);
    f=named_frame(OFT_SUB_IMAGE,image,sizeof(image),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.warmth_valid&&s.color_valid&&s.color==0x3c&&s.warmth==56);
    image[4]=0;f=named_frame(OFT_SUB_IMAGE,image,sizeof(image),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_EQUAL_UINT(0,s.warmth);
    f=named_frame(OFT_SUB_PHOTO_TIMER,timer,sizeof(timer),p);oft_settings_observe(&s,&f,1);TEST_ASSERT_TRUE(s.timer_valid&&s.timer==3);
    // A tilt lock or a speed set on the camera is no reason to hang up.
    uint8_t alive[]={0,1,4,1,1,5,1,2};f=(oft_duml_frame_t){.sender=4,.receiver=2,.cmd_set=4,.cmd_id=0x50,.payload=alive,.payload_size=8};
    TEST_ASSERT_TRUE(oft_settings_keepalive(alive,8));oft_settings_gimbal(&s,&f);TEST_ASSERT_TRUE(s.tilt_locked&&s.gimbal_speed==2);
    alive[7]=3;TEST_ASSERT_FALSE(oft_settings_keepalive(alive,8));alive[7]=1;alive[0]=1;TEST_ASSERT_FALSE(oft_settings_keepalive(alive,8));
    uint8_t pose[49]={0};pose[6]=0x40;f.cmd_id=5;f.payload=pose;f.payload_size=49;oft_settings_gimbal(&s,&f);TEST_ASSERT_EQUAL_UINT(OFT_GIMBAL_FPV,s.gimbal);
}
void oft_settings_selftests(void)
{RUN_TEST(test_settings_camera_controls);RUN_TEST(test_settings_follow_the_orientation);RUN_TEST(test_settings_camera_reports);RUN_TEST(test_settings_wire_allowlist);RUN_TEST(test_settings_capabilities_not_cartesian);RUN_TEST(test_settings_named_bounds);RUN_TEST(test_settings_mode_record_and_zoom_gates);RUN_TEST(test_settings_photo_and_unknown_values);RUN_TEST(test_settings_owner_capture);}
