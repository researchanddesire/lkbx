#include "unity.h"

#include "../../src/utils/breakTiming.h"

void setUp(void) {}
void tearDown(void) {}

// --- breakCooldownRemaining -------------------------------------------------

void test_first_break_waits_one_regularity_period(void) {
    const uint64_t start = 1700000000000;
    const uint64_t regularity = 2 * 60 * 60 * 1000;
    TEST_ASSERT_EQUAL_UINT64(regularity,
        breakCooldownRemaining(0, start, regularity, start));
    TEST_ASSERT_EQUAL_UINT64(1,
        breakCooldownRemaining(0, start, regularity, start + regularity - 1));
    TEST_ASSERT_EQUAL_UINT64(0,
        breakCooldownRemaining(0, start, regularity, start + regularity));
    TEST_ASSERT_EQUAL_UINT64(0,
        breakCooldownRemaining(0, start, regularity, start + regularity + 1));
}

void test_next_break_waits_from_actual_break_end(void) {
    const uint64_t start = 1700000000000;
    const uint64_t regularity = 2 * 60 * 60 * 1000;
    // An early end, the configured 15-minute end, and a late end all start
    // a fresh two-hour wait from the actual end timestamp.
    const uint64_t durations[] = {5 * 60 * 1000, 15 * 60 * 1000,
                                   20 * 60 * 1000};
    for (uint64_t duration : durations) {
        const uint64_t endedAt = start + regularity + duration;
        TEST_ASSERT_EQUAL_UINT64(regularity,
            breakCooldownRemaining(endedAt, start, regularity, endedAt));
        TEST_ASSERT_EQUAL_UINT64(1, breakCooldownRemaining(
            endedAt, start, regularity, endedAt + regularity - 1));
        TEST_ASSERT_EQUAL_UINT64(0, breakCooldownRemaining(
            endedAt, start, regularity, endedAt + regularity));
    }
}

void test_zero_regularity_allows_first_break_immediately(void) {
    TEST_ASSERT_EQUAL_UINT64(0,
        breakCooldownRemaining(0, 1700000000000, 0, 1700000000000));
}

// A box that lost its clock no longer knows when the last break ended. It
// knows when the wait is over, and goes by that until the next break.
void test_a_wait_from_before_a_lost_clock_ends_when_it_was_to_end(void) {
    const uint64_t now = 90000;
    const uint64_t regularity = 2 * 60 * 60 * 1000;
    const uint64_t over = now + 30 * 60 * 1000;
    TEST_ASSERT_EQUAL_UINT64(30 * 60 * 1000,
        breakCooldownRemaining(0, now, regularity, now, over));
    TEST_ASSERT_EQUAL_UINT64(1,
        breakCooldownRemaining(0, now, regularity, over - 1, over));
    TEST_ASSERT_EQUAL_UINT64(0,
        breakCooldownRemaining(0, now, regularity, over, over));
    TEST_ASSERT_EQUAL(BreakPreflight::TOO_SOON,
        evaluateBreakPreflight(true, false, 0, now, regularity, over - 1,
                               over));
    TEST_ASSERT_EQUAL(BreakPreflight::ALLOWED,
        evaluateBreakPreflight(true, false, 0, now, regularity, over, over));
    // The next break starts an ordinary wait again.
    const uint64_t endedAt = over + 1000;
    TEST_ASSERT_EQUAL_UINT64(regularity,
        breakCooldownRemaining(endedAt, now, regularity, endedAt, over));
}

// --- shouldResumeBreak ------------------------------------------------------

void test_resume_when_active_with_start(void) {
    TEST_ASSERT_TRUE(shouldResumeBreak(true, 1000));
}

void test_no_resume_when_not_active(void) {
    TEST_ASSERT_FALSE(shouldResumeBreak(false, 1000));
}

void test_no_resume_when_no_start(void) {
    TEST_ASSERT_FALSE(shouldResumeBreak(true, 0));
}

