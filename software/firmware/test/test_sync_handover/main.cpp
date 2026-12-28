// What a dashboard message makes the box do, handed from the MQTT task to the
// delay task (utils/syncHandover.h). Runs on the host.

#include <unity.h>

#include <atomic>
#include <thread>

#include "../../src/utils/syncHandover.h"

void setUp() {}
void tearDown() {}

void test_nothing_waits_at_first() {
    SyncHandover handover;
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::NONE);
    TEST_ASSERT_FALSE(handover.restartDue());
}

void test_a_step_is_handed_out_once() {
    SyncHandover handover;
    TEST_ASSERT_TRUE(handover.put(SyncEffect::BREAK));
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::BREAK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::NONE);
}

void test_every_step_arrives_as_the_one_it_was() {
    const SyncEffect steps[] = {SyncEffect::TIMER_META, SyncEffect::MOTOR_LOCK,
                                SyncEffect::MOTOR_UNLOCK, SyncEffect::OFFER,
                                SyncEffect::BREAK};
    for (const SyncEffect step : steps) {
        SyncHandover handover;
        TEST_ASSERT_TRUE(handover.put(step));
        TEST_ASSERT_TRUE(handover.take() == step);
    }
}

void test_a_message_that_changes_nothing_leaves_no_step() {
    SyncHandover handover;
    TEST_ASSERT_TRUE(handover.put(SyncEffect::OFFER));
    TEST_ASSERT_TRUE(handover.put(SyncEffect::NONE));
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::OFFER);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::NONE);
}

void test_steps_are_carried_out_in_the_order_they_came() {
    // The dashboard ends a session and offers the next one while the paddle
    // is still moving for the break before.
    SyncHandover handover;
    handover.put(SyncEffect::BREAK);
    handover.put(SyncEffect::MOTOR_LOCK);
    handover.put(SyncEffect::MOTOR_UNLOCK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::BREAK);
    handover.put(SyncEffect::OFFER);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::MOTOR_LOCK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::MOTOR_UNLOCK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::OFFER);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::NONE);
}

void test_the_same_step_twice_in_a_row_waits_once() {
    // Five changes of the end while the paddle moves: the page is drawn once,
    // from the end that is stored by then.
    SyncHandover handover;
    for (int i = 0; i < 5; i++) {
        TEST_ASSERT_TRUE(handover.put(SyncEffect::TIMER_META));
    }
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::TIMER_META);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::NONE);
}

void test_a_step_that_comes_back_later_is_carried_out_again() {
    SyncHandover handover;
    handover.put(SyncEffect::MOTOR_LOCK);
    handover.put(SyncEffect::BREAK);
    handover.put(SyncEffect::MOTOR_LOCK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::MOTOR_LOCK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::BREAK);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::MOTOR_LOCK);

    // One that arrives while the same step is being carried out counts too:
    // the session may have changed after that step had read it.
    handover.put(SyncEffect::TIMER_META);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::TIMER_META);
    handover.put(SyncEffect::TIMER_META);
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::TIMER_META);
}

void test_a_full_row_loses_its_oldest_step() {
    SyncHandover handover;
    TEST_ASSERT_TRUE(handover.put(SyncEffect::BREAK));
    for (int i = 1; i < SyncHandover::kPlaces; i++) {
        TEST_ASSERT_TRUE(handover.put(i % 2 != 0 ? SyncEffect::MOTOR_LOCK
                                                 : SyncEffect::OFFER));
    }
    TEST_ASSERT_FALSE(handover.put(SyncEffect::MOTOR_UNLOCK));

    TEST_ASSERT_TRUE(handover.take() == SyncEffect::MOTOR_LOCK);
    SyncEffect last = SyncEffect::NONE;
    int left = 0;
    for (SyncEffect step = handover.take(); step != SyncEffect::NONE;
         step = handover.take()) {
        last = step;
        left++;
    }
    TEST_ASSERT_EQUAL(SyncHandover::kPlaces - 1, left);
    TEST_ASSERT_TRUE(last == SyncEffect::MOTOR_UNLOCK);

    // Room again.
    TEST_ASSERT_TRUE(handover.put(SyncEffect::OFFER));
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::OFFER);
}

void test_a_restart_waits_for_the_steps_before_it() {
    // The dashboard unpairs a box: it ends the session, which opens the
    // paddle, and asks for the restart in the next message.
    SyncHandover handover;
    handover.put(SyncEffect::MOTOR_UNLOCK);
    handover.askRestart();
    TEST_ASSERT_FALSE(handover.restartDue());
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::MOTOR_UNLOCK);
    TEST_ASSERT_TRUE(handover.restartDue());
}

void test_a_restart_with_nothing_before_it_is_due_at_once() {
    SyncHandover handover;
    handover.askRestart();
    TEST_ASSERT_TRUE(handover.restartDue());
}

void test_a_break_that_is_over_by_its_turn_opens_nothing() {
    TEST_ASSERT_TRUE(breakStillStands("break"));
    TEST_ASSERT_TRUE(breakStillStands("break_ending"));
    // The wearer has closed the box, or a later message says it is locked.
    TEST_ASSERT_FALSE(breakStillStands("locked"));
    // The session has ended, or the next one is on offer.
    TEST_ASSERT_FALSE(breakStillStands(""));
    TEST_ASSERT_FALSE(breakStillStands("completed"));
    TEST_ASSERT_FALSE(breakStillStands("abandoned"));
    TEST_ASSERT_FALSE(breakStillStands("pending"));
}

void test_two_tasks_lose_nothing_and_keep_the_order() {
    constexpr int kRounds = 100000;
    const SyncEffect steps[] = {SyncEffect::BREAK, SyncEffect::MOTOR_LOCK,
                                SyncEffect::OFFER};
    SyncHandover handover;
    std::atomic<int> taken{0};
    std::atomic<bool> outOfOrder{false};
    std::thread mqttTask([&] {
        for (int i = 0; i < kRounds; i++) {
            // Never more than the places hold, so nothing may fall out.
            while (i - taken.load() >= SyncHandover::kPlaces) {
                std::this_thread::yield();
            }
            if (!handover.put(steps[i % 3])) outOfOrder = true;
        }
    });
    while (taken.load() < kRounds && !outOfOrder.load()) {
        const SyncEffect step = handover.take();
        if (step == SyncEffect::NONE) {
            std::this_thread::yield();
            continue;
        }
        if (step != steps[taken.load() % 3]) outOfOrder = true;
        taken++;
    }
    taken = kRounds;
    mqttTask.join();
    TEST_ASSERT_FALSE(outOfOrder.load());
    TEST_ASSERT_TRUE(handover.take() == SyncEffect::NONE);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_waits_at_first);
    RUN_TEST(test_a_step_is_handed_out_once);
    RUN_TEST(test_every_step_arrives_as_the_one_it_was);
    RUN_TEST(test_a_message_that_changes_nothing_leaves_no_step);
    RUN_TEST(test_steps_are_carried_out_in_the_order_they_came);
    RUN_TEST(test_the_same_step_twice_in_a_row_waits_once);
    RUN_TEST(test_a_step_that_comes_back_later_is_carried_out_again);
    RUN_TEST(test_a_full_row_loses_its_oldest_step);
    RUN_TEST(test_a_restart_waits_for_the_steps_before_it);
    RUN_TEST(test_a_restart_with_nothing_before_it_is_due_at_once);
    RUN_TEST(test_a_break_that_is_over_by_its_turn_opens_nothing);
    RUN_TEST(test_two_tasks_lose_nothing_and_keep_the_order);
    return UNITY_END();
}
