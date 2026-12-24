#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"
#include "../../src/utils/breakTiming.h"
#include "../../src/utils/heldLock.h"
#include "../../src/utils/timerSleep.h"

// A box that sleeps on a break, wakes and starts up again. The transition rows
// are the exact fragments used by LKBX::InnerStateMachine
// (BootSessionTransitions.inc, BreakEntryTransitions.inc and
// BreakEndTransitions.inc). The guards and actions read NVS and drive the motor
// in production, so here they are stand-ins over a plain context that model
// what those do to the break record: isOnActiveBreak uses the real
// breakRecordStands, acceptBreakEnd and clearActiveBreak close the record, and
// startBreakTimer resumes a standing record from its own start. The break
// task's deadline decision is the real breakExpiryStep; its BREAK_OVER is
// delivered by the test.

using namespace sml;
namespace Str { namespace Protocol { constexpr const char* BREAK = "break"; } }

constexpr uint64_t kBreakStart = 1796272010000ULL;  // 2026-12-03 04:26:50 UTC
constexpr uint64_t kBreakMax = 36600000ULL;         // 10 h 10 min
constexpr uint64_t kDeadline = kBreakStart + kBreakMax;
const Error kBreakOver{.error = ErrorT::BREAK_OVER};

struct Context {
    // NVS as the box left it when it went to sleep on its break.
    bool activeBreak = true;
    bool locked = true;
    bool lockHeld = false;  // the break opened the paddle, which clears it
    bool timed = true;
    bool offered = false;
    bool emergency = false;
    bool endRequested = false;
    bool breakEndAccepted = false;
    uint64_t breakStart = kBreakStart;
    uint64_t now = kBreakStart;
    // What the box did.
    int opens = 0;
    int closes = 0;
    int breakTimers = 0;
    int breakReports = 0;
    int breaksLogged = 0;
};