// Regression for Bug #1: a slept-through (already-expired) break must still
// resume from its original start instead of restarting at full time. The helper
// has no notion of expiry on purpose, so an active break with a start always
// resumes.
void test_resume_even_when_window_expired(void) {
    TEST_ASSERT_TRUE(shouldResumeBreak(true, 1000));
}

// --- breakTimeRemaining -----------------------------------------------------

void test_remaining_full_at_start(void) {
    TEST_ASSERT_EQUAL_INT64(900000,
                            breakTimeRemaining(1000, 900000, 1000));
}

void test_remaining_partway(void) {
    // 100s into a 900s break -> 800s left.
    TEST_ASSERT_EQUAL_INT64(800000,
                            breakTimeRemaining(1000, 900000, 101000));
}

// Bug #1: when the break window has been exceeded, remaining goes negative so
// the red "YOU ARE LATE" screen renders.
void test_remaining_negative_when_late(void) {
    // 1s past the end of the window (ends at 901000).
    TEST_ASSERT_EQUAL_INT64(-1000,
                            breakTimeRemaining(1000, 900000, 902000));
}

// --- breakOpenedAt ----------------------------------------------------------
// Chaster counts a hygiene opening from the moment it opened there. A box that
// opens later counts from there too, or its page promises time that Chaster
// does not give.

namespace {
const uint64_t kMinute = 60ULL * 1000;
const uint64_t kChasterOpened = 1796000000000ULL;
const uint64_t kFifteenMinutes = 15 * kMinute;
}  // namespace

void test_a_box_that_opens_late_counts_from_chasters_opening(void) {
    // 5.5 minutes late on a 15-minute opening: 9.5 minutes are left, not 15.
    const uint64_t opensAt = kChasterOpened + 330000;
    const uint64_t start =
        breakOpenedAt(kChasterOpened, 0, kFifteenMinutes, opensAt);
    TEST_ASSERT_EQUAL_UINT64(kChasterOpened, start);
    TEST_ASSERT_EQUAL_INT64(
        570000, breakTimeRemaining(start, kFifteenMinutes, opensAt));
}

void test_a_break_without_a_date_counts_from_the_boxs_opening(void) {
    TEST_ASSERT_EQUAL_UINT64(
        kChasterOpened, breakOpenedAt(0, 0, kFifteenMinutes, kChasterOpened));
}

void test_a_date_ahead_of_the_boxs_clock_is_not_used(void) {
    TEST_ASSERT_EQUAL_UINT64(
        kChasterOpened, breakOpenedAt(kChasterOpened + 1, 0, kFifteenMinutes,
                                      kChasterOpened));
    // A clock that was never set stands at 1970.
    TEST_ASSERT_EQUAL_UINT64(
        5000, breakOpenedAt(kChasterOpened, 0, kFifteenMinutes, 5000));
}

void test_the_date_of_an_earlier_break_is_not_used(void) {
    // The wearer ended the last break 3 minutes after it began, and starts
    // the next one on the box 2 minutes later: the noted start is the last
    // break's.
    const uint64_t lastEnded = kChasterOpened + 3 * kMinute;
    const uint64_t opensAt = lastEnded + 2 * kMinute;
    TEST_ASSERT_EQUAL_UINT64(
        opensAt,
        breakOpenedAt(kChasterOpened, lastEnded, kFifteenMinutes, opensAt));
    TEST_ASSERT_EQUAL_UINT64(
        opensAt, breakOpenedAt(kChasterOpened, kChasterOpened, kFifteenMinutes,
                               opensAt));
}

void test_an_opening_that_is_over_gets_a_break_of_its_own(void) {
    // A box that woke hours later: the return is late on Chaster whatever the
    // wearer does. The box opens for a whole break instead of closing at once.
    const uint64_t opensAt = kChasterOpened + 8 * 60 * kMinute;
    TEST_ASSERT_EQUAL_UINT64(
        opensAt, breakOpenedAt(kChasterOpened, 0, kFifteenMinutes, opensAt));
}

