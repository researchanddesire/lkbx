#include <unity.h>

#include "../../src/utils/consoleDrain.h"

void setUp() {}
void tearDown() {}

namespace {
constexpr size_t kQueue = 2048;

// A queue the PC empties by `perMs` bytes in every millisecond that passes,
// unless the driver has stopped sending.
struct Console {
    size_t queued;
    size_t perMs;
    uint32_t stopsAfterMs = UINT32_MAX;
    uint32_t paused = 0;
    uint32_t restarts = 0;

    bool wait(ConsoleDrain& drain) {
        return drain.wait(
            kQueue, [this]() { return kQueue - queued; },
            [this]() {
                if (paused++ < stopsAfterMs) queued -= queued < perMs ? queued : perMs;
            },
            [this]() {
                ++restarts;
                stopsAfterMs = UINT32_MAX;
            });
    }
};
}  // namespace

void test_an_empty_queue_is_not_waited_for() {
    ConsoleDrain drain;
    Console console{0, 64};
    TEST_ASSERT_TRUE(console.wait(drain));
    TEST_ASSERT_EQUAL_UINT32(0, console.paused);
}

// The fault: a log that follows while the record is still leaving the queue
// can cut a piece out of it. One byte left is not empty.
void test_the_wait_ends_when_the_last_byte_has_left() {
    ConsoleDrain drain;
    Console console{400, 64};
    TEST_ASSERT_TRUE(console.wait(drain));
    TEST_ASSERT_EQUAL_UINT32(7, console.paused);
    TEST_ASSERT_EQUAL(0, console.queued);
    TEST_ASSERT_EQUAL_UINT32(0, console.restarts);
}

// Seen on the R2: the driver stopped in the middle of a record, the wait ran out,
// and the log that started it again cut the record.
void test_a_driver_that_stopped_sending_is_started_again() {
    ConsoleDrain drain;
    Console console{400, 64, 3};
    TEST_ASSERT_TRUE(console.wait(drain));
    TEST_ASSERT_EQUAL_UINT32(1, console.restarts);
    TEST_ASSERT_LESS_THAN_UINT32(ConsoleDrain::kStillMs + 10, console.paused);
}

void test_a_queue_nobody_reads_is_given_up() {
    ConsoleDrain drain;
    Console console{kQueue, 0};
    TEST_ASSERT_FALSE(console.wait(drain));
    TEST_ASSERT_EQUAL_UINT32(ConsoleDrain::kLimitMs, console.paused);
}

// Without a cable the box is held up once, not at every heartbeat.
void test_a_queue_nobody_reads_is_waited_for_once() {
    ConsoleDrain drain;
    Console console{kQueue, 0};
    console.wait(drain);
    console.paused = 0;
    TEST_ASSERT_FALSE(console.wait(drain));
    TEST_ASSERT_FALSE(console.wait(drain));
    TEST_ASSERT_EQUAL_UINT32(0, console.paused);
}

void test_a_reader_that_comes_back_is_waited_for_again() {
    ConsoleDrain drain;
    Console console{kQueue, 0};
    console.wait(drain);
    console.queued = 0;
    TEST_ASSERT_TRUE(console.wait(drain));
    console.queued = 400;
    console.perMs = 64;
    console.paused = 0;
    TEST_ASSERT_TRUE(console.wait(drain));
    TEST_ASSERT_EQUAL_UINT32(7, console.paused);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_an_empty_queue_is_not_waited_for);
    RUN_TEST(test_the_wait_ends_when_the_last_byte_has_left);
    RUN_TEST(test_a_driver_that_stopped_sending_is_started_again);
    RUN_TEST(test_a_queue_nobody_reads_is_given_up);
    RUN_TEST(test_a_queue_nobody_reads_is_waited_for_once);
    RUN_TEST(test_a_reader_that_comes_back_is_waited_for_again);
    return UNITY_END();
}
