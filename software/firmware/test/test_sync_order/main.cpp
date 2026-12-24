#include "../../src/utils/syncOrder.h"

#include <ArduinoJson.h>
#include <unity.h>

using syncOrder::Tracker;
using syncOrder::Verdict;

static const char* kHeld = "6f1c2a4e-7d3b-4f0a-9b1e-2c5d8a7e4f10";
static const char* kOther = "0b9e8d7c-6a5f-4e3d-8c2b-1a0f9e8d7c6b";
static const uint64_t kAccepted = 1798012800000ULL;

void setUp(void) {}
void tearDown(void) {}

void test_an_overtaken_sync_does_not_undo_the_newer_one(void) {
    // The wearer accepts a Chaster lock. The dashboard says "locked, still
    // frozen" and 300 ms later "locked", and the second arrives first.
    Tracker order;
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted + 300, kHeld));
    TEST_ASSERT_EQUAL(Verdict::IGNORE, order.take(kAccepted, kHeld));
    // The next change is taken as always.
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted + 60000, kHeld));
}

void test_syncs_that_arrive_in_order_are_all_taken(void) {
    Tracker order;
    for (uint64_t step = 0; step < 5; ++step) {
        TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted + step * 200, kHeld));
    }
}

void test_an_overtaken_sync_does_not_move_the_mark_back(void) {
    Tracker order;
    order.take(kAccepted + 900, kHeld);
    TEST_ASSERT_EQUAL(Verdict::IGNORE, order.take(kAccepted, kHeld));
    TEST_ASSERT_EQUAL(Verdict::IGNORE, order.take(kAccepted + 600, kHeld));
}

void test_an_overtaken_sync_for_another_session_is_confirmed(void) {
    // One session ended while the next was offered, and the offer arrives
    // last. Dropping it would lose the offer, so the box asks.
    Tracker order;
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted + 40, kHeld));
    TEST_ASSERT_EQUAL(Verdict::CONFIRM, order.take(kAccepted, kOther));
    // Asking says nothing about the age of what the box already has.
    TEST_ASSERT_EQUAL(Verdict::IGNORE, order.take(kAccepted + 39, kHeld));
}

void test_the_order_counts_across_sessions(void) {
    // A sync for the session before the newest one is an old offer.
    Tracker order;
    order.take(kAccepted, kHeld);
    order.take(kAccepted + 500, kOther);
    TEST_ASSERT_EQUAL(Verdict::CONFIRM, order.take(kAccepted + 100, kHeld));
    TEST_ASSERT_EQUAL(Verdict::IGNORE, order.take(kAccepted + 100, kOther));
}

void test_a_sync_that_names_no_session_is_confirmed(void) {
    Tracker order;
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted + 40, ""));
    TEST_ASSERT_EQUAL(Verdict::CONFIRM, order.take(kAccepted, ""));
    TEST_ASSERT_EQUAL(Verdict::CONFIRM, order.take(kAccepted, nullptr));
}

void test_two_syncs_of_the_same_millisecond_are_both_taken(void) {
    // Which one is newer cannot be told, so the last to arrive counts.
    Tracker order;
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted, kHeld));
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(kAccepted, kHeld));
}

void test_plain_messages_are_taken_as_before(void) {
    // A box that holds no key gets plain JSON, which has no signed time.
    Tracker order;
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(0, kHeld));
    order.take(kAccepted, kHeld);
    TEST_ASSERT_EQUAL(Verdict::APPLY, order.take(0, kHeld));
    TEST_ASSERT_EQUAL(Verdict::IGNORE, order.take(kAccepted - 1, kHeld));
}

void test_a_session_name_that_does_not_fit_is_confirmed(void) {
    const char* longName =
        "6f1c2a4e-7d3b-4f0a-9b1e-2c5d8a7e4f10-6f1c2a4e-7d3b-4f0a";
    Tracker order;
    order.take(kAccepted + 40, longName);
    TEST_ASSERT_EQUAL(Verdict::CONFIRM, order.take(kAccepted, longName));
}

void test_the_session_is_read_as_the_handler_reads_it(void) {
    Tracker order;
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(
        doc, "{\"type\":\"sync\",\"isFrozen\":false,"
             "\"sessionId\":\"6f1c2a4e-7d3b-4f0a-9b1e-2c5d8a7e4f10\"}"));
    TEST_ASSERT_EQUAL(Verdict::APPLY,
                      order.take(kAccepted + 300, doc["sessionId"] | ""));
    TEST_ASSERT_FALSE(deserializeJson(
        doc, "{\"type\":\"sync\",\"isFrozen\":true,"
             "\"sessionId\":\"6f1c2a4e-7d3b-4f0a-9b1e-2c5d8a7e4f10\"}"));
    TEST_ASSERT_EQUAL(Verdict::IGNORE,
                      order.take(kAccepted, doc["sessionId"] | ""));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_overtaken_sync_does_not_undo_the_newer_one);
    RUN_TEST(test_syncs_that_arrive_in_order_are_all_taken);
    RUN_TEST(test_an_overtaken_sync_does_not_move_the_mark_back);
    RUN_TEST(test_an_overtaken_sync_for_another_session_is_confirmed);
    RUN_TEST(test_the_order_counts_across_sessions);
    RUN_TEST(test_a_sync_that_names_no_session_is_confirmed);
    RUN_TEST(test_two_syncs_of_the_same_millisecond_are_both_taken);
    RUN_TEST(test_plain_messages_are_taken_as_before);
    RUN_TEST(test_a_session_name_that_does_not_fit_is_confirmed);
    RUN_TEST(test_the_session_is_read_as_the_handler_reads_it);
    return UNITY_END();
}
