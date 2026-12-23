#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"
#include "../../src/utils/updateCheck.h"

using namespace sml;
using updateCheck::Outcome;

// Settings > Update Device said "You're up to date!" whenever the box could
// not get an answer about updates, not only when none was due (rad-app#3398).
// The rows below are the exact fragment LKBX::InnerStateMachine includes, with
// the drawing and the motor replaced by counters.

void setUp() {}
void tearDown() {}

namespace {

struct Box {
    int checks = 0;       // entries of the Updating page (startUpdate)
    int upToDate = 0;     // "You're up to date!" drawn
    int checkFailed = 0;  // "Update Check Failed" drawn
    int paddleOpens = 0;
    bool offered = true;  // the stored session is an unanswered offer
};

struct Fixture {
    auto operator()() const {
        auto isError = [](ErrorT expected) {
            return [expected](const auto& e) { return e.error == expected; };
        };
        auto isLockOffered = [](Box& b) { return b.offered; };
        auto markBootHttpDone = [](Box&) {};
        auto drawNoUpdateQR = [](Box& b) { ++b.upToDate; };
        auto drawUpdateCheckFailed = [](Box& b) { ++b.checkFailed; };
        auto clearActiveBreak = [](Box&) {};
        auto movePaddleToUnlock = [](Box& b) { ++b.paddleOpens; };
        auto startUpdate = [](Box& b) { ++b.checks; };
        return make_transition_table(
            *"home"_s + buttonPress = "update"_s,
            "update"_s + on_entry<_> / startUpdate,
#include "../../src/state/UpdateResultTransitions.inc"
            "acceptLock"_s + done = "home"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

// What the update task sends when it installs nothing (LKBX::updateTask).
Error resultOf(Outcome outcome) {
    return Error{.error = updateCheck::showsUpToDate(outcome)
                              ? ErrorT::NO_UPDATE_AVAILABLE
                              : ErrorT::UPDATE_CHECK_FAILED};
}

}  // namespace

// --- What a check found -----------------------------------------------------

void test_only_an_answered_check_with_nothing_due_is_up_to_date() {
    TEST_ASSERT_TRUE(updateCheck::classify(true, true, false, false) ==
                     Outcome::UP_TO_DATE);
    TEST_ASSERT_TRUE(updateCheck::showsUpToDate(Outcome::UP_TO_DATE));
    TEST_ASSERT_FALSE(updateCheck::showsUpToDate(Outcome::NO_ANSWER));
    TEST_ASSERT_FALSE(updateCheck::showsUpToDate(Outcome::NOT_VERIFIED));
    TEST_ASSERT_FALSE(updateCheck::showsUpToDate(Outcome::NOT_STARTED));
    TEST_ASSERT_FALSE(updateCheck::showsUpToDate(Outcome::UPDATE_READY));
}

// The bench unit on 13 Dec: the update server could not be reached at all.
void test_no_connection_or_no_answer_is_not_up_to_date() {
    TEST_ASSERT_TRUE(updateCheck::classify(false, false, false, false) ==
                     Outcome::NO_ANSWER);
    TEST_ASSERT_TRUE(updateCheck::classify(true, false, false, false) ==
                     Outcome::NO_ANSWER);
    // Whatever was left from an earlier answer does not count without one.
    TEST_ASSERT_TRUE(updateCheck::classify(true, false, true, true) ==
                     Outcome::NO_ANSWER);
}

// An offer whose signed provenance did not verify is dropped, and the box
// says so instead of claiming there was nothing to install.
void test_a_refused_offer_is_not_up_to_date() {
    TEST_ASSERT_TRUE(updateCheck::classify(true, true, true, false) ==
                     Outcome::NOT_VERIFIED);
}

void test_a_verified_offer_is_ready() {
    TEST_ASSERT_TRUE(updateCheck::classify(true, true, false, true) ==
                     Outcome::UPDATE_READY);
}

void test_the_last_outcome_is_kept_for_the_page() {
    updateCheck::record(Outcome::NOT_VERIFIED);
    TEST_ASSERT_TRUE(updateCheck::last() == Outcome::NOT_VERIFIED);
    updateCheck::record(Outcome::UP_TO_DATE);
    TEST_ASSERT_TRUE(updateCheck::last() == Outcome::UP_TO_DATE);
}

// --- What follows the page's own check --------------------------------------

// The check runs on a small stack; the install task's 26.5 KB is taken only
// for a verified release that is due (rad-app#3489).
void test_only_a_staged_release_goes_on_to_the_install() {
    using updateCheck::Next;
    TEST_ASSERT_TRUE(updateCheck::afterCheck(true, Outcome::UPDATE_READY) ==
                     Next::INSTALL);
    for (Outcome outcome : {Outcome::UP_TO_DATE, Outcome::NO_ANSWER,
                            Outcome::NOT_VERIFIED, Outcome::NOT_STARTED,
                            Outcome::UPDATE_READY}) {
        TEST_ASSERT_FALSE(updateCheck::afterCheck(false, outcome) ==
                          Next::INSTALL);
    }
}

void test_a_check_with_nothing_staged_ends_the_page() {
    using updateCheck::Next;
    TEST_ASSERT_TRUE(updateCheck::afterCheck(false, Outcome::UP_TO_DATE) ==
                     Next::UP_TO_DATE);
    TEST_ASSERT_TRUE(updateCheck::afterCheck(false, Outcome::NO_ANSWER) ==
                     Next::CHECK_FAILED);
    TEST_ASSERT_TRUE(updateCheck::afterCheck(false, Outcome::NOT_VERIFIED) ==
                     Next::CHECK_FAILED);
    TEST_ASSERT_TRUE(updateCheck::afterCheck(false, Outcome::NOT_STARTED) ==
                     Next::CHECK_FAILED);
    // Another check's "ready" is not this one's: nothing is staged here.
    TEST_ASSERT_TRUE(updateCheck::afterCheck(false, Outcome::UPDATE_READY) ==
                     Next::CHECK_FAILED);
}

// --- Where the Updating page goes -------------------------------------------

void test_nothing_due_ends_on_up_to_date() {
    Box box;
    Machine machine{box};
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("update"_s));
    machine.process_event(resultOf(Outcome::UP_TO_DATE));
    TEST_ASSERT_TRUE(machine.is("update.none"_s));
    TEST_ASSERT_EQUAL_INT(1, box.upToDate);
    TEST_ASSERT_EQUAL_INT(0, box.checkFailed);
}

void test_every_failed_check_ends_on_check_failed() {
    for (Outcome outcome : {Outcome::NO_ANSWER, Outcome::NOT_VERIFIED,
                            Outcome::NOT_STARTED, Outcome::UPDATE_READY}) {
        Box box;
        Machine machine{box};
        machine.process_event(ButtonPress{});
        machine.process_event(resultOf(outcome));
        TEST_ASSERT_TRUE(machine.is("update.checkFailed"_s));
        TEST_ASSERT_EQUAL_INT(0, box.upToDate);
        TEST_ASSERT_EQUAL_INT(1, box.checkFailed);
    }
}

// Retry checks again; a second failure shows the page again.
void test_retry_checks_again() {
    Box box;
    Machine machine{box};
    machine.process_event(ButtonPress{});
    machine.process_event(resultOf(Outcome::NO_ANSWER));
    TEST_ASSERT_EQUAL_INT(1, box.checks);

    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("update"_s));
    TEST_ASSERT_EQUAL_INT(2, box.checks);

