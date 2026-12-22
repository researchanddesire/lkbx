#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../../src/ui/hueShift.h"

// The padlock's owner colour. HueShift works the turn out once per picture
// and once per run of a colour; what it gives has to stay, bit for bit, what
// the firmware drew when it worked everything out for every pixel.

void setUp() {}
void tearDown() {}

namespace {

// The function HueShift replaced.
uint16_t everyPixel(uint16_t color565, int degrees) {
    const uint8_t r = (color565 >> 11) << 3;
    const uint8_t g = ((color565 >> 5) & 0x3F) << 2;
    const uint8_t b = (color565 & 0x1F) << 3;
    if ((r == 0 && g == 0 && b == 0) || (r >= 248 && g >= 248 && b >= 248)) {
        return color565;
    }
    const float hue = static_cast<float>(degrees);
    const float cosHue = cosf(hue * 3.14159265359f / 180.0f);
    const float sinHue = sinf(hue * 3.14159265359f / 180.0f);
    const float rf = r / 255.0f;
    const float gf = g / 255.0f;
    const float bf = b / 255.0f;
    float newR = rf * (0.213f + cosHue * 0.787f - sinHue * 0.213f) +
                 gf * (0.715f - cosHue * 0.715f - sinHue * 0.715f) +
                 bf * (0.072f - cosHue * 0.072f + sinHue * 0.928f);
    float newG = rf * (0.213f - cosHue * 0.213f + sinHue * 0.143f) +
                 gf * (0.715f + cosHue * 0.285f + sinHue * 0.140f) +
                 bf * (0.072f - cosHue * 0.072f - sinHue * 0.283f);
    float newB = rf * (0.213f - cosHue * 0.213f - sinHue * 0.787f) +
                 gf * (0.715f - cosHue * 0.715f + sinHue * 0.715f) +
                 bf * (0.072f + cosHue * 0.928f + sinHue * 0.072f);
    newR = std::min(std::max(newR, 0.0f), 1.0f);
    newG = std::min(std::max(newG, 0.0f), 1.0f);
    newB = std::min(std::max(newB, 0.0f), 1.0f);
    const auto finalR = static_cast<uint8_t>(newR * 255.0f);
    const auto finalG = static_cast<uint8_t>(newG * 255.0f);
    const auto finalB = static_cast<uint8_t>(newB * 255.0f);
    return static_cast<uint16_t>(((finalR >> 3) << 11) | ((finalG >> 2) << 5) |
                                 (finalB >> 3));
}

void test_every_colour_is_turned_as_before() {
    for (const int degrees : {-180, -90, 1, 45, 120, 200, 359}) {
        ui::HueShift shift(degrees);
        for (uint32_t color = 0; color <= 0xFFFF; color++) {
            const auto pixel = static_cast<uint16_t>(color);
            if (shift(pixel) != everyPixel(pixel, degrees)) {
                TEST_ASSERT_EQUAL_HEX16(everyPixel(pixel, degrees),
                                        shift(pixel));
            }
        }
    }
}

void test_black_and_white_stay() {
    ui::HueShift shift(77);
    TEST_ASSERT_EQUAL_HEX16(0x0000, shift(0x0000));
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, shift(0xFFFF));
    TEST_ASSERT_EQUAL_HEX16(0x0000, shift(0x0000));
}

void test_a_run_of_one_colour_ends_with_it() {
    ui::HueShift shift(120);
    const uint16_t red = everyPixel(0xF800, 120);
    const uint16_t blue = everyPixel(0x001F, 120);
    TEST_ASSERT_EQUAL_HEX16(red, shift(0xF800));
    TEST_ASSERT_EQUAL_HEX16(red, shift(0xF800));
    TEST_ASSERT_EQUAL_HEX16(blue, shift(0x001F));
    TEST_ASSERT_EQUAL_HEX16(red, shift(0xF800));
}

}  // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_every_colour_is_turned_as_before);
    RUN_TEST(test_black_and_white_stay);
    RUN_TEST(test_a_run_of_one_colour_ends_with_it);
    return UNITY_END();
}
