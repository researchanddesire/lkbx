#include <Arduino.h>
#include <unity.h>

// As on a build with owner control (BleControlPolicy.h).
#define LKBX_OWNER_CONTROL

#include "../../src/state/Events.h"
#include "../../src/structs/MenuItem.h"
#include "../../src/utils/ownerPage.h"
#include "../../src/utils/ownerPolicy.h"

using namespace sml;
using lockbox::owner::Claim;
using lockbox::owner::kKeyBytes;
using ownerPage::Page;
using ownerPolicy::Verdict;
using State = Claim::State;

void setUp() {}
void tearDown() {}

// --- When an app may ask, and when the owner may leave (ownerPolicy.h) ---

namespace {

bleUpdate::BoxState openBox(const char* state) {
    bleUpdate::BoxState box;
    box.state = state;
    box.storageRead = true;
    return box;
}

}  // namespace

void test_an_app_may_ask_an_open_box_on_a_page_for_the_question() {
    for (const char* state :
         {"home.idle", "home.settings", "blePairing", "ownerClaim"}) {
        TEST_ASSERT_TRUE_MESSAGE(ownerPolicy::claimVerdict(openBox(state)) ==
                                     Verdict::allowed,
                                 state);
    }
    // Nobody could read the question there, or it would take a page away that
    // someone needs.
    for (const char* state :
         {"starting", "init.preflight.welcome", "calibrate", "acceptLock",
          "timer", "permalock.confirm", "pairing", "bleForget", "wmConfig",
          "update", "restart", "home.sleep", ""}) {
        TEST_ASSERT_TRUE_MESSAGE(ownerPolicy::claimVerdict(openBox(state)) ==
                                     Verdict::occupied,
                                 state);
    }
}

void test_no_owner_comes_or_goes_while_a_lock_is_held() {
    for (int held = 0; held < 3; held++) {
        // A press can have opened Settings under a stored lock.
        for (const char* state : {"home.idle", "home.settings", "locked"}) {
            bleUpdate::BoxState box = openBox(state);
            box.storedLocked = held == 0;
            box.sessionHeld = held == 1;
            box.paddleLocked = held == 2;
            TEST_ASSERT_TRUE(ownerPolicy::claimVerdict(box) == Verdict::held);
            TEST_ASSERT_TRUE(ownerPolicy::releaseVerdict(box) ==
                             Verdict::held);
        }
    }
}

void test_no_app_asks_on_the_day_after_an_emergency_unlock() {
    for (const char* state : {"emergency.blocked", "emergency.wifi"}) {
        TEST_ASSERT_TRUE(ownerPolicy::claimVerdict(openBox(state)) ==
                         Verdict::held);
        // The box is open: its owner may leave.
        TEST_ASSERT_TRUE(ownerPolicy::releaseVerdict(openBox(state)) ==
                         Verdict::allowed);
    }
}

void test_a_moving_motor_or_an_unread_lock_state_answers_busy() {
    for (const char* state : {"locking", "locking.preflight",
                              "emergency.unlock"}) {
        TEST_ASSERT_TRUE(ownerPolicy::claimVerdict(openBox(state)) ==
                         Verdict::occupied);
        TEST_ASSERT_TRUE(ownerPolicy::releaseVerdict(openBox(state)) ==
                         Verdict::occupied);
    }
    bleUpdate::BoxState unread = openBox("home.idle");
    unread.storageRead = false;
    TEST_ASSERT_TRUE(ownerPolicy::claimVerdict(unread) ==
                     Verdict::storageBusy);
    TEST_ASSERT_TRUE(ownerPolicy::releaseVerdict(unread) ==
                     Verdict::storageBusy);
}

void test_refusals_have_the_codes_of_the_contract() {
    TEST_ASSERT_EQUAL_STRING("", ownerPolicy::code(Verdict::allowed));
    TEST_ASSERT_EQUAL_STRING("invalid_state",
                             ownerPolicy::code(Verdict::held));
    TEST_ASSERT_EQUAL_STRING("busy", ownerPolicy::code(Verdict::occupied));
    TEST_ASSERT_EQUAL_STRING("busy", ownerPolicy::code(Verdict::storageBusy));
    for (const Verdict verdict :
         {Verdict::held, Verdict::occupied, Verdict::storageBusy})
        TEST_ASSERT_GREATER_THAN(0, strlen(ownerPolicy::message(verdict)));
}

