#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "../../src/constants/Sizes.h"
#include "../../src/constants/strings.h"
#include "../../src/ui/breakEndText.h"
#include "../../src/ui/hintOutlines.h"
#include "../../src/ui/loadingPage.h"
#include "../../src/ui/lockoutTimeLine.h"
#include "../../src/ui/offerText.h"
#include "../../src/ui/ownerText.h"
#include "../../src/utils/ownerSession.h"
#include "../../src/utils/supportId.h"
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

// Adafruit_GFX skips a character outside the font's ' ' to '~' (the bytes of
// a UTF-8 sequence): no ink, no advance.
bool inFont(char c) {
    const auto u = static_cast<unsigned char>(c);
    return u >= ' ' && u <= '~';
}

// Adafruit_GFX::getTextBounds(text, 0, 0, ...): the width of the ink, where a
// glyph without a bitmap (a space) still counts up to its origin.
int16_t inkWidth(const Font& font, const std::string& text) {
    int16_t x = 0;
    int16_t minX = Display::WIDTH;
    int16_t maxX = -1;
    for (const char c : text) {
        if (!inFont(c)) continue;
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
    for (const char c : text)
        if (inFont(c)) x += glyph(font, c).xAdvance;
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

// True when wrapText draws a word of the description past maxWidth: a word at
// the start of a line that is wider than the column.
bool descriptionOverflows(const std::string& description,
                          int16_t right = DESCRIPTION_RIGHT) {
    std::string word;
    for (size_t i = 0; i <= description.size(); i++) {
        const char c = i < description.size() ? description[i] : '\0';
        if (c != ' ' && c != '\0') {
            word += c;
            continue;
        }
        if (c == ' ') word += ' ';
        if (!word.empty() && MARGIN + inkWidth(BODY, word) > right)
            return true;
        word.clear();
    }
    return false;
}

// The firmware measures with Adafruit_GFX's FreeSans9pt7b table; the test
// with the same metrics (fontMetrics.h). Characters outside ' ' to '~' are
// not in the font.
const Glyph* bodyGlyph(char c) {
    return inFont(c) ? &glyph(BODY, c) : nullptr;
}

std::string offerDescription(const std::string& keyholder,
                             const std::string& name) {
    return offerText::describe(bodyGlyph, keyholder, name);
}

// The text the New Lock Session page drew before rad-app#3413.
std::string oldOfferText(const std::string& keyholder,
                         const std::string& name) {
    return keyholder + " wants to start lock session \"" + name +
           "\". No response in 5 min cancels.";
}

// The printable character with the widest ink, and with the widest advance.
char widestInk() {
    char widest = 'A';
    for (char c = '!'; c <= '~'; c++)
        if (glyph(BODY, c).width > glyph(BODY, widest).width) widest = c;
    return widest;
}

char widestAdvance() {
    char widest = 'A';
    for (char c = '!'; c <= '~'; c++)
        if (glyph(BODY, c).xAdvance > glyph(BODY, widest).xAdvance) widest = c;
    return widest;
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

// Every QR page whose title and description are fixed strings. The pairing
// and break-too-soon pages put a code or a time into their text and are left
// out; the new-session page has its own tests below.
const QrPage QR_PAGES[] = {
    {"Wi-Fi setup", Str::Screen::WIFI_SETUP_TITLE,
     Str::Screen::WIFI_SETUP_DESC},
    {"Wi-Fi setup, joining", Str::Screen::WIFI_JOINING_TITLE,
     Str::Screen::WIFI_JOINING_DESC},
    {"Wi-Fi setup, wrong password", Str::Screen::WIFI_WRONG_PASSWORD_TITLE,
     Str::Screen::WIFI_WRONG_PASSWORD_DESC},
    {"Wi-Fi setup, not found", Str::Screen::WIFI_NOT_FOUND_TITLE,
     Str::Screen::WIFI_NOT_FOUND_DESC},
    {"Wi-Fi setup, not joined", Str::Screen::WIFI_NOT_JOINED_TITLE,
     Str::Screen::WIFI_NOT_JOINED_DESC},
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
    {"sleep within reach", Str::Screen::SLEEP_TITLE,
     Str::Screen::SLEEP_IN_REACH_DESC},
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

// Updating and Calibrating Motor (ui/loadingPage.h). The spinner stood in the
// middle of the screen, over the words "not turn off the" of both texts
// (rad-app#3772).
void test_a_waiting_page_shows_all_of_its_text_beside_the_spinner() {
    using namespace loadingPage;
    TEST_ASSERT_EQUAL_INT(HEADING_BASELINE + Display::Padding::P2, kRuleY);
    TEST_ASSERT_GREATER_THAN_INT(kRuleY, kSpinnerY);
    TEST_ASSERT_LESS_OR_EQUAL_INT(Display::HEIGHT, kSpinnerY + kSpinnerHeight);
    TEST_ASSERT_LESS_OR_EQUAL_INT(Display::WIDTH - MARGIN,
                                  kSpinnerX + kSpinnerWidth);
    TEST_ASSERT_LESS_THAN_INT(kSpinnerX, kTextRight);

    const QrPage pages[] = {
        {"updating", Str::Screen::UPDATING_TITLE, Str::Screen::UPDATING_DESC},
        {"calibrating motor", Str::Screen::CALIBRATING_MOTOR_TITLE,
         Str::Screen::CALIBRATING_MOTOR_DESC},
    };
    for (const QrPage& page : pages) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, headingBreak(page.title), page.name);
        TEST_ASSERT_FALSE_MESSAGE(
            descriptionOverflows(page.description, kTextRight), page.name);
        const size_t lines =
            wrapLines(page.description, kTextX, kTextRight).size();
        const int lastInk = FIRST_BASELINE +
                            static_cast<int>(lines - 1) * BODY.yAdvance +
                            bodyDescent();
        TEST_ASSERT_LESS_THAN_INT_MESSAGE(Display::HEIGHT - MARGIN, lastInk,
                                          page.name);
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


// rad-app#3413: the New Lock Session page names the keyholder and the
// session, so its text is not fixed. The layout reproduces the Test Rig
// captures of the old text (development build of lkbx staging b5d3fe7, 14 Dec
// 2026): O01 and O02 took six lines, O03 started with an empty line, drew the
// username into the QR code and took seven, S02 took four.
void test_the_layout_matches_the_bench_captures_of_the_old_offer_text() {
    const std::vector<std::string> o01 = descriptionLines(
        oldOfferText("keyholder_jo", "Denial month December").c_str());
    TEST_ASSERT_EQUAL_size_t(6, o01.size());
    TEST_ASSERT_EQUAL_STRING("cancels.", o01.back().c_str());

    const std::vector<std::string> o02 = descriptionLines(
        oldOfferText("Sir_Edward_Blackwood", "Holiday lock with breaks")
            .c_str());
    TEST_ASSERT_EQUAL_size_t(6, o02.size());

    const std::string o03 =
        oldOfferText("Lady_Katherine_Ashford", "Weekend chastity session");
    const std::vector<std::string> o03Lines = descriptionLines(o03.c_str());
    TEST_ASSERT_EQUAL_size_t(7, o03Lines.size());
    TEST_ASSERT_EQUAL_STRING("", o03Lines.front().c_str());
    TEST_ASSERT_TRUE(descriptionOverflows(o03));

    TEST_ASSERT_EQUAL_size_t(
        4, descriptionLines(
               oldOfferText("Keyholder", "UI review session").c_str())
               .size());
}

// offerText measures the way this test's model of wrapText does, for every
// fixed QR page and for offer texts.
void test_offer_text_counts_lines_like_wrap_text() {
    for (const QrPage& page : QR_PAGES) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(
            static_cast<int>(descriptionLines(page.description).size()),
            offerText::lineCount(bodyGlyph, page.description), page.name);
    }
    const std::string o01 = oldOfferText("keyholder_jo", "Denial month December");
    TEST_ASSERT_EQUAL_INT(6, offerText::lineCount(bodyGlyph, o01));
    const std::string o03 =
        oldOfferText("Lady_Katherine_Ashford", "Weekend chastity session");
    TEST_ASSERT_EQUAL_INT(-1, offerText::lineCount(bodyGlyph, o03));
    TEST_ASSERT_EQUAL_INT16(MARGIN, offerText::LEFT);
    TEST_ASSERT_EQUAL_INT16(DESCRIPTION_RIGHT, offerText::RIGHT);
    TEST_ASSERT_EQUAL_INT(maxDescriptionLines(), offerText::MAX_LINES);
}

void assertOfferFits(const std::string& keyholder, const std::string& name) {
    const std::string text = offerDescription(keyholder, name);
    const std::vector<std::string> lines = descriptionLines(text.c_str());
    TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(maxDescriptionLines(),
                                          static_cast<int>(lines.size()),
                                          text.c_str());
    TEST_ASSERT_FALSE_MESSAGE(descriptionOverflows(text), text.c_str());
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, lines.front().size(), text.c_str());
}

// Ordinary names are shown in full and fit.
void test_the_captured_offers_fit_with_their_names_in_full() {
    const char* offers[][2] = {
        {"keyholder_jo", "Denial month December"},
        {"Sir_Edward_Blackwood", "Holiday lock with breaks"},
        {"Keyholder", "UI review session"},
    };
    for (const auto& offer : offers) {
        const std::string text = offerDescription(offer[0], offer[1]);
        TEST_ASSERT_EQUAL_STRING(
            (std::string(offer[0]) + " wants to start \"" + offer[1] +
             "\". Cancels in 5 min if not answered.")
                .c_str(),
            text.c_str());
        assertOfferFits(offer[0], offer[1]);
    }
}

// A username wider than the column is shortened, with "...", instead of
// running into the QR code; the session name stays whole.
void test_a_username_wider_than_the_column_is_shortened() {
    const std::string text =
        offerDescription("Lady_Katherine_Ashford", "Weekend chastity session");
    TEST_ASSERT_EQUAL_STRING(
        "Lady_Katherine_Ashf...", text.substr(0, text.find(' ')).c_str());
    TEST_ASSERT_NOT_EQUAL(std::string::npos,
                          text.find("\"Weekend chastity session\""));
    assertOfferFits("Lady_Katherine_Ashford", "Weekend chastity session");
}

// The longest names the dashboard sends, in the widest characters the font
// has: 24-character usernames without spaces and 24-character session names,
// with and without spaces.
void test_the_widest_names_the_dashboard_can_send_fit() {
    const char chars[] = {widestInk(), widestAdvance(), 'W', 'M', 'm', '_'};
    for (const char c : chars) {
        const std::string username(24, c);
        std::string spaced(24, c);
        for (size_t i = 4; i < spaced.size(); i += 5) spaced[i] = ' ';
        const std::string names[] = {std::string(24, c), spaced, "a", "Lock"};
        for (const std::string& name : names) {
            assertOfferFits(username, name);
            assertOfferFits("jo_k", name);
            const std::string text = offerDescription(username, name);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(
                "\". Cancels in 5 min if not answered.",
                text.substr(text.rfind('"')).c_str(), text.c_str());
        }
    }
}

// Every shortened name keeps its start and ends in "...".
void test_a_shortened_name_keeps_its_start() {
    const std::string username(24, 'W');
    const std::string name = "Weekend chastity session";
    const std::string text = offerDescription(username, name);
    const std::string shownUser = text.substr(0, text.find(' '));
    TEST_ASSERT_EQUAL_STRING("...", shownUser.substr(shownUser.size() - 3).c_str());
    TEST_ASSERT_EQUAL(0, username.find(shownUser.substr(0, shownUser.size() - 3)));
    const size_t open = text.find('"');
    const std::string shownName =
        text.substr(open + 1, text.rfind('"') - open - 1);
    if (shownName != name) {
        TEST_ASSERT_EQUAL_STRING(
            "...", shownName.substr(shownName.size() - 3).c_str());
        TEST_ASSERT_EQUAL(0, name.find(shownName.substr(0, shownName.size() - 3)));
    }
}

// A stored name longer than the dashboard sends is cut before the search.
void test_a_very_long_stored_name_is_cut() {
    const std::string longName(4000, 'i');
    const std::string text = offerDescription(longName, longName);
    assertOfferFits(longName, longName);
    TEST_ASSERT_LESS_OR_EQUAL_size_t(offerText::LONGEST + 3,
                                     text.find(' '));
}

// Names the font cannot draw, control characters and empty names.
void test_odd_names_fall_back_or_are_cleaned() {
    TEST_ASSERT_EQUAL_STRING(
        "Your keyholder wants to start \"Lock session\". Cancels in 5 min if "
        "not answered.",
        offerDescription("", "").c_str());
    // Emoji only: nothing the font can draw.
    TEST_ASSERT_EQUAL_STRING(
        "Your keyholder wants to start \"Lock session\". Cancels in 5 min if "
        "not answered.",
        offerDescription("   ", "\xF0\x9F\x94\x92\xF0\x9F\x94\x92").c_str());
    // A newline would send the cursor to x 0.
    TEST_ASSERT_EQUAL_STRING(
        "jo wants to start \"Two  lines\". Cancels in 5 min if not answered.",
        offerDescription("jo", "\nTwo\r\nlines\t").c_str());
    // The font has only ASCII: an accented letter is drawn without its
    // accent (rad-app#3436), and a long name is then cut like any other.
    std::string accented;
    std::string plain;
    for (int i = 0; i < 12; i++) {
        accented += "W\xC3\xA9";  // "Wé" x 12
        plain += "We";
    }
    const std::string text = offerDescription(accented, accented);
    assertOfferFits(accented, accented);
    TEST_ASSERT_EQUAL_STRING(offerDescription(plain, plain).c_str(),
                             text.c_str());
    const std::string shownUser = text.substr(0, text.find(' '));
    const std::string kept = shownUser.substr(0, shownUser.size() - 3);
    TEST_ASSERT_EQUAL_STRING("...", shownUser.substr(kept.size()).c_str());
    TEST_ASSERT_EQUAL(0, plain.find(kept));
    // An emoji in a name is left out without a double space.
    TEST_ASSERT_EQUAL_STRING(
        "jo wants to start \"Two lines\". Cancels in 5 min if not answered.",
        offerDescription("jo\xE2\x80\x8B", "Two \xF0\x9F\x94\x92 lines")
            .c_str());
    // Shortening itself never splits a UTF-8 sequence.
    TEST_ASSERT_EQUAL_STRING("W\xC3\xA9W\xC3\xA9W...",
                             offerText::shortened(accented, 5).c_str());
}

// rad-app#3419: the End Break Requested page (drawBreakEndRequest) names who
// asked, then the break task draws the countdown at breakEndText::COUNTDOWN_ROW.
// Its text wraps across the screen, not beside a QR code.
std::vector<std::string> breakEndLines(const std::string& text) {
    return wrapLines(text.c_str(), MARGIN, breakEndText::RIGHT);
}

bool breakEndOverflows(const std::string& text) {
    std::string word;
    for (size_t i = 0; i <= text.size(); i++) {
        const char c = i < text.size() ? text[i] : '\0';
        if (c != ' ' && c != '\0') {
            word += c;
            continue;
        }
        if (c == ' ') word += ' ';
        if (!word.empty() && MARGIN + inkWidth(BODY, word) > breakEndText::RIGHT)
            return true;
        word.clear();
    }
    return false;
}

std::string breakEndDescription(const std::string& requester) {
    return breakEndText::describe(bodyGlyph, requester);
}

// The text the page drew before rad-app#3419.
std::string oldBreakEndText(const std::string& requester) {
    return requester + " is asking you to end your break now. Accept?";
}

int lastBreakEndInk(size_t lines) {
    return FIRST_BASELINE + static_cast<int>(lines - 1) * BODY.yAdvance +
           bodyDescent();
}

void assertBreakEndFits(const std::string& requester) {
    const std::string text = breakEndDescription(requester);
    const std::vector<std::string> lines = breakEndLines(text);
    TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(breakEndText::MAX_LINES,
                                          static_cast<int>(lines.size()),
                                          text.c_str());
    TEST_ASSERT_LESS_THAN_INT_MESSAGE(breakEndText::COUNTDOWN_ROW,
                                      lastBreakEndInk(lines.size()),
                                      text.c_str());
    TEST_ASSERT_FALSE_MESSAGE(breakEndOverflows(text), text.c_str());
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, lines.front().size(), text.c_str());
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        static_cast<int>(lines.size()),
        offerText::lineCount(bodyGlyph, text, breakEndText::LEFT,
                             breakEndText::RIGHT),
        text.c_str());
}

