#include <unity.h>

#include "../../src/utils/heldLock.h"
#include "../../src/utils/motorWatch.h"
#include "../../src/utils/naturalUnlock.h"
#include "../../src/utils/openedPaddle.h"

void setUp() {}
void tearDown() {}

namespace {
    // A box whose paddle takes 400 ms to open, with the motor's own watch of
    // the movement and the check two seconds after its start, as
    // Motor::unlock and LKBX::startPreflight put them together.
    struct Box {
        openedPaddle::Watch watch;
        int movement = 0;
        bool locked = true;  // the stored lock

        // Milliseconds after the unlock. -1: never.
        int opensAtMs = 400;
        int backplateOffAtMs = -1;
        int closesAgainAtMs = -1;
        // How many sensors see the backplate's magnets once it is off.
        int backplateMagnets = 2;

        static bool isPast(int atMs, int nowMs) {
            return atMs >= 0 && nowMs >= atMs;
        }
        int magnetsAt(int ms) const {
            const bool isOpen =
                isPast(opensAtMs, ms) && !isPast(closesAgainAtMs, ms);
            // The three sensors let go of the paddle one after the other.
            if (!isOpen) return isPast(opensAtMs - 100, ms) &&
                                        !isPast(closesAgainAtMs, ms)
                                    ? 1
                                    : 3;
            return isPast(backplateOffAtMs, ms) ? backplateMagnets : 0;
        }
        bool readsClosedAt(int ms) const { return magnetsAt(ms) >= 2; }

        void unlock() {
            watch.begin(++movement);
            int nowMs = 0;
            auto look = [&]() {
                nowMs += motorWatch::kStepMs;
                watch.look(movement, magnetsAt(nowMs) > 0);
            };
            // Motor::waitForUnlock, then the current watch.
            while (nowMs < 2000) {
                look();
                if (!readsClosedAt(nowMs)) break;
            }
            motorWatch::run([&]() { return movement; }, look,
                            []() { return 20.0f; }, []() {});
        }

        bool checkReadsClosed(int ms = 2000) const {
            const bool backplateOn = !isPast(backplateOffAtMs, ms);
            bool closed = readsClosedAt(ms);
            if (openedPaddle::isBackplatePassing(closed, backplateOn,
                                                 watch.sawOpen(movement))) {
                closed = false;
            }
            return closed;
        }
    };
}  // namespace

void test_an_ordinary_unlock_is_open() {
    Box box;
    box.unlock();
    TEST_ASSERT_TRUE(box.watch.sawOpen(box.movement));
    TEST_ASSERT_FALSE(box.checkReadsClosed());
}

// The wearer pulls the backplate off half a second after the paddle opened,
// and two sensors see its magnets when the check looks.
void test_a_backplate_pulled_off_at_once_is_not_a_closed_paddle() {
    Box box;
    box.backplateOffAtMs = 900;
    box.unlock();
    TEST_ASSERT_TRUE(box.readsClosedAt(2000));
    TEST_ASSERT_FALSE(box.checkReadsClosed());
    // The end of a session's timer: the session is finished.
    TEST_ASSERT_EQUAL(
        naturalUnlock::Check::OPENED,
        naturalUnlock::checkPaddle(true, true, box.checkReadsClosed()));
    // A clear from the dashboard: the box goes home.
    TEST_ASSERT_EQUAL(
        Preflight::PADDLE_OPEN,
        decidePreflight(false, box.checkReadsClosed(), false, false));
}

// A quick wearer has the backplate off 0.2 s after the paddle opened.
void test_two_looks_are_enough() {
    Box box;
    box.backplateOffAtMs = 600;
    box.unlock();
    TEST_ASSERT_FALSE(box.checkReadsClosed());
}

void test_a_stuck_paddle_stays_an_error() {
    Box box;
    box.opensAtMs = -1;
    box.unlock();
    TEST_ASSERT_TRUE(box.checkReadsClosed());
    // Also when the backplate's own sensors say that it is off.
    box.backplateOffAtMs = 1000;
    box.unlock();
    TEST_ASSERT_TRUE(box.checkReadsClosed());
}

// Under a backplate that is still on, a paddle that reads closed may really
// have shut the box again.
void test_a_paddle_that_falls_shut_under_the_backplate_stays_an_error() {
    Box box;
    box.closesAgainAtMs = 1200;
    box.unlock();
    TEST_ASSERT_TRUE(box.watch.sawOpen(box.movement));
    TEST_ASSERT_TRUE(box.checkReadsClosed());
}

// One sensor lets go for a moment, or the paddle stops short of its end.
void test_one_look_or_a_paddle_on_its_way_is_not_open() {
    openedPaddle::Watch watch;
    watch.begin(1);
    watch.look(1, true);
    watch.look(1, false);
    watch.look(1, true);
    watch.look(1, false);
    TEST_ASSERT_FALSE(watch.sawOpen(1));
    watch.look(1, false);
    TEST_ASSERT_TRUE(watch.sawOpen(1));
    // What passes the sensors later takes nothing back.
    watch.look(1, true);
    TEST_ASSERT_TRUE(watch.sawOpen(1));
}

// A later movement, whichever way, has to be seen for itself.
void test_a_later_movement_starts_again() {
    openedPaddle::Watch watch;
    TEST_ASSERT_FALSE(watch.sawOpen(0));
    watch.begin(1);
    watch.look(1, false);
    watch.look(1, false);
    TEST_ASSERT_TRUE(watch.sawOpen(1));

    // Motor::lock counts the movement and begins no watch.
    watch.look(2, false);
    watch.look(2, false);
    TEST_ASSERT_FALSE(watch.sawOpen(2));

    watch.begin(3);
    TEST_ASSERT_FALSE(watch.sawOpen(1));
    TEST_ASSERT_FALSE(watch.sawOpen(3));
    // The late look of an older movement is not one of this movement's.
    watch.look(1, false);
    watch.look(3, false);
    TEST_ASSERT_FALSE(watch.sawOpen(3));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_an_ordinary_unlock_is_open);
    RUN_TEST(test_a_backplate_pulled_off_at_once_is_not_a_closed_paddle);
    RUN_TEST(test_two_looks_are_enough);
    RUN_TEST(test_a_stuck_paddle_stays_an_error);
    RUN_TEST(test_a_paddle_that_falls_shut_under_the_backplate_stays_an_error);
    RUN_TEST(test_one_look_or_a_paddle_on_its_way_is_not_open);
    RUN_TEST(test_a_later_movement_starts_again);
    return UNITY_END();
}
