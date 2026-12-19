#include <Arduino.h>
#include <unity.h>

#include <cstring>

#include "../../src/state/Events.h"
#include "../../src/utils/blePairingUi.h"

using namespace sml;
using blePairing::Phase;

// The pairing window and the drawing are stubbed. The transition rows are the
// exact fragment LKBX::InnerStateMachine includes.
struct Context {
    blePairing::Ui ui;
    bool windowOpen = false;
    int opens = 0;
    int closes = 0;
    int pageDraws = 0;
    int welcomeDraws = 0;
    int forgets = 0;
    int forgetDraws = 0;
    int confirmDraws = 0;

    void open() {
        ui.reset();
        windowOpen = true;
        ++opens;
    }
    void close() {
        if (!windowOpen) return;
        windowOpen = false;
        ++closes;
        ui.onWindow(false);
    }
};
struct Noop {};
struct Fixture {
    auto operator()() const {
        auto openBlePairingPage = [](Context& c) { c.open(); };
        auto openWelcomeBlePairing = [](Context& c) { c.open(); };
        auto blePairingCanRetry = [](Context& c) {
            return !c.windowOpen && c.ui.phase() != Phase::paired;
        };
        auto drawBlePairing = [](Context& c) { ++c.pageDraws; };
        auto drawWelcomeBlePairing = [](Context& c) { ++c.welcomeDraws; };
        auto drawBleForgetConfirm = [](Context& c) { ++c.confirmDraws; };
        auto forgetBlePairings = [](Context& c) { ++c.forgets; };
        auto drawBleForgotten = [](Context& c) { ++c.forgetDraws; };
        return make_transition_table(
            *"home.settings"_s + event<Noop> = "blePairing"_s,
#include "../../src/state/BlePairingTransitions.inc"
            "home.settings"_s + event<Done> = "bleForget"_s,
            "init.preflight.welcome"_s + buttonPress = "init.preflight.wifiCheck"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

// The delay task's pass (LKBX::serviceBlePairing): a window that has outlived
// the page that opened it is closed there, not by an exit action.
static void service(Machine& machine, Context& c) {
    if (blePairing::closesStrayWindow(
            c.windowOpen, machine.is("blePairing"_s) ||
                              machine.is("init.preflight.welcome"_s)))
        c.close();
}

void setUp() {}
void tearDown() {}

void test_the_code_is_six_digits_split_in_two() {
    char text[blePairing::kCodeTextBytes];
    blePairing::formatCode(123456, text);
    TEST_ASSERT_EQUAL_STRING("123 456", text);
    blePairing::formatCode(42, text);
    TEST_ASSERT_EQUAL_STRING("000 042", text);
    blePairing::formatCode(0, text);
    TEST_ASSERT_EQUAL_STRING("000 000", text);
    blePairing::formatCode(999999, text);
    TEST_ASSERT_EQUAL_STRING("999 999", text);
}

void test_each_report_is_taken_once() {
    blePairing::Ui ui;
    Phase phase;
    uint32_t code = 7;
    TEST_ASSERT_TRUE(ui.phase() == Phase::closed);
    TEST_ASSERT_FALSE(ui.take(phase, code));
    ui.reset();
    TEST_ASSERT_TRUE(ui.take(phase, code));
    TEST_ASSERT_TRUE(phase == Phase::waiting);
    TEST_ASSERT_EQUAL_UINT32(0, code);
    TEST_ASSERT_FALSE(ui.take(phase, code));
    ui.onCode(654321);
    TEST_ASSERT_TRUE(ui.take(phase, code));
    TEST_ASSERT_TRUE(phase == Phase::code);
    TEST_ASSERT_EQUAL_UINT32(654321, code);
    TEST_ASSERT_EQUAL_UINT32(654321, ui.code());
    ui.onFinished(false);
    TEST_ASSERT_TRUE(ui.take(phase, code));
    TEST_ASSERT_TRUE(phase == Phase::failed);
}

// The window closes after one pairing: the page keeps saying it paired.
void test_a_window_closing_after_a_pairing_keeps_it_paired() {
    blePairing::Ui ui;
    Phase phase;
    uint32_t code;
    ui.reset();
    ui.onCode(111111);
    ui.onFinished(true);
    ui.take(phase, code);
    ui.onWindow(false);
    TEST_ASSERT_FALSE(ui.take(phase, code));
    TEST_ASSERT_TRUE(ui.phase() == Phase::paired);
    // Opening reports nothing new.
    ui.onWindow(true);
    TEST_ASSERT_FALSE(ui.take(phase, code));
}

void test_a_window_that_runs_out_closes_the_page() {
    for (const bool withCode : {false, true}) {
        blePairing::Ui ui;
        Phase phase;
        uint32_t code;
        ui.reset();
        if (withCode) ui.onCode(222222);
        ui.take(phase, code);
        ui.onWindow(false);
        TEST_ASSERT_TRUE(ui.take(phase, code));
        TEST_ASSERT_TRUE(phase == Phase::closed);
        // A second close is not a change.
        ui.onWindow(false);
        TEST_ASSERT_FALSE(ui.take(phase, code));
    }
}

void test_the_welcome_page_reopens_until_something_paired() {
    TEST_ASSERT_TRUE(blePairing::welcomeReopensWindow(false, Phase::closed));
    TEST_ASSERT_TRUE(blePairing::welcomeReopensWindow(false, Phase::failed));
    TEST_ASSERT_TRUE(blePairing::welcomeReopensWindow(false, Phase::waiting));
    TEST_ASSERT_FALSE(blePairing::welcomeReopensWindow(false, Phase::paired));
    for (const auto phase : {Phase::waiting, Phase::code, Phase::failed,
                             Phase::closed, Phase::paired})
        TEST_ASSERT_FALSE(blePairing::welcomeReopensWindow(true, phase));
}

void test_a_window_is_closed_only_off_its_pages() {
    TEST_ASSERT_TRUE(blePairing::closesStrayWindow(true, false));
    TEST_ASSERT_FALSE(blePairing::closesStrayWindow(true, true));
    TEST_ASSERT_FALSE(blePairing::closesStrayWindow(false, false));
    TEST_ASSERT_FALSE(blePairing::closesStrayWindow(false, true));
}

void test_the_settings_page_opens_and_closes_the_window() {
    Context c;
    Machine machine{c};
    machine.process_event(Noop{});
    TEST_ASSERT_TRUE(machine.is("blePairing"_s));
    TEST_ASSERT_EQUAL_INT(1, c.opens);
    TEST_ASSERT_TRUE(c.windowOpen);
    TEST_ASSERT_TRUE(machine.process_event(BlePairingChanged{}));
    TEST_ASSERT_EQUAL_INT(1, c.pageDraws);
    TEST_ASSERT_TRUE(machine.is("blePairing"_s));
    // The delay task leaves the window of the page on screen alone.
    service(machine, c);
    TEST_ASSERT_TRUE(c.windowOpen);
    TEST_ASSERT_EQUAL_INT(0, c.closes);
    // Leaving with either button closes the window on its next pass.
    machine.process_event(BackPress{});
    TEST_ASSERT_TRUE(machine.is("home.settings"_s));
    service(machine, c);
    TEST_ASSERT_FALSE(c.windowOpen);
    TEST_ASSERT_EQUAL_INT(1, c.closes);
    machine.process_event(Noop{});
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("home.settings"_s));
    service(machine, c);
    TEST_ASSERT_EQUAL_INT(2, c.opens);
    TEST_ASSERT_EQUAL_INT(2, c.closes);
    // Off the page, a change draws nothing.
    TEST_ASSERT_FALSE(machine.process_event(BlePairingChanged{}));
    TEST_ASSERT_FALSE(machine.process_event(BlePairingReopen{}));
    TEST_ASSERT_EQUAL_INT(1, c.pageDraws);
}

void test_retry_opens_a_new_window_once_one_ran_out() {
    Context c;
    Machine machine{c};
    machine.process_event(Noop{});
    c.windowOpen = false;  // ran out
    c.ui.onWindow(false);
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("blePairing"_s));
    TEST_ASSERT_EQUAL_INT(2, c.opens);
    TEST_ASSERT_TRUE(c.windowOpen);
    TEST_ASSERT_TRUE(c.ui.phase() == Phase::waiting);
}

// rad-app#3416: the two minutes ran out while the code was on screen. rad-ble
// then keeps the window open until that pairing ends, so the page hears the
// result before the window closes.
void test_a_pairing_that_outlasts_the_window_ends_on_its_result() {
    for (const bool paired : {true, false}) {
        Context c;
        Machine machine{c};
        machine.process_event(Noop{});
        Phase phase;
        uint32_t code;
        c.ui.onCode(444444);
        TEST_ASSERT_TRUE(c.ui.take(phase, code));
        TEST_ASSERT_TRUE(phase == Phase::code);
        // The deadline passes: no report, the code stays on screen.
        TEST_ASSERT_FALSE(c.ui.take(phase, code));
        c.ui.onFinished(paired);
        // The library closes the window after the result: on success at
        // once, after a failure at its next timer pass.
        c.close();
        TEST_ASSERT_TRUE(c.ui.take(phase, code));
        TEST_ASSERT_TRUE(phase == (paired ? Phase::paired : Phase::closed));
        TEST_ASSERT_TRUE(machine.process_event(BlePairingChanged{}));
        machine.process_event(ButtonPress{});
        if (paired) {
            TEST_ASSERT_TRUE(machine.is("home.settings"_s));
            TEST_ASSERT_EQUAL_INT(1, c.opens);
        } else {
            // Retry opens a new window.
            TEST_ASSERT_TRUE(machine.is("blePairing"_s));
            TEST_ASSERT_EQUAL_INT(2, c.opens);
            TEST_ASSERT_TRUE(c.ui.phase() == Phase::waiting);
        }
    }
}

void test_after_a_pairing_the_button_leaves() {
    Context c;
    Machine machine{c};
    machine.process_event(Noop{});
    c.ui.onCode(333333);
    c.ui.onFinished(true);
    c.windowOpen = false;  // the library closes it after one pairing
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("home.settings"_s));
    TEST_ASSERT_EQUAL_INT(1, c.opens);
}