// The Test Rig capture of the old page (V09, part B6 of the Lockbox screen
// review, 15 Dec 2026) took two lines; an all-capitals 24-character username
// started with an empty line, ran past the right edge and put its last line
// under the countdown.
void test_the_break_end_layout_matches_the_bench_capture_of_the_old_text() {
    const std::vector<std::string> v09 = breakEndLines(oldBreakEndText("Keyholder"));
    TEST_ASSERT_EQUAL_size_t(2, v09.size());
    TEST_ASSERT_EQUAL_STRING("Keyholder is asking you to end ", v09[0].c_str());
    TEST_ASSERT_EQUAL_STRING("your break now. Accept?", v09[1].c_str());

    const std::string wide = oldBreakEndText("MISTRESS_WHIPLASH_MAMMON");
    const std::vector<std::string> wideLines = breakEndLines(wide);
    TEST_ASSERT_EQUAL_size_t(4, wideLines.size());
    TEST_ASSERT_EQUAL_STRING("", wideLines.front().c_str());
    TEST_ASSERT_TRUE(breakEndOverflows(wide));
    TEST_ASSERT_GREATER_OR_EQUAL_INT(breakEndText::COUNTDOWN_ROW,
                                     lastBreakEndInk(wideLines.size()));
}

// Three lines end above the countdown and a fourth would not. The countdown
// starts at least a line's spacing below the third line (on the bench it read
// as a fourth line of the text at row 160), and its band, which holds two
// lines ("Break ends in: 57" / "seconds" in the 170-column canvas), ends at
// the hints.
void test_the_break_end_page_has_room_for_three_lines() {
    TEST_ASSERT_LESS_THAN_INT(breakEndText::COUNTDOWN_ROW,
                              lastBreakEndInk(breakEndText::MAX_LINES));
    TEST_ASSERT_GREATER_OR_EQUAL_INT(
        breakEndText::COUNTDOWN_ROW,
        lastBreakEndInk(breakEndText::MAX_LINES + 1));
    // The empty rows between two lines of the text, and between the text's
    // last line and the countdown's first (its canvas puts that baseline at
    // row 12).
    int ascent = 0;
    for (char c = ' '; c <= '~'; c++)
        if (-glyph(BODY, c).yOffset > ascent) ascent = -glyph(BODY, c).yOffset;
    const int lineGap = BODY.yAdvance - ascent - bodyDescent() - 1;
    const int countdownGap = breakEndText::COUNTDOWN_ROW + 12 - ascent -
                             lastBreakEndInk(breakEndText::MAX_LINES) - 1;
    TEST_ASSERT_GREATER_THAN_INT(2 * lineGap, countdownGap);
    TEST_ASSERT_EQUAL_INT(HINT_TOP, breakEndText::COUNTDOWN_ROW +
                                        breakEndText::COUNTDOWN_HEIGHT);
    // runBreakTimer's canvas starts its first baseline at row 12.
    const int countdownInk = breakEndText::COUNTDOWN_ROW + 12 + BODY.yAdvance +
                             bodyDescent();
    TEST_ASSERT_LESS_THAN_INT(HINT_TOP, countdownInk);
}

