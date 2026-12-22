#include <unity.h>

#include <cstdint>

#include "../../src/constants/Sizes.h"
#include "../../src/ui/hintOutlines.h"
#include "../../src/ui/lockoutTimeLine.h"

// rad-app#3407: the E-LOCK-20 lockout page drew its time line with the
// 48-row countdown canvas at row 216 and the baseline 34 rows into it, so the
// baseline fell on row 250 of the 240-row screen and the canvas blanked the
// hint row. The line now has the band between the QR code and the "Wi-Fi >"
// hint, and only that band of the canvas is drawn.

void setUp() {}
void tearDown() {}

namespace {

constexpr int16_t W = Display::WIDTH;
constexpr int16_t H = Display::HEIGHT;
constexpr int16_t MARGIN = Display::Padding::P2;
constexpr int16_t TIME_CANVAS_HEIGHT = 48;  // runUnlockTimer's canvas

// What getTextBounds gives for the faces the page uses, measured from the
// fonts' glyph tables: x1, w, y1 (the ink's top, from the baseline) and h.
struct Ink {
    int16_t x1;
    uint16_t w;
    int16_t y1;
    uint16_t h;
};

// Workbench SCAN 16 pt, the lockout countdown. Every countdown of a 24-hour
// lockout is 27 rows tall, and "40 seconds" is the widest.
constexpr Ink COUNTDOWN = {1, 141, -26, 27};          // "23h 59:59"
constexpr Ink WIDEST_COUNTDOWN = {-1, 159, -26, 27};  // "40 seconds"
constexpr Ink TIME_HIDDEN = {1, 173, -26, 27};        // "Time Hidden"
constexpr Ink ELAPSED_DAYS = {1, 205, -26, 27};       // "12d 23h 59:59"

// FreeSans 9 pt: "Connect Wi-Fi to see time remaining", "12d 23h 59:59" and
// the hint's "Wi-Fi".
constexpr Ink CONNECT_WIFI = {1, 289, -12, 17};
constexpr Ink ELAPSED_DAYS_TEXT = {3, 111, -12, 13};
constexpr uint16_t WIFI_HINT_TEXT = 41;

// The rows of the screen the text's ink covers, first and last.
struct Rows {
    int16_t first;
    int16_t last;
};

Rows inkRows(const Ink& ink) {
    const int16_t baseline =
        lockoutTimeLine::TOP + lockoutTimeLine::baseline(ink.y1, ink.h);
    return {static_cast<int16_t>(baseline + ink.y1),
            static_cast<int16_t>(baseline + ink.y1 + ink.h - 1)};
}

// The last column of the text's ink, with its cursor at the description's
// left edge.
int16_t inkRight(const Ink& ink) {
    return static_cast<int16_t>(lockoutTimeLine::LEFT + ink.x1 + ink.w - 1);
}

void expectInBand(const Ink& ink) {
    const Rows rows = inkRows(ink);
    TEST_ASSERT_GREATER_OR_EQUAL_INT16(lockoutTimeLine::TOP, rows.first);
    TEST_ASSERT_LESS_THAN_INT16(lockoutTimeLine::BOTTOM, rows.last);
}

}  // namespace

void test_the_band_lies_between_the_qr_code_and_the_hint_row() {
    // drawQRCode: a 90-pixel code from row 87, a margin in from the right.
    TEST_ASSERT_EQUAL_INT16(90, lockoutTimeLine::QR_SIZE);
    TEST_ASSERT_EQUAL_INT16(87, lockoutTimeLine::QR_TOP);
    TEST_ASSERT_EQUAL_INT16(218, lockoutTimeLine::QR_LEFT);
    TEST_ASSERT_EQUAL_INT16(177, lockoutTimeLine::TOP);
    TEST_ASSERT_EQUAL_INT16(216, lockoutTimeLine::BOTTOM);
    TEST_ASSERT_EQUAL_INT16(39, lockoutTimeLine::HEIGHT);

    // The band ends where the "Wi-Fi >" outline starts, the page's only hint.
    const hintOutlines::Outlines hints =
        hintOutlines::forHints(false, 0, true, WIFI_HINT_TEXT, W, H, MARGIN);
    TEST_ASSERT_EQUAL_UINT8(1, hints.count);
    TEST_ASSERT_EQUAL_INT16(lockoutTimeLine::BOTTOM, hints.boxes[0].y);
    TEST_ASSERT_EQUAL_INT16(223, hints.boxes[0].x);

    // The rows drawn come from the countdown canvas.
    TEST_ASSERT_LESS_OR_EQUAL_INT16(TIME_CANVAS_HEIGHT,
                                    lockoutTimeLine::HEIGHT);
}