// --- What the page shows (ownerPage.h) ---

void test_a_question_that_is_over_closes_the_page() {
    for (const Page shown : {Page::CLOSED, Page::ASKING}) {
        TEST_ASSERT_TRUE(ownerPage::next(shown, State::WAITING, false) ==
                         Page::ASKING);
        for (const State over :
             {State::NONE, State::REFUSED, State::EXPIRED})
            TEST_ASSERT_TRUE(ownerPage::next(shown, over, false) ==
                             Page::CLOSED);
    }
}

void test_a_yes_stays_on_the_screen_until_it_is_read() {
    for (const State open : {State::READY, State::STORING})
        TEST_ASSERT_TRUE(ownerPage::next(Page::ASKING, open, false) ==
                         Page::WAITING);
    // The key was stored and the claim cleared.
    TEST_ASSERT_TRUE(ownerPage::next(Page::WAITING, State::NONE, true) ==
                     Page::DONE);
    TEST_ASSERT_TRUE(ownerPage::next(Page::DONE, State::NONE, true) ==
                     Page::DONE);
    // The app never confirmed, or left, or flash failed.
    for (const State over : {State::EXPIRED, State::NONE}) {
        TEST_ASSERT_TRUE(ownerPage::next(Page::WAITING, over, false) ==
                         Page::FAILED);
        TEST_ASSERT_TRUE(ownerPage::next(Page::FAILED, over, false) ==
                         Page::FAILED);
    }
    // The app gave the box up while the page still said that it has it.
    TEST_ASSERT_TRUE(ownerPage::next(Page::DONE, State::NONE, false) ==
                     Page::CLOSED);
    // And an app that failed may ask again.
    TEST_ASSERT_TRUE(ownerPage::next(Page::FAILED, State::WAITING, false) ==
                     Page::ASKING);

    TEST_ASSERT_TRUE(ownerPage::isOver(Page::DONE));
    TEST_ASSERT_TRUE(ownerPage::isOver(Page::FAILED));
    for (const Page page : {Page::CLOSED, Page::ASKING, Page::WAITING})
        TEST_ASSERT_FALSE(ownerPage::isOver(page));
}

void test_the_screen_is_out_of_date_until_it_drew_the_last_change() {
    ownerPage::Screen screen;
    TEST_ASSERT_TRUE(screen.isOutOfDate(0));
    screen.drew(Page::ASKING, 7);
    TEST_ASSERT_TRUE(screen.page() == Page::ASKING);
    TEST_ASSERT_FALSE(screen.isOutOfDate(7));
    TEST_ASSERT_TRUE(screen.isOutOfDate(8));
    // Entered again: whatever it drew last time is gone.
    screen.open();
    TEST_ASSERT_TRUE(screen.isOutOfDate(7));
}

// --- The menus (MenuItem.h) ---

void test_settings_offers_remove_owner_only_with_an_owner() {
    const MenuList without = settingsMenuFor(false, false);
    const MenuList with = settingsMenuFor(true, false);
    TEST_ASSERT_EQUAL_INT(without.size + 1, with.size);
    for (int i = 0; i < without.size; i++) {
        TEST_ASSERT_TRUE(without.items[i].id != MenuItemE::REMOVE_OWNER);
        TEST_ASSERT_EQUAL_INT(without.items[i].id, with.items[i].id);
    }
    TEST_ASSERT_EQUAL_INT(MenuItemE::REMOVE_OWNER,
                          with.items[with.size - 1].id);
}

void test_the_longest_lock_menu_has_room_for_pairing() {
    // And for the voting link and Unlock (LKBX::drawEmergencyMenu).
    TEST_ASSERT_EQUAL_INT(MenuItemE::BLUETOOTH_PAIRING, pairingMenuItem.id);
    TEST_ASSERT_LESS_OR_EQUAL_INT(maxLockedMenuItems,
                                  lockedMenuFor(true, true).size + 3);
}

// --- The pages ---

// The transition rows are the exact fragments LKBX::InnerStateMachine
// includes, and the claim, its rules and the page are the real ones. What
// services/owner.cpp and LKBX.BasicPages.cpp add around them (the lock, flash,
// the drawing) is stubbed.
struct Context {
    Claim claim;
    ownerPage::Screen screen;
    bool hasOwner = false;
    std::uint32_t now = 1000;
    bool displayBusy = false;
    bool pressedOnTheBox = true;
    MenuItemE option = MenuItemE::BACK;
    bool releasesItself = false;
    bool readyToUnlock = false;
    // The stored offer still waits for the wearer's answer.
    bool lockOffered = true;

