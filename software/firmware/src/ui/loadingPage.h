#ifndef LOCKBOX_LOADING_PAGE_H
#define LOCKBOX_LOADING_PAGE_H

#include "constants/Sizes.h"

// The layout of the pages that only wait: Updating and Calibrating Motor.
//
// The text stands on the left and the spinner on the right, as the text and
// the code of a QR page do. The spinner takes 120 of the 174 rows under the
// heading, so there is no room for three lines of text above or below it: it
// stood in the middle of the screen, over the words "not turn off the" of
// "Please do not turn off the device".
//
// No Arduino dependencies: test_qr_page_text lays both texts out natively.

namespace loadingPage {
    // The pictures in ui/loadingSpinner.h.
    constexpr int kSpinnerWidth = 105;
    constexpr int kSpinnerHeight = 120;

    // The rule under the heading (drawHeading).
    constexpr int kRuleY = Display::StatusbarHeight + Display::Padding::P4 +
                           Display::Padding::P2;

    constexpr int kSpinnerX =
        Display::WIDTH - Display::Padding::P2 - kSpinnerWidth;
    constexpr int kSpinnerY =
        kRuleY + (Display::HEIGHT - kRuleY - kSpinnerHeight) / 2;

    constexpr int kTextX = Display::Padding::P2;
    // wrapText's right edge.
    constexpr int kTextRight = kSpinnerX - Display::Padding::P2;
}  // namespace loadingPage

#endif  // LOCKBOX_LOADING_PAGE_H
