#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "../../src/constants/Sizes.h"
#include "../../src/constants/strings.h"
#include "../../src/ui/hintOutlines.h"
#include "../../src/ui/lockoutTimeLine.h"
#include "fontMetrics.h"

// rad-app#3409: two first-setup error titles were wider than the screen, so
// the heading broke mid-word ("Fail" / "ed" at x 0, over the rule), and four
// error descriptions needed a sixth or seventh line, which ran onto the button
// hints. These tests lay out every QR page's title and description the way
// the firmware draws them, with the fonts' real glyph metrics (fontMetrics.h,
// generated from the pinned Adafruit GFX Library), so the texts cannot grow
// back past the layout.

void setUp() {}
void tearDown() {}

namespace {

using fontMetrics::Font;
using fontMetrics::Glyph;

const Font& HEADING = fontMetrics::FreeSansBold9pt7b;  // drawHeading
const Font& BODY = fontMetrics::FreeSans9pt7b;         // the description

constexpr int16_t MARGIN = Display::Padding::P2;

// drawQRCode: a version-7 code (45 modules) at scale 2, a margin in from the
// right edge; the description wraps at a margin left of it.
constexpr int16_t QR_SIZE = (17 + 4 * 7) * 2;
constexpr int16_t QR_LEFT = Display::WIDTH - QR_SIZE - MARGIN;
constexpr int16_t DESCRIPTION_RIGHT = QR_LEFT - MARGIN;  // wrapText's maxWidth

// drawHeading puts the title's baseline here, then the rule, and returns the
// row the description's first baseline is 14 rows below.
constexpr int16_t HEADING_BASELINE =
    Display::StatusbarHeight + Display::Padding::P4;
constexpr int16_t FIRST_BASELINE =
    HEADING_BASELINE + Display::Padding::P2 + Display::Padding::P4 + 14;

// drawButtons: the hint outlines fill the bottom 24 rows.
constexpr int16_t HINT_TOP = Display::HEIGHT - hintOutlines::HEIGHT;

const Glyph& glyph(const Font& font, char c) {
    return font.glyphs[static_cast<unsigned char>(c) - ' '];
}

// Adafruit_GFX::getTextBounds(text, 0, 0, ...): the width of the ink, where a
// glyph without a bitmap (a space) still counts up to its origin.
int16_t inkWidth(const Font& font, const std::string& text) {
    int16_t x = 0;
    int16_t minX = Display::WIDTH;
    int16_t maxX = -1;
    for (const char c : text) {
        const Glyph& g = glyph(font, c);
        const int16_t x1 = x + g.xOffset;
        const int16_t x2 = x1 + g.width - 1;
        if (x1 < minX) minX = x1;
        if (x2 > maxX) maxX = x2;
        x += g.xAdvance;
    }
    return maxX >= minX ? maxX - minX + 1 : 0;
}

int16_t advance(const Font& font, const std::string& text) {
    int16_t x = 0;
    for (const char c : text) x += glyph(font, c).xAdvance;
    return x;
}

// The lines wrapText (utils/stringFormat.h) draws: words keep their trailing
// space, and a word whose ink would pass maxWidth starts a new line at x.
std::vector<std::string> wrapLines(const char* text, int16_t x,
                                   int16_t maxWidth) {
    std::vector<std::string> lines(1);
    int16_t cursor = x;
    std::string word;
    for (const char* c = text;; c++) {
        if (*c != ' ' && *c != '\0') {
            word += *c;
            continue;
        }
        if (*c == ' ') word += ' ';
        if (!word.empty()) {
            if (cursor + inkWidth(BODY, word) > maxWidth) {
                lines.emplace_back();
                cursor = x;
            }
            lines.back() += word;
            cursor += advance(BODY, word);
        }
        word.clear();
        if (*c == '\0') break;
    }
    return lines;
}

std::vector<std::string> descriptionLines(const char* description) {
    return wrapLines(description, MARGIN, DESCRIPTION_RIGHT);
}

// Where Adafruit_GFX::write wraps the heading: the first glyph whose ink would
// pass the screen's right edge goes to x 0 on the next line. -1 if none does.
int headingBreak(const char* title) {
    int16_t cursor = MARGIN;
    for (int i = 0; title[i] != '\0'; i++) {
        const Glyph& g = glyph(HEADING, title[i]);
        if (g.width > 0 && g.height > 0 &&
            cursor + g.xOffset + g.width > Display::WIDTH)
            return i;
        cursor += g.xAdvance;
    }
    return -1;
}

// The last column of the heading's ink on its first line.
int16_t headingInkRight(const char* title) {
    int16_t cursor = MARGIN;
    int16_t right = MARGIN;
    for (const char* c = title; *c != '\0'; c++) {
        const Glyph& g = glyph(HEADING, *c);
        if (g.width > 0 && g.height > 0)
            right = cursor + g.xOffset + g.width - 1;
        cursor += g.xAdvance;
    }
    return right;
}

// The rows the body font's deepest descender reaches below a baseline.
int8_t bodyDescent() {
    int8_t descent = 0;
    for (char c = ' '; c <= '~'; c++) {
        const Glyph& g = glyph(BODY, c);
        const int8_t bottom = g.yOffset + g.height - 1;
        if (g.height > 0 && bottom > descent) descent = bottom;
    }
    return descent;
}

// How many description baselines fit above the hints, counting the deepest
// descender of the font.
int maxDescriptionLines() {
    const int8_t descent = bodyDescent();
    int lines = 0;
    while (FIRST_BASELINE + lines * BODY.yAdvance + descent < HINT_TOP) lines++;
    return lines;
}

struct QrPage {
    const char* name;
    const char* title;
    const char* description;
};

// Every QR page whose title and description are fixed strings. The pairing,
// break-too-soon and new-session pages put a code, a time or a name into their
// text and are left out.
const QrPage QR_PAGES[] = {
    {"Wi-Fi setup", Str::Screen::WIFI_SETUP_TITLE,
     Str::Screen::WIFI_SETUP_DESC},
    {"E-LOCK-10 network", Str::Screen::WIFI_ERROR_NETWORK_TITLE,
     Str::Screen::WIFI_ERROR_NETWORK_DESC},
    {"E-LOCK-10 login", Str::Screen::WIFI_ERROR_AUTH_TITLE,
     Str::Screen::WIFI_ERROR_AUTH_DESC},
    {"E-LOCK-10 no IP", Str::Screen::WIFI_ERROR_NO_IP_TITLE,
     Str::Screen::WIFI_ERROR_NO_IP_DESC},
    {"E-LOCK-10 could not connect", Str::Screen::COULD_NOT_CONNECT_TITLE,
     Str::Screen::COULD_NOT_CONNECT_DESC},
    {"E-LOCK-11", Str::Screen::MQTT_ERROR_TITLE, Str::Screen::MQTT_ERROR_DESC},
    {"E-LOCK-12", Str::Screen::WIFI_ERROR_SERVER_TITLE,
     Str::Screen::WIFI_ERROR_SERVER_DESC},
    {"E-LOCK-13", Str::Screen::AUTH_RATE_LIMITED_TITLE,
     Str::Screen::AUTH_RATE_LIMITED_DESC},
    {"E-LOCK-14", Str::Screen::SIGN_IN_FAILED_TITLE,
     Str::Screen::SIGN_IN_FAILED_DESC},
    {"E-LOCK-999", Str::Screen::DEVICE_KEY_FAILED_TITLE,
     Str::Screen::DEVICE_KEY_FAILED_DESC},
    {"E-LOCK-1", Str::Error::LOCK_TITLE, Str::Error::LOCK_DESC},
    {"E-LOCK-2", Str::Error::UNLOCK_TITLE, Str::Error::UNLOCK_DESC},
    {"E-LOCK-3", Str::Error::BACKPLATE_TITLE, Str::Error::BACKPLATE_DESC},
    {"E-LOCK-20", Str::Screen::EBLOCKED_TITLE, Str::Screen::EBLOCKED_DESC},
    {"welcome", Str::Screen::WELCOME_TITLE, Str::Screen::WELCOME_DESC},
    {"sleep", Str::Screen::SLEEP_TITLE, Str::Screen::SLEEP_DESC},
    {"take a break", Str::Screen::BREAK_QR_TITLE, Str::Screen::BREAK_QR_DESC},
    {"breaks not enabled", Str::Screen::BREAK_NOT_ENABLED_TITLE,
     Str::Screen::BREAK_NOT_ENABLED_DESC},
    {"keyholder breaks only", Str::Screen::BREAK_KEYHOLDER_ONLY_TITLE,
     Str::Screen::BREAK_KEYHOLDER_ONLY_DESC},
    {"permanent lock", Str::Screen::PERMALOCK_TITLE,
     Str::Screen::PERMALOCK_DESC},
    {"emergency unlock", Str::Screen::EUNLOCK_TITLE, Str::Screen::EUNLOCK_DESC},
    {"calibration", Str::Screen::CALIBRATION_TITLE,
     Str::Screen::CALIBRATION_DESC},
    {"up to date", Str::Screen::NO_UPDATE_TITLE, Str::Screen::NO_UPDATE_DESC},
    {"update no answer", Str::Screen::UPDATE_CHECK_FAILED_TITLE,
     Str::Screen::UPDATE_NO_ANSWER_DESC},
    {"update not verified", Str::Screen::UPDATE_CHECK_FAILED_TITLE,
     Str::Screen::UPDATE_NOT_VERIFIED_DESC},
    {"update not started", Str::Screen::UPDATE_CHECK_FAILED_TITLE,
     Str::Screen::UPDATE_NOT_STARTED_DESC},
    {"enrol in alpha", Str::Screen::ENROL_ALPHA_TITLE,
     Str::Screen::ENROL_ALPHA_DESC},
    {"vote", Str::Screen::VOTE_TITLE, Str::Screen::VOTE_DESC},
};

}  // namespace

