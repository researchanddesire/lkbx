#ifndef LOCKBOX_HUE_SHIFT_H
#define LOCKBOX_HUE_SHIFT_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ui {

// Turns the hue of RGB565 pixels by an angle, for the padlock's owner colour.
// The turn's sines and cosines are worked out once and a run of one colour
// is turned once: worked out for each of a padlock's 14,400 pixels they took
// longer than the animation shows a picture. Black and white stay as they
// are.
//
// No Arduino dependencies, so it is unit-tested natively (test_hue_shift).
class HueShift {
  public:
    explicit HueShift(int degrees) {
        const float angle = static_cast<float>(degrees) * kPi / 180.0f;
        const float cosHue = cosf(angle);
        const float sinHue = sinf(angle);
        red_[0] = 0.213f + cosHue * 0.787f - sinHue * 0.213f;
        red_[1] = 0.715f - cosHue * 0.715f - sinHue * 0.715f;
        red_[2] = 0.072f - cosHue * 0.072f + sinHue * 0.928f;
        green_[0] = 0.213f - cosHue * 0.213f + sinHue * 0.143f;
        green_[1] = 0.715f + cosHue * 0.285f + sinHue * 0.140f;
        green_[2] = 0.072f - cosHue * 0.072f - sinHue * 0.283f;
        blue_[0] = 0.213f - cosHue * 0.213f - sinHue * 0.787f;
        blue_[1] = 0.715f - cosHue * 0.715f + sinHue * 0.715f;
        blue_[2] = 0.072f + cosHue * 0.928f + sinHue * 0.072f;
    }

    uint16_t operator()(uint16_t color) {
        if (color != last_) {
            last_ = color;
            turned_ = turn(color);
        }
        return turned_;
    }

  private:
    static constexpr float kPi = 3.14159265359f;

    static uint8_t channel(const float (&row)[3], float r, float g, float b) {
        const float value = r * row[0] + g * row[1] + b * row[2];
        return static_cast<uint8_t>(
            std::min(std::max(value, 0.0f), 1.0f) * 255.0f);
    }

    uint16_t turn(uint16_t color) const {
        const uint8_t r = static_cast<uint8_t>((color >> 11) << 3);
        const uint8_t g = static_cast<uint8_t>(((color >> 5) & 0x3F) << 2);
        const uint8_t b = static_cast<uint8_t>((color & 0x1F) << 3);
        if ((r == 0 && g == 0 && b == 0) || (r >= 248 && g >= 248 && b >= 248))
            return color;
        const float rf = r / 255.0f;
        const float gf = g / 255.0f;
        const float bf = b / 255.0f;
        return static_cast<uint16_t>(((channel(red_, rf, gf, bf) >> 3) << 11) |
                                     ((channel(green_, rf, gf, bf) >> 2) << 5) |
                                     (channel(blue_, rf, gf, bf) >> 3));
    }

    float red_[3];
    float green_[3];
    float blue_[3];
    uint16_t last_ = 0;
    uint16_t turned_ = 0;
};

}  // namespace ui

#endif  // LOCKBOX_HUE_SHIFT_H
