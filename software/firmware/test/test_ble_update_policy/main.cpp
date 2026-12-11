#include <unity.h>

#include "../../src/utils/bleUpdatePolicy.h"

using bleUpdate::BoxState;
using bleUpdate::Verdict;

void setUp() {}
void tearDown() {}

namespace {

// An open box on its home menu with nothing stored: the one state in which a
// development build takes a Bluetooth firmware update.
BoxState openIdleBox() {
    BoxState box;
    box.state = "home.idle";
    box.usbPowered = true;
    box.batteryKnown = true;
    box.batteryVolts = 4.1f;
    box.storageRead = true;
    return box;
}

void assertVerdict(Verdict expected, Verdict actual) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected), static_cast<int>(actual));
}

constexpr bool kBuilt = true;
constexpr bool kNotBuilt = false;

}  // namespace

// Staging and production builds have no direct OTA channel. Whatever the box
// is doing, a firmware write is refused.
void test_a_build_without_the_channel_refuses_every_firmware_write() {
    BoxState box = openIdleBox();
    assertVerdict(Verdict::unavailable,
                  bleUpdate::verdict("application", box, kNotBuilt));
    assertVerdict(Verdict::unavailable,
                  bleUpdate::verdict("filesystem", box, kNotBuilt));
    box.state = "locked";
    box.storedLocked = true;
    box.paddleLocked = true;
    assertVerdict(Verdict::unavailable,
                  bleUpdate::verdict("application", box, kNotBuilt));
}

void test_release_profiles_are_built_without_the_channel() {
#if defined(LKBX_BLE_DIRECT_OTA)
    TEST_FAIL_MESSAGE("the native test profile must not define LKBX_BLE_DIRECT_OTA");
#else
    TEST_ASSERT_FALSE(bleUpdate::kDirectOtaBuilt);
    assertVerdict(Verdict::unavailable,
                  bleUpdate::verdict("application", openIdleBox()));
#endif
}

void test_an_open_idle_box_takes_an_update_on_a_development_build() {
    BoxState box = openIdleBox();
    assertVerdict(Verdict::allowed,
                  bleUpdate::verdict("application", box, kBuilt));
    box.state = "home.settings";
    assertVerdict(Verdict::allowed,
                  bleUpdate::verdict("filesystem", box, kBuilt));
}

void test_a_locked_box_never_takes_an_update() {
    const char* lockedPages[] = {"locked",       "locked.timer",
                                 "locked.ready", "locked.frozen",
                                 "locked.break", "lockMenu",
                                 "emergency.blocked"};
    for (const char* page : lockedPages) {
        BoxState box = openIdleBox();
        box.state = page;
        box.storedLocked = true;
        box.sessionHeld = true;
        box.paddleLocked = true;
        assertVerdict(Verdict::notIdle,
                      bleUpdate::verdict("application", box, kBuilt));
    }
}

// The home menu with a lock still stored (a page that has not caught up yet,
// or a sensor that disagrees) is refused as well.
void test_a_stored_lock_or_session_or_closed_paddle_is_refused_on_the_home_menu() {
    BoxState box = openIdleBox();
    box.storedLocked = true;
    assertVerdict(Verdict::locked, bleUpdate::verdict("application", box, kBuilt));

    box = openIdleBox();
    box.sessionHeld = true;
    assertVerdict(Verdict::locked, bleUpdate::verdict("application", box, kBuilt));

    box = openIdleBox();
    box.paddleLocked = true;
    assertVerdict(Verdict::locked, bleUpdate::verdict("application", box, kBuilt));
}

void test_an_unread_lock_state_is_refused() {
    BoxState box = openIdleBox();
    box.storageRead = false;
    assertVerdict(Verdict::storageBusy,
                  bleUpdate::verdict("application", box, kBuilt));
}

void test_pages_other_than_the_home_menu_are_refused() {
    const char* pages[] = {"starting", "acceptLock", "timer", "pairing",
                           "update",   "calibrate",  "",      "home"};
    for (const char* page : pages) {
        BoxState box = openIdleBox();
        box.state = page;
        assertVerdict(Verdict::notIdle,
                      bleUpdate::verdict("application", box, kBuilt));
    }
    BoxState box = openIdleBox();
    box.state = nullptr;
    assertVerdict(Verdict::notIdle,
                  bleUpdate::verdict("application", box, kBuilt));
}

