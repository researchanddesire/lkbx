#include <unity.h>

#include "../../src/utils/lostClock.h"

// A box with Bluetooth only never gets the time from the dashboard. After it
// has lost all its power its clock begins at 1970, and the end of a lock or of
// the emergency lockout that it has stored would be decades away
// (services/bluetoothOnly.cpp).

using lostClock::endAfterStart;
using lostClock::Note;
using lostClock::note;

namespace {

constexpr uint64_t kMinute = 60ULL * 1000;
constexpr uint64_t kHour = 60 * kMinute;
constexpr uint64_t kDay = 24 * kHour;
constexpr uint64_t kNow2026 = 1798000000000ULL;
constexpr Note kNoNote{};

}  // namespace

void setUp() {}
void tearDown() {}

// Any start whose clock went on: a restart, a wake, a flat screen.
void test_an_end_that_the_clock_reaches_first_stays() {
    const uint64_t endMs = kNow2026 + kHour;
    TEST_ASSERT_EQUAL_UINT64(
        endMs, endAfterStart(endMs, note(endMs, kNow2026 - 10 * kMinute), 0,
                             kNow2026));
    // Just written down.
    TEST_ASSERT_EQUAL_UINT64(
        endMs, endAfterStart(endMs, note(endMs, kNow2026), 0, kNow2026));
    // It has passed.
    TEST_ASSERT_EQUAL_UINT64(
        endMs, endAfterStart(endMs, note(endMs, kNow2026), 0, endMs + kHour));
    TEST_ASSERT_EQUAL_UINT64(0, endAfterStart(0, kNoNote, kDay, kNow2026));
}

void test_a_box_without_its_clock_goes_on_with_what_was_left() {
    const uint64_t endMs = kNow2026 + 2 * kHour;
    const Note noted = note(endMs, kNow2026 + 90 * kMinute);
    TEST_ASSERT_EQUAL_UINT64(30 * kMinute, noted.leftMs);
    // 1970: six seconds after power came back.
    TEST_ASSERT_EQUAL_UINT64(6000 + 30 * kMinute,
                             endAfterStart(endMs, noted, 0, 6000));
}

// However often power goes, it never gets longer than the last note.
void test_the_time_left_only_gets_less() {
    uint64_t endMs = kNow2026 + 5 * kHour;
    Note noted = note(endMs, kNow2026);
    for (int cut = 1; cut <= 9; ++cut) {
        endMs = endAfterStart(endMs, noted, 0, 6000);
        noted = note(endMs, 6000);
        // Half an hour later it writes down what is left, and power goes.
        noted = note(endMs, 6000 + 30 * kMinute);
        TEST_ASSERT_EQUAL_UINT64(5 * kHour - cut * 30 * kMinute, noted.leftMs);
    }
}

void test_a_note_counts_for_its_own_end_only() {
    // An hour was left of the day after an earlier emergency unlock.
    const Note old = note(kNow2026 - 7 * kDay, kNow2026 - 7 * kDay - kHour);
    const uint64_t endMs = kNow2026 + kDay;
    TEST_ASSERT_EQUAL_UINT64(endMs, endAfterStart(endMs, old, kDay, kNow2026));
    TEST_ASSERT_EQUAL_UINT64(6000 + kDay, endAfterStart(endMs, old, kDay, 6000));
}

void test_an_end_without_a_note_goes_by_its_whole_time() {
    const uint64_t endMs = kNow2026 + 20 * kHour;
    TEST_ASSERT_EQUAL_UINT64(6000 + kDay,
                             endAfterStart(endMs, kNoNote, kDay, 6000));
    // Not known: nothing says when it is over.
    TEST_ASSERT_EQUAL_UINT64(endMs, endAfterStart(endMs, kNoNote, 0, 6000));
}

// Power goes again before the new end has its note: the note is still for the
// old one.
void test_an_end_that_lost_its_note_is_not_put_off_again() {
    const uint64_t endMs = kNow2026 + 2 * kHour;
    const Note noted = note(endMs, kNow2026 + kHour);
    const uint64_t moved = endAfterStart(endMs, noted, kDay, 6000);
    TEST_ASSERT_EQUAL_UINT64(6000 + kHour, moved);
    TEST_ASSERT_EQUAL_UINT64(moved, endAfterStart(moved, noted, kDay, 6000));
    TEST_ASSERT_EQUAL_UINT64(moved, endAfterStart(moved, noted, 0, 6000));
}

void test_the_note_of_an_end_that_has_passed_leaves_nothing() {
    TEST_ASSERT_EQUAL_UINT64(0, note(kNow2026, kNow2026).leftMs);
    TEST_ASSERT_EQUAL_UINT64(0, note(kNow2026, kNow2026 + 1).leftMs);
    TEST_ASSERT_EQUAL_UINT64(
        6000, endAfterStart(kNow2026, note(kNow2026, kNow2026 + 1), kDay, 6000));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_an_end_that_the_clock_reaches_first_stays);
    RUN_TEST(test_a_box_without_its_clock_goes_on_with_what_was_left);
    RUN_TEST(test_the_time_left_only_gets_less);
    RUN_TEST(test_a_note_counts_for_its_own_end_only);
    RUN_TEST(test_an_end_without_a_note_goes_by_its_whole_time);
    RUN_TEST(test_an_end_that_lost_its_note_is_not_put_off_again);
    RUN_TEST(test_the_note_of_an_end_that_has_passed_leaves_nothing);
    return UNITY_END();
}
