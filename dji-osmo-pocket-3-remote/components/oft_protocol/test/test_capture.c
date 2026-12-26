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
{RUN_TEST(test_camera_mode_and_stale_state);RUN_TEST(test_button_click_hold_and_bounce);RUN_TEST(test_shutter_reply_timeout_and_policy);}
