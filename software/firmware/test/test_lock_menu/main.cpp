#include <unity.h>

#include "../../src/structs/MenuItem.h"
#include "../../src/utils/breakTiming.h"

// rad-app#3406: with breaks off and emergency unlock allowed the lock menu
// picked lockedMenuNoBreak, which still listed Take A Break. Pressing it led
// to "Breaks Not Enabled. How did you get here?". These checks pin which
// items each combination of the break and emergency unlock settings shows
// (lockedMenuFor, used by LKBX::drawEmergencyMenu).

void setUp() {}
void tearDown() {}

namespace {

void assertItems(const MenuList& menu, const MenuItemE* expected, int size) {
    TEST_ASSERT_EQUAL_INT(size, menu.size);
    for (int i = 0; i < size; i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(expected[i], menu.items[i].id,
                                      "item in this position");
    }
}

bool offers(const MenuList& menu, MenuItemE id) {
    for (int i = 0; i < menu.size; i++) {
        if (menu.items[i].id == id) return true;
    }
    return false;
}

}  // namespace

void test_breaks_and_emergency_unlock_allowed() {
    const MenuItemE expected[] = {MenuItemE::BACK,  MenuItemE::SLEEP,
                                  MenuItemE::WIFI_SETTINGS, MenuItemE::BREAK,
                                  MenuItemE::EMERGENCY, MenuItemE::RESTART};
    assertItems(lockedMenuFor(true, true), expected, 6);
}

void test_breaks_off_emergency_unlock_allowed_has_no_break() {
    const MenuItemE expected[] = {MenuItemE::BACK, MenuItemE::SLEEP,
                                  MenuItemE::WIFI_SETTINGS,
                                  MenuItemE::EMERGENCY, MenuItemE::RESTART};
    assertItems(lockedMenuFor(true, false), expected, 5);
}

void test_breaks_allowed_emergency_unlock_off() {
    const MenuItemE expected[] = {MenuItemE::BACK, MenuItemE::SLEEP,
                                  MenuItemE::WIFI_SETTINGS, MenuItemE::BREAK,
                                  MenuItemE::RESTART};
    assertItems(lockedMenuFor(false, true), expected, 5);
}

void test_breaks_and_emergency_unlock_off() {
    const MenuItemE expected[] = {MenuItemE::BACK, MenuItemE::SLEEP,
                                  MenuItemE::WIFI_SETTINGS,
                                  MenuItemE::RESTART};
    assertItems(lockedMenuFor(false, false), expected, 4);
}

void test_each_item_follows_its_setting() {
    for (int e = 0; e < 2; e++) {
        for (int b = 0; b < 2; b++) {
            const MenuList menu = lockedMenuFor(e == 1, b == 1);
            TEST_ASSERT_EQUAL(b == 1, offers(menu, MenuItemE::BREAK));
            TEST_ASSERT_EQUAL(e == 1, offers(menu, MenuItemE::EMERGENCY));
            TEST_ASSERT_TRUE(offers(menu, MenuItemE::BACK));
            TEST_ASSERT_TRUE(offers(menu, MenuItemE::RESTART));
            // The vote item is added after Go Back at run time; every menu
            // leaves room for it.
            TEST_ASSERT_TRUE(menu.size < maxLockedMenuItems);
        }
    }
}

// rad-app#3452: a dashboard offer declined (or never accepted) before a local
// Lock Forever stays in the session store, and its settings used to choose the
// local lock's menu. With emergency unlock off nothing on the box opened it.
void test_local_lock_after_declined_offer_offers_emergency_unlock() {
    // The declined offer: emergency unlock off, breaks off, a voting link.
    const LockMenuSettings settings =
        lockMenuSettingsFor(true, false, false, true);
    TEST_ASSERT_TRUE(settings.emergencyUnlock);
    TEST_ASSERT_FALSE(settings.breaks);
    TEST_ASSERT_FALSE(settings.voteLink);
    const MenuItemE expected[] = {MenuItemE::BACK, MenuItemE::SLEEP,
                                  MenuItemE::WIFI_SETTINGS,
                                  MenuItemE::EMERGENCY, MenuItemE::RESTART};
    assertItems(lockedMenuFor(settings.emergencyUnlock, settings.breaks),
                expected, 5);
}

void test_local_lock_never_offers_a_stored_break() {
    // The rig unit's stored session was an abandoned one with breaks on.
    const LockMenuSettings settings =
        lockMenuSettingsFor(true, true, true, false);
    const MenuList menu = lockedMenuFor(settings.emergencyUnlock, settings.breaks);
    TEST_ASSERT_FALSE(offers(menu, MenuItemE::BREAK));
    TEST_ASSERT_TRUE(offers(menu, MenuItemE::EMERGENCY));
}

void test_local_lock_menu_is_the_same_whatever_is_stored() {
    // A local lock's menu is the one a box with an empty session store shows
    // (emergency unlock read as on, breaks as off).
    const LockMenuSettings empty =
        lockMenuSettingsFor(true, true, kBreakAllowedWhenUnset, false);
    for (int e = 0; e < 2; e++) {
        for (int b = 0; b < 2; b++) {
            for (int v = 0; v < 2; v++) {
                const LockMenuSettings settings =
                    lockMenuSettingsFor(true, e == 1, b == 1, v == 1);
                TEST_ASSERT_EQUAL(empty.emergencyUnlock,
                                  settings.emergencyUnlock);
                TEST_ASSERT_EQUAL(empty.breaks, settings.breaks);
                TEST_ASSERT_EQUAL(empty.voteLink, settings.voteLink);
            }
        }
    }
}

void test_dashboard_lock_follows_its_session() {
    for (int e = 0; e < 2; e++) {
        for (int b = 0; b < 2; b++) {
            for (int v = 0; v < 2; v++) {
                const LockMenuSettings settings =
                    lockMenuSettingsFor(false, e == 1, b == 1, v == 1);
                TEST_ASSERT_EQUAL(e == 1, settings.emergencyUnlock);
                TEST_ASSERT_EQUAL(b == 1, settings.breaks);
                TEST_ASSERT_EQUAL(v == 1, settings.voteLink);
            }
        }
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_breaks_and_emergency_unlock_allowed);
    RUN_TEST(test_breaks_off_emergency_unlock_allowed_has_no_break);
    RUN_TEST(test_breaks_allowed_emergency_unlock_off);
    RUN_TEST(test_breaks_and_emergency_unlock_off);
    RUN_TEST(test_each_item_follows_its_setting);
    RUN_TEST(test_local_lock_after_declined_offer_offers_emergency_unlock);
    RUN_TEST(test_local_lock_never_offers_a_stored_break);
    RUN_TEST(test_local_lock_menu_is_the_same_whatever_is_stored);
    RUN_TEST(test_dashboard_lock_follows_its_session);
    return UNITY_END();
}
