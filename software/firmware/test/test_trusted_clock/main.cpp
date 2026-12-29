#include <unity.h>
#include <cstdint>
#include <initializer_list>
#include <sys/time.h>

void setUp() {}
void tearDown() {}

int64_t mockMonotonicMs = 0;
int64_t mockSystemMs = 0;
static int fakeGetTimeOfDay(timeval* tv, void*) {
    tv->tv_sec = mockSystemMs / 1000;
    tv->tv_usec = (mockSystemMs % 1000) * 1000;
    return 0;
}
static int fakeSetTimeOfDay(const timeval* tv, const void*) {
    mockSystemMs = int64_t(tv->tv_sec) * 1000 + tv->tv_usec / 1000;
    return 0;
}
#define gettimeofday fakeGetTimeOfDay
#define settimeofday fakeSetTimeOfDay
#include "../../src/utils/trustedClock.cpp"
#undef gettimeofday
#undef settimeofday

int64_t applicationMs() {
    timeval tv{};
    lockboxGetTimeOfDay(&tv);
    return int64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

bool tryCompetingTimeCorrection(int64_t* correctionSnapshot);

void unauthenticated_sntp_does_not_change_clock() {
    clearNetworkTimeHint();
    mockSystemMs = 1788800000000;
    const timeval untrusted{2000000000, 500000};
    auto hint = untrusted;
    sntp_sync_time(&hint);
    TEST_ASSERT_EQUAL_INT64(1788800000000, applicationMs());
    TEST_ASSERT_EQUAL_UINT64(2000000000500, networkTimeHintMs());
    hint.tv_sec = 1;
    sntp_sync_time(&hint);
    TEST_ASSERT_EQUAL_UINT64(2000000000500, networkTimeHintMs());
}

void failed_https_restores_clock_without_exposing_hint() {
    mockSystemMs = 1788800000000;
    mockMonotonicMs = 100;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(2000000000000));
    TEST_ASSERT_EQUAL_INT64(2000000000000, mockSystemMs);
    mockMonotonicMs = 200;
    TEST_ASSERT_EQUAL_INT64(1788800000100, applicationMs());
    TEST_ASSERT_FALSE(beginTlsClockBootstrap(2000000000000));
    TEST_ASSERT_FALSE(finishTlsClockBootstrap(0));
    TEST_ASSERT_EQUAL_INT64(1788800000100, mockSystemMs);
    TEST_ASSERT_EQUAL_INT64(1788800000100, applicationMs());
}

void authenticated_time_is_applied_once_and_late_sntp_is_only_a_hint() {
    mockSystemMs = 1788800000000;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(2000000000000));
    TEST_ASSERT_TRUE(finishTlsClockBootstrap(1788900000000));
    TEST_ASSERT_EQUAL_INT64(1788900000000, applicationMs());
    timeval later{2000000000, 0};
    sntp_sync_time(&later);
    TEST_ASSERT_EQUAL_INT64(1788900000000, applicationMs());
    TEST_ASSERT_FALSE(beginTlsClockBootstrap(UINT64_MAX));
    TEST_ASSERT_EQUAL_INT64(1788900000000, applicationMs());
    TEST_ASSERT_EQUAL(1788900000, lockboxTime());
}

void concurrent_bootstrap_cannot_capture_another_callers_hint() {
    mockSystemMs = 1788800000000;
    mockMonotonicMs = 100;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(2000000000000));
    bool began = true;
    bool finished = true;
    std::thread concurrent([&] {
        began = beginTlsClockBootstrap(2000000000000);
        finished = finishTlsClockBootstrap(2000000000000);
    });
    concurrent.join();
    TEST_ASSERT_FALSE(began);
    TEST_ASSERT_FALSE(finished);
    TEST_ASSERT_EQUAL_INT64(1788800000000, applicationMs());
    TEST_ASSERT_FALSE(finishTlsClockBootstrap(0));
    TEST_ASSERT_EQUAL_INT64(1788800000000, applicationMs());
}

