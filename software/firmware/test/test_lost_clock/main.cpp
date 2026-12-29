#include <unity.h>

#include <initializer_list>

#include "../../src/utils/lostClock.h"

using namespace lostClock;

namespace {
constexpr uint64_t kMinute = 60000, kHour = 60 * kMinute, kDay = 24 * kHour;
constexpr uint64_t kNow = 1797950000000ULL;  // December 2026
constexpr uint64_t kStart = 5000;            // a clock that was never set

End running(uint64_t nowMs, uint64_t durationMs) {
    End end;
    end.atMs = nowMs + durationMs;
    end.leftMs = durationMs;
    return end;
}
}  // namespace

void setUp() {}
void tearDown() {}

// Two times of one clock can be compared, those of two clocks cannot.
void test_only_an_end_on_the_same_clock_is_up() {
    TEST_ASSERT_TRUE(timeIsUp(kNow, kNow));
    TEST_ASSERT_TRUE(timeIsUp(kStart, kStart + 1));
    TEST_ASSERT_FALSE(timeIsUp(kNow + 1, kNow));
    // The clock was set a moment ago, the end has not followed.
    TEST_ASSERT_FALSE(timeIsUp(kStart + kHour, kNow));
    TEST_ASSERT_FALSE(timeIsUp(kNow, kStart));
    TEST_ASSERT_TRUE(sameClock(kSetClockFromMs, kNow));
    TEST_ASSERT_FALSE(sameClock(kSetClockFromMs - 1, kNow));
}

void test_a_countdown_without_an_end_does_not_wait() {
    TEST_ASSERT_TRUE(countedDown(0, kNow));
    TEST_ASSERT_TRUE(countedDown(0, kStart));
    TEST_ASSERT_TRUE(countedDown(kNow, kNow));
    TEST_ASSERT_FALSE(countedDown(kNow + 1, kNow));
    TEST_ASSERT_FALSE(countedDown(kStart, kNow));
}

void test_the_note_is_what_is_left_and_never_nothing() {
    End end = running(kNow, kHour);
    note(end, kNow + 20 * kMinute);
    TEST_ASSERT_EQUAL_UINT64(40 * kMinute, end.leftMs);
    note(end, kNow + 2 * kHour);
    TEST_ASSERT_EQUAL_UINT64(1, end.leftMs);
    // An end that has not followed the clock says nothing about it.
    end = running(kStart, kHour);
    note(end, kNow);
    TEST_ASSERT_EQUAL_UINT64(kHour, end.leftMs);
}

// A restart with the clock going on changes nothing.
void test_a_start_with_the_clock_leaves_the_end_alone() {
    End end = running(kNow, kHour);
    TEST_ASSERT_FALSE(settle(end, 0, kNow + kMinute));
    TEST_ASSERT_FALSE(settle(end, 0, kNow + 2 * kHour));
    TEST_ASSERT_EQUAL_UINT64(kNow + kHour, end.atMs);
    // Nor with a clock that was never set and went on.
    end = running(kStart, kHour);
    TEST_ASSERT_FALSE(settle(end, 0, kStart + kMinute));
    TEST_ASSERT_EQUAL_UINT64(kStart + kHour, end.atMs);
}

void test_a_lost_clock_goes_on_with_the_note_and_keeps_the_real_end() {
    End end = running(kNow, 3 * kHour);
    note(end, kNow + kHour);
    TEST_ASSERT_TRUE(settle(end, 0, kStart));
    TEST_ASSERT_EQUAL_UINT64(kStart + 2 * kHour, end.atMs);
    TEST_ASSERT_EQUAL_UINT64(kNow + 3 * kHour, end.keptMs);
    TEST_ASSERT_FALSE(settle(end, 0, kStart + kMinute));

    // Power goes again half an hour later. The real end stays on record.
    note(end, kStart + 30 * kMinute);
    TEST_ASSERT_TRUE(settle(end, 0, kStart));
    TEST_ASSERT_EQUAL_UINT64(kStart + 90 * kMinute, end.atMs);
    TEST_ASSERT_EQUAL_UINT64(kNow + 3 * kHour, end.keptMs);
}

// The time was up already when power went.
void test_a_lost_clock_does_not_bring_time_back() {
    End end = running(kNow, kHour);
    note(end, kNow + 2 * kHour);
    TEST_ASSERT_TRUE(settle(end, 0, kStart));
    TEST_ASSERT_TRUE(timeIsUp(end.atMs, kStart + 1));
}

