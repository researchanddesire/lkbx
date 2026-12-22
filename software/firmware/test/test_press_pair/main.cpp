#include <unity.h>

#include "../../src/utils/pressPair.h"

void setUp() {}
void tearDown() {}

namespace {
// Pressed at `down` and let go at `up`.
bool press(PressPair &pair, uint32_t down, uint32_t up) {
    pair.down(down);
    return pair.counts(up);
}
}  // namespace

void test_a_single_press_counts() {
    PressPair pair;
    TEST_ASSERT_TRUE(press(pair, 1000, 1120));
}

// The first press of a pair opens the timer page; the second must not lock.
void test_the_second_press_of_a_quick_pair_does_not_count() {
    PressPair pair;
    TEST_ASSERT_TRUE(press(pair, 1000, 1100));
    TEST_ASSERT_FALSE(press(pair, 1250, 1350));
}

// What decides is when the second press began, not how long it was held.
void test_a_second_press_held_long_is_still_the_second_press() {
    PressPair pair;
    TEST_ASSERT_TRUE(press(pair, 1000, 1100));
    TEST_ASSERT_FALSE(press(pair, 1499, 2200));
}

void test_presses_further_apart_both_count() {
    PressPair pair;
    TEST_ASSERT_TRUE(press(pair, 1000, 1100));
    TEST_ASSERT_TRUE(press(pair, 1500, 1600));
    TEST_ASSERT_TRUE(press(pair, 2000, 2100));
}

void test_fast_pressing_gives_one_press_for_every_two() {
    PressPair pair;
    int counted = 0;
    for (uint32_t i = 0; i < 10; i++) {
        if (press(pair, 1000 + i * 200, 1100 + i * 200)) counted++;
    }
    TEST_ASSERT_EQUAL(5, counted);
}

void test_the_first_press_after_power_on_counts() {
    PressPair pair;
    TEST_ASSERT_TRUE(press(pair, 10, 60));
}

void test_the_clock_may_wrap() {
    PressPair pair;
    TEST_ASSERT_TRUE(press(pair, 0xFFFFFF00u, 0xFFFFFFF0u));
    TEST_ASSERT_FALSE(press(pair, 0x00000050u, 0x000000A0u));
    TEST_ASSERT_TRUE(press(pair, 0x00001000u, 0x00001080u));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_a_single_press_counts);
    RUN_TEST(test_the_second_press_of_a_quick_pair_does_not_count);
    RUN_TEST(test_a_second_press_held_long_is_still_the_second_press);
    RUN_TEST(test_presses_further_apart_both_count);
    RUN_TEST(test_fast_pressing_gives_one_press_for_every_two);
    RUN_TEST(test_the_first_press_after_power_on_counts);
    RUN_TEST(test_the_clock_may_wrap);
    return UNITY_END();
}
