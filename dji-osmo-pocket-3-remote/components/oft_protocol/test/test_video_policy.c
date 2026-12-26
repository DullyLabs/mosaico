#include "unity.h"
#include "oft_video_policy.h"
static void test_video_latency_budget(void)
{
    TEST_ASSERT_TRUE(oft_video_timely(1000000,2500000,false));
    TEST_ASSERT_FALSE(oft_video_timely(1000000,2500001,false));
    TEST_ASSERT_TRUE(oft_video_timely(1000000,5000000,true));
    TEST_ASSERT_FALSE(oft_video_timely(1000000,5000001,true));
    TEST_ASSERT_FALSE(oft_video_timely(1000000,999999,true));
}

static void test_image_backoff_is_bounded(void)
{
    TEST_ASSERT_EQUAL_UINT(4000,oft_video_backoff_ms(0));TEST_ASSERT_EQUAL_UINT(8000,oft_video_backoff_ms(1));
    TEST_ASSERT_EQUAL_UINT(16000,oft_video_backoff_ms(2));TEST_ASSERT_EQUAL_UINT(30000,oft_video_backoff_ms(3));
    TEST_ASSERT_EQUAL_UINT(30000,oft_video_backoff_ms(UINT32_MAX));
    TEST_ASSERT_EQUAL_UINT(800000,oft_video_request_gap_us(0));TEST_ASSERT_EQUAL_UINT(4000000,oft_video_request_gap_us(1));
    TEST_ASSERT_EQUAL_UINT(8000000,oft_video_request_gap_us(2));TEST_ASSERT_EQUAL_UINT(30000000,oft_video_request_gap_us(UINT32_MAX));
}

static void test_only_an_unbroken_run_is_decoded(void)
{
    bool sync=false;
    TEST_ASSERT_FALSE(oft_video_admit(false,true,0,&sync));TEST_ASSERT_TRUE(oft_video_admit(true,true,2,&sync));
    sync=true;
    for(unsigned i=0;i<100;i++)TEST_ASSERT_TRUE(oft_video_admit(false,true,0,&sync));
    TEST_ASSERT_TRUE(oft_video_admit(false,true,2,&sync));
    TEST_ASSERT_FALSE(oft_video_admit(false,false,9,&sync));TEST_ASSERT_TRUE(sync);
    TEST_ASSERT_FALSE(oft_video_admit(false,true,1,&sync));TEST_ASSERT_FALSE(sync);
    TEST_ASSERT_FALSE(oft_video_admit(false,true,0,&sync));
}

static void test_a_lost_idr_is_asked_for_again(void)
{
    TEST_ASSERT_FALSE(oft_video_ask_again(799999,0,true));TEST_ASSERT_TRUE(oft_video_ask_again(800000,0,true));
    TEST_ASSERT_FALSE(oft_video_ask_again(1599999,1,true));TEST_ASSERT_TRUE(oft_video_ask_again(1600000,1,true));
    TEST_ASSERT_TRUE(oft_video_ask_again(3200000,2,true));TEST_ASSERT_FALSE(oft_video_ask_again(9000000,3,true));
    TEST_ASSERT_FALSE(oft_video_ask_again(8000000,0,false));TEST_ASSERT_TRUE(oft_video_ask_again(8000001,0,false));
    TEST_ASSERT_FALSE(oft_video_ask_again(9000000,1,false));
}

static void test_frame_numbers_wrap(void)
{
    TEST_ASSERT_TRUE(oft_video_follows(7,7));TEST_ASSERT_FALSE(oft_video_follows(8,7));
    TEST_ASSERT_TRUE(oft_video_follows(0,16));TEST_ASSERT_TRUE(oft_video_follows(0,65536));
    TEST_ASSERT_FALSE(oft_video_follows(0,8));TEST_ASSERT_FALSE(oft_video_follows(0,17));TEST_ASSERT_FALSE(oft_video_follows(1,16));
}

static void test_picture_keeps_its_shape(void)
{
    unsigned w,h;
    oft_video_fit(1280,720,352,198,&w,&h);TEST_ASSERT_EQUAL_UINT(352,w);TEST_ASSERT_EQUAL_UINT(198,h);
    oft_video_fit(720,1280,352,198,&w,&h);TEST_ASSERT_EQUAL_UINT(111,w);TEST_ASSERT_EQUAL_UINT(198,h);
    oft_video_fit(1280,544,352,198,&w,&h);TEST_ASSERT_EQUAL_UINT(352,w);TEST_ASSERT_EQUAL_UINT(149,h);
}

void oft_video_policy_selftests(void)
{RUN_TEST(test_video_latency_budget);RUN_TEST(test_image_backoff_is_bounded);RUN_TEST(test_only_an_unbroken_run_is_decoded);RUN_TEST(test_a_lost_idr_is_asked_for_again);RUN_TEST(test_frame_numbers_wrap);RUN_TEST(test_picture_keeps_its_shape);}
