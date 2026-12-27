#include "oft_capture.h"
#include "oft_pocket3.h"
#include "unity.h"
static void test_camera_mode_and_stale_state(void)
{
    uint8_t p[58]={0};p[57]=1;
    oft_duml_frame_t f={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=0x80,.payload=p,.payload_size=58};oft_camera_state_t s;
    TEST_ASSERT_TRUE(oft_capture_status(&f,100,&s));TEST_ASSERT_EQUAL(OFT_SHUTTER_START,oft_capture_select(s,100));
    p[0]=0x80;oft_capture_status(&f,100,&s);TEST_ASSERT_EQUAL(OFT_SHUTTER_STOP,oft_capture_select(s,100));
    p[0]=0;p[57]=5;oft_capture_status(&f,100,&s);TEST_ASSERT_EQUAL(OFT_SHUTTER_PHOTO,oft_capture_select(s,100));
    TEST_ASSERT_EQUAL(OFT_SHUTTER_NONE,oft_capture_select(s,2000101));TEST_ASSERT_EQUAL(OFT_SHUTTER_NONE,oft_capture_select(s,99));
    p[6]=1;p[17]=0x88;p[18]=0x13;p[29]=0xf2;p[30]=2;oft_capture_status(&f,100,&s);TEST_ASSERT_TRUE(s.card);TEST_ASSERT_EQUAL_UINT(5000,s.left_s);TEST_ASSERT_EQUAL_UINT(754,s.recorded_s);
    p[17]=0x40;p[18]=0x0d;p[19]=3;oft_capture_status(&f,100,&s);TEST_ASSERT_TRUE(s.card);TEST_ASSERT_EQUAL_UINT(200000,s.left_s);
    p[17]=p[18]=0xff;p[19]=0;oft_capture_status(&f,100,&s);TEST_ASSERT_FALSE(s.card); // not known
    p[57]=0x17;oft_capture_status(&f,100,&s);TEST_ASSERT_EQUAL(OFT_SHUTTER_NONE,oft_capture_select(s,100));
    f.payload_size=57;TEST_ASSERT_FALSE(oft_capture_status(&f,100,&s));
}
static void test_shutter_in_each_mode(void)
{
    static const struct {uint8_t raw;oft_shutter_action_t idle,recording;oft_p3_command_t command;uint8_t id,value;} modes[]={
        {OFT_MODE_VIDEO,OFT_SHUTTER_START,OFT_SHUTTER_STOP,OFT_P3_RECORD_START,2,1},{OFT_MODE_SLOW,OFT_SHUTTER_START,OFT_SHUTTER_STOP,OFT_P3_RECORD_START,2,1},
        {OFT_MODE_LAPSE,OFT_SHUTTER_LAPSE_START,OFT_SHUTTER_LAPSE_STOP,OFT_P3_LAPSE_START,1,1},
        {OFT_MODE_PHOTO,OFT_SHUTTER_PHOTO,OFT_SHUTTER_NONE,OFT_P3_PHOTO,1,1},{OFT_MODE_PANORAMA,OFT_SHUTTER_PANORAMA,OFT_SHUTTER_NONE,OFT_P3_PANORAMA,1,7}};
    for(unsigned i=0;i<sizeof(modes)/sizeof(*modes);i++){
        uint8_t p[58]={0},raw[32];p[57]=modes[i].raw;oft_camera_state_t s;
        oft_duml_frame_t f={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=0x80,.payload=p,.payload_size=58},sent;
        oft_capture_status(&f,100,&s);TEST_ASSERT_EQUAL(modes[i].idle,oft_capture_select(s,100));
        TEST_ASSERT_EQUAL(modes[i].command,OFT_P3_PHOTO+(modes[i].idle-OFT_SHUTTER_PHOTO)); /* as oft_udp.c picks it */
        size_t n=oft_p3_build(modes[i].command,7,0,0,raw,sizeof(raw));TEST_ASSERT_TRUE(oft_p3_allowed(raw,n,false,true));TEST_ASSERT_TRUE(oft_duml_decode(raw,n,&sent));
        TEST_ASSERT_EQUAL_UINT8(modes[i].id,sent.cmd_id);TEST_ASSERT_EQUAL_UINT(1,sent.payload_size);TEST_ASSERT_EQUAL_UINT8(modes[i].value,sent.payload[0]);
        p[0]=0x80;oft_capture_status(&f,100,&s);TEST_ASSERT_EQUAL(modes[i].recording,oft_capture_select(s,100));
    }
    TEST_ASSERT_EQUAL(OFT_P3_LAPSE_STOP,OFT_P3_PHOTO+(OFT_SHUTTER_LAPSE_STOP-OFT_SHUTTER_PHOTO));
    /* A timelapse answers as a photo does, is done once it records, and may take its time. */
    uint8_t ok=0;oft_shutter_tx_t t;oft_duml_frame_t f={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=1,.flags=0x80,.sequence=9,.payload=&ok,.payload_size=1};
    oft_camera_state_t s={.mode=OFT_CAPTURE_LAPSE,.valid=true,.updated_us=6000000};
    oft_shutter_begin(&t,OFT_SHUTTER_LAPSE_START,9,100);TEST_ASSERT_TRUE(oft_shutter_reply(&t,&f));TEST_ASSERT_TRUE(t.pending);
    oft_shutter_observe(&t,s,6000000);TEST_ASSERT_TRUE(t.pending);s.recording=true;oft_shutter_observe(&t,s,6000000);TEST_ASSERT_EQUAL(1,t.result);
    oft_shutter_begin(&t,OFT_SHUTTER_LAPSE_START,9,100);oft_shutter_observe(&t,s,4000100);TEST_ASSERT_EQUAL(-1,t.result); /* never answered */
    oft_shutter_begin(&t,OFT_SHUTTER_PANORAMA,9,100);TEST_ASSERT_TRUE(oft_shutter_reply(&t,&f));TEST_ASSERT_FALSE(t.pending);TEST_ASSERT_EQUAL(1,t.result);
}
static void test_button_click_hold_and_bounce(void)
{
    oft_button_filter_t b={.blocked=true};
    #define STEP(want,down,ms) TEST_ASSERT_EQUAL(want,oft_button_step(&b,down,(ms)*1000LL))
    STEP(OFT_BUTTON_NONE,true,0);STEP(OFT_BUTTON_NONE,true,900);         // Held since the start counts as neither.
    STEP(OFT_BUTTON_NONE,false,910);STEP(OFT_BUTTON_NONE,false,960);
    STEP(OFT_BUTTON_NONE,true,1000);STEP(OFT_BUTTON_NONE,true,1040);
    STEP(OFT_BUTTON_NONE,false,1200);STEP(OFT_BUTTON_NONE,false,1239);STEP(OFT_BUTTON_CLICK,false,1240);STEP(OFT_BUTTON_NONE,false,1300);
    STEP(OFT_BUTTON_NONE,true,2000);STEP(OFT_BUTTON_NONE,true,2050);
    STEP(OFT_BUTTON_NONE,false,2200);STEP(OFT_BUTTON_NONE,true,2210);    // A bounce neither clicks nor starts the hold again.
    STEP(OFT_BUTTON_NONE,true,2499);STEP(OFT_BUTTON_HELD,true,2500);STEP(OFT_BUTTON_NONE,true,4000);
    STEP(OFT_BUTTON_NONE,false,4100);STEP(OFT_BUTTON_NONE,false,4200);
    STEP(OFT_BUTTON_NONE,true,5000);STEP(OFT_BUTTON_NONE,false,5030);STEP(OFT_BUTTON_NONE,false,5100);
    STEP(OFT_BUTTON_NONE,true,6000);STEP(OFT_BUTTON_NONE,true,6010);STEP(OFT_BUTTON_NONE,false,6020);STEP(OFT_BUTTON_CLICK,false,6060);    // a quick tap
    #undef STEP
}
static void test_shutter_reply_timeout_and_policy(void)
{
    oft_shutter_tx_t t;oft_shutter_begin(&t,OFT_SHUTTER_START,12,100);
    uint8_t p=0;oft_duml_frame_t f={.sender=1,.receiver=2,.cmd_set=2,.cmd_id=2,.flags=0x80,.sequence=11,.payload=&p,.payload_size=1};
    TEST_ASSERT_FALSE(oft_shutter_reply(&t,&f));f.sequence=12;TEST_ASSERT_TRUE(oft_shutter_reply(&t,&f));TEST_ASSERT_TRUE(t.pending);
    oft_camera_state_t s={.mode=OFT_CAPTURE_VIDEO,.valid=true,.recording=true,.updated_us=200};
    oft_shutter_observe(&t,s,200);TEST_ASSERT_FALSE(t.pending);TEST_ASSERT_EQUAL(1,t.result);
    TEST_ASSERT_FALSE(oft_shutter_reply(&t,&f));
    oft_shutter_begin(&t,OFT_SHUTTER_STOP,13,100);oft_shutter_observe(&t,s,4000100);TEST_ASSERT_EQUAL(-1,t.result);
    oft_shutter_begin(&t,OFT_SHUTTER_PHOTO,14,100);f.sequence=14;f.cmd_id=1;p=0xd9;
    TEST_ASSERT_TRUE(oft_shutter_reply(&t,&f));TEST_ASSERT_EQUAL(-2,t.result);
    uint8_t raw[32];size_t n=oft_p3_build(OFT_P3_PHOTO,14,0,0,raw,sizeof(raw));
    TEST_ASSERT_EQUAL_UINT(14,n);TEST_ASSERT_TRUE(oft_p3_allowed(raw,n,false,true));
    TEST_ASSERT_FALSE(oft_p3_allowed(raw,n,true,true));TEST_ASSERT_FALSE(oft_p3_allowed(raw,n,false,false));
}
void oft_capture_selftests(void)
{RUN_TEST(test_camera_mode_and_stale_state);RUN_TEST(test_shutter_in_each_mode);RUN_TEST(test_button_click_hold_and_bounce);RUN_TEST(test_shutter_reply_timeout_and_policy);}
