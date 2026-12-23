#include "unity.h"
#include "../../src/utils/timerSleep.h"

void setUp() {}
void tearDown() {}

void test_only_inactive_timer_sleeps_indefinitely() {
    TEST_ASSERT_EQUAL_UINT64(0, timerSleepDelayMs(false, 0, 1000, 120000));
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, 0, 1000, 120000));
}

void test_near_and_expired_deadlines_stay_awake() {
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, 999, 1000, 120000));
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, 1000, 1000, 120000));
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, 121000, 1000, 120000));
}

void test_long_timer_wakes_before_deadline_without_32_bit_overflow() {
    const uint64_t now = 1789180000000ULL;
    TEST_ASSERT_EQUAL_UINT64(60000, timerSleepDelayMs(true, now + 180000, now, 120000));
    TEST_ASSERT_EQUAL_UINT64(2591880000ULL,
        timerSleepDelayMs(true, now + 2592000000ULL, now, 120000));
}

// A hidden timer must not light the box up before its deadline: it sleeps
// until the deadline itself, and the Sleep item never keeps it awake early.
void test_hidden_timer_wakes_at_the_deadline_not_before() {
    const uint64_t now = 1789180000000ULL;
    TEST_ASSERT_EQUAL_UINT64(120000, timerWakeMarginMs(true, 120000));
    TEST_ASSERT_EQUAL_UINT64(0, timerWakeMarginMs(false, 120000));

    const uint64_t hidden = timerWakeMarginMs(false, 120000);
    // Three minutes, ninety seconds and five seconds before the end all sleep
    // until the end: nothing distinguishes the last minutes.
    TEST_ASSERT_EQUAL_UINT64(180000, timerSleepDelayMs(true, now + 180000, now, hidden));
    TEST_ASSERT_EQUAL_UINT64(90000, timerSleepDelayMs(true, now + 90000, now, hidden));
    TEST_ASSERT_EQUAL_UINT64(5000, timerSleepDelayMs(true, now + 5000, now, hidden));
    // The same moments with a visible countdown stay awake inside the margin.
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, now + 90000, now, 120000));
    // Once the deadline has passed the box stays awake either way.
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, now, now, hidden));
    TEST_ASSERT_EQUAL_UINT64(1, timerSleepDelayMs(true, now - 1000, now, hidden));
}

// --- A break the box is on ---------------------------------------------------

static const uint64_t kNow = 1789180000000ULL;
static const uint64_t kHour = 3600000ULL;

static StoredSleepDeadlines onBreak(uint64_t breakStart, uint64_t breakMax) {
    StoredSleepDeadlines s;
    s.locked = true;
    s.activeBreak = true;
    s.breakStart = breakStart;
    s.breakMax = breakMax;
    return s;
}

void test_break_wakes_the_box_ahead_of_its_deadline() {
    TEST_ASSERT_EQUAL_UINT64(600000, kBreakWakeMarginMs);
    // A permanent lock used to sleep until a press: now the break's end wakes it.
    const StoredSleepDeadlines s = onBreak(kNow - kHour, 10 * kHour);
    TEST_ASSERT_EQUAL_UINT64(9 * kHour - kBreakWakeMarginMs,
                             storedSleepDelayMs(s, kNow, 120000));
}

void test_break_inside_its_wake_margin_or_just_over_keeps_the_box_awake() {
    const StoredSleepDeadlines s = onBreak(kNow - kHour, kHour + kBreakWakeMarginMs);
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(s, kNow, 120000));
    const StoredSleepDeadlines ending = onBreak(kNow - kHour, kHour + 1);
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(ending, kNow, 120000));
    // At and just after the deadline the box stays up: its break page ends the
    // break, or reports it missed, on time.
    const StoredSleepDeadlines due = onBreak(kNow - kHour, kHour);
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(due, kNow, 120000));
    const StoredSleepDeadlines late = onBreak(kNow - kHour, kHour - kBreakWakeMarginMs + 1);
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(late, kNow, 120000));
}

