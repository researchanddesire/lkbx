#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "../../src/constants/Sizes.h"
#include "../../src/ui/hintOutlines.h"
#include "../../src/ui/setupHints.h"
#include "../test_qr_page_text/fontMetrics.h"

// rad-app#3408: during first setup every error page showed "< Retry" and
// "Skip >", but nothing skipped. Enter opened Wi-Fi Setup (E-LOCK-10,
// E-LOCK-12) or tried the sign-in again (E-LOCK-11, 13, 14), and Back went
// back to the Wi-Fi step. E-LOCK-999 drew Continue on the left and Back on the
// right, the other way round from its buttons, and first setup's Wi-Fi Setup
// showed a Back hint that nothing answers. These checks pin the hints each of
// those pages draws (setupHints::forPage, used by the init.preflight.* pages
// in state/LKBX.h) against what the transition table does with each button.

void setUp() {}
void tearDown() {}

namespace {

using setupHints::Page;

constexpr Page ALL_PAGES[] = {Page::WIFI_ERROR, Page::SIGN_IN_ERROR,
                              Page::DEVICE_KEY_FAILED, Page::WIFI_SETUP};

void expectHint(const char* name, bool visible, const Action& hint) {
    TEST_ASSERT_EQUAL_STRING(name, hint.name);
    TEST_ASSERT_EQUAL(visible, hint.visible);
    TEST_ASSERT_FALSE(hint.hold);
}

// Adafruit_GFX::getTextBounds width of a FreeSans 9 pt label, as
// drawButtons measures it.
uint16_t labelWidth(const char* text) {
    const fontMetrics::Font& font = fontMetrics::FreeSans9pt7b;
    int16_t x = 0;
    int16_t minX = Display::WIDTH;
    int16_t maxX = -1;
    for (const char* c = text; *c; c++) {
        const fontMetrics::Glyph& g =
            font.glyphs[static_cast<unsigned char>(*c) - ' '];
        const int16_t x1 = x + g.xOffset;
        const int16_t x2 = x1 + g.width - 1;
        if (x1 < minX) minX = x1;
        if (x2 > maxX) maxX = x2;
        x += g.xAdvance;
    }
    return maxX >= minX ? static_cast<uint16_t>(maxX - minX + 1) : 0;
}

}  // namespace

void test_wifi_error_pages_offer_wifi_setup_and_retry() {
    // init.preflight.wifiError* + buttonPress = init.preflight.wifiSetup,
    // + backPress = init.preflight.wifiCheck.
    const setupHints::Hints hints = setupHints::forPage(Page::WIFI_ERROR);
    expectHint("Wi-Fi", true, hints.right);
    expectHint("Retry", true, hints.left);
}

void test_sign_in_error_pages_retry_on_enter_and_start_over_on_back() {
    // init.preflight.{mqttError, authRateLimited, signInFailed} + buttonPress
    // = init.preflight.mqttConnecting, + backPress = init.preflight.wifiCheck.
    const setupHints::Hints hints = setupHints::forPage(Page::SIGN_IN_ERROR);
    expectHint("Retry", true, hints.right);
    expectHint("Start Over", true, hints.left);
}

void test_device_key_page_continues_on_the_right() {
    // init.preflight.deviceKeyFailed + buttonPress =
    // init.preflight.mqttConnecting, + backPress = init.preflight.wifiCheck.
    const setupHints::Hints hints =
        setupHints::forPage(Page::DEVICE_KEY_FAILED);
    expectHint("Continue", true, hints.right);
    expectHint("Back", true, hints.left);
}

void test_first_setup_wifi_setup_has_no_back_hint() {
    // init.preflight.wifiSetup answers buttonPress (on to the update check)
    // and a Wi-Fi connection, but no backPress.
    const setupHints::Hints hints = setupHints::forPage(Page::WIFI_SETUP);
    expectHint("Continue", true, hints.right);
    TEST_ASSERT_FALSE(hints.left.visible);
}

void test_no_first_setup_page_offers_skip() {
    for (const Page page : ALL_PAGES) {
        const setupHints::Hints hints = setupHints::forPage(page);
        TEST_ASSERT_NOT_EQUAL(0, std::strcmp("Skip", hints.right.name));
        TEST_ASSERT_NOT_EQUAL(0, std::strcmp("Skip", hints.left.name));
    }
}

void test_both_hints_fit_side_by_side() {
    // Each shown hint gets an outline as wide as its label plus its arrow;
    // the two must not touch on a 320 px screen.
    for (const Page page : ALL_PAGES) {
        const setupHints::Hints hints = setupHints::forPage(page);
        const hintOutlines::Outlines out = hintOutlines::forHints(
            hints.left.visible, labelWidth(hints.left.name),
            hints.right.visible, labelWidth(hints.right.name), Display::WIDTH,
            Display::HEIGHT, Display::Padding::P2);
        if (out.count < 2) continue;
        const hintOutlines::Box& left = out.boxes[0];
        const hintOutlines::Box& right = out.boxes[1];
        TEST_ASSERT_LESS_THAN_INT16(right.x - 8, left.x + left.w);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_wifi_error_pages_offer_wifi_setup_and_retry);
    RUN_TEST(test_sign_in_error_pages_retry_on_enter_and_start_over_on_back);
    RUN_TEST(test_device_key_page_continues_on_the_right);
    RUN_TEST(test_first_setup_wifi_setup_has_no_back_hint);
    RUN_TEST(test_no_first_setup_page_offers_skip);
    RUN_TEST(test_both_hints_fit_side_by_side);
    return UNITY_END();
}