void test_the_break_end_title_fits_on_one_line() {
    const char* title = Str::Screen::BREAK_END_REQUEST_TITLE;
    TEST_ASSERT_EQUAL_STRING("End Break Requested", title);
    TEST_ASSERT_EQUAL_INT(-1, headingBreak(title));
    TEST_ASSERT_LESS_THAN_INT16(Display::WIDTH - MARGIN, headingInkRight(title));
}

// Accept is the page's only answer, so the text says what it does and asks
// nothing.
void test_the_break_end_text_says_what_accept_does() {
    const char* requesters[] = {"Keyholder", "Your dashboard", "Chaster",
                                "keyholder_jo", "Sir_Edward_Blackwood",
                                "TheMightyKeyholderOfDoom"};
    for (const char* requester : requesters) {
        const std::string text = breakEndDescription(requester);
        TEST_ASSERT_EQUAL_STRING(
            (std::string(requester) +
             " asked you to end your break now. Accept locks the device "
             "again.")
                .c_str(),
            text.c_str());
        TEST_ASSERT_EQUAL(std::string::npos, text.find('?'));
        assertBreakEndFits(requester);
    }
}

// The widest usernames the dashboard sends (24 characters without spaces) are
// shortened with "..." and keep their start; the rest of the text stays whole.
void test_the_widest_requester_names_fit() {
    const char chars[] = {widestInk(), widestAdvance(), 'W', 'M', 'm', '_'};
    std::vector<std::string> names = {"MISTRESS_WHIPLASH_MAMMON"};
    for (const char c : chars) names.emplace_back(24, c);
    for (const std::string& name : names) {
        assertBreakEndFits(name);
        const std::string text = breakEndDescription(name);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(
            Str::Screen::BREAK_END_REQUEST_ASKED,
            text.substr(text.find(' ')).c_str(), text.c_str());
        const std::string shown = text.substr(0, text.find(' '));
        if (shown == name) continue;
        TEST_ASSERT_EQUAL_STRING("...", shown.substr(shown.size() - 3).c_str());
        TEST_ASSERT_EQUAL(0, name.find(shown.substr(0, shown.size() - 3)));
    }
    const std::string cut = breakEndDescription("MISTRESS_WHIPLASH_MAMMON");
    TEST_ASSERT_EQUAL_STRING("MISTRESS_WHIPLASH_MAMM...",
                             cut.substr(0, cut.find(' ')).c_str());
}

