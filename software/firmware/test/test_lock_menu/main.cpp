#include <unity.h>

#include "../../src/structs/MenuItem.h"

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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_breaks_and_emergency_unlock_allowed);
    RUN_TEST(test_breaks_off_emergency_unlock_allowed_has_no_break);
    RUN_TEST(test_breaks_allowed_emergency_unlock_off);
    RUN_TEST(test_breaks_and_emergency_unlock_off);
    RUN_TEST(test_each_item_follows_its_setting);
    return UNITY_END();
}
