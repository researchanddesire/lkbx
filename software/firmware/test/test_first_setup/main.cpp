#include <Arduino.h>
#include <unity.h>

#include "../../src/state/Events.h"
#include "../../src/utils/firstSetup.h"

// The way of a start from the logo to the session read, for a new box, a box
// that has been set up and a box that holds a lock (rad-app#4114). The
// transition rows are the exact fragment used by LKBX::InnerStateMachine
// (FirstSetupTransitions.inc) and the rule is the real firstSetup::isOver.
// The guards and actions read and write NVS in production, so here they work
// on a plain context. `start` plays what the tasks of the steps send, for a
// network and a dashboard that can or cannot be reached. The sign-in stores
// what persistLockboxAuthToNvs does (software/scripts/test_session_state.py
// holds that part of the code).

using namespace sml;

struct Context {
    firstSetup::Stored stored{true, false, false, false};
    bool wifiSaved = false;
    bool needsPairing = false;
};

struct Noop {};
struct Fixture {
    auto operator()() const {
        auto hasFinishedOnboarding = [](Context& c) {
            return firstSetup::isOver(c.stored);
        };
        auto isStoredLockEnded = [](Context& c) {
            return c.stored.read && !c.stored.locked;
        };
        auto hasSavedWifiCredentials = [](Context& c) { return c.wifiSaved; };
        auto needsPairing = [](Context& c) { return c.needsPairing; };
        auto isError = [](ErrorT expected) {
            return [expected](const auto& e) { return e.error == expected; };
        };
        auto isMqttConnectionError = [](const auto& e) {
            return e.error == ErrorT::MQTT_AUTH_FAILED ||
                   e.error == ErrorT::MQTT_TIMEOUT ||
                   e.error == ErrorT::AUTH_RATE_LIMITED ||
                   e.error == ErrorT::DASHBOARD_SIGN_IN_FAILED;
        };
        auto setOnboardingComplete = [](Context& c) { c.stored.finished = true; };
        auto saveWifiSync = [](Context& c, const WiFiSync&) { c.wifiSaved = true; };
        auto holdStart = [](Context&) {};
        return make_transition_table(
            *"fixture"_s + event<Noop> = "fixture"_s,
#include "../../src/state/FirstSetupTransitions.inc"
            "fixture"_s + event<Done> = "fixture"_s
        );
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

// What a start finds.
struct World {
    bool network = true;
    ErrorT networkError = ErrorT::WIFI_NETWORK_UNREACHABLE;
    // Done, or what the sign-in ends with.
    ErrorT signIn = ErrorT::UNDEFINED;
    // Whether the dashboard has an account for the box. The box learns it
    // from a sign-in that works.
    bool paired = false;
    bool pairingKnown = true;
};

void setUp() {}
void tearDown() {}

// Plays a start until the session is read or a page waits for a press.
static void run(Context& c, Machine& machine, const World& world) {
    bool online = false;
    for (int step = 0; step < 12; ++step) {
        if (machine.is("init.preflight"_s) ||
            machine.is("init.preflight.wifiCheck"_s) ||
            machine.is("init.preflight.updateCheck"_s) ||
            machine.is("init.preflight.datetimeSync"_s) ||
            machine.is("init.preflight.pairingSuccess"_s)) {
            machine.process_event(Done{});
        } else if (machine.is("init.preflight.wifiConnecting"_s)) {
            online = world.network;
            if (online) machine.process_event(Done{});
            else machine.process_event(Error{.error = world.networkError});
        } else if (machine.is("init.preflight.mqttConnecting"_s)) {
            // Offline the sign-in task lets the start go on at once.
            if (!online || world.signIn == ErrorT::UNDEFINED) {
                c.needsPairing = online && !world.paired;
                if (online && world.paired) {
                    c.stored.paired = true;
                    c.stored.finished = true;
                }
                machine.process_event(Done{});
            } else {
                machine.process_event(Error{.error = world.signIn});
            }
        } else if (machine.is("init.preflight.pairingCheck"_s)) {
            if (online && !world.pairingKnown) {
                machine.process_event(Error{.error = ErrorT::SERVER_UNREACHABLE});
            } else {
                machine.process_event(Done{});
            }
        } else {
            return;
        }
    }
    TEST_FAIL_MESSAGE("the start goes round in circles");
}

struct Box {
    Context c;
    Machine machine{c};
    explicit Box(const Context& context) : c(context) {}
    void start(const World& world) {
        machine.set_current_states("init.preflight"_s);
        run(c, machine, world);
    }
    template <class Event>
    void press(const World& world) {
        TEST_ASSERT_TRUE(machine.process_event(Event{}));
        run(c, machine, world);
    }
};

#define ASSERT_AT(box, state) TEST_ASSERT_TRUE_MESSAGE((box).machine.is(state##_s), state)

static const World kNoNetwork{.network = false};
static const World kNoDashboard{.signIn = ErrorT::DASHBOARD_SIGN_IN_FAILED,
                                .pairingKnown = false};
static const World kPaired{.paired = true};
static const World kUnpaired{};

// The worlds a start can meet, each with a network saved and without one.
static const World kWorlds[] = {
    kNoNetwork,
    {.network = false, .networkError = ErrorT::WIFI_AUTH_FAILED},
    {.network = false, .networkError = ErrorT::WIFI_NO_IP},
    {.network = false, .networkError = ErrorT::SERVER_UNREACHABLE},
    kNoDashboard,
    {.signIn = ErrorT::AUTH_RATE_LIMITED, .pairingKnown = false},
    {.signIn = ErrorT::MQTT_AUTH_FAILED},
    {.signIn = ErrorT::MQTT_TIMEOUT, .paired = true},
    kPaired,
    kUnpaired,
};

void test_the_rule() {
    using firstSetup::isOver;
    using firstSetup::Stored;
    TEST_ASSERT_FALSE(isOver(Stored{true, false, false, false}));
    TEST_ASSERT_TRUE(isOver(Stored{true, true, false, false}));
    TEST_ASSERT_TRUE(isOver(Stored{true, false, true, false}));
    TEST_ASSERT_TRUE(isOver(Stored{true, false, false, true}));
    // Settings that cannot be read never hold a locked box up.
    TEST_ASSERT_TRUE(isOver(Stored{}));
}

// The reported case: Next on the welcome page, then the box is paired.
void test_next_and_a_pairing_end_the_first_setup() {
    Box box{Context{}};
    box.start(kUnpaired);
    ASSERT_AT(box, "init.preflight.welcome");
    box.press<ButtonPress>(kUnpaired);
    ASSERT_AT(box, "init.preflight.wifiSetup");
    box.c.wifiSaved = true;
    box.press<WifiConnected>(kUnpaired);
    ASSERT_AT(box, "init.preflight.pairingPrompt");
    TEST_ASSERT_FALSE(box.c.stored.finished);
    box.press<PairingConfirmed>(kUnpaired);
    ASSERT_AT(box, "init.preflight.syncLockState");
    TEST_ASSERT_TRUE(box.c.stored.finished);

    // From now on it starts by itself, whatever it finds. (Only a dashboard
    // that no longer has an account for it gets the pairing code again.)
    for (const World& world : kWorlds) {
        if (!world.paired && world.signIn == ErrorT::UNDEFINED && world.network) continue;
        box.start(world);
        ASSERT_AT(box, "init.preflight.syncLockState");
    }
}

// Paired from the dashboard after the code was skipped: the next sign-in
// says so, and that start is the last with a welcome page.
void test_a_sign_in_of_a_paired_box_ends_the_first_setup() {
    Context c;
    c.wifiSaved = true;
    Box box{c};
    box.start(kPaired);
    ASSERT_AT(box, "init.preflight.welcome");
    box.press<ButtonPress>(kPaired);
    ASSERT_AT(box, "init.preflight.syncLockState");
    box.start(kPaired);
    ASSERT_AT(box, "init.preflight.syncLockState");

    // The dashboard's restart command clears the stored pairing.
    box.c.stored.paired = false;
    box.start(kNoNetwork);
    ASSERT_AT(box, "init.preflight.syncLockState");
}

// A box that was set up with Next before this rule: right after the update
// only the pairing is stored.
void test_a_box_paired_long_ago_starts_by_itself() {
    for (const World& world : {kPaired, kNoNetwork, kNoDashboard}) {
        Context c;
        c.wifiSaved = true;
        c.stored.paired = true;
        Box box{c};
        box.start(world);
        ASSERT_AT(box, "init.preflight.syncLockState");
    }
}

// A stored lock is reached without a press in every world, whatever is
// stored about the setup, the network and the pairing.
void test_a_locked_box_never_waits_for_a_press() {
    for (const World& world : kWorlds) {
        for (int bits = 0; bits < 8; ++bits) {
            Context c;
            c.stored.locked = true;
            c.stored.finished = (bits & 1) != 0;
            c.stored.paired = (bits & 2) != 0;
            c.wifiSaved = (bits & 4) != 0;
            Box box{c};
            box.start(world);
            ASSERT_AT(box, "init.preflight.syncLockState");
        }
    }
}

void test_a_box_whose_settings_cannot_be_read_does_not_wait_either() {
    for (const World& world : kWorlds) {
        Context c;
        c.stored = firstSetup::Stored{};
        Box box{c};
        box.start(world);
        ASSERT_AT(box, "init.preflight.syncLockState");
    }
}

// A lock ends no setup for good: tried out in a shop, the box still welcomes
// the person who bought it.
void test_a_lock_that_has_ended_leaves_the_welcome_page() {
    Context c;
    c.stored.locked = true;
    Box box{c};
    box.start(kNoNetwork);
    ASSERT_AT(box, "init.preflight.syncLockState");
    TEST_ASSERT_FALSE(box.c.stored.finished);
    box.c.stored.locked = false;
    box.start(kNoNetwork);
    ASSERT_AT(box, "init.preflight.welcome");
}

// A new box is guided as before: welcome, Wi-Fi setup, the error pages.
void test_a_new_box_is_guided_through_its_setup() {
    struct {
        World world;
        const char* page;
        bool (*at)(Machine&);
    } const cases[] = {
        {kNoNetwork, "wifiErrorNetwork",
         [](Machine& m) { return m.is("init.preflight.wifiErrorNetwork"_s); }},
        {{.network = false, .networkError = ErrorT::WIFI_AUTH_FAILED}, "wifiErrorAuth",
         [](Machine& m) { return m.is("init.preflight.wifiErrorAuth"_s); }},
        {{.network = false, .networkError = ErrorT::WIFI_NO_IP}, "wifiErrorNoIp",
         [](Machine& m) { return m.is("init.preflight.wifiErrorNoIp"_s); }},
        {{.network = false, .networkError = ErrorT::SERVER_UNREACHABLE}, "wifiErrorServer",
         [](Machine& m) { return m.is("init.preflight.wifiErrorServer"_s); }},
        {kNoDashboard, "signInFailed",
         [](Machine& m) { return m.is("init.preflight.signInFailed"_s); }},
        {{.signIn = ErrorT::AUTH_RATE_LIMITED}, "authRateLimited",
         [](Machine& m) { return m.is("init.preflight.authRateLimited"_s); }},
        {{.signIn = ErrorT::DEVICE_KEY_FAILED}, "deviceKeyFailed",
         [](Machine& m) { return m.is("init.preflight.deviceKeyFailed"_s); }},
        {{.signIn = ErrorT::MQTT_TIMEOUT}, "mqttError",
         [](Machine& m) { return m.is("init.preflight.mqttError"_s); }},
        {{.pairingKnown = false}, "wifiErrorServer",
         [](Machine& m) { return m.is("init.preflight.wifiErrorServer"_s); }},
    };
    for (const auto& expected : cases) {
        Box box{Context{}};
        box.start(expected.world);
        ASSERT_AT(box, "init.preflight.welcome");
        box.press<ButtonPress>(expected.world);
        ASSERT_AT(box, "init.preflight.wifiSetup");
        box.c.wifiSaved = true;
        box.press<WifiConnected>(expected.world);
        TEST_ASSERT_TRUE_MESSAGE(expected.at(box.machine), expected.page);
    }

    // Neither paired nor used, it is still new at its next start.
    Box box{Context{}};
    box.start(kNoNetwork);
    box.press<ButtonPress>(kNoNetwork);
    box.press<ButtonPress>(kNoNetwork);
    ASSERT_AT(box, "init.preflight.syncLockState");
    box.start(kNoNetwork);
    ASSERT_AT(box, "init.preflight.welcome");
}

// "Don't show again" and the pages of an open box stay as they were.
void test_an_open_box_still_asks_for_its_network_and_its_pairing() {
    Box box{Context{}};
    box.start(kUnpaired);
    box.press<BackPress>(kUnpaired);
    ASSERT_AT(box, "init.preflight.wifiSetup");
    box.start(kUnpaired);
    ASSERT_AT(box, "init.preflight.wifiSetup");
    box.press<ButtonPress>(kUnpaired);
    ASSERT_AT(box, "init.preflight.syncLockState");

    box.c.wifiSaved = true;
    box.start(kUnpaired);
    ASSERT_AT(box, "init.preflight.pairingPrompt");
    box.press<ButtonPress>(kUnpaired);
    ASSERT_AT(box, "init.preflight.syncLockState");
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_rule);
    RUN_TEST(test_next_and_a_pairing_end_the_first_setup);
    RUN_TEST(test_a_sign_in_of_a_paired_box_ends_the_first_setup);
    RUN_TEST(test_a_box_paired_long_ago_starts_by_itself);
    RUN_TEST(test_a_locked_box_never_waits_for_a_press);
    RUN_TEST(test_a_box_whose_settings_cannot_be_read_does_not_wait_either);
    RUN_TEST(test_a_lock_that_has_ended_leaves_the_welcome_page);
    RUN_TEST(test_a_new_box_is_guided_through_its_setup);
    RUN_TEST(test_an_open_box_still_asks_for_its_network_and_its_pairing);
    return UNITY_END();
}
