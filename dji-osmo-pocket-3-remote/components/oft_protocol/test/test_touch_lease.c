#include "unity.h"
#include "oft_touch_lease.h"
static void arm_test_lease(oft_lease_t *l,oft_touch_sample_t *s,oft_touch_region_t *r)
{
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(l,*s,*r,s->at));
    for(unsigned i=1;i<=50;i++){
        s->at+=20000;r->at=s->at;
        TEST_ASSERT_EQUAL_UINT(i==50?OFT_LEASE_PRESS:OFT_LEASE_NONE,oft_touch_lease_step(l,*s,*r,s->at));
    }
}
static void test_touch_press_release_and_lock(void)
{
    oft_lease_t l={0};oft_touch_region_t r={true,90,318,390,374,1000};oft_touch_sample_t s={true,1,240,346,1000};
    arm_test_lease(&l,&s,&r);
    s.x=10;s.y=10;s.at+=20000;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_HOLD,oft_touch_lease_step(&l,s,r,s.at));
    s.count=0;s.at+=20000;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_RELEASE,oft_touch_lease_step(&l,s,r,s.at));
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
    s.count=1;s.at+=20000;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
    s.x=240;s.y=346;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
}
static void test_touch_stale_and_error_fail_closed(void)
{
    oft_lease_t l={0};oft_touch_region_t r={true,90,318,390,374,1000};oft_touch_sample_t s={true,1,240,346,1000};
    oft_touch_sample_t idle_error={0};TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,idle_error,r,1000));
    arm_test_lease(&l,&s,&r);
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_RELEASE,oft_touch_lease_step(&l,s,r,s.at+100000));
    s.at+=120000;r.at=s.at;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
    s.count=0;oft_touch_lease_step(&l,s,r,s.at);s.count=1;arm_test_lease(&l,&s,&r);
    s.valid=false;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_RELEASE,oft_touch_lease_step(&l,s,r,s.at));
}
static void test_touch_ui_lease_and_multiple_contacts(void)
{
    oft_lease_t l={0};oft_touch_region_t r={true,90,318,390,374,1000};oft_touch_sample_t s={true,1,240,346,1000};
    arm_test_lease(&l,&s,&r);
    for(unsigned i=0;i<12;i++){s.at+=20000;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_HOLD,oft_touch_lease_step(&l,s,r,s.at));}
    s.at+=10000;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_RELEASE,oft_touch_lease_step(&l,s,r,s.at));
    r.at=s.at;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
    s.count=0;oft_touch_lease_step(&l,s,r,s.at);s.count=1;arm_test_lease(&l,&s,&r);
    s.count=2;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_RELEASE,oft_touch_lease_step(&l,s,r,s.at));
}
static void test_touch_longpress_cancel(void)
{
    oft_lease_t l={0};oft_touch_region_t r={true,48,104,432,392,1000};oft_touch_sample_t s={true,1,240,240,1000};
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
    s.at+=20000;s.x+=25;r.at=s.at;TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));
    TEST_ASSERT_TRUE(l.blocked);TEST_ASSERT_FALSE(l.held);
    s.count=0;oft_touch_lease_step(&l,s,r,s.at);s.count=1;s.x=240;
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));s.count=0;s.at+=20000;
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at));TEST_ASSERT_FALSE(l.pending);
}
static void test_touch_hold_after_idle(void)
{
    oft_lease_t l={0};oft_touch_region_t r={true,48,104,432,392,1000};oft_touch_sample_t s={true,0,240,240,1000};
    oft_touch_lease_step(&l,s,r,s.at);
    TEST_ASSERT_EQUAL_UINT(OFT_LEASE_NONE,oft_touch_lease_step(&l,s,r,s.at+150000)); /* the last look before touch.c sleeps */
    l.last_step=0;
    s.count=1;s.at+=5000000;r.at=s.at;arm_test_lease(&l,&s,&r);
}
void oft_touch_lease_selftests(void)
{RUN_TEST(test_touch_hold_after_idle);RUN_TEST(test_touch_press_release_and_lock);RUN_TEST(test_touch_stale_and_error_fail_closed);RUN_TEST(test_touch_ui_lease_and_multiple_contacts);RUN_TEST(test_touch_longpress_cancel);}