void test_a_qr_page_has_room_for_five_description_lines() {
    TEST_ASSERT_EQUAL_INT16(218, QR_LEFT);
    TEST_ASSERT_EQUAL_INT16(206, DESCRIPTION_RIGHT);
    TEST_ASSERT_EQUAL_INT16(104, FIRST_BASELINE);
    TEST_ASSERT_EQUAL_INT16(216, HINT_TOP);
    // Baselines 104 to 192; a sixth at 214 puts descenders on the hints.
    TEST_ASSERT_EQUAL_INT(5, maxDescriptionLines());
}

// The layout reproduces what the Test Rig's R8 unit showed for the old texts
// (development build of lkbx staging 72e50f5, 14 Dec 2026).
void test_the_layout_matches_the_bench_captures_of_the_old_texts() {
    TEST_ASSERT_EQUAL_INT(
        static_cast<int>(
            std::string("E-LOCK-14: Dashboard Sign-In Fail").size()),
        headingBreak("E-LOCK-14: Dashboard Sign-In Failed"));

    const std::vector<std::string> network = descriptionLines(
        "Your saved Wi-Fi network was not found or is out of range. Move "
        "closer to your router or choose a different network.");
    TEST_ASSERT_EQUAL_size_t(6, network.size());
    TEST_ASSERT_EQUAL_STRING("network.", network.back().c_str());

    const std::vector<std::string> signIn = descriptionLines(
        "The Lockbox could not finish signing in to the dashboard. Check "
        "your internet connection, then retry, or skip for now.");
    TEST_ASSERT_EQUAL_size_t(6, signIn.size());
    TEST_ASSERT_EQUAL_STRING("now.", signIn.back().c_str());
}