void test_forget_asks_first() {
    Context c;
    Machine machine{c};
    machine.process_event(Done{});
    TEST_ASSERT_TRUE(machine.is("bleForget"_s));
    TEST_ASSERT_EQUAL_INT(1, c.confirmDraws);
    machine.process_event(BackPress{});
    TEST_ASSERT_TRUE(machine.is("home.settings"_s));
    TEST_ASSERT_EQUAL_INT(0, c.forgets);
    machine.process_event(Done{});
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("bleForget.done"_s));
    TEST_ASSERT_EQUAL_INT(1, c.forgets);
    TEST_ASSERT_EQUAL_INT(1, c.forgetDraws);
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("home.settings"_s));
    TEST_ASSERT_EQUAL_INT(1, c.forgets);
}

void test_the_welcome_page_shows_pairing_and_closes_it_on_leaving() {
    Context c;
    Machine machine{c};
    machine.set_current_states("init.preflight.welcome"_s);
    c.open();  // its entry, in LKBX.h
    TEST_ASSERT_TRUE(machine.process_event(BlePairingChanged{}));
    TEST_ASSERT_EQUAL_INT(1, c.welcomeDraws);
    c.windowOpen = false;
    c.ui.onWindow(false);
    TEST_ASSERT_TRUE(machine.process_event(BlePairingReopen{}));
    TEST_ASSERT_TRUE(c.windowOpen);
    TEST_ASSERT_EQUAL_INT(2, c.opens);
    service(machine, c);
    TEST_ASSERT_TRUE(c.windowOpen);
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("init.preflight.wifiCheck"_s));
    service(machine, c);
    TEST_ASSERT_FALSE(c.windowOpen);
    TEST_ASSERT_FALSE(machine.process_event(BlePairingReopen{}));
    TEST_ASSERT_EQUAL_INT(2, c.opens);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_code_is_six_digits_split_in_two);
    RUN_TEST(test_each_report_is_taken_once);
    RUN_TEST(test_a_window_closing_after_a_pairing_keeps_it_paired);
    RUN_TEST(test_a_window_that_runs_out_closes_the_page);
    RUN_TEST(test_the_welcome_page_reopens_until_something_paired);
    RUN_TEST(test_a_window_is_closed_only_off_its_pages);
    RUN_TEST(test_the_settings_page_opens_and_closes_the_window);
    RUN_TEST(test_retry_opens_a_new_window_once_one_ran_out);
    RUN_TEST(test_a_pairing_that_outlasts_the_window_ends_on_its_result);
    RUN_TEST(test_after_a_pairing_the_button_leaves);
    RUN_TEST(test_forget_asks_first);
    RUN_TEST(test_the_welcome_page_shows_pairing_and_closes_it_on_leaving);
    return UNITY_END();
}