void test_an_unknown_or_missing_component_counts_as_a_firmware_write() {
    BoxState box = openIdleBox();
    box.state = "locked";
    assertVerdict(Verdict::unavailable,
                  bleUpdate::verdict("bootloader", box, kNotBuilt));
    assertVerdict(Verdict::unavailable,
                  bleUpdate::verdict(nullptr, box, kNotBuilt));
    assertVerdict(Verdict::notIdle,
                  bleUpdate::verdict("Restart", box, kBuilt));
}

void test_motion_and_a_low_battery_are_refused() {
    BoxState box = openIdleBox();
    box.state = "locking.motor";
    assertVerdict(Verdict::motorMoving,
                  bleUpdate::verdict("application", box, kBuilt));

    box = openIdleBox();
    box.usbPowered = false;
    box.batteryVolts = 3.4f;
    assertVerdict(Verdict::batteryLow,
                  bleUpdate::verdict("application", box, kBuilt));
}

// A restart keeps its old rule on every build: refused while the motor moves
// or on a low battery, accepted otherwise, locked or not.
void test_a_restart_keeps_its_old_rule() {
    BoxState box = openIdleBox();
    box.state = "locked.timer";
    box.storedLocked = true;
    box.sessionHeld = true;
    box.paddleLocked = true;
    box.storageRead = false;
    assertVerdict(Verdict::allowed, bleUpdate::verdict("restart", box, kNotBuilt));
    assertVerdict(Verdict::allowed, bleUpdate::verdict("restart", box, kBuilt));

    const char* moving[] = {"locking", "locking.motor", "unlocking",
                            "unlocking.motor", "emergency.unlock",
                            "emergency.unlocking"};
    for (const char* state : moving) {
        box.state = state;
        assertVerdict(Verdict::motorMoving,
                      bleUpdate::verdict("restart", box, kNotBuilt));
    }

    box = openIdleBox();
    box.usbPowered = false;
    box.batteryVolts = 3.49f;
    assertVerdict(Verdict::batteryLow,
                  bleUpdate::verdict("restart", box, kNotBuilt));
    box.batteryKnown = false;
    assertVerdict(Verdict::allowed,
                  bleUpdate::verdict("restart", box, kNotBuilt));
    box.batteryKnown = true;
    box.usbPowered = true;
    assertVerdict(Verdict::allowed,
                  bleUpdate::verdict("restart", box, kNotBuilt));
}

void test_the_session_states_that_keep_the_box_shut() {
    TEST_ASSERT_TRUE(bleUpdate::sessionKeepsBoxShut("locked"));
    TEST_ASSERT_TRUE(bleUpdate::sessionKeepsBoxShut("break"));
    TEST_ASSERT_TRUE(bleUpdate::sessionKeepsBoxShut("break_ending"));
    TEST_ASSERT_FALSE(bleUpdate::sessionKeepsBoxShut("unlocked"));
    TEST_ASSERT_FALSE(bleUpdate::sessionKeepsBoxShut("completed"));
    TEST_ASSERT_FALSE(bleUpdate::sessionKeepsBoxShut(""));
    TEST_ASSERT_FALSE(bleUpdate::sessionKeepsBoxShut(nullptr));
}

void test_every_refusal_has_a_code_and_a_message() {
    const Verdict refusals[] = {Verdict::unavailable, Verdict::motorMoving,
                                Verdict::batteryLow,  Verdict::notIdle,
                                Verdict::locked,      Verdict::storageBusy};
    for (Verdict verdict : refusals) {
        TEST_ASSERT_TRUE(bleUpdate::code(verdict)[0] != '\0');
        TEST_ASSERT_TRUE(bleUpdate::message(verdict)[0] != '\0');
    }
    TEST_ASSERT_EQUAL_STRING("ota_unavailable",
                             bleUpdate::code(Verdict::unavailable));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_build_without_the_channel_refuses_every_firmware_write);
    RUN_TEST(test_release_profiles_are_built_without_the_channel);
    RUN_TEST(test_an_open_idle_box_takes_an_update_on_a_development_build);
    RUN_TEST(test_a_locked_box_never_takes_an_update);
    RUN_TEST(test_a_stored_lock_or_session_or_closed_paddle_is_refused_on_the_home_menu);
    RUN_TEST(test_an_unread_lock_state_is_refused);
    RUN_TEST(test_pages_other_than_the_home_menu_are_refused);
    RUN_TEST(test_an_unknown_or_missing_component_counts_as_a_firmware_write);
    RUN_TEST(test_motion_and_a_low_battery_are_refused);
    RUN_TEST(test_a_restart_keeps_its_old_rule);
    RUN_TEST(test_the_session_states_that_keep_the_box_shut);
    RUN_TEST(test_every_refusal_has_a_code_and_a_message);
    return UNITY_END();
}
