#ifndef LOCKBOX_CLEARDISPLAY_H
#define LOCKBOX_CLEARDISPLAY_H

#include <atomic>
#include <cstdint>

#include "Adafruit_GFX.h"
#include "constants/Sizes.h"

// How many times a page has cleared the screen under the status bar. A task
// that keeps one part of a page up to date and sends it only when it has
// changed (the countdown band, ui/countdownFrame.h) reads this to learn that
// its part has been wiped and must be sent again.
inline std::atomic<uint32_t> screenClears{0};

static auto clearScreen = [](Adafruit_GFX &display) {
    display.fillRect(0, Display::StatusbarHeight, Display::WIDTH,
                     Display::HEIGHT - Display::StatusbarHeight,
                     0x0000);  // Black color
    screenClears.fetch_add(1, std::memory_order_relaxed);
};

#endif  // LOCKBOX_CLEARDISPLAY_H