    machine.process_event(resultOf(Outcome::NO_ANSWER));
    TEST_ASSERT_TRUE(machine.is("update.checkFailed"_s));
    TEST_ASSERT_EQUAL_INT(2, box.checkFailed);

    // The connection is back and nothing is due.
    machine.process_event(ButtonPress{});
    machine.process_event(resultOf(Outcome::UP_TO_DATE));
    TEST_ASSERT_TRUE(machine.is("update.none"_s));
    TEST_ASSERT_EQUAL_INT(3, box.checks);
}

// Back leaves without checking again, to home, which restores a lock.
void test_back_returns_home() {
    Box box;
    Machine machine{box};
    machine.process_event(ButtonPress{});
    machine.process_event(resultOf(Outcome::NOT_VERIFIED));
    machine.process_event(BackPress{});
    TEST_ASSERT_TRUE(machine.is("home"_s));
    TEST_ASSERT_EQUAL_INT(1, box.checks);
}

// "You're up to date!" keeps its buttons: either one returns home.
void test_up_to_date_returns_home_on_either_button() {
    Box box;
    Machine machine{box};
    machine.process_event(ButtonPress{});
    machine.process_event(resultOf(Outcome::UP_TO_DATE));
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("home"_s));
    TEST_ASSERT_EQUAL_INT(1, box.checks);

    machine.process_event(ButtonPress{});
    machine.process_event(resultOf(Outcome::UP_TO_DATE));
    machine.process_event(BackPress{});
    TEST_ASSERT_TRUE(machine.is("home"_s));
}

// A lock offered while the page is up is still accepted from it, and an
// update the dashboard pushes starts the check again.
void test_a_lock_offer_and_a_pushed_update_still_reach_the_page() {
    Box box;
    Machine machine{box};
    machine.process_event(ButtonPress{});
    machine.process_event(resultOf(Outcome::NO_ANSWER));
    machine.process_event(ForceUpdate{});
    TEST_ASSERT_TRUE(machine.is("update"_s));
    TEST_ASSERT_EQUAL_INT(2, box.checks);

    machine.process_event(resultOf(Outcome::NO_ANSWER));
    // An offer that has been answered opens nothing (rad-app#3630).
    box.offered = false;
    machine.process_event(LockOffered{});
    TEST_ASSERT_TRUE(machine.is("update.checkFailed"_s));
    TEST_ASSERT_EQUAL_INT(0, box.paddleOpens);

    box.offered = true;
    machine.process_event(LockOffered{});
    TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
    TEST_ASSERT_EQUAL_INT(1, box.paddleOpens);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_only_an_answered_check_with_nothing_due_is_up_to_date);
    RUN_TEST(test_no_connection_or_no_answer_is_not_up_to_date);
    RUN_TEST(test_a_refused_offer_is_not_up_to_date);
    RUN_TEST(test_a_verified_offer_is_ready);
    RUN_TEST(test_the_last_outcome_is_kept_for_the_page);
    RUN_TEST(test_only_a_staged_release_goes_on_to_the_install);
    RUN_TEST(test_a_check_with_nothing_staged_ends_the_page);
    RUN_TEST(test_nothing_due_ends_on_up_to_date);
    RUN_TEST(test_every_failed_check_ends_on_check_failed);
    RUN_TEST(test_retry_checks_again);
    RUN_TEST(test_back_returns_home);
    RUN_TEST(test_up_to_date_returns_home_on_either_button);
    RUN_TEST(test_a_lock_offer_and_a_pushed_update_still_reach_the_page);
    return UNITY_END();
}
