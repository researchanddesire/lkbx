#include <unity.h>

#include "../../src/utils/advertisingKeeper.h"

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t kWait = advertisingKeeper::kOffBeforeStartMs;
}  // namespace

void test_a_box_that_advertises_is_left_alone() {
    AdvertisingKeeper keeper;
    TEST_ASSERT_FALSE(keeper.due(true, true, 0));
    TEST_ASSERT_FALSE(keeper.due(true, true, 10 * kWait));
}

// A connected client, and Bluetooth paused for a firmware update.
void test_a_box_that_should_not_advertise_is_left_alone() {
    AdvertisingKeeper keeper;
    TEST_ASSERT_FALSE(keeper.due(false, false, 0));
    TEST_ASSERT_FALSE(keeper.due(false, false, 10 * kWait));
}

// The radio stops advertising as soon as it has accepted a client, a moment
// before NimBLE reports the connection.
void test_a_connection_being_set_up_is_given_its_time() {
    AdvertisingKeeper keeper;
    TEST_ASSERT_FALSE(keeper.due(true, false, 1000));
    TEST_ASSERT_FALSE(keeper.due(true, false, 1000 + kWait - 1));
    TEST_ASSERT_FALSE(keeper.due(false, false, 1000 + kWait));
    // The client leaves later: the wait starts anew.
    TEST_ASSERT_FALSE(keeper.due(true, false, 60000));
    TEST_ASSERT_FALSE(keeper.due(true, false, 60000 + kWait - 1));
    TEST_ASSERT_FALSE(keeper.due(true, true, 60000 + kWait));
}

// The fault: R8 could not be found for over two minutes, until it was
// restarted.
void test_a_box_that_stays_silent_starts_again_and_again() {
    AdvertisingKeeper keeper;
    uint32_t now = 5000;
    TEST_ASSERT_FALSE(keeper.due(true, false, now));
    for (int attempt = 0; attempt < 10; ++attempt) {
        TEST_ASSERT_FALSE(keeper.due(true, false, now + kWait - 1));
        now += kWait;
        TEST_ASSERT_TRUE(keeper.due(true, false, now));
        // Once per wait, however often it is asked.
        TEST_ASSERT_FALSE(keeper.due(true, false, now));
        TEST_ASSERT_FALSE(keeper.due(true, false, now + 100));
    }
    TEST_ASSERT_FALSE(keeper.due(true, true, now + 200));
}

void test_the_wait_survives_the_millisecond_counter_wrapping() {
    AdvertisingKeeper keeper;
    const uint32_t silentAt = UINT32_MAX - 500;
    TEST_ASSERT_FALSE(keeper.due(true, false, silentAt));
    TEST_ASSERT_FALSE(keeper.due(true, false, silentAt + kWait - 1));
    TEST_ASSERT_TRUE(keeper.due(true, false, silentAt + kWait));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_box_that_advertises_is_left_alone);
    RUN_TEST(test_a_box_that_should_not_advertise_is_left_alone);
    RUN_TEST(test_a_connection_being_set_up_is_given_its_time);
    RUN_TEST(test_a_box_that_stays_silent_starts_again_and_again);
    RUN_TEST(test_the_wait_survives_the_millisecond_counter_wrapping);
    return UNITY_END();
}
