#ifndef LOCKBOX_HINT_OUTLINES_H
#define LOCKBOX_HINT_OUTLINES_H

#include <cstdint>

// The outlines drawButtons (state/LKBX.BasicPages.cpp) draws around the hints
// at the bottom of a page: "< Back" on the left, "Lock >" on the right. Each
// hint that is shown gets its own outline and a hint that is not shown gets
// none. The right outline used to be drawn with the left hint, so a page with
// only "Menu >" (the locked pages, the Chaster answers) had no outline and a
// page with only "< Back" (Timer Unavailable, Add time, the vote page) had an
// empty box on the right (rad-app#3402).
namespace hintOutlines {

constexpr int16_t ICON = 24;          // the arrow icon, square
constexpr int16_t HEIGHT = 24;        // the outline, flush with the bottom edge
constexpr int16_t TEXT_PADDING = 20;  // 10 px either side of the label
constexpr int16_t RADIUS = 3;

struct Box {
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
};

// An outline is as wide as its label plus the padding and the arrow icon.
constexpr int16_t width(uint16_t textWidth) {
    return static_cast<int16_t>(textWidth + TEXT_PADDING + ICON);
}

constexpr Box left(uint16_t textWidth, int16_t screenHeight, int16_t margin) {
    return {margin, static_cast<int16_t>(screenHeight - HEIGHT),
            width(textWidth), HEIGHT};
}

constexpr Box right(uint16_t textWidth, int16_t screenWidth,
                    int16_t screenHeight, int16_t margin) {
    return {static_cast<int16_t>(screenWidth - margin - width(textWidth)),
            static_cast<int16_t>(screenHeight - HEIGHT), width(textWidth),
            HEIGHT};
}

struct Outlines {
    Box boxes[2];
    uint8_t count;
};

// The outlines to draw for a page's hints, left first.
inline Outlines forHints(bool leftVisible, uint16_t leftTextWidth,
                         bool rightVisible, uint16_t rightTextWidth,
                         int16_t screenWidth, int16_t screenHeight,
                         int16_t margin) {
    Outlines out{};
    if (leftVisible) {
        out.boxes[out.count++] = left(leftTextWidth, screenHeight, margin);
    }
    if (rightVisible) {
        out.boxes[out.count++] =
            right(rightTextWidth, screenWidth, screenHeight, margin);
    }
    return out;
}

}  // namespace hintOutlines

#endif  // LOCKBOX_HINT_OUTLINES_H
