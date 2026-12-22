#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"

using namespace sml;

// Hardware boundaries only are stubbed. The rows below are the exact fragment
// used by LKBX::InnerStateMachine.
struct Context {
    bool paddleLocked = true;
    bool localPlay = true;
    int motors = 0;
};
struct Fixture {
    auto operator()() const {
        auto isPaddleLocked = [](Context& c) { return c.paddleLocked; };
        auto clearLocalPlay = [](Context& c) { c.localPlay = false; };
        auto unlockAction = [](Context& c) { ++c.motors; };
        return make_transition_table(
            *"fixture"_s + done = "fixture"_s,
#include "../../src/state/LateUnlockTransitions.inc"
            "locking"_s + done = "fixture"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

void setUp() {}
void tearDown() {}

template <class State>
void assertOpensFrom(State state, bool paddleLocked) {
    Context c;
    c.paddleLocked = paddleLocked;
    Machine machine{c};
    machine.set_current_states(state);
    TEST_ASSERT_TRUE(machine.process_event(Unlock{}));
    TEST_ASSERT_TRUE(machine.is("locking"_s));
    TEST_ASSERT_EQUAL_INT(1, c.motors);
    TEST_ASSERT_FALSE(c.localPlay);
}

template <class State>
void assertOpenBoxStaysOn(State state) {
    Context c;
    c.paddleLocked = false;
    Machine machine{c};
    machine.set_current_states(state);
    TEST_ASSERT_FALSE(machine.process_event(Unlock{}));
    TEST_ASSERT_TRUE(machine.is(state));
    TEST_ASSERT_EQUAL_INT(0, c.motors);
    TEST_ASSERT_TRUE(c.localPlay);
}

// The paddle's sensors do not decide on a page only a locked box shows.
void test_unlock_opens_the_box_from_every_break_page() {
    for (const bool paddleLocked : {true, false}) {
        assertOpensFrom("locked.breaking"_s, paddleLocked);
        assertOpensFrom("locked.breakError"_s, paddleLocked);
        assertOpensFrom("locked.breakCooldown"_s, paddleLocked);
    }
}

void test_unlock_opens_a_closed_box_from_the_wifi_and_update_pages() {
    assertOpensFrom("wmConfig"_s, true);
    assertOpensFrom("wmConfig.error"_s, true);
    assertOpensFrom("update.none"_s, true);
    assertOpensFrom("update.checkFailed"_s, true);
}

void test_an_open_box_stays_on_the_wifi_and_update_pages() {
    assertOpenBoxStaysOn("wmConfig"_s);
    assertOpenBoxStaysOn("wmConfig.error"_s);
    assertOpenBoxStaysOn("update.none"_s);
    assertOpenBoxStaysOn("update.checkFailed"_s);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_unlock_opens_the_box_from_every_break_page);
    RUN_TEST(test_unlock_opens_a_closed_box_from_the_wifi_and_update_pages);
    RUN_TEST(test_an_open_box_stays_on_the_wifi_and_update_pages);
    return UNITY_END();
}