void test_an_opening_in_its_last_minute_counts_as_over(void) {
    // The paddle never closes within a minute of having opened.
    const uint64_t lastUsable =
        kChasterOpened + kFifteenMinutes - kShortestBreakLeftMs;
    TEST_ASSERT_EQUAL_UINT64(
        kChasterOpened,
        breakOpenedAt(kChasterOpened, 0, kFifteenMinutes, lastUsable));
    TEST_ASSERT_EQUAL_UINT64(
        lastUsable + 1,
        breakOpenedAt(kChasterOpened, 0, kFifteenMinutes, lastUsable + 1));
}

void test_a_break_without_a_length_counts_from_the_boxs_opening(void) {
    const uint64_t opensAt = kChasterOpened + 1000;
    TEST_ASSERT_EQUAL_UINT64(opensAt,
                             breakOpenedAt(kChasterOpened, 0, 0, opensAt));
    // Shorter than the least a counted break has left.
    TEST_ASSERT_EQUAL_UINT64(
        opensAt, breakOpenedAt(kChasterOpened, 0, 30000, opensAt));
}

// The box reports the start it counts from. Once it has closed, the dashboard's
// echo of that break is one it has already taken.
void test_a_break_counted_from_chasters_opening_is_known_as_taken(void) {
    const uint64_t opensAt = kChasterOpened + 330000;
    const uint64_t start =
        breakOpenedAt(kChasterOpened, 0, kFifteenMinutes, opensAt);
    const uint64_t closedAt = opensAt + 2 * kMinute;
    TEST_ASSERT_TRUE(isServerBreakAlreadyTaken(start, closedAt));
}

// --- isLockWindowOver -------------------------------------------------------

void test_lock_window_over_when_now_past_end(void) {
    TEST_ASSERT_TRUE(isLockWindowOver(1000, 2000));
}

void test_lock_window_not_over_when_now_before_end(void) {
    TEST_ASSERT_FALSE(isLockWindowOver(5000, 2000));
}

void test_lock_window_not_over_at_exact_end(void) {
    TEST_ASSERT_FALSE(isLockWindowOver(2000, 2000));
}

// lockEnd == 0 means "unknown" and must never be treated as over (avoids a
// spurious unlock when the field hasn't been synced yet).
void test_lock_window_zero_end_is_not_over(void) {
    TEST_ASSERT_FALSE(isLockWindowOver(0, 2000));
}

// --- isWithinBreakCooldown --------------------------------------------------
// A server-pushed break landing inside the cooldown of a just-ended break must
// be suppressed (the stale-"break" echo); outside it, allowed.

void test_cooldown_active_just_after_break(void) {
    // breakLast=1000, cooldown=60000 -> suppressed until 61000; now=2000 inside.
    TEST_ASSERT_TRUE(isWithinBreakCooldown(1000, 60000, 2000));
}

void test_cooldown_elapsed_after_window(void) {
    TEST_ASSERT_FALSE(isWithinBreakCooldown(1000, 60000, 61001));
}

void test_cooldown_at_exact_boundary_is_elapsed(void) {
    // now == breakLast + cooldown -> not within (cooldown has just elapsed).
    TEST_ASSERT_FALSE(isWithinBreakCooldown(1000, 60000, 61000));
}

// breakLast == 0 means no break recorded -> never suppress (don't block the
// first-ever break).
void test_cooldown_never_suppresses_when_no_break(void) {
    TEST_ASSERT_FALSE(isWithinBreakCooldown(0, 60000, 2000));
}

// --- isServerBreakEcho ------------------------------------------------------
// Only the fixed floor separates a keyholder-pushed break from the stale echo
// of the break the device just ended. The wearer's interval never widens it.

void test_server_break_inside_floor_is_echo(void) {
    TEST_ASSERT_TRUE(
        isServerBreakEcho(1000, 1000 + kServerBreakCooldownFloorMs - 1));
}

void test_server_break_at_floor_is_real(void) {
    TEST_ASSERT_FALSE(
        isServerBreakEcho(1000, 1000 + kServerBreakCooldownFloorMs));
}