void test_every_qr_page_title_fits_on_one_line() {
    for (const QrPage& page : QR_PAGES) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, headingBreak(page.title), page.name);
        // The same margin on the right as on the left.
        TEST_ASSERT_LESS_THAN_INT16_MESSAGE(
            Display::WIDTH - MARGIN, headingInkRight(page.title), page.name);
    }
}

void test_every_qr_page_description_fits_above_the_hints() {
    const int maxLines = maxDescriptionLines();
    for (const QrPage& page : QR_PAGES) {
        const std::vector<std::string> lines =
            descriptionLines(page.description);
        TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(
            maxLines, static_cast<int>(lines.size()), page.name);
    }
}

// The first-setup sign-in pages promise nothing the buttons do not do: no
// "skip for now" (rad-app#3408).
void test_the_sign_in_pages_do_not_offer_a_skip() {
    const char* descriptions[] = {Str::Screen::MQTT_ERROR_DESC,
                                  Str::Screen::AUTH_RATE_LIMITED_DESC,
                                  Str::Screen::SIGN_IN_FAILED_DESC};
    for (const char* description : descriptions) {
        TEST_ASSERT_NULL_MESSAGE(strstr(description, "skip"), description);
    }
}

// The E-LOCK-20 lockout page draws its time line in the band between the QR
// code and the hint row (ui/lockoutTimeLine.h, rad-app#3407), so its
// description has to end above that band, not only above the hints.
void test_the_lockout_description_ends_above_the_time_line() {
    const std::vector<std::string> lines =
        descriptionLines(Str::Screen::EBLOCKED_DESC);
    TEST_ASSERT_EQUAL_size_t(4, lines.size());
    const int lastInk = FIRST_BASELINE +
                        static_cast<int>(lines.size() - 1) * BODY.yAdvance +
                        bodyDescent();
    TEST_ASSERT_LESS_THAN_INT(lockoutTimeLine::TOP, lastInk);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_qr_page_has_room_for_five_description_lines);
    RUN_TEST(test_the_layout_matches_the_bench_captures_of_the_old_texts);
    RUN_TEST(test_every_qr_page_title_fits_on_one_line);
    RUN_TEST(test_every_qr_page_description_fits_above_the_hints);
    RUN_TEST(test_the_sign_in_pages_do_not_offer_a_skip);
    RUN_TEST(test_the_lockout_description_ends_above_the_time_line);
    return UNITY_END();
}