// Empty, unprintable, multi-line and very long names.
void test_odd_requester_names_fall_back_or_are_cleaned() {
    const std::string fallback =
        "Your dashboard asked you to end your break now. Accept locks the "
        "device again.";
    TEST_ASSERT_EQUAL_STRING(fallback.c_str(), breakEndDescription("").c_str());
    TEST_ASSERT_EQUAL_STRING(fallback.c_str(),
                             breakEndDescription("\xF0\x9F\x94\x92 ").c_str());
    TEST_ASSERT_EQUAL_STRING(
        "jo k asked you to end your break now. Accept locks the device again.",
        breakEndDescription("\njo\tk\r\n").c_str());
    // Accents and curly quotes are drawn as the font can (rad-app#3436).
    TEST_ASSERT_EQUAL_STRING(
        "Zoe's asked you to end your break now. Accept locks the device "
        "again.",
        breakEndDescription("Zo\xC3\xAB\xE2\x80\x99s").c_str());
    const std::string longName(4000, 'i');
    assertBreakEndFits(longName);
    TEST_ASSERT_LESS_OR_EQUAL_size_t(breakEndText::LONGEST + 3,
                                     breakEndDescription(longName).find(' '));
}

// The Still Locked page (drawAskAnswer through drawNotice): a session Chaster
// does not control asked the dashboard at the end of its timer and was told
// "not yet". Its description is the dashboard's reason, or the box's own text
// when the answer has none, then STILL_LOCKED_SUFFIX, wrapped across the
// screen to a margin of P4 on the right.
constexpr int16_t NOTICE_RIGHT = Display::WIDTH - Display::Padding::P4;

