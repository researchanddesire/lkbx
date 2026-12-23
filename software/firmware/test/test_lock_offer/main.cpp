#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"

using namespace sml;

// One offer can send LockOffered twice, and a press of Accept or Decline can
// get its turn between the two (rad-app#3630). The offer rows below are the
// exact fragment LKBX::InnerStateMachine includes, with the motor replaced by
// counters.

namespace {

enum class Session { NONE, PENDING, LOCKED, ABANDONED };

struct Box {
    Session session = Session::NONE;  // the stored session (session/lockState)
    int opens = 0;
    int closes = 0;
    int breaksCleared = 0;
    int offerPages = 0;

    // As saveState: the offer is stored before the event is sent.
    void storeOffer() { session = Session::PENDING; }
};

struct Fixture {
    auto operator()() const {
        // Guard.h: reads the stored session each time.
        auto isLockOffered = [](Box& b) {
            return b.session == Session::PENDING;
        };
        auto clearActiveBreak = [](Box& b) { ++b.breaksCleared; };
        auto movePaddleToUnlock = [](Box& b) { ++b.opens; };
        auto drawAcceptLockQR = [](Box& b) { ++b.offerPages; };
        // Actions.h: the guard stores the accepted session.
        auto acceptOfferedLockSession = [](Box& b) {
            if (b.session != Session::PENDING) return false;
            b.session = Session::LOCKED;
            return true;
        };
        auto lockTimerAction = [](Box& b) { ++b.closes; };
        auto declineLockAction = [](Box& b) {
            if (b.session == Session::PENDING) b.session = Session::ABANDONED;
        };
        return make_transition_table(
            *"fixture"_s + done = "fixture"_s,
#include "../../src/state/LockOfferTransitions.inc"
            "acceptLock"_s + on_entry<_> / drawAcceptLockQR,
            "acceptLock"_s + buttonPress[acceptOfferedLockSession] / lockTimerAction = "locking"_s,
            "acceptLock"_s + backPress / declineLockAction = "home.idle"_s,
            "acceptLock"_s + lockOffered / drawAcceptLockQR,
            "locking"_s + done = "locking.preflight"_s,
            "locking.preflight"_s + done = "locked.timer"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

template <class Name>
void assertTakesOnlyAnOpenOffer(front::state<Name> page) {
    const char* name = Name::c_str();
    for (const Session answered :
         {Session::NONE, Session::LOCKED, Session::ABANDONED}) {
        Box box;
        box.session = answered;
        Machine machine{box};
        machine.set_current_states(page);
        TEST_ASSERT_FALSE(machine.process_event(LockOffered{}));
        TEST_ASSERT_TRUE_MESSAGE(machine.is(page), name);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, box.opens, name);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, box.breaksCleared, name);
    }
    Box box;
    box.storeOffer();
    Machine machine{box};
    machine.set_current_states(page);
    TEST_ASSERT_TRUE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE_MESSAGE(machine.is("acceptLock"_s), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, box.opens, name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, box.breaksCleared, name);
}

template <class... States>
void assertEachTakesOnlyAnOpenOffer(States... pages) {
    (assertTakesOnlyAnOpenOffer(pages), ...);
}

}  // namespace

void setUp() {}
void tearDown() {}

// The order on the Test Rig's R8 unit, 2026-12-23: the offer page came up,
// Accept closed the paddle, and the second event opened it again.
void test_a_late_second_event_leaves_an_accepted_lock_closed() {
    Box box;
    Machine machine{box};
    machine.set_current_states("home.idle"_s);
    box.storeOffer();
    TEST_ASSERT_TRUE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
    TEST_ASSERT_EQUAL_INT(1, box.opens);

    TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(1, box.closes);

    TEST_ASSERT_FALSE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(1, box.opens);
    TEST_ASSERT_EQUAL_INT(1, box.offerPages);

    // Later still, the box has gone on to its check and its locked page.
    machine.process_event(Done{});
    TEST_ASSERT_FALSE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE(machine.is("locking.preflight"_s));
    machine.process_event(Done{});
    TEST_ASSERT_FALSE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE(machine.is("locked.timer"_s));
    TEST_ASSERT_EQUAL_INT(1, box.opens);
}

void test_a_late_second_event_does_not_bring_a_declined_offer_back() {
    Box box;
    Machine machine{box};
    machine.set_current_states("home.idle"_s);
    box.storeOffer();
    machine.process_event(LockOffered{});
    machine.process_event(BackPress{});
    TEST_ASSERT_TRUE(machine.is("home.idle"_s));
    TEST_ASSERT_FALSE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE(machine.is("home.idle"_s));
    TEST_ASSERT_EQUAL_INT(1, box.offerPages);
}

void test_a_second_event_before_the_answer_only_draws_the_page_again() {
    Box box;
    Machine machine{box};
    machine.set_current_states("home.idle"_s);
    box.storeOffer();
    machine.process_event(LockOffered{});
    TEST_ASSERT_TRUE(machine.process_event(LockOffered{}));
    TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
    TEST_ASSERT_EQUAL_INT(1, box.opens);
    TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
}

// Another session offered while the box is still closing for the last one.
void test_a_new_offer_while_locking_still_opens_the_offer_page() {
    for (const bool inPreflight : {false, true}) {
        Box box;
        Machine machine{box};
        machine.set_current_states("home.idle"_s);
        box.storeOffer();
        machine.process_event(LockOffered{});
        machine.process_event(ButtonPress{});
        if (inPreflight) machine.process_event(Done{});

        box.storeOffer();
        TEST_ASSERT_TRUE(machine.process_event(LockOffered{}));
        TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
        TEST_ASSERT_EQUAL_INT(2, box.opens);
        TEST_ASSERT_EQUAL_INT(2, box.offerPages);
        TEST_ASSERT_TRUE(machine.process_event(ButtonPress{}));
        TEST_ASSERT_TRUE(machine.is("locking"_s));
        TEST_ASSERT_EQUAL_INT(2, box.closes);
    }
}

void test_every_page_takes_an_offer_only_while_it_is_open() {
    assertEachTakesOnlyAnOpenOffer(
        "home.idle"_s, "home.settings"_s, "enrolInAlpha"_s, "pairing"_s,
        "pairing.wifi"_s, "blePairing"_s, "bleForget"_s, "bleForget.done"_s,
        "home.sleep"_s, "timer"_s, "permalock.confirm"_s, "wmConfig"_s,
        "wmConfig.error"_s, "update.wifi"_s);
    assertEachTakesOnlyAnOpenOffer(
        "locking"_s, "locking.preflight"_s, "locking.errorLock"_s,
        "locking.errorBackplate"_s, "locked"_s, "locked.timer"_s,
        "locked.ready"_s, "locked.ready.addTime"_s, "locked.breaking"_s,
        "locked.breakPreflight"_s, "locked.breakError"_s,
        "locked.breakCooldown"_s, "locked.break"_s, "lockMenu"_s,
        "lockMenu.wifi"_s, "lockMenu.sleep"_s, "lockMenu.vote"_s,
        "emergency.unlock"_s);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_late_second_event_leaves_an_accepted_lock_closed);
    RUN_TEST(test_a_late_second_event_does_not_bring_a_declined_offer_back);
    RUN_TEST(test_a_second_event_before_the_answer_only_draws_the_page_again);
    RUN_TEST(test_a_new_offer_while_locking_still_opens_the_offer_page);
    RUN_TEST(test_every_page_takes_an_offer_only_while_it_is_open);
    return UNITY_END();
}
