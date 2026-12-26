// The few of Unity's checks that the protocol tests use, for a Mac.
#pragma once
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
extern int unity_tests, unity_failures;
extern jmp_buf unity_end;
#define UNITY_BEGIN() ((void)0)
#define UNITY_END() (printf("%d protocol tests, %d failed\n", unity_tests, unity_failures), unity_failures != 0)
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); unity_failures++; longjmp(unity_end, 1); } } while (0)
#define RUN_TEST(test) do { unity_tests++; if (!setjmp(unity_end)) test(); } while (0)
#define TEST_ASSERT_TRUE(a) CHECK(a)
#define TEST_ASSERT_FALSE(a) CHECK(!(a))
#define TEST_ASSERT_NOT_NULL(a) CHECK((a) != NULL)
#define TEST_ASSERT_EQUAL(a, b) CHECK((a) == (b))
#define TEST_ASSERT_NOT_EQUAL(a, b) CHECK((a) != (b))
#define TEST_ASSERT_EQUAL_INT TEST_ASSERT_EQUAL
#define TEST_ASSERT_EQUAL_UINT(a, b) CHECK((unsigned long long)(a) == (unsigned long long)(b))
#define TEST_ASSERT_EQUAL_UINT8(a, b) CHECK((unsigned char)(a) == (unsigned char)(b))
#define TEST_ASSERT_EQUAL_HEX8 TEST_ASSERT_EQUAL_UINT8
#define TEST_ASSERT_EQUAL_HEX16(a, b) CHECK((unsigned short)(a) == (unsigned short)(b))
#define TEST_ASSERT_EQUAL_MEMORY(a, b, n) CHECK(!memcmp(a, b, n))
#define TEST_ASSERT_EQUAL_HEX8_ARRAY TEST_ASSERT_EQUAL_MEMORY
#define TEST_ASSERT_FLOAT_WITHIN(d, a, b) CHECK(fabsf((float)(a) - (float)(b)) <= (d))
#define TEST_ASSERT_GREATER_THAN_UINT(a, b) CHECK((b) > (a))
#define TEST_ASSERT_GREATER_THAN_INT TEST_ASSERT_GREATER_THAN_UINT
#define TEST_ASSERT_GREATER_THAN_FLOAT TEST_ASSERT_GREATER_THAN_UINT
#define TEST_ASSERT_LESS_THAN_INT(a, b) CHECK((b) < (a))
#define TEST_ASSERT_LESS_THAN_FLOAT TEST_ASSERT_LESS_THAN_INT
#define TEST_ASSERT_LESS_OR_EQUAL_FLOAT(a, b) CHECK((b) <= (a))