void test_keyholder_break_inside_wearer_interval_is_real(void) {
    // 2026-09-27: the wearer's last break ended at 15:45 under an 18 h
    // interval and the keyholder opened the lock at 18:58. The device must
    // open; the interval only governs the wearer's own button.
    const uint64_t endedAt = 1790000000000ULL;
    const uint64_t threeHours = 3ULL * 60 * 60 * 1000;
    TEST_ASSERT_FALSE(isServerBreakEcho(endedAt, endedAt + threeHours));
}

void test_server_break_never_echo_without_previous_break(void) {
    TEST_ASSERT_FALSE(isServerBreakEcho(0, 2000));
}

// --- isServerBreakAlreadyTaken / isStaleServerBreak --------------------------
// The dashboard dates the break it reports. A break that began no later than
// the box's last moment on a break is one the box has taken and closed; the
// dashboard still shows it when the box's LOCKED report was lost or could not
// be recorded. A restart or a reconnect must not open the box for it again.

namespace {
const uint64_t kBreakBegan = 1795000000000ULL;      // dashboard's breakStart
const uint64_t kBoxClosed = kBreakBegan + 5 * 60 * 1000;  // box's breakLast
const uint64_t kHour = 60ULL * 60 * 1000;
}  // namespace

void test_a_break_the_box_closed_is_not_opened_again_after_a_restart(void) {
    // Hours later, long past the echo floor, the dashboard still says "break".
    const uint64_t restartAt = kBoxClosed + 3 * kHour;
    TEST_ASSERT_FALSE(isServerBreakEcho(kBoxClosed, restartAt));
    TEST_ASSERT_TRUE(isServerBreakAlreadyTaken(kBreakBegan, kBoxClosed));
    TEST_ASSERT_TRUE(isStaleServerBreak(kBreakBegan, kBoxClosed, restartAt));
}

void test_a_break_that_ran_out_while_the_box_slept_is_not_opened_again(void) {
    // Fifteen minutes, and the box fell asleep on battery with five of them
    // left. It starts ninety seconds after the end, closes, and reads its
    // state while the dashboard still shows the break. Its last stamp is from
    // before the sleep, long past the echo floor, and still later than the
    // break's own start.
    const uint64_t kMinute = 60ULL * 1000;
    const uint64_t end = kBreakBegan + 15 * kMinute;
    const uint64_t lastStamp = end - 5 * kMinute;
    const uint64_t readAt = end + 100 * 1000;
    TEST_ASSERT_TRUE(breakTimeRemaining(kBreakBegan, 15 * kMinute, readAt) < 0);
    TEST_ASSERT_FALSE(isServerBreakEcho(lastStamp, readAt));
    TEST_ASSERT_TRUE(isStaleServerBreak(kBreakBegan, lastStamp, readAt));
}

void test_a_break_dated_by_the_box_itself_is_already_taken(void) {
    // The box reports its own start, and stamps breakLast from then on, so
    // even a break ended at once has start <= breakLast.
    TEST_ASSERT_TRUE(isServerBreakAlreadyTaken(kBreakBegan, kBreakBegan));
}

void test_a_break_that_began_after_the_box_last_closed_is_new(void) {
    // A keyholder or Chaster opens the lock again three hours later.
    const uint64_t newBreak = kBoxClosed + 3 * kHour;
    TEST_ASSERT_FALSE(isServerBreakAlreadyTaken(newBreak, kBoxClosed));
    TEST_ASSERT_FALSE(isStaleServerBreak(newBreak, kBoxClosed, newBreak + 1000));
}

void test_a_break_without_a_start_is_left_to_the_echo_floor(void) {
    // A break no box has opened for yet carries no start. It opens the box,
    // except right after the box ended a break.
    TEST_ASSERT_FALSE(isServerBreakAlreadyTaken(0, kBoxClosed));
    TEST_ASSERT_FALSE(isStaleServerBreak(0, kBoxClosed, kBoxClosed + kHour));
    TEST_ASSERT_TRUE(isStaleServerBreak(
        0, kBoxClosed, kBoxClosed + kServerBreakCooldownFloorMs - 1));
}

