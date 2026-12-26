#include "oft_interval.h"
#include "unity.h"
#define S 1000000LL
static void test_interval_times_and_count(void)
{
    oft_interval_t r={0};
    TEST_ASSERT_FALSE(oft_interval_press(&r,0,true));
    r.every_s=5;r.total=3;
    TEST_ASSERT_FALSE(oft_interval_press(&r,0,false));
    TEST_ASSERT_FALSE(r.running);
    TEST_ASSERT_TRUE(oft_interval_press(&r,100*S,true));
    TEST_ASSERT_TRUE(oft_interval_step(&r,100*S,true,0));
    TEST_ASSERT_FALSE(oft_interval_step(&r,106*S,true,0));
    TEST_ASSERT_TRUE(oft_interval_step(&r,106*S,true,1));
    TEST_ASSERT_FALSE(oft_interval_step(&r,106*S+1,true,1));
    TEST_ASSERT_FALSE(oft_interval_step(&r,110*S-1,true,0));
    TEST_ASSERT_FALSE(oft_interval_step(&r,110*S,false,0));
    TEST_ASSERT_TRUE(oft_interval_step(&r,127*S,true,0));
    TEST_ASSERT_EQUAL(130*S,r.due_us);
    TEST_ASSERT_TRUE(r.running);
    TEST_ASSERT_FALSE(oft_interval_step(&r,140*S,true,1));
    TEST_ASSERT_FALSE(r.running);TEST_ASSERT_EQUAL_UINT(3,r.taken);
    TEST_ASSERT_TRUE(oft_interval_press(&r,200*S,true));
    TEST_ASSERT_EQUAL_UINT(0,r.taken);
}
static void test_interval_stop_and_refusals(void)
{
    oft_interval_t r={.every_s=1};
    int64_t now=0;
    oft_interval_press(&r,now,true);
    for(int i=0;i<4;i++,now+=S)TEST_ASSERT_TRUE(oft_interval_step(&r,now,true,i?-1:0));
    TEST_ASSERT_TRUE(oft_interval_step(&r,now,true,1));
    for(int i=0;i<4;i++){now+=S;TEST_ASSERT_TRUE(oft_interval_step(&r,now,true,-1));}
    TEST_ASSERT_TRUE(r.running);TEST_ASSERT_EQUAL_UINT(1,r.taken);
    TEST_ASSERT_FALSE(oft_interval_step(&r,now+S,true,-1));
    TEST_ASSERT_FALSE(r.running);TEST_ASSERT_EQUAL_UINT(OFT_INTERVAL_TRIES,r.refused);
    oft_interval_press(&r,now,true);oft_interval_step(&r,now,true,0);
    TEST_ASSERT_TRUE(oft_interval_press(&r,now,false));
    TEST_ASSERT_FALSE(r.running);
    TEST_ASSERT_FALSE(oft_interval_step(&r,now+9*S,true,1));
    TEST_ASSERT_EQUAL_UINT(0,r.taken);
}
void oft_interval_selftests(void)
{RUN_TEST(test_interval_times_and_count);RUN_TEST(test_interval_stop_and_refusals);}