std::string stillLockedDescription(const char* reason) {
    return std::string(reason) + Str::Screen::STILL_LOCKED_SUFFIX;
}

// The two reasons the dashboard sends with "not yet" (TIME_ADDED_REASON and
// TIME_NOT_UP_REASON in rad-app apps/web/src/app/api/lockbox/ask/answer.ts),
// and the box's own text.
const char* const STILL_LOCKED_REASONS[] = {
    "Time was added to this lock.",
    "The time is not up yet.",
    Str::Screen::STILL_LOCKED_DEFAULT,
};

// rad-app#3437: the suffix was written for the box's own text ("This lock's
// time has not run out. The box stays locked until it has.") and read wrong
// after both reasons the dashboard sends (Test Rig captures S01 and S02, part
// B7 of the Lockbox screen review, 16 Dec 2026).
void test_the_still_locked_text_follows_every_reason() {
    TEST_ASSERT_EQUAL_STRING(
        "Time was added to this lock. The box stays locked until the time is "
        "up.",
        stillLockedDescription(STILL_LOCKED_REASONS[0]).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "The time is not up yet. The box stays locked until the time is up.",
        stillLockedDescription(STILL_LOCKED_REASONS[1]).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "This lock's time has not run out. The box stays locked until the "
        "time is up.",
        stillLockedDescription(STILL_LOCKED_REASONS[2]).c_str());
}

void test_every_still_locked_text_fits_above_the_hints() {
    const char* title = Str::Screen::STILL_LOCKED_TITLE;
    TEST_ASSERT_EQUAL_INT(-1, headingBreak(title));
    TEST_ASSERT_LESS_THAN_INT16(Display::WIDTH - MARGIN, headingInkRight(title));
    for (const char* reason : STILL_LOCKED_REASONS) {
        const std::string text = stillLockedDescription(reason);
        const std::vector<std::string> lines =
            wrapLines(text.c_str(), MARGIN, NOTICE_RIGHT);
        TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(
            maxDescriptionLines(), static_cast<int>(lines.size()),
            text.c_str());
        TEST_ASSERT_NOT_EQUAL_MESSAGE(0, lines.front().size(), text.c_str());
        TEST_ASSERT_FALSE_MESSAGE(descriptionOverflows(text, NOTICE_RIGHT),
                                  text.c_str());
    }
}

// rad-app#3438: the dashboard answered that Chaster could not be reached, or
// that it holds no such session. Those pages (drawAskAnswer through
// drawNotice) no longer send the wearer to check a Wi-Fi that works.
struct AskAnswerText {
    const char* title;
    const char* description;
};

const AskAnswerText ASK_ANSWER_TEXTS[] = {
    {Str::Screen::CHASTER_NO_ANSWER_TITLE,
     Str::Screen::UNLOCK_CHASTER_UNAVAILABLE_DESC},
    {Str::Screen::CHASTER_NO_ANSWER_TITLE,
     Str::Screen::BREAK_CHASTER_UNAVAILABLE_DESC},
    {Str::Screen::CHECKING_LOCK_TITLE, Str::Screen::CHECKING_LOCK_DESC},
    {Str::Screen::CHASTER_NO_ANSWER_TITLE, Str::Screen::UNLOCK_NO_ANSWER_DESC},
    {Str::Screen::CHASTER_NO_ANSWER_TITLE, Str::Screen::BREAK_NO_ANSWER_DESC},
};

void test_the_chaster_unavailable_pages_give_no_wifi_advice() {
    for (const char* text : {Str::Screen::UNLOCK_CHASTER_UNAVAILABLE_DESC,
                             Str::Screen::BREAK_CHASTER_UNAVAILABLE_DESC}) {
        const std::string description(text);
        TEST_ASSERT_EQUAL_MESSAGE(std::string::npos,
                                  description.find("Wi-Fi"), text);
        TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos,
                                      description.find("stays locked"), text);
        TEST_ASSERT_NOT_EQUAL_MESSAGE(
            std::string::npos, description.find("in a few minutes"), text);
    }
}

void test_every_ask_answer_text_fits_above_the_hints() {
    for (const AskAnswerText& page : ASK_ANSWER_TEXTS) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, headingBreak(page.title), page.title);
        TEST_ASSERT_LESS_THAN_INT16(Display::WIDTH - MARGIN,
                                    headingInkRight(page.title));
        const std::vector<std::string> lines =
            wrapLines(page.description, MARGIN, NOTICE_RIGHT);
        TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(maxDescriptionLines(),
                                              static_cast<int>(lines.size()),
                                              page.description);
        TEST_ASSERT_FALSE_MESSAGE(
            descriptionOverflows(page.description, NOTICE_RIGHT),
            page.description);
    }
}

