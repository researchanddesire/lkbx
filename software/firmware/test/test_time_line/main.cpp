#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "../../src/constants/Sizes.h"
#include "../../src/constants/strings.h"
#include "../../src/ui/lockoutTimeLine.h"
#include "../../src/ui/timeLine.h"
#include "../test_qr_page_text/fontMetrics.h"

// rad-app#3414: the locked page said "Connect Wi-Fi to see time remaining"
// whenever the clock was not verified, and that replaced "Time Hidden": a
// hidden timer promised to show its time once Wi-Fi was connected, and a box
// on Wi-Fi that had not heard from the dashboard yet asked for Wi-Fi while
// its status bar showed Wi-Fi up.

void setUp() {}
void tearDown() {}

namespace {

using timeLine::Shows;

constexpr int16_t W = Display::WIDTH;
constexpr int16_t MARGIN = Display::Padding::P2;

// Adafruit_GFX::getTextBounds(text, 0, 0, ...) for FreeSans 9 pt, from the
// font's glyph table: x1, w, y1 (the ink's top, from the baseline) and h.
struct Ink {
    int16_t x1;
    int16_t w;
    int16_t y1;
    int16_t h;
};

Ink measure(const char* text) {
    const fontMetrics::Font& font = fontMetrics::FreeSans9pt7b;
    int16_t x = 0;
    int16_t minX = W, maxX = -1, minY = 100, maxY = -100;
    for (const char* c = text; *c != '\0'; ++c) {
        const fontMetrics::Glyph& g =
            font.glyphs[static_cast<unsigned char>(*c) - ' '];
        if (g.width > 0 && g.height > 0) {
            const int16_t gx = x + g.xOffset;
            if (gx < minX) minX = gx;
            if (gx + g.width - 1 > maxX) maxX = gx + g.width - 1;
            if (g.yOffset < minY) minY = g.yOffset;
            if (g.yOffset + g.height - 1 > maxY) maxY = g.yOffset + g.height - 1;
        }
        x += g.xAdvance;
    }
    return {minX, static_cast<int16_t>(maxX - minX + 1), minY,
            static_cast<int16_t>(maxY - minY + 1)};
}

// The locked page centres the line: (W - w) / 2.
void expectCentredInsideTheMargins(const Ink& ink) {
    const int16_t left = (W - ink.w) / 2 + ink.x1;
    TEST_ASSERT_GREATER_OR_EQUAL_INT16(MARGIN, left);
    TEST_ASSERT_LESS_OR_EQUAL_INT16(W - MARGIN, left + ink.w);
}

// The lockout page starts the line at the description's left edge, in the
// band between the QR code and the hint row (ui/lockoutTimeLine.h).
void expectInTheLockoutBand(const Ink& ink) {
    const int16_t right = lockoutTimeLine::LEFT + ink.x1 + ink.w - 1;
    TEST_ASSERT_LESS_THAN_INT16(W - MARGIN, right);
    const int16_t baseline = lockoutTimeLine::TOP +
                             lockoutTimeLine::baseline(ink.y1, ink.h);
    TEST_ASSERT_GREATER_OR_EQUAL_INT16(lockoutTimeLine::TOP,
                                       baseline + ink.y1);
    TEST_ASSERT_LESS_THAN_INT16(lockoutTimeLine::BOTTOM,
                                baseline + ink.y1 + ink.h);
}

}  // namespace

void test_a_hidden_timer_reads_time_hidden_whatever_the_clock_and_wifi() {
    for (int clock = 0; clock < 2; ++clock) {
        for (int wifi = 0; wifi < 2; ++wifi) {
            TEST_ASSERT_TRUE(Shows::TIME_HIDDEN ==
                             timeLine::choose(false, clock, wifi));
        }
    }
    TEST_ASSERT_EQUAL_STRING(Str::Screen::TIME_HIDDEN,
                             timeLine::fixedText(Shows::TIME_HIDDEN));
    TEST_ASSERT_FALSE(timeLine::isNotice(Shows::TIME_HIDDEN));
}

