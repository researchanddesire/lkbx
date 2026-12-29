#include <unity.h>

#include <functional>

#include "../../src/utils/motorWatch.h"

void setUp() {}
void tearDown() {}

namespace {
    constexpr float kMoving = 20;
    constexpr float kAtTheStop = 120;

    // A motor and its clock. Beginning a movement powers the motor, as
    // Motor::lock and Motor::unlock do.
    struct Bench {
        int movement = 0;
        int nowMs = 0;
        bool powered = false;
        int switchedOff = 0;
        int switchedOffAtMs = -1;
        int readings = 0;
        float milliamps = kMoving;

        // What else happens while the watch waits, and while it reads the
        // current.
        std::function<void()> duringWait = []() {};
        std::function<void()> duringReading = []() {};

        void begin() {
            movement++;
            powered = true;
        }

        void watch() {
            motorWatch::run([this]() { return movement; },
                            [this]() {
                                nowMs += motorWatch::kStepMs;
                                duringWait();
                            },
                            [this]() {
                                readings++;
                                const float measured = milliamps;
                                duringReading();
                                return measured;
                            },
                            [this]() {
                                powered = false;
                                switchedOff++;
                                switchedOffAtMs = nowMs;
                            });
        }
    };
}  // namespace

// A paddle that meets its stop: the motor is switched off at the limit, once.
void test_a_movement_is_switched_off_at_its_own_limit() {
    Bench bench;
    bench.begin();
    bench.duringWait = [&]() {
        if (bench.nowMs == 300) bench.milliamps = kAtTheStop;
    };
    bench.watch();
    TEST_ASSERT_FALSE(bench.powered);
    TEST_ASSERT_EQUAL(1, bench.switchedOff);
    // 20, 20 and 120 mA average 53 mA.
    TEST_ASSERT_EQUAL(300, bench.switchedOffAtMs);
}

// One reading over the limit is averaged with the two before it.
void test_a_short_peak_does_not_switch_the_motor_off() {
    Bench bench;
    bench.begin();
    bench.duringWait = [&]() {
        bench.milliamps = bench.nowMs == 300 ? 100 : kMoving;
    };
    bench.watch();
    TEST_ASSERT_EQUAL(motorWatch::kPressMs, bench.switchedOffAtMs);
}

// A movement that never meets the limit is switched off after the second.
void test_a_movement_is_switched_off_when_its_time_is_over() {
    Bench bench;
    bench.begin();
    bench.watch();
    TEST_ASSERT_FALSE(bench.powered);
    TEST_ASSERT_EQUAL(1, bench.switchedOff);
    TEST_ASSERT_EQUAL(motorWatch::kPressMs, bench.switchedOffAtMs);
}

// After the limit nothing is read any more, and the watch stays to the end of
// its second: a restart waits for as long as it is there (services/wm.cpp).
void test_the_watch_stays_after_the_limit() {
    Bench bench;
    bench.begin();
    bench.milliamps = kAtTheStop;
    bench.watch();
    TEST_ASSERT_EQUAL(1, bench.switchedOff);
    TEST_ASSERT_EQUAL(2, bench.readings);
    TEST_ASSERT_EQUAL(motorWatch::kPressMs, bench.nowMs);
}

// The fault: the paddle was open already, so the opening movement stood at its
// stop, and Accept closed the lock during the wait before the reading that
// reached the limit. Whichever wait it is, the closing movement keeps its
// power and the older watch is gone at once.
void test_a_movement_that_begins_during_a_wait_keeps_its_power() {
    for (float current : {kMoving, kAtTheStop}) {
        for (int beginsMs = motorWatch::kStepMs;
             beginsMs <= motorWatch::kPressMs;
             beginsMs += motorWatch::kStepMs) {
            Bench bench;
            bench.begin();
            bench.milliamps = current;
            bench.duringWait = [&]() {
                if (bench.nowMs == beginsMs) bench.begin();
            };
            bench.watch();
            TEST_ASSERT_TRUE_MESSAGE(bench.powered,
                                     "the older watch cut the newer movement");
            TEST_ASSERT_EQUAL(beginsMs, bench.nowMs);
        }
    }
}

// Reading the current takes a moment as well.
void test_a_movement_that_begins_during_a_reading_keeps_its_power() {
    Bench bench;
    bench.begin();
    bench.milliamps = kAtTheStop;
    bench.duringReading = [&]() {
        if (bench.readings == 2) bench.begin();
    };
    bench.watch();
    TEST_ASSERT_TRUE(bench.powered);
    TEST_ASSERT_EQUAL(0, bench.switchedOff);
}

// The newer movement has a watch of its own, which still switches it off.
void test_the_newer_movement_is_switched_off_by_its_own_watch() {
    Bench bench;
    bench.begin();
    bench.milliamps = kAtTheStop;
    bench.duringWait = [&]() {
        if (bench.nowMs == 100) bench.begin();
    };
    bench.watch();
    TEST_ASSERT_TRUE(bench.powered);

    bench.duringWait = []() {};
    bench.watch();
    TEST_ASSERT_FALSE(bench.powered);
    TEST_ASSERT_EQUAL(1, bench.switchedOff);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_movement_is_switched_off_at_its_own_limit);
    RUN_TEST(test_a_short_peak_does_not_switch_the_motor_off);
    RUN_TEST(test_a_movement_is_switched_off_when_its_time_is_over);
    RUN_TEST(test_the_watch_stays_after_the_limit);
    RUN_TEST(test_a_movement_that_begins_during_a_wait_keeps_its_power);
    RUN_TEST(test_a_movement_that_begins_during_a_reading_keeps_its_power);
    RUN_TEST(test_the_newer_movement_is_switched_off_by_its_own_watch);
    return UNITY_END();
}
