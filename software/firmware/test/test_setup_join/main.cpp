// The network saved on the phone's setup page, from Save to the box's own
// network in the driver again: the file that does it on the device, against a
// simulated Wi-Fi driver (driver.h). What comes next, and why a network could
// not be joined, is WifiJoin's (test_wifi_join).

#include <ArduinoFake.h>
#include <unity.h>

#include "driver.h"

using namespace fakeit;

// The real one brings WiFiManager. driver.h has the little it needs of it.
#define LOCKBOX_WM_H
#include "../../src/services/setupJoin.cpp"

Driver driver;
FakeWiFi WiFi;
FakeServer server;
FakeManager wm{&server};
unsigned long nowMs = 0;

namespace {

    using setupJoin::Step;

    // How often the loop of the setup network's task comes round.
    constexpr unsigned long kPassMs = 50;

    int changes = 0;

    Step pass() {
        nowMs += kPassMs;
        const Step step = setupJoin::service();
        if (step == Step::CHANGED) ++changes;
        return step;
    }

    void passes(int count) {
        while (count-- > 0) pass();
    }

    // Until the box has logged in once more.
    void untilLogin() {
        const int before = driver.logins;
        for (int i = 0; i < 100 && driver.logins == before; ++i) pass();
        TEST_ASSERT_EQUAL_MESSAGE(before + 1, driver.logins, "no login");
    }

    // The router refuses the password of the login that is running.
    void refuse() {
        setupJoin::noteStationLost(WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT);
        pass();
    }

    // And of all that follow.
    void refuseAll() {
        while (setupJoin::outcome() == WifiJoin::Outcome::None) {
            untilLogin();
            refuse();
        }
    }

    void assertOwnNetworkIsBack() {
        TEST_ASSERT_EQUAL_STRING("Home/right-home", driver.held().c_str());
        TEST_ASSERT_EQUAL_STRING("Home/right-home", driver.stored().c_str());
        TEST_ASSERT_EQUAL(WIFI_STORAGE_FLASH, driver.storage);
        TEST_ASSERT_TRUE(driver.reconnects);
        TEST_ASSERT_FALSE(setupJoin::running());
    }

    std::string answer(HTTPMethod method, const char *name = "",
                       const char *password = "") {
        server.asked = method;
        server.form = {{"s", name}, {"p", password}};
        setupJoin::answerPhone();
        return server.page;
    }

    bool has(const std::string &page, const char *text) {
        return page.find(text) != std::string::npos;
    }

}  // namespace

void setUp() {
    ArduinoFakeReset();
    When(Method(ArduinoFake(), millis)).AlwaysDo([]() { return nowMs; });
    setupJoin::cancel();
    driver = Driver();
    server = FakeServer();
    changes = 0;
}

void tearDown() {}

void test_a_wrong_password_costs_the_box_nothing() {
    TEST_ASSERT_TRUE(setupJoin::save("Hotspot", "mistyped"));
    TEST_ASSERT_TRUE(setupJoin::running());
    untilLogin();
    // The new network is in the driver's RAM only, and nobody else logs in.
    TEST_ASSERT_EQUAL_STRING("Hotspot/mistyped", driver.held().c_str());
    TEST_ASSERT_EQUAL_STRING("Home/right-home", driver.stored().c_str());
    TEST_ASSERT_FALSE(driver.reconnects);

    refuse();
    TEST_ASSERT_EQUAL(WifiJoin::Outcome::None, setupJoin::outcome());
    refuseAll();

    TEST_ASSERT_EQUAL(WifiJoin::Outcome::WrongPassword, setupJoin::outcome());
    TEST_ASSERT_EQUAL(2, driver.logins);
    assertOwnNetworkIsBack();
    // The page says it is joining, and then that the password was wrong.
    TEST_ASSERT_EQUAL(2, changes);
    // The box is on no network now, so it has to go back to its own.
    TEST_ASSERT_TRUE(setupJoin::cancel());
    TEST_ASSERT_FALSE(setupJoin::cancel());
}

void test_the_right_password_is_stored_once_the_box_is_on_the_network() {
    TEST_ASSERT_TRUE(setupJoin::save("Hotspot", "right-hotspot"));
    untilLogin();
    passes(20);
    TEST_ASSERT_EQUAL_STRING("Home/right-home", driver.stored().c_str());
    driver.connected = true;
    TEST_ASSERT_EQUAL(Step::JOINED, pass());

    TEST_ASSERT_EQUAL_STRING("Hotspot/right-hotspot", driver.stored().c_str());
    TEST_ASSERT_EQUAL(WIFI_STORAGE_FLASH, driver.storage);
    TEST_ASSERT_EQUAL(WifiJoin::Outcome::Joined, setupJoin::outcome());
    TEST_ASSERT_TRUE(driver.reconnects);
    TEST_ASSERT_FALSE(setupJoin::running());
    // The page is left because of it: the box stays on this network.
    const int leavings = driver.leavings;
    TEST_ASSERT_FALSE(setupJoin::cancel());
    TEST_ASSERT_EQUAL(leavings, driver.leavings);
    TEST_ASSERT_EQUAL_STRING("Hotspot/right-hotspot", driver.held().c_str());
}