void test_the_band_starts_below_the_description() {
    // drawQRCode's description: FreeSans 9 pt from baseline 104, 22 rows a
    // line, ink at most 4 rows below a baseline. Its four lines end on row
    // 174, above the band.
    const int16_t firstBaseline = Display::StatusbarHeight +
                                  Display::Padding::P4 + Display::Padding::P2 +
                                  Display::Padding::P4 + 14;
    TEST_ASSERT_EQUAL_INT16(104, firstBaseline);
    const int16_t lastInk = firstBaseline + 3 * 22 + 4;
    TEST_ASSERT_EQUAL_INT16(174, lastInk);
    TEST_ASSERT_LESS_THAN_INT16(lockoutTimeLine::TOP, lastInk);
}

void test_the_countdown_sits_in_the_band_left_of_the_qr_code() {
    // Baseline 32 rows into the band, row 209: ink on rows 183 to 209, six
    // rows clear of the QR code above and of the hint row below.
    TEST_ASSERT_EQUAL_INT16(
        32, lockoutTimeLine::baseline(COUNTDOWN.y1, COUNTDOWN.h));
    const Rows rows = inkRows(COUNTDOWN);
    TEST_ASSERT_EQUAL_INT16(183, rows.first);
    TEST_ASSERT_EQUAL_INT16(209, rows.last);
    expectInBand(COUNTDOWN);
    expectInBand(WIDEST_COUNTDOWN);
    expectInBand(TIME_HIDDEN);

    // In the description's column, so nowhere under the QR code.
    TEST_ASSERT_TRUE(lockoutTimeLine::fitsColumn(COUNTDOWN.x1, COUNTDOWN.w));
    TEST_ASSERT_TRUE(lockoutTimeLine::fitsColumn(WIDEST_COUNTDOWN.x1,
                                                 WIDEST_COUNTDOWN.w));
    TEST_ASSERT_TRUE(
        lockoutTimeLine::fitsColumn(TIME_HIDDEN.x1, TIME_HIDDEN.w));
    TEST_ASSERT_EQUAL_INT16(185, inkRight(TIME_HIDDEN));
    TEST_ASSERT_LESS_THAN_INT16(lockoutTimeLine::QR_LEFT,
                                inkRight(TIME_HIDDEN));
}

void test_connect_wifi_sits_in_the_band_inside_the_margins() {
    // Baseline 23 rows into the band, row 200: ink on rows 188 to 204.
    TEST_ASSERT_EQUAL_INT16(
        23, lockoutTimeLine::baseline(CONNECT_WIFI.y1, CONNECT_WIFI.h));
    const Rows rows = inkRows(CONNECT_WIFI);
    TEST_ASSERT_EQUAL_INT16(188, rows.first);
    TEST_ASSERT_EQUAL_INT16(204, rows.last);
    expectInBand(CONNECT_WIFI);

    // Longer than the column: it runs under the QR code, eleven rows below
    // it, and ends inside the right margin, so the canvas does not wrap it.
    TEST_ASSERT_FALSE(
        lockoutTimeLine::fitsColumn(CONNECT_WIFI.x1, CONNECT_WIFI.w));
    TEST_ASSERT_EQUAL_INT16(11, rows.first - lockoutTimeLine::TOP);
    TEST_ASSERT_EQUAL_INT16(301, inkRight(CONNECT_WIFI));
    TEST_ASSERT_LESS_THAN_INT16(W - MARGIN, inkRight(CONNECT_WIFI));
}

void test_a_time_too_wide_for_the_column_takes_the_text_face() {
    // The ended session's elapsed time can run to days.
    TEST_ASSERT_FALSE(
        lockoutTimeLine::fitsColumn(ELAPSED_DAYS.x1, ELAPSED_DAYS.w));
    TEST_ASSERT_TRUE(lockoutTimeLine::fitsColumn(ELAPSED_DAYS_TEXT.x1,
                                                 ELAPSED_DAYS_TEXT.w));
    expectInBand(ELAPSED_DAYS_TEXT);
}

void test_the_column_ends_a_margin_short_of_the_qr_code() {
    TEST_ASSERT_EQUAL_INT16(12, lockoutTimeLine::LEFT);
    TEST_ASSERT_EQUAL_INT16(206, lockoutTimeLine::COLUMN_RIGHT);
    TEST_ASSERT_TRUE(lockoutTimeLine::fitsColumn(1, 193));
    TEST_ASSERT_FALSE(lockoutTimeLine::fitsColumn(1, 194));
}

void test_text_taller_than_the_band_starts_at_its_top() {
    TEST_ASSERT_EQUAL_INT16(32, lockoutTimeLine::baseline(-32, 115));
    TEST_ASSERT_EQUAL_INT16(32, lockoutTimeLine::baseline(-32, 39));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_band_lies_between_the_qr_code_and_the_hint_row);
    RUN_TEST(test_the_band_starts_below_the_description);
    RUN_TEST(test_the_countdown_sits_in_the_band_left_of_the_qr_code);
    RUN_TEST(test_connect_wifi_sits_in_the_band_inside_the_margins);
    RUN_TEST(test_a_time_too_wide_for_the_column_takes_the_text_face);
    RUN_TEST(test_the_column_ends_a_margin_short_of_the_qr_code);
    RUN_TEST(test_text_taller_than_the_band_starts_at_its_top);
    return UNITY_END();
}
