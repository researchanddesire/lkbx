#ifndef LOCKBOX_MENU_PALETTE_H
#define LOCKBOX_MENU_PALETTE_H

#include <cstdint>

// RGB565 colours the menus (home, Settings and the lock menu, src/ui/menuUI.cpp
// and src/structs/MenuItem.h) draw with, and the button hints at the bottom of
// every other page. Kept free of display headers so the native test
// test_menu_contrast can check their contrast.
namespace MenuPalette {
    // The page behind every menu.
    constexpr uint16_t page = 0x0000;

    // bg-gray-900 rgb(16 24 41): the bar behind the selected item
    // (Colors::bgGray900).
    constexpr uint16_t highlight = 0x10c5;

    // Text and icon of the selected item: white, 17.7:1 on its bar.
    constexpr uint16_t focusedText = 0xffff;

    // Text and icon of every unselected item: rgb(132 138 148), 6.0:1 on the
    // page and 3.5:1 below the selected item's white, the grey the RADR menus
    // use. Was Colors::bgGray600, rgb(74 85 99), 2.8:1 (rad-app#3396).
    constexpr uint16_t unfocusedText = 0x8452;

    // Emergency Unlock in the lock menu. Selected: a light red, rgb(255 101
    // 99), 6.2:1 on its bar (pure red there was 4.4:1). Unselected: pure red,
    // rgb(255 0 0), 5.3:1 on the page and still darker than the selected red.
    // Was Colors::dimRed, rgb(132 0 0), 2.0:1 (rad-app#3396).
    constexpr uint16_t emergencyFocused = 0xfb2c;
    constexpr uint16_t emergencyUnfocused = 0xf800;

    // The button hints at the bottom of a page (drawButtons in
    // src/state/LKBX.BasicPages.cpp: label, arrow and outline, such as
    // "< Back" and "Lock >") and the LOCAL PLAY label under a local session's
    // locked page (src/state/LKBX.animation.cpp): the unselected item's grey,
    // 6.0:1 on the page. Was Colors::bgGray600, 2.8:1 (rad-app#3401).
    constexpr uint16_t hint = unfocusedText;
}

#endif  // LOCKBOX_MENU_PALETTE_H
