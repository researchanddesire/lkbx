#include <unity.h>

#include "../../src/utils/setupNetwork.h"

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t kSettle = setupNetwork::kSettleMs;
constexpr uint32_t kLimitMs = setupNetwork::kUnattendedS * 1000;

// The setup network with WiFiManager's own clock (configPortalHasTimeout), for
// a page that no phone asks for: without a limit the clock starts over.
struct Network {
    OpenSetupNetwork network;
    uint32_t startMs;
    bool open = true;
    explicit Network(uint32_t nowMs, uint32_t touchedMs)
        : network(touchedMs), startMs(nowMs) {}
    void pass(uint32_t nowMs, uint32_t touchedMs) {
        if (!open) return;
        const uint32_t limitMs = network.timeLimitS(touchedMs) * 1000;
        if (limitMs == 0) {
            startMs = nowMs;
            return;
        }
        if (nowMs > startMs + limitMs) open = false;
    }
};
}  // namespace

// A box nobody uses must not keep an open network on, nor stay off the
// broker.
void test_the_network_closes_when_nobody_uses_it() {
    TEST_ASSERT_EQUAL_UINT32(400000, kLimitMs);
    Network box(5000, 4000);
    uint32_t now = 5000;
    for (; now <= 5000 + kLimitMs; now += 50) box.pass(now, 4000);
    TEST_ASSERT_TRUE(box.open);
    box.pass(now, 4000);
    TEST_ASSERT_FALSE(box.open);
}

// The fault: the limit ran from the moment the page had opened, whatever
// happened at the box, so the network went away under somebody reading it.
void test_every_touch_starts_the_time_limit_over() {
    Network box(0, 0);
    uint32_t touched = 0;
    for (uint32_t now = 0; now < 3600000; now += 50) {
        if (now % 390000 == 0) touched = now;
        box.pass(now, touched);
        TEST_ASSERT_TRUE(box.open);
    }
    // And then nobody comes back.
    for (uint32_t now = 3600000; now < touched + kLimitMs; now += 50) {
        box.pass(now, touched);
        TEST_ASSERT_TRUE(box.open);
    }
    box.pass(touched + kLimitMs + 100, touched);
    TEST_ASSERT_FALSE(box.open);
}

void test_a_touch_opens_a_closed_network_again() {
    ClosedSetupPage page;
    page.closed(1000);
    TEST_ASSERT_TRUE(page.isClosed());
    // Nobody has touched the box since.
    TEST_ASSERT_FALSE(page.openAgain(1000, 1000));
    TEST_ASSERT_FALSE(page.openAgain(1000, 900000));
    TEST_ASSERT_TRUE(page.openAgain(900000, 900000 + kSettle));
    page.done();
    TEST_ASSERT_FALSE(page.isClosed());
    TEST_ASSERT_FALSE(page.openAgain(950000, 990000));
}

// Closing takes WiFiManager more than a second. Somebody who comes back in
// that second must not have to touch the box twice.
void test_a_touch_while_the_network_closes_counts() {
    Network box(0, 0);
    box.pass(kLimitMs + 50, 0);
    TEST_ASSERT_FALSE(box.open);
    const uint32_t touched = kLimitMs + 600;
    ClosedSetupPage page;
    page.closed(box.network.touchedMs());
    TEST_ASSERT_TRUE(page.openAgain(touched, touched + 700));
}

// Back and Continue are touches too. They leave the page at once, so the
// caller finds no setup page any more when the wait is over.
void test_a_press_gets_the_time_to_leave_the_page() {
    ClosedSetupPage page;
    page.closed(1000);
    TEST_ASSERT_FALSE(page.openAgain(5000, 5000));
    TEST_ASSERT_FALSE(page.openAgain(5000, 5000 + kSettle - 1));
    TEST_ASSERT_TRUE(page.openAgain(5000, 5000 + kSettle));
}

void test_a_network_that_is_on_is_left_alone() {
    ClosedSetupPage page;
    TEST_ASSERT_FALSE(page.isClosed());
    TEST_ASSERT_FALSE(page.openAgain(5000, 60000));
}

void test_the_wait_survives_the_millisecond_counter_wrapping() {
    ClosedSetupPage page;
    page.closed(UINT32_MAX - 5000);
    const uint32_t touched = UINT32_MAX - 100;
    TEST_ASSERT_FALSE(page.openAgain(touched, UINT32_MAX));
    TEST_ASSERT_TRUE(page.openAgain(touched, touched + kSettle));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_network_closes_when_nobody_uses_it);
    RUN_TEST(test_every_touch_starts_the_time_limit_over);
    RUN_TEST(test_a_touch_opens_a_closed_network_again);
    RUN_TEST(test_a_touch_while_the_network_closes_counts);
    RUN_TEST(test_a_press_gets_the_time_to_leave_the_page);
    RUN_TEST(test_a_network_that_is_on_is_left_alone);
    RUN_TEST(test_the_wait_survives_the_millisecond_counter_wrapping);
    return UNITY_END();
}