void test_a_try_after_a_wrong_password_is_stored_too() {
    setupJoin::save("Hotspot", "mistyped");
    refuseAll();
    setupJoin::save("Hotspot", "right-hotspot");
    untilLogin();
    driver.connected = true;
    TEST_ASSERT_EQUAL(Step::JOINED, pass());
    TEST_ASSERT_EQUAL_STRING("Hotspot/right-hotspot", driver.stored().c_str());
}

// The driver drops a network that it already holds. After two saves of the same
// one it still has to reach the flash.
void test_a_network_that_differs_in_nothing_is_stored_again() {
    for (int i = 0; i < 2; ++i) {
        driver.flash = network("Home", "from-before");
        setupJoin::save("Hotspot", "right-hotspot");
        untilLogin();
        driver.connected = true;
        TEST_ASSERT_EQUAL(Step::JOINED, pass());
        TEST_ASSERT_EQUAL_STRING("Hotspot/right-hotspot",
                                 driver.stored().c_str());
    }
}

void test_a_new_password_for_the_network_on_the_form() {
    // The form shows the box's own network, and a phone sends no name then.
    TEST_ASSERT_TRUE(setupJoin::save("", "new-home-pass"));
    untilLogin();
    TEST_ASSERT_EQUAL_STRING("Home/new-home-pass", driver.held().c_str());
    TEST_ASSERT_EQUAL_STRING("Home/right-home", driver.stored().c_str());
    driver.connected = true;
    TEST_ASSERT_EQUAL(Step::JOINED, pass());
    TEST_ASSERT_EQUAL_STRING("Home/new-home-pass", driver.stored().c_str());
}

void test_a_name_of_full_length() {
    const char *name = "12345678901234567890123456789012";
    driver.ram = network(name, "right-home");
    TEST_ASSERT_TRUE(setupJoin::save("", "new-home-pass"));
    untilLogin();
    TEST_ASSERT_EQUAL_MEMORY(name, driver.ram.sta.ssid, 32);
    TEST_ASSERT_EQUAL_STRING("new-home-pass", reinterpret_cast<const char *>(
                                                  driver.ram.sta.password));
}

void test_leaving_the_page_in_the_middle_of_a_try() {
    setupJoin::save("Hotspot", "right-hotspot");
    untilLogin();
    passes(5);
    const int leavings = driver.leavings;
    // The driver is still busy with the login it has to end.
    driver.busy = 7;
    TEST_ASSERT_TRUE(setupJoin::cancel());
    TEST_ASSERT_EQUAL(leavings + 1, driver.leavings);
    TEST_ASSERT_EQUAL(7, driver.waits);
    assertOwnNetworkIsBack();
    TEST_ASSERT_EQUAL(WifiJoin::Outcome::None, setupJoin::outcome());
    TEST_ASSERT_EQUAL(Step::NOTHING, pass());
}

void test_leaving_never_waits_forever() {
    setupJoin::save("Hotspot", "right-hotspot");
    untilLogin();
    driver.busy = 1000;
    TEST_ASSERT_TRUE(setupJoin::cancel());
    TEST_ASSERT_EQUAL(40, driver.waits);
    TEST_ASSERT_FALSE(setupJoin::running());
}

void test_leaving_before_the_first_login_stays_on_the_own_network() {
    setupJoin::save("Hotspot", "right-hotspot");
    passes(5);
    TEST_ASSERT_FALSE(setupJoin::cancel());
    TEST_ASSERT_EQUAL(0, driver.leavings);
    TEST_ASSERT_TRUE(driver.connected);
    assertOwnNetworkIsBack();
}

void test_another_network_saved_in_the_middle_of_a_try() {
    setupJoin::save("Hotspot", "mistyped");
    untilLogin();
    const int leavings = driver.leavings;
    TEST_ASSERT_TRUE(setupJoin::save("Neighbour", "their-password"));
    TEST_ASSERT_EQUAL(leavings + 1, driver.leavings);
    // The first login's own answer comes too late to count.
    setupJoin::noteStationLost(WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT);
    untilLogin();
    TEST_ASSERT_EQUAL_STRING("Neighbour/their-password", driver.held().c_str());
    refuse();
    refuseAll();
    TEST_ASSERT_EQUAL(3, driver.logins);
    // The box's own network is still the one from before the first try.
    assertOwnNetworkIsBack();
}

