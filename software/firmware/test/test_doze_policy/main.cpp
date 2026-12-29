#include <unity.h>

#include <initializer_list>

#include "../../src/utils/dozePolicy.h"

// A box that is switched to Bluetooth only rests in light sleep between two
// looks of its tasks (services/doze.cpp, rad-app#2992). These checks pin when
// it may, and that all its tasks look in the same moment.

using dozePolicy::Box;

void setUp() {}
void tearDown() {}

namespace {

Box resting() {
    Box box;
    box.dark = true;
    return box;
}

}  // namespace

void test_a_dark_box_that_nobody_uses_may_doze() {
    TEST_ASSERT_FALSE(dozePolicy::busy(resting()));
}

void test_anything_that_goes_on_keeps_it_awake() {
    TEST_ASSERT_TRUE(dozePolicy::busy(Box{}));  // the screen is lit

    Box box = resting();
    box.usbPowered = true;
    TEST_ASSERT_TRUE(dozePolicy::busy(box));

    box = resting();
    box.buttonHeld = true;
    TEST_ASSERT_TRUE(dozePolicy::busy(box));

    box = resting();
    box.motorRuns = true;
    TEST_ASSERT_TRUE(dozePolicy::busy(box));

    box = resting();
    box.stirred = true;
    TEST_ASSERT_TRUE(dozePolicy::busy(box));
}

// A press wakes the box, but counts only when the button is let go, and a
// command is followed by the look of other tasks at what it changed.
void test_it_stays_awake_for_a_while_after_it_was_busy() {
    TEST_ASSERT_FALSE(dozePolicy::dozes(5000, 5000));
    TEST_ASSERT_FALSE(
        dozePolicy::dozes(5000, 5000 + dozePolicy::kAwakeForMs - 1));
    TEST_ASSERT_TRUE(dozePolicy::dozes(5000, 5000 + dozePolicy::kAwakeForMs));
    TEST_ASSERT_GREATER_THAN_UINT32(1000, dozePolicy::kAwakeForMs);
}

// millis() starts again at zero after 49.7 days, which a box in a drawer
// reaches.
void test_the_clock_of_the_loops_may_start_again() {
    const uint32_t busyAt = 0xFFFFFF00u;
    TEST_ASSERT_FALSE(dozePolicy::dozes(busyAt, busyAt + 1000));
    TEST_ASSERT_TRUE(dozePolicy::dozes(busyAt, busyAt + 5000));
}

// The chip wakes once a second for all of them together: whenever a task
// begins to wait, its next look falls on a whole second.
void test_every_look_falls_on_a_whole_second() {
    for (uint32_t now = 0; now < 5 * dozePolicy::kPassMs; now++) {
        const uint32_t wait = dozePolicy::waitMs(now);
        TEST_ASSERT_EQUAL_UINT32(0, (now + wait) % dozePolicy::kPassMs);
        TEST_ASSERT_GREATER_OR_EQUAL_UINT32(dozePolicy::kShortestWaitMs, wait);
        TEST_ASSERT_LESS_THAN_UINT32(
            dozePolicy::kPassMs + dozePolicy::kShortestWaitMs, wait);
    }
}

// A task that was woken a moment before the second would otherwise look twice.
void test_a_task_that_is_early_skips_to_the_next_second() {
    TEST_ASSERT_EQUAL_UINT32(1000, dozePolicy::waitMs(7000));
    TEST_ASSERT_EQUAL_UINT32(990, dozePolicy::waitMs(7010));
    TEST_ASSERT_EQUAL_UINT32(1001, dozePolicy::waitMs(6999));
    TEST_ASSERT_EQUAL_UINT32(200, dozePolicy::waitMs(6800));
    TEST_ASSERT_EQUAL_UINT32(1199, dozePolicy::waitMs(6801));
}

constexpr uint32_t kLongestWaitMs =
    dozePolicy::kPassMs + dozePolicy::kShortestWaitMs;

// Several looks may be missed, by a slow task or a busy display, before the
// box counts as one that hangs.
void test_a_few_missed_looks_are_no_hang() {
    TEST_ASSERT_FALSE(dozePolicy::hangs(5000, 5000));
    TEST_ASSERT_FALSE(dozePolicy::hangs(5000, 5000 + 10 * kLongestWaitMs));
    TEST_ASSERT_TRUE(dozePolicy::hangs(5000, 35000));
}

