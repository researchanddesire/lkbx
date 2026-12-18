#include <unity.h>

#include <cstdint>
#include <cstring>

#include "../../src/constants/Sizes.h"
#include "../../src/ui/countdownFrame.h"

// The countdown task works out the time line ten times a second and used to
// send it to the display every time: 15,360 pixels, one at a time, for a line
// that changes once a second at most. It now sends the band only when its
// fingerprint differs from the band on the screen (ui/countdownFrame.h).

void setUp() {}
void tearDown() {}

namespace {

constexpr int HEIGHT = 48;
constexpr size_t BYTES = countdownFrame::rowBytes(Display::WIDTH, HEIGHT);
uint8_t band[BYTES];
uint8_t other[BYTES];

void test_a_band_covers_the_canvas_rows() {
    // GFXcanvas1 keeps one bit per pixel, each row padded to a whole byte.
    TEST_ASSERT_EQUAL_UINT32(40 * 48, BYTES);
    TEST_ASSERT_EQUAL_UINT32(41, countdownFrame::rowBytes(321, 1));
    TEST_ASSERT_EQUAL_UINT32(0, countdownFrame::rowBytes(320, 0));
}

void test_the_same_band_is_not_drawn_twice() {
    memset(band, 0, sizeof(band));
    band[100] = 0x3c;
    memcpy(other, band, sizeof(band));
    TEST_ASSERT_EQUAL_UINT32(countdownFrame::fingerprint(band, BYTES, 44, HEIGHT),
                             countdownFrame::fingerprint(other, BYTES, 44, HEIGHT));
}

void test_one_changed_pixel_is_drawn() {
    memset(band, 0, sizeof(band));
    memcpy(other, band, sizeof(band));
    for (size_t index = 0; index < BYTES; index += 97) {
        for (uint8_t bit = 1; bit != 0; bit = static_cast<uint8_t>(bit << 1)) {
            other[index] = bit;
            TEST_ASSERT_NOT_EQUAL(
                countdownFrame::fingerprint(band, BYTES, 44, HEIGHT),
                countdownFrame::fingerprint(other, BYTES, 44, HEIGHT));
            other[index] = 0;
        }
    }
}

void test_the_same_pixels_elsewhere_are_drawn() {
    memset(band, 0x55, sizeof(band));
    const uint32_t onTimerPage =
        countdownFrame::fingerprint(band, BYTES, 44, HEIGHT);
    // The held page's band starts lower; the lockout page shows fewer rows.
    TEST_ASSERT_NOT_EQUAL(onTimerPage,
                          countdownFrame::fingerprint(band, BYTES, 96, HEIGHT));
    TEST_ASSERT_NOT_EQUAL(
        onTimerPage,
        countdownFrame::fingerprint(
            band, countdownFrame::rowBytes(Display::WIDTH, 24), 44, 24));
    TEST_ASSERT_NOT_EQUAL(
        countdownFrame::fingerprint(band, 0, 44, 24),
        countdownFrame::fingerprint(band, 0, 44, 48));
}

void test_a_canvas_without_memory_has_a_fingerprint() {
    // The canvas could not get its buffer: nothing is drawn, nothing crashes.
    TEST_ASSERT_EQUAL_UINT32(countdownFrame::fingerprint(nullptr, BYTES, 44, HEIGHT),
                             countdownFrame::fingerprint(nullptr, BYTES, 44, HEIGHT));
}

}  // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_band_covers_the_canvas_rows);
    RUN_TEST(test_the_same_band_is_not_drawn_twice);
    RUN_TEST(test_one_changed_pixel_is_drawn);
    RUN_TEST(test_the_same_pixels_elsewhere_are_drawn);
    RUN_TEST(test_a_canvas_without_memory_has_a_fingerprint);
    return UNITY_END();
}
