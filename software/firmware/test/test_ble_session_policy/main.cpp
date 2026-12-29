#include <unity.h>

#include <initializer_list>

#include "../../src/utils/bleSessionPolicy.h"

using bleSession::Verdict;
using bleUpdate::BoxState;

void setUp() {}
void tearDown() {}

namespace {

// First setup or an open box with nothing stored.
BoxState openBox() {
    BoxState box;
    box.state = "home.idle";
    box.storageRead = true;
    return box;
}

void assertVerdict(Verdict expected, Verdict actual) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(expected), static_cast<int>(actual));
}

constexpr uint64_t kEnd = 1796990000000ULL;

}  // namespace

void test_a_hidden_timer_reports_no_end() {
    TEST_ASSERT_EQUAL_UINT64(0, bleSession::visibleLockEnd(kEnd, false));
    TEST_ASSERT_FALSE(bleSession::remainingTimeVisible(false));
}

void test_a_shown_timer_reports_its_end() {
    TEST_ASSERT_EQUAL_UINT64(kEnd, bleSession::visibleLockEnd(kEnd, true));
    TEST_ASSERT_TRUE(bleSession::remainingTimeVisible(true));
    TEST_ASSERT_EQUAL_UINT64(0, bleSession::visibleLockEnd(0, true));
}

void test_only_network_changes_are_wifi_changes() {
    TEST_ASSERT_TRUE(bleSession::changesWifiNetwork("wifi.configure"));
    TEST_ASSERT_TRUE(bleSession::changesWifiNetwork("wifi.connect"));
    TEST_ASSERT_TRUE(bleSession::changesWifiNetwork("wifi.forget"));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork("wifi.scan"));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork("wifi.status"));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork("wifi"));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork("wifi.forgetAll"));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork("WIFI.FORGET"));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork(""));
    TEST_ASSERT_FALSE(bleSession::changesWifiNetwork(nullptr));
}

void test_an_open_box_with_no_session_changes_its_wifi() {
    const BoxState box = openBox();
    for (const char* operation : {"wifi.configure", "wifi.connect", "wifi.forget"})
        assertVerdict(Verdict::allowed,
                      bleSession::wifiChangeVerdict(operation, box, false));
}

void test_a_locked_box_keeps_its_wifi() {
    BoxState box = openBox();
    box.state = "locked.timer";
    box.storedLocked = true;
    for (const char* operation : {"wifi.configure", "wifi.connect", "wifi.forget"})
        assertVerdict(Verdict::sessionHeld,
                      bleSession::wifiChangeVerdict(operation, box, false));
}

void test_a_held_session_keeps_its_wifi_on_a_break() {
    // On a break the paddle is open and nothing is stored as locked, but the
    // session still holds the box.
    BoxState box = openBox();
    box.state = "locked.break";
    box.sessionHeld = true;
    assertVerdict(Verdict::sessionHeld,
                  bleSession::wifiChangeVerdict("wifi.forget", box, false));
}

void test_an_unreadable_lock_state_refuses_the_change() {
    BoxState box = openBox();
    box.storageRead = false;
    assertVerdict(Verdict::storageBusy,
                  bleSession::wifiChangeVerdict("wifi.configure", box, false));
}

void test_a_network_the_box_is_joining_is_not_changed_under_it() {
    BoxState box = openBox();
    for (const char* operation : {"wifi.configure", "wifi.connect", "wifi.forget"})
        assertVerdict(Verdict::joining,
                      bleSession::wifiChangeVerdict(operation, box, true));
    assertVerdict(Verdict::allowed,
                  bleSession::wifiChangeVerdict("wifi.scan", box, true));
    // A lock is the reason that lasts.
    box.storedLocked = true;
    assertVerdict(Verdict::sessionHeld,
                  bleSession::wifiChangeVerdict("wifi.configure", box, true));
}

void test_scans_and_other_operations_are_not_this_rules_business() {
    BoxState box = openBox();
    box.storedLocked = true;
    box.sessionHeld = true;
    box.storageRead = false;
    for (const char* operation : {"wifi.scan", "system.restart", "ota.begin",
                                  "device.name", "input.press"})
        assertVerdict(Verdict::allowed,
                      bleSession::wifiChangeVerdict(operation, box, false));
}

// A box that is switched to Bluetooth only: a scan turns Wi-Fi on as well.
void test_what_needs_wifi_is_more_than_what_changes_it() {
    for (const char* operation :
         {"wifi.scan", "wifi.configure", "wifi.connect", "wifi.forget"})
        TEST_ASSERT_TRUE_MESSAGE(bleSession::needsWifi(operation), operation);
    for (const char* operation : {"wifi.status", "wifi", "device.name",
                                  "system.restart", "setting.write", ""})
        TEST_ASSERT_FALSE_MESSAGE(bleSession::needsWifi(operation), operation);
    TEST_ASSERT_FALSE(bleSession::needsWifi(nullptr));
}

void test_refusals_carry_rad_ble_codes_and_a_message() {
    TEST_ASSERT_EQUAL_STRING("invalid_state",
                             bleSession::code(Verdict::sessionHeld));
    TEST_ASSERT_EQUAL_STRING("busy", bleSession::code(Verdict::storageBusy));
    TEST_ASSERT_EQUAL_STRING("busy", bleSession::code(Verdict::joining));
    TEST_ASSERT_EQUAL_STRING("invalid_state",
                             bleSession::code(Verdict::wifiOff));
    TEST_ASSERT_EQUAL_STRING("", bleSession::code(Verdict::allowed));
    TEST_ASSERT_TRUE(strlen(bleSession::message(Verdict::sessionHeld)) > 0);
    TEST_ASSERT_TRUE(strlen(bleSession::message(Verdict::storageBusy)) > 0);
    TEST_ASSERT_TRUE(strlen(bleSession::message(Verdict::wifiOff)) > 0);
    TEST_ASSERT_TRUE(strlen(bleSession::message(Verdict::joining)) > 0);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_hidden_timer_reports_no_end);
    RUN_TEST(test_a_shown_timer_reports_its_end);
    RUN_TEST(test_only_network_changes_are_wifi_changes);
    RUN_TEST(test_an_open_box_with_no_session_changes_its_wifi);
    RUN_TEST(test_a_locked_box_keeps_its_wifi);
    RUN_TEST(test_a_held_session_keeps_its_wifi_on_a_break);
    RUN_TEST(test_an_unreadable_lock_state_refuses_the_change);
    RUN_TEST(test_a_network_the_box_is_joining_is_not_changed_under_it);
    RUN_TEST(test_scans_and_other_operations_are_not_this_rules_business);
    RUN_TEST(test_what_needs_wifi_is_more_than_what_changes_it);
    RUN_TEST(test_refusals_carry_rad_ble_codes_and_a_message);
    return UNITY_END();
}
