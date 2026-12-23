#include <Arduino.h>
#include <unity.h>

// As on a build with the mode (BleControlPolicy.h).
#define LKBX_OWNER_CONTROL
#define LKBX_BLUETOOTH_ONLY_MODE

#include "../../src/state/Events.h"
#include "../../src/structs/MenuItem.h"

using namespace sml;

// A box that is switched to Bluetooth only (services/bluetoothOnly.h,
// rad-app#2992): how it starts, and what its menus leave out.

void setUp() {}
void tearDown() {}

// --- The rows of the table ---

// The rows are the exact fragment LKBX::InnerStateMachine includes. Below it
// stand the rows for every other box, as in LKBX.h, which come after it there
// too.
struct Context {
    bool bluetoothOnly = false;
    bool onboarded = true;
    int wifiSetups = 0;
};
struct Fixture {
    auto operator()() const {
        auto isBluetoothOnly = [](Context& c) { return c.bluetoothOnly; };
        auto hasFinishedOnboarding = [](Context& c) { return c.onboarded; };
        auto openWifiSetup = [](Context& c) { ++c.wifiSetups; };
        return make_transition_table(
            *"init"_s + done = "init.preflight"_s,
#include "../../src/state/BluetoothOnlyTransitions.inc"
            "init.preflight"_s + done[!hasFinishedOnboarding] = "init.preflight.welcome"_s,
            "init.preflight"_s + done = "init.preflight.wifiCheck"_s,
            "init.preflight.wifiCheck"_s + done = "init.preflight.datetimeSync"_s,
            "init.preflight.datetimeSync"_s + done = "init.preflight.mqttConnecting"_s,
            "init.preflight.mqttConnecting"_s + done = "init.preflight.syncLockState"_s,
            "emergency.blocked"_s + buttonPress / openWifiSetup = "wmConfig"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

void test_the_start_goes_straight_to_what_the_box_has_stored() {
    for (const bool onboarded : {true, false}) {
        Context c;
        c.bluetoothOnly = true;
        c.onboarded = onboarded;
        Machine machine{c};
        TEST_ASSERT_TRUE(machine.process_event(Done{}));
        TEST_ASSERT_TRUE(machine.is("init.preflight"_s));
        TEST_ASSERT_TRUE(machine.process_event(Done{}));
        TEST_ASSERT_TRUE(machine.is("init.preflight.datetimeSync"_s));
        TEST_ASSERT_TRUE(machine.process_event(Done{}));
        TEST_ASSERT_TRUE(machine.is("init.preflight.syncLockState"_s));
    }
}

void test_every_other_box_starts_as_before() {
    Context c;
    Machine machine{c};
    machine.process_event(Done{});
    TEST_ASSERT_TRUE(machine.process_event(Done{}));
    TEST_ASSERT_TRUE(machine.is("init.preflight.wifiCheck"_s));
    TEST_ASSERT_TRUE(machine.process_event(Done{}));
    TEST_ASSERT_TRUE(machine.is("init.preflight.datetimeSync"_s));
    TEST_ASSERT_TRUE(machine.process_event(Done{}));
    TEST_ASSERT_TRUE(machine.is("init.preflight.mqttConnecting"_s));

    Context fresh;
    fresh.onboarded = false;
    Machine first{fresh};
    first.process_event(Done{});
    TEST_ASSERT_TRUE(first.process_event(Done{}));
    TEST_ASSERT_TRUE(first.is("init.preflight.welcome"_s));
}

void test_the_lockout_page_opens_no_wifi_setup() {
    Context c;
    c.bluetoothOnly = true;
    Machine machine{c};
    machine.set_current_states("emergency.blocked"_s);
    machine.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(machine.is("emergency.blocked"_s));
    TEST_ASSERT_EQUAL_INT(0, c.wifiSetups);

    Context other;
    Machine normal{other};
    normal.set_current_states("emergency.blocked"_s);
    normal.process_event(ButtonPress{});
    TEST_ASSERT_TRUE(normal.is("wmConfig"_s));
    TEST_ASSERT_EQUAL_INT(1, other.wifiSetups);
}

// --- Settings ---

namespace {

int placeOf(const MenuList& menu, MenuItemE id) {
    for (int i = 0; i < menu.size; i++) {
        if (menu.items[i].id == id) return i;
    }
    return -1;
}

}  // namespace

void test_only_a_box_with_an_owner_can_be_switched() {
    for (const MenuItemE id :
         {MenuItemE::BLUETOOTH_ONLY, MenuItemE::REMOVE_OWNER}) {
        TEST_ASSERT_EQUAL_INT(-1, placeOf(settingsMenuFor(false, false), id));
        TEST_ASSERT_NOT_EQUAL(-1, placeOf(settingsMenuFor(true, false), id));
    }
}

void test_a_box_without_an_owner_has_the_settings_it_always_had() {
    const MenuList without = settingsMenuFor(false, false);
    const MenuList with = settingsMenuFor(true, false);
    TEST_ASSERT_EQUAL_INT(without.size + 2, with.size);
    for (int i = 0; i < without.size; i++) {
        TEST_ASSERT_EQUAL_INT(without.items[i].id, with.items[i].id);
    }
    TEST_ASSERT_NOT_EQUAL(-1, placeOf(without, MenuItemE::WIFI_SETTINGS));
    TEST_ASSERT_NOT_EQUAL(-1, placeOf(without, MenuItemE::UPDATE));
}

void test_nothing_that_needs_wifi_is_offered_without_it() {
    const MenuList menu = settingsMenuFor(true, true);
    for (const MenuItemE id :
         {MenuItemE::WIFI_SETTINGS, MenuItemE::UPDATE, MenuItemE::ENROL_IN_ALPHA,
          MenuItemE::PAIRING}) {
        TEST_ASSERT_EQUAL_INT(-1, placeOf(menu, id));
    }
    // The ways out of it.
    for (const MenuItemE id :
         {MenuItemE::BACK, MenuItemE::BLUETOOTH_ONLY, MenuItemE::RESTART,
          MenuItemE::REMOVE_OWNER, MenuItemE::BLUETOOTH_PAIRING,
          MenuItemE::FORGET_BLUETOOTH}) {
        TEST_ASSERT_NOT_EQUAL(-1, placeOf(menu, id));
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_start_goes_straight_to_what_the_box_has_stored);
    RUN_TEST(test_every_other_box_starts_as_before);
    RUN_TEST(test_the_lockout_page_opens_no_wifi_setup);
    RUN_TEST(test_only_a_box_with_an_owner_can_be_switched);
    RUN_TEST(test_a_box_without_an_owner_has_the_settings_it_always_had);
    RUN_TEST(test_nothing_that_needs_wifi_is_offered_without_it);
    return UNITY_END();
}
