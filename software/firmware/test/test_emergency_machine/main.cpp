#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"
#include "../../src/utils/emergencyLockout.h"

using namespace sml;

// Hardware boundaries only are stubbed. The transition rows below are the
// exact fragment used by LKBX::InnerStateMachine, not a copy of its behavior.
struct Context {
    bool running = true;
    // The stored session is an offer that waits for the wearer's answer.
    bool offered = true;
    int clears = 0;
    int motors = 0;
    int unlocks = 0;
    int locks = 0;
    int timers = 0;
};
struct Noop {};
struct Fixture {
    auto operator()() const {
        auto isEmergencyLockoutRunning = [](Context& c) { return c.running; };
        auto isLockOffered = [](Context& c) { return c.offered; };
        auto clearActiveBreak = [](Context&) {};
        auto movePaddleToUnlock = [](Context& c) { ++c.motors; };
        auto clearEBlock = [](Context& c) { ++c.clears; };
        auto clearLocalPlay = [](Context&) {};
        auto unlockAction = [](Context& c) { ++c.unlocks; };
        auto lockAction = [](Context& c) { ++c.locks; };
        auto lockTimerAction = [](Context& c) { ++c.timers; };
        return make_transition_table(
            *"fixture"_s + event<Noop> = "fixture"_s,
#include "../../src/state/EmergencyTransitions.inc"
            "fixture"_s + event<Done> = "fixture"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

void setUp() {}
void tearDown() {}

namespace {
constexpr uint64_t kEnd = 1'800'000'000'000ULL;
}

void test_a_lockout_runs_until_its_stored_end() {
    TEST_ASSERT_TRUE(emergencyLockoutRunning(true, kEnd, kEnd - 1));
    TEST_ASSERT_FALSE(emergencyLockoutRunning(true, kEnd, kEnd));
    TEST_ASSERT_FALSE(emergencyLockoutRunning(true, kEnd, kEnd + 1));
}

void test_no_flag_or_no_end_is_not_a_running_lockout() {
    TEST_ASSERT_FALSE(emergencyLockoutRunning(false, kEnd, kEnd - 1));
    TEST_ASSERT_FALSE(emergencyLockoutRunning(true, 0, 0));
    TEST_ASSERT_FALSE(emergencyLockoutRunning(true, 0, kEnd));
}

// rad-app#2214 prod check, 2026-10-27: E-LOCK-20 vanished the moment an
// unlock reached the box during the lockout.
void test_a_running_lockout_ignores_unlock_and_locks() {
    for (auto page : {0, 1}) {
        Context c;
        Machine machine{c};
        if (page == 0) machine.set_current_states("emergency.blocked"_s);
        else machine.set_current_states("emergency.wifi"_s);
        TEST_ASSERT_FALSE(machine.process_event(Unlock{}));
        TEST_ASSERT_FALSE(machine.process_event(Lock{}));
        TEST_ASSERT_FALSE(machine.process_event(LockTimer{}));
        TEST_ASSERT_TRUE(page == 0 ? machine.is("emergency.blocked"_s)
                                   : machine.is("emergency.wifi"_s));
        TEST_ASSERT_EQUAL_INT(0, c.clears);
        TEST_ASSERT_EQUAL_INT(0, c.unlocks + c.locks + c.timers + c.motors);
    }
}

// Accepting a new lock on the box still ends a running lockout.
void test_a_running_lockout_still_takes_an_offer_to_the_accept_page() {
    for (auto page : {0, 1}) {
        Context c;
        Machine machine{c};
        if (page == 0) machine.set_current_states("emergency.blocked"_s);
        else machine.set_current_states("emergency.wifi"_s);
        // An offer that has been answered opens nothing (rad-app#3630).
        c.offered = false;
        TEST_ASSERT_FALSE(machine.process_event(LockOffered{}));
        TEST_ASSERT_EQUAL_INT(0, c.motors);
        c.offered = true;
        machine.process_event(LockOffered{});
        TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
        TEST_ASSERT_EQUAL_INT(1, c.motors);
        TEST_ASSERT_EQUAL_INT(0, c.clears);
    }
}

// The countdown's unlock at the stored end, and a dashboard clear that
// lifted the lockout, find it no longer running.
void test_a_lockout_that_has_ended_releases_on_unlock() {
    for (auto page : {0, 1}) {
        Context c;
        c.running = false;
        Machine machine{c};
        if (page == 0) machine.set_current_states("emergency.blocked"_s);
        else machine.set_current_states("emergency.wifi"_s);
        TEST_ASSERT_TRUE(machine.process_event(Unlock{}));
        TEST_ASSERT_TRUE(machine.is("home"_s));
        TEST_ASSERT_EQUAL_INT(1, c.clears);
        TEST_ASSERT_EQUAL_INT(1, c.unlocks);
    }
}

void test_a_lockout_that_has_ended_takes_locks() {
    {
        Context c;
        c.running = false;
        Machine machine{c};
        machine.set_current_states("emergency.blocked"_s);
        machine.process_event(Lock{});
        TEST_ASSERT_TRUE(machine.is("locking"_s));
        TEST_ASSERT_EQUAL_INT(1, c.clears);
        TEST_ASSERT_EQUAL_INT(1, c.locks);
    }
    {
        Context c;
        c.running = false;
        Machine machine{c};
        machine.set_current_states("emergency.wifi"_s);
        machine.process_event(LockTimer{});
        TEST_ASSERT_TRUE(machine.is("locking"_s));
        TEST_ASSERT_EQUAL_INT(1, c.clears);
        TEST_ASSERT_EQUAL_INT(1, c.timers);
    }
}

int runUnityTests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_a_lockout_runs_until_its_stored_end);
    RUN_TEST(test_no_flag_or_no_end_is_not_a_running_lockout);
    RUN_TEST(test_a_running_lockout_ignores_unlock_and_locks);
    RUN_TEST(test_a_running_lockout_still_takes_an_offer_to_the_accept_page);
    RUN_TEST(test_a_lockout_that_has_ended_releases_on_unlock);
    RUN_TEST(test_a_lockout_that_has_ended_takes_locks);
    return UNITY_END();
}

int main(void) { return runUnityTests(); }
