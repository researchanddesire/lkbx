// The handover of a boot step's task to the delay task (utils/bootStep.h).
// Runs on the host.

#include <unity.h>

#include "../../src/utils/bootStep.h"

using bootStep::Handover;
using bootStep::Step;

void setUp() {}
void tearDown() {}

void test_nothing_waits_at_first() {
    Handover handover;
    TEST_ASSERT_FALSE(handover.isWaiting());
    TEST_ASSERT_TRUE(handover.take(1000) == Step::NONE);
}

void test_a_step_is_not_started_by_the_task_that_asked() {
    // The page asks from the task of the step that is ending. The delay task
    // may look in the same millisecond; that task still holds its stack.
    Handover handover;
    handover.ask(Step::CLOCK_SYNC, 5000);
    TEST_ASSERT_TRUE(handover.isWaiting());
    TEST_ASSERT_TRUE(handover.take(5000) == Step::NONE);
    TEST_ASSERT_TRUE(handover.take(5000 + bootStep::kSettleMs - 1) ==
                     Step::NONE);
    TEST_ASSERT_TRUE(handover.isWaiting());
}

void test_a_step_is_started_once_after_the_moment() {
    Handover handover;
    handover.ask(Step::MQTT_CONNECT, 5000);
    TEST_ASSERT_TRUE(handover.take(5000 + bootStep::kSettleMs) ==
                     Step::MQTT_CONNECT);
    TEST_ASSERT_FALSE(handover.isWaiting());
    TEST_ASSERT_TRUE(handover.take(5200) == Step::NONE);
}

void test_the_delay_tasks_passes_start_every_step_of_a_start() {
    // The delay task looks every 100 ms; each step ends at once (offline) and
    // its Done asks for the next.
    const Step steps[] = {Step::WIFI_CHECK,    Step::WIFI_CONNECT,
                          Step::UPDATE_CHECK,  Step::CLOCK_SYNC,
                          Step::MQTT_CONNECT,  Step::PAIRING_CHECK,
                          Step::SESSION_SYNC};
    Handover handover;
    uint32_t now = 2000;
    for (const Step step : steps) {
        handover.ask(step, now + 7);
        int passes = 0;
        Step started = Step::NONE;
        while (started == Step::NONE && passes < 5) {
            now += 100;
            passes++;
            started = handover.take(now);
        }
        TEST_ASSERT_TRUE(started == step);
        TEST_ASSERT_EQUAL(1, passes);
    }
}

void test_a_newer_step_replaces_one_that_still_waits() {
    // Back on an error page leads to the Wi-Fi check again before the step of
    // the page that was left has been started.
    Handover handover;
    handover.ask(Step::WIFI_CONNECT, 5000);
    handover.ask(Step::WIFI_CHECK, 5020);
    // The newer step waits its own moment.
    TEST_ASSERT_TRUE(handover.take(5040) == Step::NONE);
    TEST_ASSERT_TRUE(handover.take(5050) == Step::WIFI_CHECK);
    TEST_ASSERT_TRUE(handover.take(5200) == Step::NONE);
}

void test_the_clock_wrapping_does_not_hold_a_step_back() {
    // Three bytes of milliseconds wrap every 4.6 hours.
    Handover handover;
    const uint32_t beforeWrap = 0x00FFFFF0u;
    handover.ask(Step::SESSION_SYNC, beforeWrap);
    TEST_ASSERT_TRUE(handover.take(beforeWrap + 10) == Step::NONE);
    TEST_ASSERT_TRUE(handover.take(beforeWrap + 40) == Step::SESSION_SYNC);

    // And millis() itself wrapping after 49 days.
    handover.ask(Step::CLOCK_SYNC, 0xFFFFFFF0u);
    TEST_ASSERT_TRUE(handover.take(0xFFFFFFF0u + 40) == Step::CLOCK_SYNC);
}

void test_the_install_task_waits_for_the_check_tasks_stack() {
    // The Updating page's check asks for the install as its own task ends
    // (LKBX::runUpdateCheck). The delay task starts it on its next pass, not
    // in the millisecond it was asked for.
    Handover handover;
    handover.ask(Step::UPDATE_INSTALL, 90000);
    TEST_ASSERT_TRUE(handover.take(90000) == Step::NONE);
    TEST_ASSERT_TRUE(handover.take(90100) == Step::UPDATE_INSTALL);
    TEST_ASSERT_TRUE(handover.take(90200) == Step::NONE);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_waits_at_first);
    RUN_TEST(test_a_step_is_not_started_by_the_task_that_asked);
    RUN_TEST(test_a_step_is_started_once_after_the_moment);
    RUN_TEST(test_the_delay_tasks_passes_start_every_step_of_a_start);
    RUN_TEST(test_a_newer_step_replaces_one_that_still_waits);
    RUN_TEST(test_the_clock_wrapping_does_not_hold_a_step_back);
    RUN_TEST(test_the_install_task_waits_for_the_check_tasks_stack);
    return UNITY_END();
}