void correction_snapshot_survives_a_competing_sync_after_tls_finishes() {
    constexpr int64_t oldTime = 1704067200000;
    constexpr int64_t verifiedTime = 1788800000000;
    constexpr int64_t duration = 60000;
    mockSystemMs = oldTime;
    mockMonotonicMs = 100;
    int64_t correctionSnapshot = applicationMs();
    int64_t localDeadline = oldTime + duration;
    {
        const NetworkTimeTransaction transaction;
        TEST_ASSERT_TRUE(bool(transaction));
        TEST_ASSERT_TRUE(beginTlsClockBootstrap(2000000000000));
        TEST_ASSERT_TRUE(finishTlsClockBootstrap(verifiedTime));
        // Critical interleaving: the TLS mutex is released, but the original
        // caller has not yet recorded its wall-clock jump for local timers.
        bool competed = true;
        std::thread contender([&] {
            competed = tryCompetingTimeCorrection(&correctionSnapshot);
        });
        contender.join();
        TEST_ASSERT_FALSE(competed);
        TEST_ASSERT_EQUAL_INT64(oldTime, correctionSnapshot);
        localDeadline += applicationMs() - correctionSnapshot;
        TEST_ASSERT_EQUAL_INT64(duration, localDeadline - applicationMs());
    }
    TEST_ASSERT_TRUE(tryCompetingTimeCorrection(&correctionSnapshot));
    TEST_ASSERT_EQUAL_INT64(verifiedTime, correctionSnapshot);
}

// A restart (Restart Device, a restart over Bluetooth, a crash, waking from
// deep sleep) clears the memory. The clock and the note about it stay.
static void restartTheBox(int64_t takesMs = 1300) {
    if (authority.active()) xSemaphoreGive(operationMutex());
    authority = {};
    clockEpoch = 0;
    hintMs = 0;
    mockMonotonicMs = 0;
    mockSystemMs += takesMs;
    settleClockAfterRestart();
}

// All power gone: the clock starts again in 1970.
static void cutThePower() {
    xSemaphoreGive(operationMutex());
    authority = {};
    mockMonotonicMs = 0;
    mockSystemMs = 900;
}

void a_restart_in_the_middle_of_a_time_check_does_not_keep_the_hint() {
    for (const int64_t hint : {int64_t(1789500000000), int64_t(1788799999000),
                               int64_t(1704067200000), int64_t(4102444799999)}) {
        mockSystemMs = 1788800000000;
        mockMonotonicMs = 100;
        TEST_ASSERT_TRUE(beginTlsClockBootstrap(hint));
        mockSystemMs += 4000;
        mockMonotonicMs += 4000;
        TEST_ASSERT_EQUAL_INT64(1788800004000, applicationMs());
        restartTheBox();
        // The box's own clock, with the time the check and the restart took.
        TEST_ASSERT_EQUAL_INT64(1788800005300, applicationMs());
        TEST_ASSERT_EQUAL_INT64(1788800005300, mockSystemMs);
    }
}

void a_box_that_slept_through_its_time_check_keeps_its_clock() {
    mockSystemMs = 1788800000000;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(1789500000000));
    restartTheBox(4 * 3600 * 1000);
    TEST_ASSERT_EQUAL_INT64(1788814400000, applicationMs());
}

void a_clock_that_was_never_set_stays_unset() {
    mockSystemMs = 12000;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(1789500000000));
    restartTheBox();
    TEST_ASSERT_EQUAL_INT64(13300, applicationMs());
}

// Dates before and after the box's own: a note that is left behind shows with
// one or the other.
const std::initializer_list<int64_t> kHints = {1704067200000, 1789500000000};

void a_restart_after_the_time_check_changes_nothing() {
    for (const int64_t hint : kHints) {
        mockSystemMs = 12000;
        TEST_ASSERT_TRUE(beginTlsClockBootstrap(hint));
        TEST_ASSERT_TRUE(finishTlsClockBootstrap(1788900000000));
        restartTheBox();
        TEST_ASSERT_EQUAL_INT64(1788900001300, applicationMs());
        TEST_ASSERT_TRUE(beginTlsClockBootstrap(hint));
        TEST_ASSERT_FALSE(finishTlsClockBootstrap(0));
        restartTheBox();
        TEST_ASSERT_EQUAL_INT64(1788900002600, applicationMs());
        // A check without a hint leaves the clock alone as well.
        TEST_ASSERT_TRUE(beginTlsClockBootstrap(0));
        restartTheBox();
        TEST_ASSERT_EQUAL_INT64(1788900003900, applicationMs());
    }
}