void test_the_page_hears_at_once_and_the_network_follows() {
    setupJoin::save("Hotspot", "mistyped");
    untilLogin();
    setupJoin::noteStationLost(WIFI_REASON_AUTH_FAIL);
    pass();
    untilLogin();
    driver.busy = 3;
    setupJoin::noteStationLost(WIFI_REASON_AUTH_FAIL);
    TEST_ASSERT_EQUAL(Step::CHANGED, pass());
    TEST_ASSERT_EQUAL(WifiJoin::Outcome::WrongPassword, setupJoin::outcome());
    // Until the driver has the box's own network, nobody else may change it.
    TEST_ASSERT_TRUE(setupJoin::running());
    passes(2);
    TEST_ASSERT_TRUE(setupJoin::running());
    pass();
    assertOwnNetworkIsBack();
    // And the page is not drawn again for it.
    TEST_ASSERT_EQUAL(2, changes);
}

void test_a_network_that_is_not_there() {
    setupJoin::save("Nowhere", "some-password");
    while (setupJoin::outcome() == WifiJoin::Outcome::None) {
        untilLogin();
        setupJoin::noteStationLost(WIFI_REASON_NO_AP_FOUND);
        pass();
    }
    TEST_ASSERT_EQUAL(WifiJoin::Outcome::NotFound, setupJoin::outcome());
    assertOwnNetworkIsBack();
}

void test_a_driver_that_takes_no_login() {
    driver.takesLogins = false;
    setupJoin::save("Hotspot", "right-hotspot");
    for (int i = 0; i < 400 && setupJoin::running(); ++i) pass();
    TEST_ASSERT_EQUAL(WifiJoin::Outcome::NotJoined, setupJoin::outcome());
    TEST_ASSERT_EQUAL(3, driver.logins);
    assertOwnNetworkIsBack();
}

void test_a_box_that_has_no_network_yet() {
    driver.ram = driver.flash = network("", "");
    driver.connected = false;
    TEST_ASSERT_FALSE(setupJoin::save("", "some-password"));
    TEST_ASSERT_FALSE(setupJoin::save("", ""));
    TEST_ASSERT_FALSE(setupJoin::running());
    TEST_ASSERT_EQUAL(Step::NOTHING, pass());

    TEST_ASSERT_TRUE(setupJoin::save("Hotspot", "mistyped"));
    refuseAll();
    TEST_ASSERT_EQUAL_STRING("/", driver.stored().c_str());
    TEST_ASSERT_EQUAL_STRING("/", driver.held().c_str());
}

void test_the_phone_hears_how_it_goes() {
    std::string page = answer(HTTP_POST, "Hot<spot>", "mistyped");
    TEST_ASSERT_TRUE(has(page, Str::Portal::JOINING_TITLE));
    TEST_ASSERT_TRUE(has(page, "Hot&lt;spot&gt;"));
    TEST_ASSERT_TRUE(has(page, "http-equiv=\"refresh\""));
    untilLogin();
    // It asks again: nothing is saved a second time.
    page = answer(HTTP_GET, "Hot<spot>", "mistyped");
    TEST_ASSERT_TRUE(has(page, Str::Portal::JOINING_TITLE));
    refuse();
    refuseAll();
    TEST_ASSERT_EQUAL(2, driver.logins);
    page = answer(HTTP_GET);
    TEST_ASSERT_TRUE(has(page, Str::Screen::WIFI_WRONG_PASSWORD_TITLE));
    TEST_ASSERT_TRUE(has(page, Str::Portal::WRONG_PASSWORD_DESC));
    TEST_ASSERT_FALSE(has(page, "http-equiv=\"refresh\""));
    // The password is on none of its pages.
    TEST_ASSERT_FALSE(has(page, "mistyped"));
}

void test_the_phone_sends_an_empty_form() {
    setupJoin::save("Hotspot", "mistyped");
    refuseAll();
    // Not the outcome of the network before.
    const std::string page = answer(HTTP_POST);
    TEST_ASSERT_TRUE(has(page, Str::Portal::NO_NETWORK_TITLE));
    TEST_ASSERT_FALSE(setupJoin::running());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_a_wrong_password_costs_the_box_nothing);
    RUN_TEST(test_the_right_password_is_stored_once_the_box_is_on_the_network);
    RUN_TEST(test_a_try_after_a_wrong_password_is_stored_too);
    RUN_TEST(test_a_network_that_differs_in_nothing_is_stored_again);
    RUN_TEST(test_a_new_password_for_the_network_on_the_form);
    RUN_TEST(test_a_name_of_full_length);
    RUN_TEST(test_leaving_the_page_in_the_middle_of_a_try);
    RUN_TEST(test_leaving_never_waits_forever);
    RUN_TEST(test_leaving_before_the_first_login_stays_on_the_own_network);
    RUN_TEST(test_another_network_saved_in_the_middle_of_a_try);
    RUN_TEST(test_the_page_hears_at_once_and_the_network_follows);
    RUN_TEST(test_a_network_that_is_not_there);
    RUN_TEST(test_a_driver_that_takes_no_login);
    RUN_TEST(test_a_box_that_has_no_network_yet);
    RUN_TEST(test_the_phone_hears_how_it_goes);
    RUN_TEST(test_the_phone_sends_an_empty_form);
    return UNITY_END();
}