void test_a_first_break_is_never_already_taken(void) {
    // The box has never been on a break in this session.
    TEST_ASSERT_FALSE(isServerBreakAlreadyTaken(kBreakBegan, 0));
    TEST_ASSERT_FALSE(isStaleServerBreak(kBreakBegan, 0, kBreakBegan + 1000));
}

void test_a_new_break_inside_the_echo_floor_is_still_held_off(void) {
    // Unchanged: within a minute of ending a break the box ignores a pushed
    // break, whenever that break says it began.
    const uint64_t newBreak = kBoxClosed + 10 * 1000;
    TEST_ASSERT_FALSE(isServerBreakAlreadyTaken(newBreak, kBoxClosed));
    TEST_ASSERT_TRUE(isStaleServerBreak(newBreak, kBoxClosed, newBreak + 1000));
}

void test_what_is_left_of_the_echo_floor(void) {
    TEST_ASSERT_EQUAL_UINT64(kServerBreakCooldownFloorMs,
                             serverBreakEchoLeft(kBoxClosed, kBoxClosed));
    TEST_ASSERT_EQUAL_UINT64(
        1, serverBreakEchoLeft(kBoxClosed,
                               kBoxClosed + kServerBreakCooldownFloorMs - 1));
    TEST_ASSERT_EQUAL_UINT64(
        0, serverBreakEchoLeft(kBoxClosed,
                               kBoxClosed + kServerBreakCooldownFloorMs));
    TEST_ASSERT_EQUAL_UINT64(0, serverBreakEchoLeft(0, 2000));
}

void test_which_break_inside_the_echo_floor_may_be_new(void) {
    // Dated clearly after the box closed, or not dated at all.
    TEST_ASSERT_TRUE(mayBeANewBreak(kBoxClosed + 6 * 1000, kBoxClosed));
    TEST_ASSERT_TRUE(mayBeANewBreak(0, kBoxClosed));
    // The one the box has ended, also when Chaster dates it a moment late.
    TEST_ASSERT_FALSE(mayBeANewBreak(kBreakBegan, kBoxClosed));
    TEST_ASSERT_FALSE(mayBeANewBreak(kBoxClosed, kBoxClosed));
    TEST_ASSERT_FALSE(
        mayBeANewBreak(kBoxClosed + kBreakDateMarginMs, kBoxClosed));
}

// --- evaluateBreakPreflight -------------------------------------------------

void test_preflight_allows_after_interval(void) {
    const uint64_t endedAt = 1700000000000ULL;
    const uint64_t regularity = 2ULL * 60 * 60 * 1000;
    TEST_ASSERT_EQUAL(BreakPreflight::ALLOWED,
        evaluateBreakPreflight(true, false, endedAt, 0, regularity,
                               endedAt + regularity));
}

void test_preflight_too_soon_inside_interval(void) {
    const uint64_t endedAt = 1700000000000ULL;
    const uint64_t regularity = 2ULL * 60 * 60 * 1000;
    TEST_ASSERT_EQUAL(BreakPreflight::TOO_SOON,
        evaluateBreakPreflight(true, false, endedAt, 0, regularity,
                               endedAt + regularity - 1));
}

void test_preflight_refuses_wearer_when_keyholder_only(void) {
    // Even with the interval long elapsed (or set to one minute), the wearer
    // cannot start a break on a keyholder-only lock.
    const uint64_t endedAt = 1700000000000ULL;
    TEST_ASSERT_EQUAL(BreakPreflight::KEYHOLDER_ONLY,
        evaluateBreakPreflight(true, true, endedAt, 0, 60000,
                               endedAt + 24ULL * 60 * 60 * 1000));
}

void test_preflight_not_enabled_wins_over_keyholder_only(void) {
    TEST_ASSERT_EQUAL(BreakPreflight::NOT_ENABLED,
        evaluateBreakPreflight(false, true, 0, 0, 0, 1000));
}

