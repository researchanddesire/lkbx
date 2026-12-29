#include <initializer_list>

#include "unity.h"
#include "../../src/utils/offeredLock.h"
void setUp() {}
void tearDown() {}

void test_acceptance_starts_full_duration_after_waiting() {
    const uint64_t received = 1789188000000ULL;
    const uint64_t accepted = received + 120000;
    TEST_ASSERT_EQUAL_UINT64(accepted + 600000, acceptedOfferDeadline(true, accepted, 600000));
    TEST_ASSERT_EQUAL_UINT64(0, acceptedOfferDeadline(false, accepted, 600000));
}
void test_invalid_offer_cannot_start_a_timer() {
    TEST_ASSERT_EQUAL_UINT64(0, acceptedOfferDeadline(true, 0, 600000));
    TEST_ASSERT_EQUAL_UINT64(0, acceptedOfferDeadline(true, 1789188000000ULL, 0));
    TEST_ASSERT_EQUAL_UINT64(0, acceptedOfferDeadline(true, UINT64_MAX - 100, 600000));
}
void test_retries_preserve_decisions_but_new_sessions_are_offered() {
    TEST_ASSERT_TRUE(preserveOfferedDecision(true, true, false));
    TEST_ASSERT_TRUE(preserveOfferedDecision(true, false, true));
    TEST_ASSERT_FALSE(preserveOfferedDecision(false, true, false));
    TEST_ASSERT_FALSE(preserveOfferedDecision(false, false, true));
    TEST_ASSERT_FALSE(preserveOfferedDecision(true, false, false));
}
void test_five_minute_timeout_across_millis_rollover() {
    const uint32_t start = UINT32_MAX - 100000;
    TEST_ASSERT_FALSE(offeredLockTimedOut(start, start + 299999));
    TEST_ASSERT_TRUE(offeredLockTimedOut(start, start + 300000));
}
// The page can come up under a finger that is already on its way down.
void test_an_offer_is_read_before_it_is_accepted() {
    for (const uint32_t start : {uint32_t(5000), UINT32_MAX - 300}) {
        const uint32_t shown = offerShownAt(true, start);
        TEST_ASSERT_FALSE(offerReadable(shown, start));
        TEST_ASSERT_FALSE(offerReadable(shown, start + kOfferReadMs - 1));
        TEST_ASSERT_TRUE(offerReadable(shown, start + kOfferReadMs));
        TEST_ASSERT_TRUE(offerReadable(shown, start + 5 * 60 * 1000));
        // Drawn once more, it is read once more.
        const uint32_t again = offerShownAt(true, start + 800);
        TEST_ASSERT_FALSE(offerReadable(again, start + kOfferReadMs));
        TEST_ASSERT_TRUE(offerReadable(again, start + 800 + kOfferReadMs));
    }
    // The clock can stand at 0, which means "not on the screen".
    const uint32_t shown = offerShownAt(true, 0);
    TEST_ASSERT_FALSE(offerReadable(shown, 0));
    TEST_ASSERT_FALSE(offerReadable(shown, kOfferReadMs - 2));
    TEST_ASSERT_TRUE(offerReadable(shown, kOfferReadMs));
}
void test_an_offer_nobody_can_see_is_never_accepted() {
    for (const uint32_t now : {uint32_t(0), kOfferReadMs, uint32_t(300000), UINT32_MAX}) {
        TEST_ASSERT_EQUAL_UINT32(0, offerShownAt(false, now));
        TEST_ASSERT_FALSE(offerReadable(offerShownAt(false, now), now));
        TEST_ASSERT_FALSE(offerReadable(0, now));
        TEST_ASSERT_NOT_EQUAL(0, offerShownAt(true, now));
    }
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_an_offer_is_read_before_it_is_accepted);
    RUN_TEST(test_an_offer_nobody_can_see_is_never_accepted);
    RUN_TEST(test_acceptance_starts_full_duration_after_waiting);
    RUN_TEST(test_invalid_offer_cannot_start_a_timer);
    RUN_TEST(test_retries_preserve_decisions_but_new_sessions_are_offered);
    RUN_TEST(test_five_minute_timeout_across_millis_rollover);
    return UNITY_END();
}