void test_a_hang_is_seen_across_the_wrap_of_the_uptime() {
    TEST_ASSERT_FALSE(dozePolicy::hangs(UINT32_MAX - 999, 1000));
    TEST_ASSERT_TRUE(dozePolicy::hangs(UINT32_MAX - 999, 29000));
}

// A restart by another task keeps the clock for certain, the watchdog's may
// not: each task gets several looks before the watchdog's turn.
void test_the_other_tasks_come_before_the_watchdog() {
    TEST_ASSERT_GREATER_THAN_UINT32(
        dozePolicy::kHangsAfterMs + 5 * kLongestWaitMs,
        dozePolicy::kWatchdogAfterMs);
    // The SDK gives a restart one second to get going.
    TEST_ASSERT_GREATER_THAN_UINT32(1000, dozePolicy::kWatchdogAgainAfterMs);
}

void test_a_low_battery_ends_it() {
    TEST_ASSERT_FALSE(dozePolicy::batteryLow(4.15f));
    TEST_ASSERT_FALSE(dozePolicy::batteryLow(3.50f));
    TEST_ASSERT_TRUE(dozePolicy::batteryLow(3.49f));
    TEST_ASSERT_TRUE(dozePolicy::batteryLow(2.9f));
    // A sensor that did not answer says nothing about the battery.
    TEST_ASSERT_FALSE(dozePolicy::batteryLow(0.0f));
    TEST_ASSERT_FALSE(dozePolicy::batteryLow(-0.01f));
}

void test_it_advertises_about_once_a_second() {
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1022.5f,
                             dozePolicy::kAdvertisingUnits * 0.625f);
}

namespace {

float milliseconds(uint16_t interval) { return interval * 1.25f; }

float heardEveryMs(const dozePolicy::Connection& wanted) {
    return milliseconds(wanted.longestInterval) * (wanted.missedCalls + 1);
}

}  // namespace

void test_a_dozing_box_listens_to_an_app_about_once_a_second() {
    const dozePolicy::Connection& wanted = dozePolicy::kDozingConnection;
    TEST_ASSERT_LESS_OR_EQUAL_FLOAT(dozePolicy::kPassMs, heardEveryMs(wanted));
    TEST_ASSERT_GREATER_THAN_FLOAT(0.9f * dozePolicy::kPassMs,
                                   heardEveryMs(wanted));
    TEST_ASSERT_EQUAL_UINT16(0, dozePolicy::kAwakeConnection.missedCalls);
}

// Phones refuse anything else. Apple's accessory guidelines are the strictest.
void test_phones_accept_what_an_app_is_asked_for() {
    for (const auto& wanted :
         {dozePolicy::kDozingConnection, dozePolicy::kAwakeConnection}) {
        TEST_ASSERT_GREATER_OR_EQUAL_FLOAT(
            15.0f, milliseconds(wanted.shortestInterval));
        TEST_ASSERT_EQUAL_UINT16(0, wanted.shortestInterval % 12);  // 15 ms
        TEST_ASSERT_GREATER_OR_EQUAL_FLOAT(
            15.0f, milliseconds(wanted.longestInterval) -
                       milliseconds(wanted.shortestInterval));
        TEST_ASSERT_LESS_OR_EQUAL_UINT16(30, wanted.missedCalls);
        TEST_ASSERT_LESS_OR_EQUAL_FLOAT(2000.0f, heardEveryMs(wanted));
        TEST_ASSERT_EQUAL_UINT16(600, wanted.timeout);  // 6 s
        TEST_ASSERT_GREATER_THAN_FLOAT(3 * heardEveryMs(wanted),
                                       wanted.timeout * 10.0f);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_dark_box_that_nobody_uses_may_doze);
    RUN_TEST(test_anything_that_goes_on_keeps_it_awake);
    RUN_TEST(test_it_stays_awake_for_a_while_after_it_was_busy);
    RUN_TEST(test_the_clock_of_the_loops_may_start_again);
    RUN_TEST(test_every_look_falls_on_a_whole_second);
    RUN_TEST(test_a_task_that_is_early_skips_to_the_next_second);
    RUN_TEST(test_a_few_missed_looks_are_no_hang);
    RUN_TEST(test_a_hang_is_seen_across_the_wrap_of_the_uptime);
    RUN_TEST(test_the_other_tasks_come_before_the_watchdog);
    RUN_TEST(test_a_low_battery_ends_it);
    RUN_TEST(test_it_advertises_about_once_a_second);
    RUN_TEST(test_a_dozing_box_listens_to_an_app_about_once_a_second);
    RUN_TEST(test_phones_accept_what_an_app_is_asked_for);
    return UNITY_END();
}