    int draws = 0;
    int pairingOpens = 0;
    int pairingDraws = 0;
    bool pairingRetries = false;
    int breaksCleared = 0;
    int paddleOpens = 0;
    int unlocks = 0;
    int localPlayClears = 0;

    Page next() const {
        return ownerPage::next(screen.page(), claim.state(), hasOwner);
    }
    void draw() {
        const Page page = next();
        if (page == Page::CLOSED || displayBusy) return;
        ++draws;
        screen.drew(page, claim.revision());
        if (page == Page::ASKING) claim.show(claim.revision(), now);
    }
    void open() {
        screen.open();
        draw();
    }
    void allow() {
        std::uint8_t key[kKeyBytes];
        for (std::size_t i = 0; i < sizeof(key); i++) key[i] = i + 1;
        if (pressedOnTheBox && claim.allow(key, now)) draw();
    }
    // The app confirmed the key, and it went to flash.
    void confirm(std::uint16_t connection, bool stored = true) {
        char text[lockbox::owner::kKeyTextChars + 1];
        TEST_ASSERT_TRUE(claim.takeKeyText(connection, text));
        TEST_ASSERT_TRUE(claim.confirm(connection));
        hasOwner = stored;
        claim.clear();
    }
};

struct GoSettings {};
struct GoPairing {};
struct GoLockMenu {};

