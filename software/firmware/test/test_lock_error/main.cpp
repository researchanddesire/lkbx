#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"
#include "../../src/utils/heldLock.h"

using namespace sml;

// The pages after a lock that failed: E-LOCK-1 (the paddle did not close) and
// E-LOCK-3 (no backplate). The rows below are the exact fragment
// LKBX::InnerStateMachine includes, with the hardware replaced by counters.
// Each test plays the button or the dashboard's clear on the page and follows
// the box to where it leads (rad-app#3635).

namespace {

struct Box {
    bool locked = true;     // the stored lock (lockbox/isLocked)
    bool timer = true;      // lockbox/isLockTimer
    bool readable = true;   // whether the settings could be read
    bool local = false;     // lockbox/isLocalPlay
    bool paddleClosed = false;
    bool backplate = true;
    int opens = 0;   // the paddle was told to open, the stored lock kept
    int unlocks = 0;  // the paddle was told to open and the stored lock ended
    int locks = 0;
    int timerLocks = 0;
    int unlockedReports = 0;
    int lockedReports = 0;
    int calibrationsCleared = 0;
    int lockPages = 0;
    int backplatePages = 0;

    // clearState: a clear from the dashboard ends the stored lock before the
    // Unlock event is sent.
    void dashboardEndsTheSession() { locked = false; }
};

struct Fixture {
    auto operator()() const {
        auto isError = [](ErrorT expected) {
            return [expected](const auto& e) { return e.error == expected; };
        };
        // Guard.h: isLocked and isLockedTimer read "no lock" when the
        // settings cannot be read; isStoredLockEnded says so only when they
        // could.
        auto isLocked = [](Box& b) { return b.readable && b.locked; };
        auto isLockedTimer = [](Box& b) {
            return b.readable && b.locked && b.timer;
        };
        auto isStoredLockEnded = [](Box& b) {
            return b.readable && !b.locked;
        };
        auto movePaddleToUnlock = [](Box& b) {
            ++b.opens;
            b.paddleClosed = false;
        };
        auto unlockAction = [](Box& b) {
            ++b.unlocks;
            b.locked = false;
            b.paddleClosed = false;
        };
        auto lockAction = [](Box& b) { ++b.locks; };
        auto lockTimerAction = [](Box& b) { ++b.timerLocks; };
        auto clearLocalPlay = [](Box& b) { b.local = false; };
        auto clearCalibration = [](Box& b) { ++b.calibrationsCleared; };
        auto drawErrorLockQR = [](Box& b) { ++b.lockPages; };
        auto drawErrorNoBackplateQR = [](Box& b) { ++b.backplatePages; };
        auto reportUnlocked = [](Box& b) { ++b.unlockedReports; };
        auto reportLocked = [](Box& b) { ++b.lockedReports; };
        return make_transition_table(
            *"fixture"_s + done = "fixture"_s,
#include "../../src/state/LockErrorTransitions.inc"
            "locking"_s + done = "locking.preflight"_s,
            "locking.preflight"_s + done[isLockedTimer] / reportLocked = "locked.timer"_s,
            "locking.preflight"_s + done[isLocked] / reportLocked = "locked"_s,
            "locking.preflight"_s + done / reportUnlocked = "home"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

const Error kCannotLock{.error = ErrorT::CANNOT_LOCK};
const Error kNoBackplate{.error = ErrorT::NO_BACKPLATE};

// The check after the motor movement, decided as the firmware decides it.
void check(Machine& machine, const Box& box) {
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_TRUE(machine.process_event(Done{}));
    switch (decidePreflight(box.locked, box.paddleClosed, box.backplate,
                            /*lockHeld=*/false)) {
        case Preflight::LOCK_CONFIRMED:
        case Preflight::PADDLE_OPEN:
            TEST_ASSERT_TRUE(machine.process_event(Done{}));
            break;
        case Preflight::CANNOT_LOCK:
            TEST_ASSERT_TRUE(machine.process_event(kCannotLock));
            break;
        case Preflight::NO_BACKPLATE:
            TEST_ASSERT_TRUE(machine.process_event(kNoBackplate));
            break;
        default:
            TEST_FAIL_MESSAGE("not a check of these pages");
    }
}

// A dashboard session whose lock failed: the page is up, the paddle was told
// to open, and the lock is still stored.
void failLock(Machine& machine, Box& box, bool backplate = true) {
    box.backplate = backplate;
    box.paddleClosed = !backplate;
    machine.set_current_states("locking"_s);
    check(machine, box);
    if (backplate) {
        TEST_ASSERT_TRUE(machine.is("locking.errorLock"_s));
        TEST_ASSERT_EQUAL_INT(1, box.lockPages);
    } else {
        TEST_ASSERT_TRUE(machine.is("locking.errorBackplate"_s));
        TEST_ASSERT_EQUAL_INT(1, box.backplatePages);
    }
    TEST_ASSERT_TRUE(box.locked);
    TEST_ASSERT_FALSE(box.paddleClosed);
}

void assertHomeAndOpen(Machine& machine, const Box& box) {
    TEST_ASSERT_TRUE(machine.is("home"_s));
    TEST_ASSERT_FALSE(box.locked);
    TEST_ASSERT_FALSE(box.paddleClosed);
    TEST_ASSERT_EQUAL_INT(1, box.unlocks);
    TEST_ASSERT_EQUAL_INT(1, box.unlockedReports);
    TEST_ASSERT_EQUAL_INT(0, box.lockedReports);
    TEST_ASSERT_EQUAL_INT(0, box.locks + box.timerLocks);
}

}  // namespace

void setUp() {}
void tearDown() {}

// Test Rig, R8, 2026-12-23: the page stayed after the dashboard had ended the
// session.
void test_a_clear_on_the_lock_error_page_leads_home() {
    Box box;
    Machine machine{box};
    failLock(machine, box);

    box.dashboardEndsTheSession();
    TEST_ASSERT_TRUE(machine.process_event(Unlock{}));
    check(machine, box);
    assertHomeAndOpen(machine, box);
}

void test_a_clear_on_the_backplate_page_leads_home() {
    Box box;
    Machine machine{box};
    failLock(machine, box, /*backplate=*/false);

    box.dashboardEndsTheSession();
    TEST_ASSERT_TRUE(machine.process_event(Unlock{}));
    check(machine, box);
    assertHomeAndOpen(machine, box);
}

// ... and Retry did nothing. The event that ends the page can be missing: the
// box may have been away from the dashboard when it came.
void test_retry_without_a_running_lock_leads_home() {
    for (const bool timer : {true, false}) {
        Box box;
        box.timer = timer;
        Machine machine{box};
        failLock(machine, box);

        box.dashboardEndsTheSession();
        TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
        check(machine, box);
        assertHomeAndOpen(machine, box);
    }
}

void test_retry_with_a_running_lock_still_locks() {
    for (const bool timer : {true, false}) {
        Box box;
        box.timer = timer;
        Machine machine{box};
        failLock(machine, box);

        TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
        TEST_ASSERT_EQUAL_INT(timer ? 1 : 0, box.timerLocks);
        TEST_ASSERT_EQUAL_INT(timer ? 0 : 1, box.locks);
        box.paddleClosed = true;
        check(machine, box);
        if (timer) {
            TEST_ASSERT_TRUE(machine.is("locked.timer"_s));
        } else {
            TEST_ASSERT_TRUE(machine.is("locked"_s));
        }
        TEST_ASSERT_TRUE(box.locked);
        TEST_ASSERT_EQUAL_INT(0, box.unlocks);
        TEST_ASSERT_EQUAL_INT(1, box.lockedReports);
        TEST_ASSERT_EQUAL_INT(0, box.unlockedReports);
    }
}

// The paddle fails again: the same page, as often as the wearer tries, and
// the lock stays stored.
void test_retry_that_fails_again_shows_the_page_again() {
    Box box;
    Machine machine{box};
    failLock(machine, box);
    for (int attempt = 1; attempt <= 3; ++attempt) {
        TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
        check(machine, box);
        TEST_ASSERT_TRUE(machine.is("locking.errorLock"_s));
        TEST_ASSERT_EQUAL_INT(attempt, box.timerLocks);
        TEST_ASSERT_EQUAL_INT(1 + attempt, box.opens);
        TEST_ASSERT_EQUAL_INT(1 + attempt, box.lockPages);
    }
    TEST_ASSERT_TRUE(box.locked);
    TEST_ASSERT_EQUAL_INT(0, box.unlocks);
}

// A read that fails must not end a lock, and must not leave a dead button
// either: the box restarts and restores what is stored.
void test_retry_restarts_when_the_stored_lock_cannot_be_read() {
    for (const bool locked : {true, false}) {
        Box box;
        Machine machine{box};
        failLock(machine, box);
        box.locked = locked;
        box.readable = false;
        TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
        TEST_ASSERT_TRUE(machine.is("restart"_s));
        TEST_ASSERT_EQUAL_INT(0, box.unlocks);
        TEST_ASSERT_EQUAL_INT(0, box.locks + box.timerLocks);
        TEST_ASSERT_EQUAL(locked, box.locked);
    }
}

void test_the_other_buttons_and_updates_work_as_before() {
    Box box;
    Machine machine{box};
    failLock(machine, box);
    TEST_ASSERT_TRUE(machine.process_event(BackPress{}));
    TEST_ASSERT_TRUE(machine.is("calibrate"_s));
    TEST_ASSERT_EQUAL_INT(1, box.calibrationsCleared);
    machine.set_current_states("locking.errorLock"_s);
    TEST_ASSERT_TRUE(machine.process_event(ForceUpdate{}));
    TEST_ASSERT_TRUE(machine.is("update"_s));

    Box other;
    Machine second{other};
    failLock(second, other, /*backplate=*/false);
    TEST_ASSERT_TRUE(second.process_event(ButtonPress{}));
    TEST_ASSERT_TRUE(second.is("restart"_s));
    TEST_ASSERT_TRUE(other.locked);
    second.set_current_states("locking.errorBackplate"_s);
    TEST_ASSERT_TRUE(second.process_event(BackPress{}));
    TEST_ASSERT_TRUE(second.is("calibrate"_s));
    second.set_current_states("locking.errorBackplate"_s);
    TEST_ASSERT_TRUE(second.process_event(ForceUpdate{}));
    TEST_ASSERT_TRUE(second.is("update"_s));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_clear_on_the_lock_error_page_leads_home);
    RUN_TEST(test_a_clear_on_the_backplate_page_leads_home);
    RUN_TEST(test_retry_without_a_running_lock_leads_home);
    RUN_TEST(test_retry_with_a_running_lock_still_locks);
    RUN_TEST(test_retry_that_fails_again_shows_the_page_again);
    RUN_TEST(test_retry_restarts_when_the_stored_lock_cannot_be_read);
    RUN_TEST(test_the_other_buttons_and_updates_work_as_before);
    return UNITY_END();
}