// The pages of an app that controls the box, or asks to: drawOwnerPage, Remove
// Owner, Bluetooth Only, and Add time during a lock of such an app (all through
// drawNotice).
// Most of their texts name the app (ui/ownerText.h), which chooses its own
// name.
struct OwnerText {
    const char* title;
    const char* before;  // nullptr: the text names nobody
    const char* after;
};

const OwnerText OWNER_TEXTS[] = {
    {Str::Screen::OWNER_ASK_TITLE, Str::Screen::OWNER_ASK_BEFORE,
     Str::Screen::OWNER_ASK_AFTER},
    {Str::Screen::OWNER_WAITING_TITLE, Str::Screen::OWNER_WAITING_BEFORE,
     Str::Screen::OWNER_WAITING_AFTER},
    {Str::Screen::OWNER_DONE_TITLE, "", Str::Screen::OWNER_DONE_AFTER},
    {Str::Screen::OWNER_FAILED_TITLE, "", Str::Screen::OWNER_FAILED_AFTER},
    {Str::Screen::ADD_TIME_TITLE, Str::Screen::OWNER_ADD_TIME_BEFORE,
     Str::Screen::OWNER_ADD_TIME_AFTER},
    {Str::Screen::OWNER_REMOVE_TITLE, "", Str::Screen::OWNER_REMOVE_AFTER},
    {Str::Screen::OWNER_REMOVED_TITLE, nullptr,
     Str::Screen::OWNER_REMOVED_DESC},
    {Str::Screen::OWNER_REMOVE_FAILED_TITLE, nullptr,
     Str::Screen::OWNER_REMOVE_FAILED_DESC},
    {Str::Screen::BLE_ONLY_TITLE, "", Str::Screen::BLE_ONLY_TURN_ON_AFTER},
    {Str::Screen::BLE_ONLY_TITLE, Str::Screen::BLE_ONLY_TURN_OFF_BEFORE,
     Str::Screen::BLE_ONLY_TURN_OFF_AFTER},
    {Str::Screen::BLE_ONLY_ON_TITLE, nullptr,
     Str::Screen::BLE_ONLY_RESTARTS_DESC},
    {Str::Screen::BLE_ONLY_OFF_TITLE, nullptr,
     Str::Screen::BLE_ONLY_RESTARTS_DESC},
    {Str::Screen::BLE_ONLY_FAILED_TITLE, nullptr,
     Str::Screen::BLE_ONLY_FAILED_DESC},
    {Str::Screen::OWNER_REMOVED_TITLE, nullptr,
     Str::Screen::BLE_ONLY_OWNER_REMOVED_DESC},
};

void assertNoticeFits(const std::string& text) {
    const std::vector<std::string> lines =
        wrapLines(text.c_str(), MARGIN, NOTICE_RIGHT);
    TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(maxDescriptionLines(),
                                          static_cast<int>(lines.size()),
                                          text.c_str());
    TEST_ASSERT_NOT_EQUAL_MESSAGE(0, lines.front().size(), text.c_str());
    TEST_ASSERT_FALSE_MESSAGE(descriptionOverflows(text, NOTICE_RIGHT),
                              text.c_str());
}

void test_the_owner_texts_are_measured_for_the_notice_page() {
    TEST_ASSERT_EQUAL_INT16(MARGIN, ownerText::LEFT);
    TEST_ASSERT_EQUAL_INT16(NOTICE_RIGHT, ownerText::RIGHT);
    TEST_ASSERT_EQUAL_INT(maxDescriptionLines(), ownerText::MAX_LINES);
}

void test_every_owner_text_fits_with_an_ordinary_name_in_full() {
    for (const OwnerText& page : OWNER_TEXTS) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, headingBreak(page.title), page.title);
        TEST_ASSERT_LESS_THAN_INT16_MESSAGE(
            Display::WIDTH - MARGIN, headingInkRight(page.title), page.title);
        if (page.before == nullptr) {
            assertNoticeFits(page.after);
            continue;
        }
        for (const std::string name :
             {"App", "Keyholder Companion", "My Lock Controller 2"}) {
            const std::string text = ownerText::naming(
                bodyGlyph, page.before, name.c_str(), page.after);
            TEST_ASSERT_EQUAL_STRING((page.before + name + page.after).c_str(),
                                     text.c_str());
            assertNoticeFits(text);
        }
    }
}

// 32 bytes is the longest name a box takes (Claim::kNameBytes).
void test_the_widest_app_names_are_shortened_to_fit() {
    for (const OwnerText& page : OWNER_TEXTS) {
        if (page.before == nullptr) continue;
        for (const char widest : {widestInk(), widestAdvance(), 'W', 'i'}) {
            for (const char* pattern : {"xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
                                        "xxxxxxxxxxxxxxx xxxxxxxxxxxxxxxx"}) {
                std::string name = pattern;
                for (char& c : name)
                    if (c == 'x') c = widest;
                const std::string text = ownerText::naming(
                    bodyGlyph, page.before, name.c_str(), page.after);
                assertNoticeFits(text);
                // It still starts with the name, and says that it was cut.
                const std::string named =
                    text.substr(strlen(page.before),
                                text.size() - strlen(page.before) -
                                    strlen(page.after));
                TEST_ASSERT_EQUAL_CHAR(widest, named.front());
                if (named != name)
                    TEST_ASSERT_EQUAL_STRING(
                        "...", named.substr(named.size() - 3).c_str());
            }
        }
    }
}