struct Fixture {
    auto operator()() const {
        auto isOption = [](MenuItemE value) {
            return [value](Context& c) { return c.option == value; };
        };
        auto ownerAsks = [](Context& c) {
            return c.claim.state() == State::WAITING;
        };
        auto ownerPageCloses = [](Context& c) {
            return c.next() == Page::CLOSED;
        };
        auto ownerPageIsOver = [](Context& c) {
            return ownerPage::isOver(c.screen.page());
        };
        auto openOwnerPage = [](Context& c) { c.open(); };
        auto drawOwnerPage = [](Context& c) { c.draw(); };
        auto allowOwner = [](Context& c) { c.allow(); };
        auto refuseOwner = [](Context& c) { c.claim.refuse(c.now); };

        auto openBlePairingPage = [](Context& c) { ++c.pairingOpens; };
        auto drawBlePairing = [](Context& c) { ++c.pairingDraws; };
        auto blePairingCanRetry = [](Context& c) { return c.pairingRetries; };
        auto openWelcomeBlePairing = [](Context&) {};
        auto drawWelcomeBlePairing = [](Context&) {};
        auto drawBleForgetConfirm = [](Context&) {};
        auto forgetBlePairings = [](Context&) {};
        auto drawBleForgotten = [](Context&) {};

        auto clearActiveBreak = [](Context& c) { ++c.breaksCleared; };
        auto movePaddleToUnlock = [](Context& c) { ++c.paddleOpens; };
        auto switchToLock = [](Context&) {};
        auto switchToTimer = [](Context&) {};
        auto clearLocalPlay = [](Context& c) { ++c.localPlayClears; };
        auto unlockAction = [](Context& c) { ++c.unlocks; };
        auto acceptLocalTimerUnlock = [](Context& c) {
            return c.releasesItself;
        };
        auto showsReadyToUnlock = [](Context& c) { return c.readyToUnlock; };
        auto isLockOffered = [](Context& c) { return c.lockOffered; };

        return make_transition_table(
            *"home"_s = "home.idle"_s,
            "home.idle"_s + event<GoSettings> = "home.settings"_s,
            "home.idle"_s + event<GoPairing> = "blePairing"_s,
            "home.idle"_s + event<GoLockMenu> = "lockMenu"_s,
            // In the order of LKBX.h: the question goes before the pairing
            // page's own change.
#include "../../src/state/OwnerTransitions.inc"
#include "../../src/state/BlePairingTransitions.inc"
            "lockMenu"_s + backPress = "locked"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

// A pass of the delay task (LKBX::serviceOwner).
static void service(Machine& machine, Context& c) {
    c.claim.expire(c.now);
    const bool changed =
        machine.is("ownerClaim"_s)
            ? c.screen.isOutOfDate(c.claim.revision())
            : c.claim.state() == State::WAITING &&
                  (machine.is("home.idle"_s) ||
                   machine.is("home.settings"_s) || machine.is("blePairing"_s));
    if (changed) machine.process_event(BlePairingChanged{});
}

constexpr std::uint16_t kPhone = 3;

// The question, on the screen for long enough to be answered.
static void ask(Machine& machine, Context& c) {
    TEST_ASSERT_TRUE(c.claim.ask(kPhone, "Test App", c.now));
    service(machine, c);
    TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
    TEST_ASSERT_TRUE(c.screen.page() == Page::ASKING);
    c.now += Claim::kReadMs;
}

// Bluetooth Pairing, opened from the lock menu.
static void openLockedPairing(Machine& machine, Context& c) {
    machine.process_event(GoLockMenu{});
    c.option = MenuItemE::BLUETOOTH_PAIRING;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("lockMenu.pairing"_s));
    TEST_ASSERT_EQUAL_INT(1, c.pairingOpens);
}

void test_a_press_on_the_box_gives_it_an_owner() {
    for (int from = 0; from < 3; from++) {
        Context c;
        Machine machine{c};
        if (from == 1) machine.process_event(GoSettings{});
        if (from == 2) machine.process_event(GoPairing{});
        // Nobody asks: the pages are left alone.
        service(machine, c);
        TEST_ASSERT_FALSE(machine.is("ownerClaim"_s));

        ask(machine, c);
        TEST_ASSERT_EQUAL_INT(1, c.draws);
        service(machine, c);  // nothing new to draw
        TEST_ASSERT_EQUAL_INT(1, c.draws);

        machine.process_event(ButtonPress{});
        TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
        TEST_ASSERT_TRUE(c.screen.page() == Page::WAITING);
        TEST_ASSERT_FALSE(c.hasOwner);
        // A second press does not hurry the app.
        machine.process_event(ButtonPress{});
        TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
        TEST_ASSERT_TRUE(c.claim.state() == State::READY);

        c.confirm(kPhone);
        service(machine, c);
        TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
        TEST_ASSERT_TRUE(c.screen.page() == Page::DONE);
        machine.process_event(ButtonPress{});
        TEST_ASSERT_TRUE(machine.is("home.idle"_s));
        TEST_ASSERT_TRUE(c.hasOwner);
        TEST_ASSERT_EQUAL_INT(0, c.pairingDraws);
    }
}

void test_a_press_nobody_can_have_meant_is_no_yes() {
    Context c;
    Machine machine{c};
    ask(machine, c);
    // Pressing through a menu while the question came up.
    c.now -= Claim::kReadMs;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(c.claim.state() == State::WAITING);
    TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
    // A press that did not come from the buttons.
    c.now += Claim::kReadMs;
    c.pressedOnTheBox = false;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(c.claim.state() == State::WAITING);
    c.pressedOnTheBox = true;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(c.claim.state() == State::READY);
}

void test_back_refuses_and_takes_a_yes_back() {
    for (const bool saidYes : {false, true}) {
        Context c;
        Machine machine{c};
        ask(machine, c);
        if (saidYes) machine.process_event(ButtonPress{});
        machine.process_event(BackPress{});
        TEST_ASSERT_TRUE(machine.is("home.idle"_s));
        TEST_ASSERT_TRUE(c.claim.state() == State::REFUSED);
        // The question does not come back by itself.
        service(machine, c);
        TEST_ASSERT_TRUE(machine.is("home.idle"_s));
    }
}

void test_back_on_the_last_page_changes_nothing() {
    Context c;
    Machine machine{c};
    ask(machine, c);
    machine.process_event(ButtonPress{});
    c.confirm(kPhone);
    service(machine, c);
    machine.process_event(BackPress{});
    TEST_ASSERT_TRUE(machine.is("home.idle"_s));
    TEST_ASSERT_TRUE(c.hasOwner);
}

void test_the_question_leaves_with_the_phone_or_the_minute() {
    for (const bool phoneLeft : {false, true}) {
        Context c;
        Machine machine{c};
        ask(machine, c);
        if (phoneLeft)
            c.claim.drop(kPhone);
        else
            c.now += Claim::kAnswerMs;
        service(machine, c);
        TEST_ASSERT_TRUE(machine.is("home.idle"_s));
        TEST_ASSERT_FALSE(c.hasOwner);
    }
}

void test_an_app_that_never_confirms_leaves_the_box_without_an_owner() {
    for (int why = 0; why < 3; why++) {
        Context c;
        Machine machine{c};
        ask(machine, c);
        machine.process_event(ButtonPress{});
        if (why == 0) c.claim.drop(kPhone);
        if (why == 1) c.now += Claim::kConfirmMs;
        if (why == 2) c.confirm(kPhone, false);  // flash failed
        service(machine, c);
        TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
        TEST_ASSERT_TRUE(c.screen.page() == Page::FAILED);
        TEST_ASSERT_FALSE(c.hasOwner);
        // It says so until it is read.
        service(machine, c);
        TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
        machine.process_event(ButtonPress{});
        TEST_ASSERT_TRUE(machine.is("home.idle"_s));
    }
}

void test_a_busy_display_only_delays_the_page() {
    Context c;
    Machine machine{c};
    c.displayBusy = true;
    TEST_ASSERT_TRUE(c.claim.ask(kPhone, "Test App", c.now));
    service(machine, c);
    TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
    TEST_ASSERT_EQUAL_INT(0, c.draws);
    // The question is not on the screen, so no press answers it.
    c.now += Claim::kReadMs;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(c.claim.state() == State::WAITING);
    c.displayBusy = false;
    service(machine, c);
    TEST_ASSERT_TRUE(c.screen.page() == Page::ASKING);
    c.now += Claim::kReadMs;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(c.claim.state() == State::READY);
}

void test_what_takes_the_page_away_takes_the_question_back() {
    for (const bool saidYes : {false, true}) {
        Context c;
        Machine machine{c};
        ask(machine, c);
        if (saidYes) machine.process_event(ButtonPress{});
        machine.process_event(LockOffered{});
        TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
        TEST_ASSERT_TRUE(c.claim.state() == State::REFUSED);
        TEST_ASSERT_EQUAL_INT(1, c.breaksCleared);
        TEST_ASSERT_EQUAL_INT(1, c.paddleOpens);

        Context d;
        Machine updating{d};
        ask(updating, d);
        if (saidYes) updating.process_event(ButtonPress{});
        updating.process_event(ForceUpdate{});
        TEST_ASSERT_TRUE(updating.is("update"_s));
        TEST_ASSERT_TRUE(d.claim.state() == State::REFUSED);
    }
}

// The event of an offer can arrive again after the wearer has answered it.
void test_an_answered_offer_takes_no_page_away() {
    Context c;
    c.lockOffered = false;
    Machine machine{c};
    ask(machine, c);
    machine.process_event(LockOffered{});
    TEST_ASSERT_TRUE(machine.is("ownerClaim"_s));
    TEST_ASSERT_TRUE(c.claim.state() == State::WAITING);
    TEST_ASSERT_EQUAL_INT(0, c.paddleOpens);

    Context d;
    d.lockOffered = false;
    Machine locked{d};
    openLockedPairing(locked, d);
    locked.process_event(LockOffered{});
    TEST_ASSERT_TRUE(locked.is("lockMenu.pairing"_s));
    TEST_ASSERT_EQUAL_INT(0, d.breaksCleared);
    TEST_ASSERT_EQUAL_INT(0, d.paddleOpens);
}

void test_the_question_comes_up_nowhere_else() {
    Context c;
    Machine machine{c};
    machine.process_event(GoLockMenu{});
    TEST_ASSERT_TRUE(machine.is("lockMenu"_s));
    TEST_ASSERT_TRUE(c.claim.ask(kPhone, "Test App", c.now));
    service(machine, c);
    machine.process_event(BlePairingChanged{});
    TEST_ASSERT_TRUE(machine.is("lockMenu"_s));
}

// --- Bluetooth Pairing from the lock menu ---

void test_the_lock_menu_pairs_and_comes_back() {
    for (const bool withBack : {false, true}) {
        Context c;
        Machine machine{c};
        openLockedPairing(machine, c);
        // The code, then the result: the page's own changes.
        machine.process_event(BlePairingChanged{});
        TEST_ASSERT_EQUAL_INT(1, c.pairingDraws);
        TEST_ASSERT_TRUE(machine.is("lockMenu.pairing"_s));
        if (withBack)
            machine.process_event(BackPress{});
        else
            machine.process_event(ButtonPress{});
        TEST_ASSERT_TRUE(machine.is("lockMenu"_s));
        TEST_ASSERT_EQUAL_INT(0, c.unlocks);
    }
}

void test_retry_opens_a_new_window_from_the_lock_menu() {
    Context c;
    Machine machine{c};
    openLockedPairing(machine, c);
    c.pairingRetries = true;
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("lockMenu.pairing"_s));
    TEST_ASSERT_EQUAL_INT(2, c.pairingOpens);
}

// Nobody may keep a lock running by staying on the page, or miss what the
// dashboard or the owner sends.
void test_a_lock_goes_on_under_the_locked_pairing_page() {
    {
        Context c;
        Machine machine{c};
        openLockedPairing(machine, c);
        machine.process_event(Unlock{});
        TEST_ASSERT_TRUE(machine.is("locking"_s));
        TEST_ASSERT_EQUAL_INT(1, c.unlocks);
        TEST_ASSERT_EQUAL_INT(1, c.localPlayClears);
    }
    {
        Context c;
        Machine machine{c};
        openLockedPairing(machine, c);
        // Not at the end yet, or an end the wearer is not told about.
        machine.process_event(TimerExpired{});
        TEST_ASSERT_TRUE(machine.is("lockMenu.pairing"_s));
        c.releasesItself = true;
        machine.process_event(TimerExpired{});
        TEST_ASSERT_TRUE(machine.is("locking"_s));
        TEST_ASSERT_EQUAL_INT(1, c.unlocks);
    }
    {
        Context c;
        Machine machine{c};
        openLockedPairing(machine, c);
        c.readyToUnlock = true;
        machine.process_event(TimerExpired{});
        TEST_ASSERT_TRUE(machine.is("locked.ready"_s));
        TEST_ASSERT_EQUAL_INT(0, c.unlocks);
    }
    for (int what = 0; what < 5; what++) {
        Context c;
        Machine machine{c};
        openLockedPairing(machine, c);
        if (what == 0) machine.process_event(Lock{});
        if (what == 1) machine.process_event(LockTimer{});
        if (what <= 1) TEST_ASSERT_TRUE(machine.is("locking"_s));
        if (what == 2) {
            machine.process_event(Break{});
            TEST_ASSERT_TRUE(machine.is("locked.break"_s));
        }
        if (what == 3) {
            machine.process_event(LockOffered{});
            TEST_ASSERT_TRUE(machine.is("acceptLock"_s));
        }
        if (what == 4) {
            machine.process_event(ForceUpdate{});
            TEST_ASSERT_TRUE(machine.is("update"_s));
        }
        TEST_ASSERT_EQUAL_INT(0, c.unlocks);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_app_may_ask_an_open_box_on_a_page_for_the_question);
    RUN_TEST(test_no_owner_comes_or_goes_while_a_lock_is_held);
    RUN_TEST(test_no_app_asks_on_the_day_after_an_emergency_unlock);
    RUN_TEST(test_a_moving_motor_or_an_unread_lock_state_answers_busy);
    RUN_TEST(test_refusals_have_the_codes_of_the_contract);
    RUN_TEST(test_a_question_that_is_over_closes_the_page);
    RUN_TEST(test_a_yes_stays_on_the_screen_until_it_is_read);
    RUN_TEST(test_the_screen_is_out_of_date_until_it_drew_the_last_change);
    RUN_TEST(test_settings_offers_remove_owner_only_with_an_owner);
    RUN_TEST(test_the_longest_lock_menu_has_room_for_pairing);
    RUN_TEST(test_a_press_on_the_box_gives_it_an_owner);
    RUN_TEST(test_a_press_nobody_can_have_meant_is_no_yes);
    RUN_TEST(test_back_refuses_and_takes_a_yes_back);
    RUN_TEST(test_back_on_the_last_page_changes_nothing);
    RUN_TEST(test_the_question_leaves_with_the_phone_or_the_minute);
    RUN_TEST(
        test_an_app_that_never_confirms_leaves_the_box_without_an_owner);
    RUN_TEST(test_a_busy_display_only_delays_the_page);
    RUN_TEST(test_what_takes_the_page_away_takes_the_question_back);
    RUN_TEST(test_an_answered_offer_takes_no_page_away);
    RUN_TEST(test_the_question_comes_up_nowhere_else);
    RUN_TEST(test_the_lock_menu_pairs_and_comes_back);
    RUN_TEST(test_retry_opens_a_new_window_from_the_lock_menu);
    RUN_TEST(test_a_lock_goes_on_under_the_locked_pairing_page);
    return UNITY_END();
}