// A break still standing a margin after its deadline (a dashboard end request
// the wearer has not answered, or a break page that never started) must not
// hold the box up until its battery is gone. Nor does a break whose end is
// unknown. Both sleep until a press, as before.
void test_break_long_over_or_without_a_start_sleeps_until_a_press() {
    const StoredSleepDeadlines over = onBreak(kNow - kHour, kHour - kBreakWakeMarginMs);
    TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(over, kNow, 120000));
    const StoredSleepDeadlines unknown = onBreak(0, kHour);
    TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(unknown, kNow, 120000));
    // A lock timer still wakes such a box, as it did before.
    StoredSleepDeadlines timed = over;
    timed.lockTimer = true;
    timed.lockEnd = kNow + kHour;
    TEST_ASSERT_EQUAL_UINT64(kHour - 120000, storedSleepDelayMs(timed, kNow, 120000));
}

void test_sooner_of_lock_timer_and_break_wakes_the_box() {
    StoredSleepDeadlines s = onBreak(kNow, 2 * kHour);
    s.lockTimer = true;
    // Lock ends after the break: the break decides.
    s.lockEnd = kNow + 5 * kHour;
    TEST_ASSERT_EQUAL_UINT64(2 * kHour - kBreakWakeMarginMs,
                             storedSleepDelayMs(s, kNow, 120000));
    // Lock ends first: its own two-minute margin decides, as before.
    s.lockEnd = kNow + kHour;
    TEST_ASSERT_EQUAL_UINT64(kHour - 120000, storedSleepDelayMs(s, kNow, 120000));
    // A hidden lock timer keeps waking at its deadline itself; the break,
    // whose countdown is always on screen, keeps its own margin.
    s.timerDisplayed = false;
    TEST_ASSERT_EQUAL_UINT64(kHour, storedSleepDelayMs(s, kNow, 120000));
    s.lockEnd = kNow + 5 * kHour;
    TEST_ASSERT_EQUAL_UINT64(2 * kHour - kBreakWakeMarginMs,
                             storedSleepDelayMs(s, kNow, 120000));
}

void test_no_break_keeps_the_lock_timer_rules() {
    StoredSleepDeadlines s;
    TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(s, kNow, 120000));
    s.locked = true;
    TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(s, kNow, 120000));
    s.lockTimer = true;
    s.lockEnd = kNow + 180000;
    TEST_ASSERT_EQUAL_UINT64(60000, storedSleepDelayMs(s, kNow, 120000));
    s.lockEnd = 0;
    TEST_ASSERT_EQUAL_UINT64(1, storedSleepDelayMs(s, kNow, 120000));
    // The emergency countdown is always shown, and decides on its own end.
    StoredSleepDeadlines e;
    e.emergency = true;
    e.emergencyEnd = kNow + 180000;
    e.timerDisplayed = false;
    TEST_ASSERT_EQUAL_UINT64(60000, storedSleepDelayMs(e, kNow, 120000));
}

// Guess the timer: a hidden timer the dashboard decides wakes nothing, before
// or after its deadline, so the box neither lights up nor stays up at the
// end. The wearer wakes it to choose Unlock. A break the box is on keeps its
// own wake, and the emergency lockout its own.
void test_hidden_dashboard_timer_wakes_nothing() {
    StoredSleepDeadlines s;
    s.locked = true;
    s.lockTimer = true;
    s.timerDisplayed = false;
    s.asksDashboard = true;
    const uint64_t ends[] = {kNow + 5 * kHour, kNow + 180000, kNow + 1, kNow,
                             kNow - kHour};
    for (uint64_t end : ends) {
        s.lockEnd = end;
        TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(s, kNow, 120000));
    }
    StoredSleepDeadlines b = onBreak(kNow, 2 * kHour);
    b.lockTimer = true;
    b.lockEnd = kNow + kHour;
    b.timerDisplayed = false;
    b.asksDashboard = true;
    TEST_ASSERT_EQUAL_UINT64(2 * kHour - kBreakWakeMarginMs,
                             storedSleepDelayMs(b, kNow, 120000));
    StoredSleepDeadlines e = s;
    e.emergency = true;
    e.emergencyEnd = kNow + 180000;
    TEST_ASSERT_EQUAL_UINT64(60000, storedSleepDelayMs(e, kNow, 120000));
    // A visible timer of the dashboard wakes ahead of its end, as before.
    s.timerDisplayed = true;
    s.lockEnd = kNow + 180000;
    TEST_ASSERT_EQUAL_UINT64(60000, storedSleepDelayMs(s, kNow, 120000));
}