void test_an_owner_without_a_readable_name_is_the_app() {
    const char* const after = Str::Screen::OWNER_REMOVE_AFTER;
    for (const char* name : {"", "   ", "\xE2\x9C\xA8"}) {
        TEST_ASSERT_EQUAL_STRING(
            (std::string("The app") + after).c_str(),
            ownerText::naming(bodyGlyph, "", name, after).c_str());
    }
}

// The page of the owner's offer (LKBX::drawAcceptLock). What it says is what
// the wearer agrees to.
constexpr std::uint64_t MINUTE_MS = 60000;
constexpr std::uint64_t HOUR_MS = 60 * MINUTE_MS;
constexpr std::uint64_t DAY_MS = 24 * HOUR_MS;

// Offered by the app under the name the wearer allowed, if `app` is empty.
std::string ownerOffer(const std::string& from, const std::string& lockName,
                       std::uint64_t ms, bool timeShown, bool emergencyUnlock,
                       const std::string& app = "") {
    return ownerText::offering(bodyGlyph,
                               (app.empty() ? from : app).c_str(),
                               from.c_str(), lockName.c_str(), ms, timeShown,
                               emergencyUnlock);
}

void test_the_owners_offer_says_what_the_wearer_agrees_to() {
    const std::uint64_t time = 3 * DAY_MS + 4 * HOUR_MS;
    TEST_ASSERT_EQUAL_STRING(
        "Sam wants to lock this box for 3 days 4 h. You can open it with "
        "emergency unlock. Cancels in 5 min if not answered.",
        ownerOffer("Sam", "", time, true, true).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "Sam wants to lock this box for 3 days 4 h (\"Weekend\"). Emergency "
        "unlock is OFF: only the app can open the box sooner, or add time.",
        ownerOffer("Sam", "Weekend", time, true, false).c_str());
    // A session that hides its timer does not give the time away here.
    TEST_ASSERT_EQUAL_STRING(
        "Sam wants to lock this box for a hidden time. You can open it with "
        "emergency unlock. Cancels in 5 min if not answered.",
        ownerOffer("Sam", "", time, false, true).c_str());
    // Whoever cannot open the box in an emergency has to know the limit.
    TEST_ASSERT_EQUAL_STRING(
        "Sam wants to lock this box for a hidden time, 7 days at most. "
        "Emergency unlock is OFF: only the app can open the box sooner, or "
        "add time.",
        ownerOffer("Sam", "", time, false, false).c_str());
    TEST_ASSERT_EQUAL_UINT64(7 * DAY_MS, ownerSession::kLockedInMaxMs);
}

// The app gives a name with every offer. The wearer allowed another one.
void test_the_owners_offer_names_the_app_the_wearer_allowed() {
    const std::uint64_t time = 3 * DAY_MS + 4 * HOUR_MS;
    TEST_ASSERT_EQUAL_STRING(
        "Sam via Companion wants to lock this box for 3 days 4 h "
        "(\"Weekend\"). You can open it with emergency unlock. Cancels in 5 "
        "min if not answered.",
        ownerOffer("Sam", "Weekend", time, true, true, "Companion").c_str());
    // No name with the offer, or one that cannot be read.
    for (const char* from : {"", "  ", "\xE2\x9C\xA8"}) {
        TEST_ASSERT_EQUAL_STRING(
            "The app via Companion wants to lock this box for 3 days 4 h. You "
            "can open it with emergency unlock. Cancels in 5 min if not "
            "answered.",
            ownerOffer(from, "", time, true, true, "Companion").c_str());
    }
    // A long name leaves the allowed one its place.
    for (const bool emergencyUnlock : {true, false}) {
        const std::string text =
            ownerOffer(std::string(32, widestAdvance()), "", time, true,
                       emergencyUnlock, "Companion");
        TEST_ASSERT_TRUE_MESSAGE(
            text.find(" via Companion wants") != std::string::npos,
            text.c_str());
    }
}

void test_an_offer_never_says_less_time_than_it_takes() {
    const struct {
        std::uint64_t ms;
        const char* text;
    } times[] = {
        {MINUTE_MS, "1 min"},
        {MINUTE_MS + 1, "2 min"},
        {HOUR_MS - 1, "1 h"},
        {HOUR_MS, "1 h"},
        {90 * MINUTE_MS, "1 h 30 min"},
        {DAY_MS, "1 day"},
        {DAY_MS + HOUR_MS + MINUTE_MS + 1000, "1 day 1 h 2 min"},
        {7 * DAY_MS + 5 * MINUTE_MS, "7 days 5 min"},
        {365 * DAY_MS, "365 days"},
    };
    for (const auto& time : times)
        TEST_ASSERT_EQUAL_STRING(time.text,
                                 ownerText::lockTime(time.ms).c_str());
}

void test_every_offer_of_the_owner_fits_its_page() {
    TEST_ASSERT_EQUAL_INT(-1, headingBreak(Str::Screen::ACCEPT_LOCK_TITLE));
    // The longest time in words.
    const std::uint64_t time =
        364 * DAY_MS + 23 * HOUR_MS + 59 * MINUTE_MS;
    std::vector<std::string> names = {"Sam", "Keyholder Companion"};
    for (const char widest : {widestInk(), widestAdvance(), 'W', 'i'}) {
        names.push_back(std::string(32, widest));
        names.push_back(std::string(15, widest) + ' ' +
                        std::string(16, widest));
    }
    for (const bool timeShown : {true, false}) {
        for (const bool emergencyUnlock : {true, false}) {
            const std::string terms =
                std::string(emergencyUnlock
                                ? Str::Screen::OWNER_OFFER_EMERGENCY_ON
                                : Str::Screen::OWNER_OFFER_EMERGENCY_OFF);
            for (const std::string& from : names) {
                for (const std::string& app : names) {
                    for (const std::string& lockName : names) {
                        const std::string text =
                            ownerOffer(from, lockName, time, timeShown,
                                       emergencyUnlock, app);
                        assertNoticeFits(text);
                        // A long name is cut, never the terms.
                        TEST_ASSERT_TRUE_MESSAGE(
                            text.size() > terms.size() &&
                                text.compare(text.size() - terms.size(),
                                             terms.size(), terms) == 0,
                            text.c_str());
                    }
                }
                // An ordinary name is there in full.
                if (from.size() < 32) {
                    TEST_ASSERT_EQUAL_INT_MESSAGE(
                        0,
                        ownerOffer(from, "", time, timeShown, emergencyUnlock)
                            .find(from + Str::Screen::OWNER_OFFER_WANTS),
                        from.c_str());
                }
            }
        }
    }
}