struct Noop {};
struct Fixture {
    auto operator()() const {
        auto isOnActiveBreak = [](Context& c) {
            return breakRecordStands(c.activeBreak, c.locked, c.lockHeld);
        };
        auto isLockOffered = [](Context& c) { return c.offered; };
        auto isEmergencyBlocked = [](Context& c) { return c.emergency; };
        auto isLockedTimer = [](Context& c) { return c.locked && c.timed; };
        auto isLocked = [](Context& c) { return c.locked; };
        auto always = [] { return true; };
        auto isBreakEndRequested = [](Context& c) { return c.endRequested; };
        auto isError = [](ErrorT expected) {
            return [expected](const auto& e) { return e.error == expected; };
        };
        // Actions.h: the record is closed before the paddle moves.
        auto acceptBreakEnd = [](Context& c) {
            c.breakEndAccepted = true;
            c.activeBreak = false;
            c.breakStart = 0;
            return true;
        };
        auto clearActiveBreak = [](Context& c) {
            c.activeBreak = false;
            c.breakStart = 0;
        };
        auto stopLoadingAnimation = [](Context&) {};
        auto lockAction = [](Context& c) { ++c.closes; };
        auto lockTimerAction = [](Context& c) { ++c.closes; };
        auto movePaddleToLock = [](Context& c) { ++c.closes; };
        auto movePaddleToUnlock = [](Context& c) { ++c.opens; };
        auto clearLocalPlay = [](Context&) {};
        auto unlockAction = [](Context& c) { ++c.opens; };
        // LKBX::startBreakTimer: a standing record is resumed from its own
        // start; only a new break is stamped now.
        auto startBreakTimer = [](Context& c) {
            ++c.breakTimers;
            if (!c.activeBreak) {
                c.activeBreak = true;
                c.breakStart = c.now;
            }
        };
        // services/eventLog: the break entry writes the event log.
        auto logBreakStarted = [](Context& c) { ++c.breaksLogged; };
        auto clearLockedReport = [](Context&) {};
        auto sendMessage = [](const char*) {
            return [](Context& c) { ++c.breakReports; };
        };
        return make_transition_table(
            *"fixture"_s + event<Noop> = "fixture"_s,
#include "../../src/state/BootSessionTransitions.inc"
#include "../../src/state/BreakEntryTransitions.inc"
#include "../../src/state/BreakEndTransitions.inc"
            "fixture"_s + event<Done> = "fixture"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

void setUp() {}
void tearDown() {}

// The box starts up on its boot sync page, as it does after a wake.
static void bootInto(Machine& machine) {
    machine.set_current_states("init.preflight.syncLockState"_s);
}

static void assertResumedBreakEndsOnPress(Context& c, Machine& machine) {
    TEST_ASSERT_TRUE(machine.is("locked.break"_s));
    // Resumed, not restarted: the deadline is still the original one.
    TEST_ASSERT_EQUAL_UINT64(kBreakStart, c.breakStart);
    TEST_ASSERT_EQUAL_INT(1, c.breakTimers);
    TEST_ASSERT_EQUAL_INT(0, c.closes);

    TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(1, c.closes);
    TEST_ASSERT_TRUE(c.breakEndAccepted);
    TEST_ASSERT_FALSE(c.activeBreak);
}

void test_wake_with_dashboard_break_accepts_end_break() {
    Context c;
    Machine machine{c};
    bootInto(machine);
    TEST_ASSERT_TRUE(machine.process_event(Break{}));
    assertResumedBreakEndsOnPress(c, machine);
}

void test_wake_with_dashboard_lock_resumes_own_break_and_accepts_end_break() {
    Context c;
    Machine machine{c};
    bootInto(machine);
    TEST_ASSERT_TRUE(machine.process_event(LockTimer{}));
    assertResumedBreakEndsOnPress(c, machine);

    Context permanent;
    permanent.timed = false;
    Machine second{permanent};
    bootInto(second);
    TEST_ASSERT_TRUE(second.process_event(Lock{}));
    assertResumedBreakEndsOnPress(permanent, second);
}

void test_offline_wake_resumes_break_and_accepts_end_break() {
    Context c;
    Machine machine{c};
    bootInto(machine);
    // Offline, unpaired or a failed pull: the boot sync reports Done.
    TEST_ASSERT_TRUE(machine.process_event(Done{}));
    assertResumedBreakEndsOnPress(c, machine);
}

// Lock safety: a break record left beside a held lock is never resumed, so
// a wake never opens a confirmed lock for it.
void test_wake_never_resumes_a_record_beside_a_held_lock() {
    Context c;
    c.lockHeld = true;
    Machine machine{c};
    bootInto(machine);
    TEST_ASSERT_TRUE(machine.process_event(LockTimer{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(0, c.opens);

    Context offline;
    offline.lockHeld = true;
    Machine second{offline};
    bootInto(second);
    TEST_ASSERT_TRUE(second.process_event(Done{}));
    TEST_ASSERT_TRUE(second.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(0, offline.opens);
}

// A Done says nothing about the page it was meant for, and one can arrive on
// the break page: the page before was left before its delay had run out, or a
// boot step's task ends after the dashboard's break has opened the box. The
// break goes on. So it does for the errors of other pages.
void test_what_other_pages_send_does_not_end_the_break() {
    Context c;
    Machine machine{c};
    bootInto(machine);
    TEST_ASSERT_TRUE(machine.process_event(Break{}));
    TEST_ASSERT_TRUE(machine.is("locked.break"_s));

    TEST_ASSERT_FALSE(machine.process_event(Done{}));
    for (int code = 0; code < static_cast<int>(ErrorT::BREAK_OVER); ++code) {
        TEST_ASSERT_FALSE(machine.process_event(
            Error{.error = static_cast<ErrorT>(code)}));
    }
    TEST_ASSERT_TRUE(machine.is("locked.break"_s));
    TEST_ASSERT_TRUE(c.activeBreak);
    TEST_ASSERT_EQUAL_INT(0, c.closes);
    TEST_ASSERT_EQUAL_INT(1, c.breakReports);

    // The wearer still ends it.
    assertResumedBreakEndsOnPress(c, machine);
}

// The break task's tick once the deadline has passed: the missed break is
// reported once, and the end of the break locks the box again.
void test_expired_break_is_reported_missed_and_relocks() {
    Context c;
    Machine machine{c};
    bootInto(machine);
    machine.process_event(Break{});

    const int64_t late = breakTimeRemaining(c.breakStart, kBreakMax, kDeadline + 1000);
    const BreakExpiry first = breakExpiryStep(late, false, c.endRequested);
    TEST_ASSERT_TRUE(first.reportMissed);
    TEST_ASSERT_TRUE(first.endBreak);
    TEST_ASSERT_FALSE(breakExpiryStep(late, true, c.endRequested).reportMissed);

    TEST_ASSERT_TRUE(machine.process_event(kBreakOver));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(1, c.closes);
    TEST_ASSERT_FALSE(c.activeBreak);
}

// A dashboard request to end the break waits for the wearer past the
// deadline; the missed report still goes, and End Break still works.
void test_expired_break_with_end_request_reports_missed_and_waits_for_wearer() {
    Context c;
    c.endRequested = true;
    Machine machine{c};
    bootInto(machine);
    machine.process_event(Break{});

    const BreakExpiry step = breakExpiryStep(-1, false, c.endRequested);
    TEST_ASSERT_TRUE(step.reportMissed);
    TEST_ASSERT_FALSE(step.endBreak);
    TEST_ASSERT_FALSE(machine.process_event(kBreakOver));
    TEST_ASSERT_TRUE(machine.is("locked.break"_s));

    TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
}

// The reported case end to end: a box that goes to sleep on battery early in
// a 10 h 10 min break wakes itself before the deadline, is back on its break
// page with time to spare, and a press there ends the break.
void test_box_asleep_on_a_break_wakes_in_time_for_end_break() {
    Context c;
    StoredSleepDeadlines stored;
    stored.locked = true;
    stored.lockTimer = true;
    stored.lockEnd = kDeadline + 7ULL * 24 * 3600 * 1000;  // a long lock
    stored.activeBreak = true;
    stored.breakStart = kBreakStart;
    stored.breakMax = kBreakMax;

    const uint64_t sleptAt = kBreakStart + 10ULL * 60 * 1000;
    const uint64_t delay = storedSleepDelayMs(stored, sleptAt, 120000);
    TEST_ASSERT_TRUE(delay > 1);
    const uint64_t wokeAt = sleptAt + delay;
    TEST_ASSERT_EQUAL_UINT64(kDeadline - kBreakWakeMarginMs, wokeAt);

    // From then on the box does not deep-sleep again before the deadline.
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(stored, wokeAt, 120000));
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(stored, kDeadline - 1, 120000));

    // It starts up, resumes the break, and the wearer ends it before the end.
    c.now = wokeAt + 2ULL * 60 * 1000;  // a slow start-up
    Machine machine{c};
    bootInto(machine);
    machine.process_event(Break{});
    TEST_ASSERT_TRUE(breakTimeRemaining(c.breakStart, kBreakMax, c.now) > 0);
    assertResumedBreakEndsOnPress(c, machine);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_wake_with_dashboard_break_accepts_end_break);
    RUN_TEST(test_wake_with_dashboard_lock_resumes_own_break_and_accepts_end_break);
    RUN_TEST(test_offline_wake_resumes_break_and_accepts_end_break);
    RUN_TEST(test_wake_never_resumes_a_record_beside_a_held_lock);
    RUN_TEST(test_what_other_pages_send_does_not_end_the_break);
    RUN_TEST(test_expired_break_is_reported_missed_and_relocks);
    RUN_TEST(test_expired_break_with_end_request_reports_missed_and_waits_for_wearer);
    RUN_TEST(test_box_asleep_on_a_break_wakes_in_time_for_end_break);
    return UNITY_END();
}