void a_second_restart_changes_nothing_more() {
    for (const int64_t hint : kHints) {
        mockSystemMs = 1788800000000;
        TEST_ASSERT_TRUE(beginTlsClockBootstrap(hint));
        restartTheBox();
        restartTheBox();
        TEST_ASSERT_EQUAL_INT64(1788800002600, applicationMs());
    }
}

void a_loss_of_power_leaves_the_clock_unset() {
    mockSystemMs = 1788800000000;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(1789500000000));
    cutThePower();
    settleClockAfterRestart();
    TEST_ASSERT_EQUAL_INT64(900, applicationMs());
}

void what_the_memory_holds_after_a_loss_of_power_is_no_note() {
    mockSystemMs = 900;
    for (const uint32_t state : {uint32_t(0), uint32_t(1), kHintOnClock, kChanging}) {
        clockNote.state = state;
        clockNote.ownMs = 1788800000000;
        clockNote.hintMs = 7;
        clockNote.seal = 0x5A5A5A5A;
        settleClockAfterRestart();
        TEST_ASSERT_EQUAL_INT64(900, applicationMs());
    }
}

// The moment between the note and the clock, before and after the check: which
// date the clock reads cannot be told, so it counts for nothing.
void a_clock_that_was_just_being_set_counts_as_unset() {
    mockSystemMs = 1788800000000;
    TEST_ASSERT_TRUE(beginTlsClockBootstrap(1704067200000));
    clockNote.state = kChanging;
    restartTheBox();
    TEST_ASSERT_LESS_THAN_INT64(1704067200000, applicationMs());
}

// The clock of a start that found it in the wrong place, for example.
void a_clock_before_1970_counts_as_unset() {
    for (const int64_t wrong : {int64_t(-1), int64_t(-2147483648000)}) {
        mockSystemMs = wrong;
        settleClockAfterRestart();
        TEST_ASSERT_EQUAL_INT64(0, applicationMs());
    }
    mockSystemMs = 0;
    settleClockAfterRestart();
    TEST_ASSERT_EQUAL_INT64(0, applicationMs());
}

// Away from the start of the memory, where ESP-IDF keeps the clock itself.
void the_note_stands_at_the_end_of_the_memory() {
    TEST_ASSERT_EQUAL_PTR(rtcMemory + sizeof(rtcMemory), &clockNote + 1);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(unauthenticated_sntp_does_not_change_clock);
    RUN_TEST(failed_https_restores_clock_without_exposing_hint);
    RUN_TEST(authenticated_time_is_applied_once_and_late_sntp_is_only_a_hint);
    RUN_TEST(concurrent_bootstrap_cannot_capture_another_callers_hint);
    RUN_TEST(correction_snapshot_survives_a_competing_sync_after_tls_finishes);
    RUN_TEST(a_restart_in_the_middle_of_a_time_check_does_not_keep_the_hint);
    RUN_TEST(a_box_that_slept_through_its_time_check_keeps_its_clock);
    RUN_TEST(a_clock_that_was_never_set_stays_unset);
    RUN_TEST(a_restart_after_the_time_check_changes_nothing);
    RUN_TEST(a_second_restart_changes_nothing_more);
    RUN_TEST(a_loss_of_power_leaves_the_clock_unset);
    RUN_TEST(what_the_memory_holds_after_a_loss_of_power_is_no_note);
    RUN_TEST(a_clock_that_was_just_being_set_counts_as_unset);
    RUN_TEST(a_clock_before_1970_counts_as_unset);
    RUN_TEST(the_note_stands_at_the_end_of_the_memory);
    return UNITY_END();
}
