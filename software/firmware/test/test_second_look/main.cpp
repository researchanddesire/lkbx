#include <cstdint>
#include <string>

#include "../../src/utils/breakTiming.h"
#include "../../src/utils/lockedReport.h"
#include "../../src/utils/secondLook.h"
#include "../../src/utils/stateRead.h"
#include "unity.h"

// A break that comes within a minute of the box's last one is let go by, and
// looked at again once the minute is over (rad-app#4189).

namespace {
    constexpr uint32_t kSecond = 1000;
    constexpr uint32_t kMinute = 60 * kSecond;
    // The box's clock when its last break ended.
    constexpr uint64_t kClosedAt = 1798500000000ULL;

    // The dashboard: what it says about the session when it is asked.
    struct Dashboard {
        bool onBreak = false;
        // When the break it shows began; 0 when it has no date for it.
        uint64_t breakStart = 0;
    };

    // A locked box that has just ended a break. The rules are the ones the
    // firmware uses; serverBreakIsStale and serviceStateRead, which put them
    // together there, are followed line by line and read from the source in
    // software/scripts/test_dashboard_breaks.py.
    struct Box {
        uint64_t breakLast = kClosedAt;
        uint32_t bootedBefore = 0;  // millis() when the break ended
        uint32_t elapsed = 0;       // ms since then
        bool open = false;
        int reads = 0;
        int openedAfterMs = -1;
        SecondLook look;
        StateRead plan;
        lockedReport::Tracker report;

        explicit Box(uint32_t millisAtClose = 5 * kMinute)
            : bootedBefore(millisAtClose) {
            report.onReport(7, ms(), "locked");
        }

        uint32_t ms() const { return bootedBefore + elapsed; }
        uint64_t clock() const { return kClosedAt + elapsed; }

        // The box's word for a break the dashboard shows.
        void hear(const Dashboard &dashboard) {
            if (!dashboard.onBreak || open) return;
            if (isServerBreakAlreadyTaken(dashboard.breakStart, breakLast))
                return;
            const uint64_t left = serverBreakEchoLeft(breakLast, clock());
            if (left > 0) {
                if (mayBeANewBreak(dashboard.breakStart, breakLast))
                    look.want(ms(), left);
                return;
            }
            open = true;
            openedAfterMs = static_cast<int>(elapsed);
        }

        // The delay task, every 100 ms.
        void run(uint32_t forMs, const Dashboard &dashboard) {
            const uint32_t until = elapsed + forMs;
            while (elapsed < until) {
                elapsed += 100;
                if (look.wanted() && look.due(ms(), report.isPending()))
                    plan.want();
                if (!plan.due(ms())) continue;
                plan.begin(ms());
                reads++;
                hear(dashboard);
                plan.finished(true, ms());
            }
        }

        void brokerTakesReport() { report.onPublished(7); }
    };
}  // namespace

void setUp(void) {}
void tearDown(void) {}

// --- a break that somebody has just started ---------------------------------

void test_a_break_within_the_minute_opens_once_the_minute_is_over(void) {
    // Six, seven and 51 seconds after the last break, as in production.
    for (const uint32_t after : {6u, 7u, 51u}) {
        Box box;
        box.brokerTakesReport();
        Dashboard dashboard;
        box.run(after * kSecond, dashboard);
        dashboard = {true, kClosedAt + after * kSecond};
        box.hear(dashboard);
        TEST_ASSERT_FALSE(box.open);
        box.run(kMinute - after * kSecond, dashboard);
        TEST_ASSERT_FALSE(box.open);
        box.run(2 * kSecond, dashboard);
        TEST_ASSERT_TRUE(box.open);
        TEST_ASSERT_EQUAL(1, box.reads);
        TEST_ASSERT_INT_WITHIN(1100, 60000, box.openedAfterMs);
    }
}

void test_a_break_without_a_date_opens_too(void) {
    // One the keyholder started on the dashboard: no box has opened for it.
    Box box;
    box.brokerTakesReport();
    box.run(20 * kSecond, {});
    const Dashboard dashboard{true, 0};
    box.hear(dashboard);
    box.run(kMinute, dashboard);
    TEST_ASSERT_TRUE(box.open);
}

void test_a_break_that_is_over_by_then_opens_nothing(void) {
    Box box;
    box.brokerTakesReport();
    box.run(10 * kSecond, {});
    box.hear({true, kClosedAt + 10 * kSecond});
    box.run(5 * kMinute, {});
    TEST_ASSERT_EQUAL(1, box.reads);
    TEST_ASSERT_FALSE(box.open);
}

void test_the_same_break_told_twice_is_read_once(void) {
    // The dashboard repeats an opening by itself after 65 seconds.
    Box box;
    box.brokerTakesReport();
    box.run(10 * kSecond, {});
    const Dashboard dashboard{true, kClosedAt + 10 * kSecond};
    box.hear(dashboard);
    box.run(5 * kSecond, dashboard);
    box.hear(dashboard);
    box.run(60 * kSecond, dashboard);
    TEST_ASSERT_TRUE(box.open);
    TEST_ASSERT_EQUAL(1, box.reads);
    box.hear(dashboard);
    box.run(5 * kMinute, dashboard);
    TEST_ASSERT_EQUAL(1, box.reads);
}

// --- a break the wearer has ended on the box ---------------------------------