void test_missing_break_flag_grants_no_break(void) {
    // A session stored without its isBreak flag never lets the wearer start a
    // break the keyholder did not grant.
    TEST_ASSERT_FALSE(kBreakAllowedWhenUnset);
    TEST_ASSERT_EQUAL(BreakPreflight::NOT_ENABLED,
        evaluateBreakPreflight(kBreakAllowedWhenUnset, false, 0, 0, 0, 1000));
}

int runUnityTests(void) {
    UNITY_BEGIN();
    RUN_TEST(test_first_break_waits_one_regularity_period);
    RUN_TEST(test_next_break_waits_from_actual_break_end);
    RUN_TEST(test_zero_regularity_allows_first_break_immediately);
    RUN_TEST(test_a_wait_from_before_a_lost_clock_ends_when_it_was_to_end);
    RUN_TEST(test_resume_when_active_with_start);
    RUN_TEST(test_no_resume_when_not_active);
    RUN_TEST(test_no_resume_when_no_start);
    RUN_TEST(test_resume_even_when_window_expired);
    RUN_TEST(test_remaining_full_at_start);
    RUN_TEST(test_remaining_partway);
    RUN_TEST(test_remaining_negative_when_late);
    RUN_TEST(test_a_box_that_opens_late_counts_from_chasters_opening);
    RUN_TEST(test_a_break_without_a_date_counts_from_the_boxs_opening);
    RUN_TEST(test_a_date_ahead_of_the_boxs_clock_is_not_used);
    RUN_TEST(test_the_date_of_an_earlier_break_is_not_used);
    RUN_TEST(test_an_opening_that_is_over_gets_a_break_of_its_own);
    RUN_TEST(test_an_opening_in_its_last_minute_counts_as_over);
    RUN_TEST(test_a_break_without_a_length_counts_from_the_boxs_opening);
    RUN_TEST(test_a_break_counted_from_chasters_opening_is_known_as_taken);
    RUN_TEST(test_lock_window_over_when_now_past_end);
    RUN_TEST(test_lock_window_not_over_when_now_before_end);
    RUN_TEST(test_lock_window_not_over_at_exact_end);
    RUN_TEST(test_lock_window_zero_end_is_not_over);
    RUN_TEST(test_cooldown_active_just_after_break);
    RUN_TEST(test_cooldown_elapsed_after_window);
    RUN_TEST(test_cooldown_at_exact_boundary_is_elapsed);
    RUN_TEST(test_cooldown_never_suppresses_when_no_break);
    RUN_TEST(test_server_break_inside_floor_is_echo);
    RUN_TEST(test_server_break_at_floor_is_real);
    RUN_TEST(test_keyholder_break_inside_wearer_interval_is_real);
    RUN_TEST(test_server_break_never_echo_without_previous_break);
    RUN_TEST(test_a_break_the_box_closed_is_not_opened_again_after_a_restart);
    RUN_TEST(test_a_break_that_ran_out_while_the_box_slept_is_not_opened_again);
    RUN_TEST(test_a_break_dated_by_the_box_itself_is_already_taken);
    RUN_TEST(test_a_break_that_began_after_the_box_last_closed_is_new);
    RUN_TEST(test_a_break_without_a_start_is_left_to_the_echo_floor);
    RUN_TEST(test_a_first_break_is_never_already_taken);
    RUN_TEST(test_a_new_break_inside_the_echo_floor_is_still_held_off);
    RUN_TEST(test_what_is_left_of_the_echo_floor);
    RUN_TEST(test_which_break_inside_the_echo_floor_may_be_new);
    RUN_TEST(test_preflight_allows_after_interval);
    RUN_TEST(test_preflight_too_soon_inside_interval);
    RUN_TEST(test_preflight_refuses_wearer_when_keyholder_only);
    RUN_TEST(test_preflight_not_enabled_wins_over_keyholder_only);
    RUN_TEST(test_missing_break_flag_grants_no_break);
    return UNITY_END();
}

int main(void) { return runUnityTests(); }