// rad-app#3696: the page of a box that belongs to an account names the box, so
// that support can find the account. Six digits, as the admin app and the OSSM
// show them.
void test_the_support_id_is_the_end_of_the_mac_address() {
    TEST_ASSERT_EQUAL_STRING("4C5D6E", supportId("D8:3B:DA:4C:5D:6E").c_str());
    TEST_ASSERT_EQUAL_STRING("4C5D6E", supportId("d8-3b-da-4c-5d-6e").c_str());
    TEST_ASSERT_EQUAL_STRING("0A0B0C", supportId("D83BDA0A0B0C").c_str());
    // Leading zeros stay, and too short an address is shown as it is.
    TEST_ASSERT_EQUAL_STRING("000001", supportId("D8:3B:DA:00:00:01").c_str());
    TEST_ASSERT_EQUAL_STRING("5D6E", supportId("5D:6E").c_str());
    TEST_ASSERT_EQUAL_STRING("", supportId("").c_str());
}

void test_the_already_paired_page_fits_with_its_id_in_one_piece() {
    const char* title = Str::Screen::ALREADY_PAIRED_TITLE;
    TEST_ASSERT_EQUAL_INT(-1, headingBreak(title));
    TEST_ASSERT_LESS_THAN_INT16(Display::WIDTH - MARGIN, headingInkRight(title));
    // The digits differ in width, so an ID of each one.
    for (const char digit : std::string("0123456789ABCDEF")) {
        const std::string id = supportId(std::string(12, digit));
        const std::string text = Str::Screen::ALREADY_PAIRED_DESC_PREFIX + id;
        const std::vector<std::string> lines =
            wrapLines(text.c_str(), MARGIN, NOTICE_RIGHT);
        TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(
            maxDescriptionLines(), static_cast<int>(lines.size()),
            text.c_str());
        TEST_ASSERT_FALSE_MESSAGE(descriptionOverflows(text, NOTICE_RIGHT),
                                  text.c_str());
        const std::string& last = lines.back();
        TEST_ASSERT_EQUAL_STRING(
            id.c_str(), last.substr(last.size() - id.size()).c_str());
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_qr_page_has_room_for_five_description_lines);
    RUN_TEST(test_the_layout_matches_the_bench_captures_of_the_old_texts);
    RUN_TEST(test_every_qr_page_title_fits_on_one_line);
    RUN_TEST(test_every_qr_page_description_fits_above_the_hints);
    RUN_TEST(test_a_waiting_page_shows_all_of_its_text_beside_the_spinner);
    RUN_TEST(test_the_sign_in_pages_do_not_offer_a_skip);
    RUN_TEST(test_the_lockout_description_ends_above_the_time_line);
    RUN_TEST(test_the_layout_matches_the_bench_captures_of_the_old_offer_text);
    RUN_TEST(test_offer_text_counts_lines_like_wrap_text);
    RUN_TEST(test_the_captured_offers_fit_with_their_names_in_full);
    RUN_TEST(test_a_username_wider_than_the_column_is_shortened);
    RUN_TEST(test_the_widest_names_the_dashboard_can_send_fit);
    RUN_TEST(test_a_shortened_name_keeps_its_start);
    RUN_TEST(test_odd_names_fall_back_or_are_cleaned);
    RUN_TEST(test_a_very_long_stored_name_is_cut);
    RUN_TEST(test_the_break_end_layout_matches_the_bench_capture_of_the_old_text);
    RUN_TEST(test_the_break_end_page_has_room_for_three_lines);
    RUN_TEST(test_the_break_end_title_fits_on_one_line);
    RUN_TEST(test_the_break_end_text_says_what_accept_does);
    RUN_TEST(test_the_widest_requester_names_fit);
    RUN_TEST(test_odd_requester_names_fall_back_or_are_cleaned);
    RUN_TEST(test_the_still_locked_text_follows_every_reason);
    RUN_TEST(test_every_still_locked_text_fits_above_the_hints);
    RUN_TEST(test_the_chaster_unavailable_pages_give_no_wifi_advice);
    RUN_TEST(test_every_ask_answer_text_fits_above_the_hints);
    RUN_TEST(test_the_owner_texts_are_measured_for_the_notice_page);
    RUN_TEST(test_every_owner_text_fits_with_an_ordinary_name_in_full);
    RUN_TEST(test_the_widest_app_names_are_shortened_to_fit);
    RUN_TEST(test_an_owner_without_a_readable_name_is_the_app);
    RUN_TEST(test_the_owners_offer_says_what_the_wearer_agrees_to);
    RUN_TEST(test_an_offer_never_says_less_time_than_it_takes);
    RUN_TEST(test_the_owners_offer_names_the_app_the_wearer_allowed);
    RUN_TEST(test_every_offer_of_the_owner_fits_its_page);
    RUN_TEST(test_the_support_id_is_the_end_of_the_mac_address);
    RUN_TEST(test_the_already_paired_page_fits_with_its_id_in_one_piece);
    return UNITY_END();
}