void test_the_ended_break_never_opens_the_box_again(void) {
    // The dashboard goes on showing the break, with the box's own start or
    // Chaster's: the end was lost, or it could not record it.
    Box box;
    box.brokerTakesReport();
    const Dashboard dashboard{true, kClosedAt - 5 * kMinute};
    box.hear(dashboard);
    TEST_ASSERT_FALSE(box.look.wanted());
    box.run(10 * kMinute, dashboard);
    TEST_ASSERT_EQUAL(0, box.reads);
    TEST_ASSERT_FALSE(box.open);
}

void test_an_opening_chaster_writes_down_late_is_no_new_break(void) {
    // The dashboard tells Chaster about a break taken on the box, and Chaster
    // dates it a moment after the box has closed again.
    for (const uint32_t late : {1u, 1000u, 3000u}) {
        Box box;
        box.brokerTakesReport();
        box.run(4 * kSecond, {});
        const Dashboard dashboard{true, kClosedAt + late};
        box.hear(dashboard);
        TEST_ASSERT_FALSE(box.look.wanted());
        box.run(10 * kMinute, dashboard);
        TEST_ASSERT_FALSE(box.open);
    }
}

void test_a_dashboard_that_has_not_heard_of_the_end_is_not_asked(void) {
    // The break had no date yet, so the box cannot tell it from a new one.
    // Its LOCKED report is still on its way when the minute ends.
    Box box;
    Dashboard dashboard{true, 0};
    box.run(2 * kSecond, dashboard);
    box.hear(dashboard);
    TEST_ASSERT_TRUE(box.look.wanted());
    box.run(3 * kMinute, dashboard);
    TEST_ASSERT_EQUAL(0, box.reads);

    // The broker takes it. The dashboard needs a few seconds to act on it.
    box.brokerTakesReport();
    box.run(5 * kSecond, dashboard);
    TEST_ASSERT_EQUAL(0, box.reads);
    dashboard = {};
    box.run(10 * kSecond, dashboard);
    TEST_ASSERT_EQUAL(1, box.reads);
    TEST_ASSERT_FALSE(box.open);
}

void test_a_report_taken_early_does_not_delay_the_look(void) {
    Box box;
    box.run(5 * kSecond, {});
    const Dashboard dashboard{true, kClosedAt + 6 * kSecond};
    box.hear(dashboard);
    box.run(3 * kSecond, dashboard);
    box.brokerTakesReport();
    box.run(53 * kSecond + 500, dashboard);
    TEST_ASSERT_TRUE(box.open);
}

// --- the note itself ---------------------------------------------------------

void test_nothing_noted_is_never_due(void) {
    SecondLook look;
    TEST_ASSERT_FALSE(look.wanted());
    TEST_ASSERT_FALSE(look.due(0, false));
    TEST_ASSERT_FALSE(look.due(UINT32_MAX, false));
}

void test_a_look_is_due_once(void) {
    SecondLook look;
    look.want(1000, 500);
    const uint32_t at = 1500 + secondLook::kAfterTheMinuteMs;
    TEST_ASSERT_TRUE(look.wanted());
    TEST_ASSERT_FALSE(look.due(at - 1, false));
    TEST_ASSERT_TRUE(look.due(at, false));
    TEST_ASSERT_FALSE(look.wanted());
    TEST_ASSERT_FALSE(look.due(at + kMinute, false));
}

void test_millis_starting_over_does_not_matter(void) {
    // The break ends 20 s before millis() wraps.
    Box box(UINT32_MAX - 20 * kSecond);
    box.brokerTakesReport();
    box.run(10 * kSecond, {});
    const Dashboard dashboard{true, kClosedAt + 10 * kSecond};
    box.hear(dashboard);
    box.run(49 * kSecond, dashboard);
    TEST_ASSERT_FALSE(box.open);
    box.run(3 * kSecond, dashboard);
    TEST_ASSERT_TRUE(box.open);

    // A look that falls due at 0 is not taken for none.
    SecondLook look;
    look.want(UINT32_MAX - 499 - secondLook::kAfterTheMinuteMs, 500);
    TEST_ASSERT_TRUE(look.wanted());
    TEST_ASSERT_FALSE(look.due(UINT32_MAX, false));
    TEST_ASSERT_TRUE(look.due(0, false));
}

void test_a_clock_set_back_does_not_put_the_look_off_for_good(void) {
    SecondLook look;
    look.want(0, 400ULL * 24 * 60 * kMinute);
    TEST_ASSERT_FALSE(look.due(secondLook::kLongestWaitMs - 1, false));
    TEST_ASSERT_TRUE(look.due(secondLook::kLongestWaitMs, false));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_a_break_within_the_minute_opens_once_the_minute_is_over);
    RUN_TEST(test_a_break_without_a_date_opens_too);
    RUN_TEST(test_a_break_that_is_over_by_then_opens_nothing);
    RUN_TEST(test_the_same_break_told_twice_is_read_once);
    RUN_TEST(test_the_ended_break_never_opens_the_box_again);
    RUN_TEST(test_an_opening_chaster_writes_down_late_is_no_new_break);
    RUN_TEST(test_a_dashboard_that_has_not_heard_of_the_end_is_not_asked);
    RUN_TEST(test_a_report_taken_early_does_not_delay_the_look);
    RUN_TEST(test_nothing_noted_is_never_due);
    RUN_TEST(test_a_look_is_due_once);
    RUN_TEST(test_millis_starting_over_does_not_matter);
    RUN_TEST(test_a_clock_set_back_does_not_put_the_look_off_for_good);
    return UNITY_END();
}
