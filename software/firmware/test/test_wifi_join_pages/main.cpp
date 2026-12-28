#include <Arduino.h>
#include <unity.h>

#include <string>

#include "../../src/state/Events.h"
#include "../../src/ui/wifiJoinText.h"

using namespace sml;
using Outcome = WifiJoin::Outcome;
using wifiJoinText::Words;

// What the box and the phone say while the box joins the network saved on the
// phone's setup page, and after it could not (ui/wifiJoinText.h). That the
// box's texts fit beside the code is checked in test_qr_page_text.

// The drawing is stubbed. The transition rows are the exact fragment
// LKBX::InnerStateMachine includes.
struct Context {
    int entered = 0;
    int drawn = 0;
};
struct NextPage {};
struct Fixture {
    auto operator()() const {
        auto enter = [](Context& c) { ++c.entered; };
        auto drawWifiJoin = [](Context& c) { ++c.drawn; };
        return make_transition_table(
            *"home"_s + event<NextPage> = "init.preflight.wifiSetup"_s,
            "init.preflight.wifiSetup"_s + on_entry<_> / enter,
            "init.preflight.wifiSetup"_s + event<NextPage> = "pairing.wifi"_s,
            "pairing.wifi"_s + on_entry<_> / enter,
            "pairing.wifi"_s + event<NextPage> = "lockMenu.wifi"_s,
            "lockMenu.wifi"_s + on_entry<_> / enter,
            "lockMenu.wifi"_s + event<NextPage> = "emergency.wifi"_s,
            "emergency.wifi"_s + on_entry<_> / enter,
            "emergency.wifi"_s + event<NextPage> = "wmConfig"_s,
            "wmConfig"_s + on_entry<_> / enter,
            "wmConfig"_s + event<NextPage> = "update.wifi"_s,
            "update.wifi"_s + on_entry<_> / enter,
#include "../../src/state/WifiJoinTransitions.inc"
            "update.wifi"_s + event<NextPage> = "locked"_s);
    }
};
using Machine = sml::sm<Fixture, sml::testing>;

namespace {

    const Outcome kFailures[] = {Outcome::WrongPassword, Outcome::NotFound,
                                 Outcome::NotJoined};

    std::string phonePage(const Words& words, const char* joining) {
        std::string page;
        wifiJoinText::addPhonePage(page, words, joining);
        return page;
    }

    bool contains(const std::string& page, const char* text) {
        return page.find(text) != std::string::npos;
    }

}  // namespace

void setUp() {}
void tearDown() {}

void test_every_setup_page_draws_a_change_without_being_entered_again() {
    Context context;
    Machine machine{context};
    for (int page = 1; page <= 6; ++page) {
        TEST_ASSERT_TRUE(machine.process_event(NextPage{}));
        TEST_ASSERT_EQUAL(page, context.entered);
        TEST_ASSERT_TRUE(machine.process_event(WifiJoinChanged{}));
        // Entering a setup page opens a setup network of its own.
        TEST_ASSERT_EQUAL(page, context.entered);
        TEST_ASSERT_EQUAL(page, context.drawn);
    }
}

void test_a_page_that_was_left_in_the_meantime_is_not_drawn_over() {
    Context context;
    Machine machine{context};
    TEST_ASSERT_FALSE(machine.process_event(WifiJoinChanged{}));
    for (int page = 0; page < 7; ++page) machine.process_event(NextPage{});
    TEST_ASSERT_TRUE(machine.is("locked"_s));
    TEST_ASSERT_FALSE(machine.process_event(WifiJoinChanged{}));
    TEST_ASSERT_EQUAL(0, context.drawn);
}

