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

static void test_burst_requires_contiguous_prefix(void)
{
    bool sync=true;unsigned remaining=3;
    TEST_ASSERT_FALSE(oft_video_admit(false,false,9,3,&sync,&remaining));TEST_ASSERT_EQUAL_UINT(3,remaining);
    for(unsigned i=0;i<3;i++)TEST_ASSERT_TRUE(oft_video_admit(false,true,0,3,&sync,&remaining));
    TEST_ASSERT_FALSE(oft_video_admit(false,true,0,3,&sync,&remaining));
    remaining=3;sync=false;TEST_ASSERT_FALSE(oft_video_admit(false,true,0,3,&sync,&remaining));
    sync=true;TEST_ASSERT_FALSE(oft_video_admit(false,true,1,3,&sync,&remaining));TEST_ASSERT_FALSE(sync);
    TEST_ASSERT_TRUE(oft_video_admit(true,true,2,3,&sync,&remaining));
    TEST_ASSERT_EQUAL_UINT(3,oft_video_predicted_prefix(3,400,200,20,1600));
    TEST_ASSERT_EQUAL_UINT(2,oft_video_predicted_prefix(3,900,300,20,1600));
    TEST_ASSERT_EQUAL_UINT(1,oft_video_predicted_prefix(3,1100,400,20,1600));
    TEST_ASSERT_EQUAL_UINT(0,oft_video_predicted_prefix(3,1550,400,20,1600));
    TEST_ASSERT_EQUAL_UINT(0,oft_video_predicted_prefix(0,400,200,20,1600));
    TEST_ASSERT_EQUAL_UINT(2,oft_video_predicted_prefix(3,0,0,0,1600));
    TEST_ASSERT_EQUAL_UINT(5,oft_video_predicted_prefix(6,600,160,20,1600));
    TEST_ASSERT_EQUAL_UINT(6,oft_video_predicted_prefix(6,400,100,20,1600));
    TEST_ASSERT_EQUAL_UINT(2,oft_video_predicted_prefix(6,900,300,20,1600));
    TEST_ASSERT_EQUAL_UINT(0,oft_video_predicted_prefix(3,UINT32_MAX,UINT32_MAX,20,1600));
}

static void test_fresh_picture_budget(void)
{
    TEST_ASSERT_EQUAL_UINT(0,oft_video_predicted_prefix(1,757,253,20,900));
    TEST_ASSERT_EQUAL_UINT(1,oft_video_predicted_prefix(1,600,160,20,900));
    TEST_ASSERT_EQUAL_UINT(0,oft_video_predicted_prefix(1,1000,100,20,900));
    TEST_ASSERT_TRUE(oft_video_prediction_timely(1000000,1650000,250,900));
    TEST_ASSERT_FALSE(oft_video_prediction_timely(1000000,1650001,250,900));
    TEST_ASSERT_FALSE(oft_video_prediction_timely(1000000,999999,0,900));
    TEST_ASSERT_FALSE(oft_video_prediction_timely(1000000,1000000,UINT32_MAX,900));
    TEST_ASSERT_EQUAL_UINT(3,oft_video_predicted_prefix(3,600,160,20,1600));
}

static void test_picture_keeps_its_shape(void)
{
    unsigned w,h;
    oft_video_fit(1280,720,352,198,&w,&h);TEST_ASSERT_EQUAL_UINT(352,w);TEST_ASSERT_EQUAL_UINT(198,h);
    oft_video_fit(720,1280,352,198,&w,&h);TEST_ASSERT_EQUAL_UINT(111,w);TEST_ASSERT_EQUAL_UINT(198,h);
    oft_video_fit(1280,544,352,198,&w,&h);TEST_ASSERT_EQUAL_UINT(352,w);TEST_ASSERT_EQUAL_UINT(149,h);
}

void oft_video_policy_selftests(void)
{RUN_TEST(test_video_latency_budget);RUN_TEST(test_image_backoff_is_bounded);RUN_TEST(test_burst_requires_contiguous_prefix);RUN_TEST(test_fresh_picture_budget);RUN_TEST(test_picture_keeps_its_shape);}
