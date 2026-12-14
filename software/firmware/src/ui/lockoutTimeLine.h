#ifndef LOCKBOX_LOCKOUT_TIME_LINE_H
#define LOCKBOX_LOCKOUT_TIME_LINE_H

#include <cstdint>

#include "constants/Sizes.h"
#include "ui/hintOutlines.h"

// Where the countdown task (LKBX::runUnlockTimer) draws the time line of the
// E-LOCK-20 lockout page: the time left in the lockout, or "Connect Wi-Fi to
// see time remaining" while the clock is not verified. The page is a QR page
// (LKBX::drawQRCode): the heading, the description on the left, the QR code
// on the right and a "Wi-Fi >" hint in the bottom row. The line gets the band
// between the QR code and the hint row, starts at the description's left
// edge, and only that band of the countdown canvas is put on the screen.
//
// Before, the 48-row canvas was put at row 216 with the line's baseline 34
// rows into it, so the baseline fell on row 250 of the 240-row screen: only
// the top rows of the line showed, and the canvas blanked the hint row every
// time it was drawn (rad-app#3407).
namespace lockoutTimeLine {

// drawQRCode's code: version 7 (45 modules) at two pixels a module, centred
// vertically and then moved down by the margin, a margin in from the right
// edge.
constexpr int16_t QR_SIZE = (17 + 4 * 7) * 2;
constexpr int16_t QR_TOP =
    (Display::HEIGHT - QR_SIZE) / 2 + Display::Padding::P2;
constexpr int16_t QR_LEFT = Display::WIDTH - QR_SIZE - Display::Padding::P2;

// The band, from the first row below the QR code to the hint row (exclusive).
// The description (drawQRCode wraps it beside the code) ends above the code's
// bottom: its four lines have their baselines from row 104 to row 170, and
// its ink ends on row 174. A longer description, wrapped to a fifth line,
// would reach into the band.
constexpr int16_t TOP = QR_TOP + QR_SIZE;
constexpr int16_t BOTTOM = Display::HEIGHT - hintOutlines::HEIGHT;
constexpr int16_t HEIGHT = BOTTOM - TOP;

// The description's column: drawQRCode wraps it from the margin to a margin
// short of the QR code.
constexpr int16_t LEFT = Display::Padding::P2;
constexpr int16_t COLUMN_RIGHT = QR_LEFT - Display::Padding::P2;

// Whether text that getTextBounds measured (x1 and w) stays in the
// description's column when its cursor is at LEFT. The countdown does; a
// line that does not is drawn in the text face instead.
constexpr bool fitsColumn(int16_t inkLeft, uint16_t inkWidth) {
    return LEFT + inkLeft + static_cast<int16_t>(inkWidth) <= COLUMN_RIGHT;
}

// The baseline, in rows from the top of the band, that centres text whose
// ink starts inkTop rows from its baseline (getTextBounds' y1, negative) and
// is inkHeight rows tall. Text taller than the band starts at its top.
constexpr int16_t baseline(int16_t inkTop, uint16_t inkHeight) {
    return static_cast<int16_t>(
        (inkHeight < HEIGHT ? (HEIGHT - static_cast<int16_t>(inkHeight)) / 2
                            : 0) -
        inkTop);
}

}  // namespace lockoutTimeLine

#endif  // LOCKBOX_LOCKOUT_TIME_LINE_H