void test_the_box_says_that_it_is_joining_and_why_it_could_not() {
    TEST_ASSERT_EQUAL_STRING("Connecting to Wi-Fi",
                             wifiJoinText::onTheBox(Outcome::None).title);
    TEST_ASSERT_EQUAL_STRING(
        "Wrong Wi-Fi Password",
        wifiJoinText::onTheBox(Outcome::WrongPassword).title);
    TEST_ASSERT_EQUAL_STRING("Wi-Fi Network Not Found",
                             wifiJoinText::onTheBox(Outcome::NotFound).title);
    TEST_ASSERT_EQUAL_STRING("Could Not Join Wi-Fi",
                             wifiJoinText::onTheBox(Outcome::NotJoined).title);
}

void test_the_phone_is_told_the_same() {
    for (const Outcome outcome : kFailures) {
        TEST_ASSERT_EQUAL_STRING(
            wifiJoinText::onTheBox(outcome).title,
            wifiJoinText::onThePhone(false, outcome).title);
    }
    TEST_ASSERT_EQUAL_STRING(
        "Connected", wifiJoinText::onThePhone(false, Outcome::Joined).title);
    // Saved without a name, or asked before anything was saved.
    TEST_ASSERT_EQUAL_STRING(
        "No Network", wifiJoinText::onThePhone(false, Outcome::None).title);
}

void test_the_phone_asks_again_only_while_the_box_is_joining() {
    const std::string joining =
        phonePage(wifiJoinText::onThePhone(true, Outcome::None), "Home Wi-Fi");
    TEST_ASSERT_TRUE(contains(joining, "content=\"3;url=/wifisave\""));
    TEST_ASSERT_TRUE(contains(joining, "joining <b>Home Wi-Fi</b>. This can"));
    for (const Outcome outcome : kFailures) {
        const std::string page =
            phonePage(wifiJoinText::onThePhone(false, outcome), "");
        TEST_ASSERT_FALSE(contains(page, "http-equiv"));
        TEST_ASSERT_FALSE(contains(page, "<b>"));
    }
}

void test_the_phone_can_go_back_to_the_form() {
    for (const Outcome outcome : kFailures) {
        TEST_ASSERT_TRUE(
            contains(phonePage(wifiJoinText::onThePhone(false, outcome), ""),
                     "<a href=\"/0wifi\">Choose the network again</a>"));
    }
}

void test_a_network_name_cannot_become_a_part_of_the_page() {
    const std::string page =
        phonePage(wifiJoinText::onThePhone(true, Outcome::None),
                  "<script>\"a\" & 'b'</script>");
    TEST_ASSERT_FALSE(contains(page, "<script"));
    TEST_ASSERT_TRUE(contains(page,
                              "<b>&lt;script&gt;&quot;a&quot; &amp; "
                              "&#39;b&#39;&lt;/script&gt;</b>"));
}

void test_the_phones_page_fits_the_room_kept_for_it() {
    // A name has at most 32 characters, and one takes at most six on the page.
    const std::string longestName(32, '"');
    size_t longest = phonePage(wifiJoinText::onThePhone(true, Outcome::None),
                               longestName.c_str())
                         .size();
    for (const Outcome outcome : kFailures) {
        const size_t size =
            phonePage(wifiJoinText::onThePhone(false, outcome), "").size();
        if (size > longest) longest = size;
    }
    TEST_ASSERT_LESS_OR_EQUAL(wifiJoinText::kPhonePageBytes, longest);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_every_setup_page_draws_a_change_without_being_entered_again);
    RUN_TEST(test_a_page_that_was_left_in_the_meantime_is_not_drawn_over);
    RUN_TEST(test_the_box_says_that_it_is_joining_and_why_it_could_not);
    RUN_TEST(test_the_phone_is_told_the_same);
    RUN_TEST(test_the_phone_asks_again_only_while_the_box_is_joining);
    RUN_TEST(test_the_phone_can_go_back_to_the_form);
    RUN_TEST(test_a_network_name_cannot_become_a_part_of_the_page);
    RUN_TEST(test_the_phones_page_fits_the_room_kept_for_it);
    return UNITY_END();
}