// A break record beside a held lock, or on an unlocked box, is left over
// (utils/heldLock.h) and wakes nothing.
void test_left_over_break_record_wakes_nothing() {
    StoredSleepDeadlines held = onBreak(kNow - kHour, kHour - 1);
    held.lockHeld = true;
    TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(held, kNow, 120000));
    StoredSleepDeadlines unlocked = onBreak(kNow - kHour, kHour - 1);
    unlocked.locked = false;
    TEST_ASSERT_EQUAL_UINT64(0, storedSleepDelayMs(unlocked, kNow, 120000));
}

// The deadline never wraps, and a long or absurd break still wakes the box
// once a day: the delay must fit the microsecond timer wake.
void test_break_sleep_is_capped_at_a_day_and_never_wraps() {
    TEST_ASSERT_EQUAL_UINT64(kBreakSleepCapMs,
        breakSleepDelayMs(true, kNow, UINT64_MAX, kNow, kBreakWakeMarginMs));
    TEST_ASSERT_EQUAL_UINT64(kBreakSleepCapMs,
        breakSleepDelayMs(true, kNow, 3 * 24 * kHour, kNow, kBreakWakeMarginMs));
    TEST_ASSERT_EQUAL_UINT64(24 * kHour - kBreakWakeMarginMs,
        breakSleepDelayMs(true, kNow, 24 * kHour, kNow, kBreakWakeMarginMs));
    TEST_ASSERT_EQUAL_UINT64(0, soonerSleepDelayMs(0, 0));
    TEST_ASSERT_EQUAL_UINT64(5, soonerSleepDelayMs(0, 5));
    TEST_ASSERT_EQUAL_UINT64(5, soonerSleepDelayMs(5, 0));
    TEST_ASSERT_EQUAL_UINT64(1, soonerSleepDelayMs(1, 5));
}

// A box that holds a session of its owner writes down how much time is left.
// It cannot do that in deep sleep, so it never sleeps longer than four hours
// in one go; what it would wake up for anyway stays as it is.
void test_a_sleep_with_a_time_to_keep_comes_in_legs() {
    TEST_ASSERT_EQUAL_UINT64(4 * kHour, kNoteWakeMs);
    const uint64_t delays[] = {1, 60000, kNoteWakeMs};
    for (uint64_t delay : delays) {
        TEST_ASSERT_EQUAL_UINT64(delay, nextSleepLeg(delay, true).wakeAfterMs);
        TEST_ASSERT_FALSE(nextSleepLeg(delay, true).forNote);
    }
    // Longer than that, or until a press.
    const uint64_t longer[] = {kNoteWakeMs + 1, 24 * kHour, 7 * 24 * kHour, 0};
    for (uint64_t delay : longer) {
        TEST_ASSERT_EQUAL_UINT64(kNoteWakeMs,
                                 nextSleepLeg(delay, true).wakeAfterMs);
        TEST_ASSERT_TRUE(nextSleepLeg(delay, true).forNote);
    }
}

void test_any_other_box_sleeps_in_one_go() {
    const uint64_t delays[] = {0, 1, kNoteWakeMs, kNoteWakeMs + 1, 24 * kHour};
    for (uint64_t delay : delays) {
        TEST_ASSERT_EQUAL_UINT64(delay, nextSleepLeg(delay, false).wakeAfterMs);
        TEST_ASSERT_FALSE(nextSleepLeg(delay, false).forNote);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_only_inactive_timer_sleeps_indefinitely);
    RUN_TEST(test_near_and_expired_deadlines_stay_awake);
    RUN_TEST(test_long_timer_wakes_before_deadline_without_32_bit_overflow);
    RUN_TEST(test_hidden_timer_wakes_at_the_deadline_not_before);
    RUN_TEST(test_break_wakes_the_box_ahead_of_its_deadline);
    RUN_TEST(test_break_inside_its_wake_margin_or_just_over_keeps_the_box_awake);
    RUN_TEST(test_break_long_over_or_without_a_start_sleeps_until_a_press);
    RUN_TEST(test_sooner_of_lock_timer_and_break_wakes_the_box);
    RUN_TEST(test_no_break_keeps_the_lock_timer_rules);
    RUN_TEST(test_hidden_dashboard_timer_wakes_nothing);
    RUN_TEST(test_left_over_break_record_wakes_nothing);
    RUN_TEST(test_break_sleep_is_capped_at_a_day_and_never_wraps);
    RUN_TEST(test_a_sleep_with_a_time_to_keep_comes_in_legs);
    RUN_TEST(test_any_other_box_sleeps_in_one_go);
    return UNITY_END();
}