void test_a_visible_timer_with_a_verified_clock_shows_the_time() {
    TEST_ASSERT_TRUE(Shows::TIME == timeLine::choose(true, true, true));
    // The clock stays verified when Wi-Fi drops; the time keeps showing.
    TEST_ASSERT_TRUE(Shows::TIME == timeLine::choose(true, true, false));
    TEST_ASSERT_NULL(timeLine::fixedText(Shows::TIME));
    TEST_ASSERT_FALSE(timeLine::isNotice(Shows::TIME));
}

void test_an_unverified_clock_asks_for_wifi_only_while_wifi_is_down() {
    TEST_ASSERT_TRUE(Shows::CONNECT_WIFI ==
                     timeLine::choose(true, false, false));
    TEST_ASSERT_EQUAL_STRING(Str::Screen::WIFI_FOR_TIME,
                             timeLine::fixedText(Shows::CONNECT_WIFI));
    TEST_ASSERT_EQUAL_STRING("Connect Wi-Fi to see time remaining",
                             timeLine::fixedText(Shows::CONNECT_WIFI));

    TEST_ASSERT_TRUE(Shows::CLOCK_NOT_SET ==
                     timeLine::choose(true, false, true));
    TEST_ASSERT_EQUAL_STRING(Str::Screen::CLOCK_FOR_TIME,
                             timeLine::fixedText(Shows::CLOCK_NOT_SET));
    TEST_ASSERT_NULL(strstr(timeLine::fixedText(Shows::CLOCK_NOT_SET), "Wi-Fi"));

    TEST_ASSERT_TRUE(timeLine::isNotice(Shows::CONNECT_WIFI));
    TEST_ASSERT_TRUE(timeLine::isNotice(Shows::CLOCK_NOT_SET));
}

void test_both_notices_fit_the_locked_page_and_the_lockout_band() {
    const Ink connect = measure(Str::Screen::WIFI_FOR_TIME);
    // The value test_lockout_time_line holds for this line.
    TEST_ASSERT_EQUAL_INT16(1, connect.x1);
    TEST_ASSERT_EQUAL_INT16(289, connect.w);
    TEST_ASSERT_EQUAL_INT16(-12, connect.y1);
    TEST_ASSERT_EQUAL_INT16(17, connect.h);

    const Ink clock = measure(Str::Screen::CLOCK_FOR_TIME);
    TEST_ASSERT_LESS_OR_EQUAL_INT16(connect.w, clock.w);

    expectCentredInsideTheMargins(connect);
    expectCentredInsideTheMargins(clock);
    expectInTheLockoutBand(connect);
    expectInTheLockoutBand(clock);
}

// Under the time left of an owner's session once the box has lost its clock.
// The time it goes on with can be more than is really left, and only the
// dashboard's time brings the real end back. Without Wi-Fi the wearer has to
// see to that; a box that is on Wi-Fi only waits for it.
void test_a_lost_clock_says_how_the_real_time_comes_back() {
    TEST_ASSERT_EQUAL_STRING("Clock lost. Connect Wi-Fi to set it.",
                             timeLine::clockLostText(false));
    TEST_ASSERT_EQUAL_STRING("Clock lost. Waiting for the time.",
                             timeLine::clockLostText(true));
    expectCentredInsideTheMargins(measure(timeLine::clockLostText(false)));
    expectCentredInsideTheMargins(measure(timeLine::clockLostText(true)));
    // With Bluetooth only it does not come back, whatever Wi-Fi is.
    for (const bool wifiUp : {false, true}) {
        TEST_ASSERT_EQUAL_STRING("Clock lost. Time may be too long.",
                                 timeLine::clockLostText(wifiUp, true));
    }
    expectCentredInsideTheMargins(measure(timeLine::clockLostText(false, true)));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_hidden_timer_reads_time_hidden_whatever_the_clock_and_wifi);
    RUN_TEST(test_a_visible_timer_with_a_verified_clock_shows_the_time);
    RUN_TEST(test_an_unverified_clock_asks_for_wifi_only_while_wifi_is_down);
    RUN_TEST(test_both_notices_fit_the_locked_page_and_the_lockout_band);
    RUN_TEST(test_a_lost_clock_says_how_the_real_time_comes_back);
    return UNITY_END();
}