void test_without_a_note_the_whole_time_counts_when_it_is_known() {
    End end = running(kNow, kHour);
    end.leftMs = 0;
    TEST_ASSERT_TRUE(settle(end, kDay, kStart));
    TEST_ASSERT_EQUAL_UINT64(kStart + kDay, end.atMs);
    // A note of more than that is damaged.
    end = running(kNow, kHour);
    end.leftMs = 3 * kDay;
    TEST_ASSERT_TRUE(settle(end, kDay, kStart));
    TEST_ASSERT_EQUAL_UINT64(kStart + kDay, end.atMs);
    // Not known: the end stays, and the note as well.
    end = running(kNow, kHour);
    end.leftMs = 0;
    TEST_ASSERT_FALSE(settle(end, 0, kStart));
    TEST_ASSERT_EQUAL_UINT64(kNow + kHour, end.atMs);
    TEST_ASSERT_EQUAL_UINT64(0, end.keptMs);
}

// Back online: the end from before the clock was lost counts, whatever the box
// went on with.
void test_the_real_end_comes_back_with_the_time() {
    End end = running(kNow, 3 * kHour);
    settle(end, 0, kStart);
    TEST_ASSERT_TRUE(correct(end, kNow, false));
    TEST_ASSERT_EQUAL_UINT64(kNow + 3 * kHour, end.atMs);
    TEST_ASSERT_EQUAL_UINT64(0, end.keptMs);
    // The box started again before the end had followed the clock.
    end = running(kNow, 3 * kHour);
    settle(end, 0, kStart);
    TEST_ASSERT_TRUE(settle(end, 0, kNow + kHour));
    TEST_ASSERT_EQUAL_UINT64(kNow + 3 * kHour, end.atMs);
    TEST_ASSERT_EQUAL_UINT64(0, end.keptMs);
}

// An end made on a clock that was never set moves with it, so what is left
// stays the same.
void test_an_end_from_a_lost_clock_follows_the_time() {
    for (bool madeInThisRun : {true, false}) {
        End end = running(kStart, kDay);
        TEST_ASSERT_TRUE(correct(end, kNow, madeInThisRun));
        TEST_ASSERT_EQUAL_UINT64(kNow + kStart + kDay, end.atMs);
        // The same jump again is not for it any more.
        TEST_ASSERT_FALSE(correct(end, kNow, madeInThisRun));
        TEST_ASSERT_EQUAL_UINT64(kNow + kStart + kDay, end.atMs);
    }
    // The box started again before that was stored: the note counts.
    End end = running(kStart, kDay);
    note(end, kStart + kHour);
    TEST_ASSERT_TRUE(settle(end, kDay, kNow));
    TEST_ASSERT_EQUAL_UINT64(kNow + 23 * kHour, end.atMs);
    // Without a note nothing says that there is time left.
    end = running(kStart, kDay);
    end.leftMs = 0;
    TEST_ASSERT_TRUE(settle(end, 0, kNow));
    TEST_ASSERT_TRUE(timeIsUp(end.atMs, kNow));
}

// A real date from before this start is right as it is. One from this run was
// made on the clock that is corrected now.
void test_a_real_date_moves_only_with_the_clock_it_is_from() {
    End end = running(kNow, kHour);
    TEST_ASSERT_FALSE(correct(end, 30000, false));
    TEST_ASSERT_FALSE(correct(end, kNow, false));
    TEST_ASSERT_EQUAL_UINT64(kNow + kHour, end.atMs);
    TEST_ASSERT_TRUE(correct(end, -30000, true));
    TEST_ASSERT_EQUAL_UINT64(kNow + kHour - 30000, end.atMs);
    TEST_ASSERT_FALSE(correct(end, kNow, true));
}

void test_no_end_stays_no_end() {
    End end;
    TEST_ASSERT_FALSE(settle(end, kDay, kStart));
    TEST_ASSERT_FALSE(settle(end, kDay, kNow));
    TEST_ASSERT_FALSE(correct(end, kNow, true));
    TEST_ASSERT_EQUAL_UINT64(0, end.atMs);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_only_an_end_on_the_same_clock_is_up);
    RUN_TEST(test_a_countdown_without_an_end_does_not_wait);
    RUN_TEST(test_the_note_is_what_is_left_and_never_nothing);
    RUN_TEST(test_a_start_with_the_clock_leaves_the_end_alone);
    RUN_TEST(test_a_lost_clock_goes_on_with_the_note_and_keeps_the_real_end);
    RUN_TEST(test_a_lost_clock_does_not_bring_time_back);
    RUN_TEST(test_without_a_note_the_whole_time_counts_when_it_is_known);
    RUN_TEST(test_the_real_end_comes_back_with_the_time);
    RUN_TEST(test_an_end_from_a_lost_clock_follows_the_time);
    RUN_TEST(test_a_real_date_moves_only_with_the_clock_it_is_from);
    RUN_TEST(test_no_end_stays_no_end);
    return UNITY_END();
}
