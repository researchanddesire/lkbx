#include "ui/menuUI.h"

#include <Fonts/FreeSans9pt7b.h>

#include "constants/Colors.h"
#include "constants/Sizes.h"
#include "constants/menuPalette.h"
#include "utils/clearDisplay.h"
#include "utils/normalizeOption.h"

namespace {

constexpr int kTop = Display::StatusbarHeight;
constexpr int kHeight = Display::HEIGHT - Display::StatusbarHeight;
constexpr int kScrollWidth = 6;
constexpr int kMenuWidth =
    Display::WIDTH - kScrollWidth - Display::Padding::P1 * 2;
constexpr int kMenuItemHeight = Display::Icons::Small + Display::Padding::P2;
// A menu with more items than fit scrolls: the selected one stays in the
// middle and the others move past it.
constexpr int kVisibleItems = 5;

void drawScrollBar(Adafruit_GFX& gfx, int currentOption, int numOptions) {
    const float scrollPercent = (float)currentOption / (numOptions);
    const int scrollPosition = scrollPercent * (kHeight - 20);
    const int scrollX = Display::WIDTH - kScrollWidth;

    gfx.fillRect(scrollX, kTop, kScrollWidth, kHeight, Colors::black);
    gfx.drawFastVLine(scrollX + kScrollWidth / 2, kTop + Display::Padding::P0,
                      kHeight - Display::Padding::P1, Colors::bgGray900);
    gfx.fillRoundRect(scrollX, kTop + scrollPosition, kScrollWidth, 20, 3,
                      Colors::white);
}

void drawMenuItem(Adafruit_GFX& gfx, int index, const MenuItem& option,
                  bool selected) {
    const auto focusedColor =
        option.color > 0 ? option.color : MenuPalette::focusedText;
    const auto unfocusedColor = option.unfocusedColor > 0
                                    ? option.unfocusedColor
                                    : MenuPalette::unfocusedText;
    const auto color = selected ? focusedColor : unfocusedColor;

    const int x = Display::Padding::P1;
    const int y = kTop + Display::Padding::P2 + kMenuItemHeight * index;

    gfx.fillRect(x, y, kMenuWidth, kMenuItemHeight, Colors::black);
    if (index > 0) {
        gfx.drawFastHLine(x + Display::Padding::P1, y,
                          kMenuWidth - Display::Padding::P2,
                          Colors::bgGray900);
    }
    if (selected) {
        gfx.fillRoundRect(x, y, kMenuWidth, kMenuItemHeight, 3,
                          Colors::bgGray900);
    }

    const int iconX = x + Display::Padding::P2;
    const int textOffset = 6;
    gfx.drawBitmap(iconX, y + textOffset, option.bitmap, Display::Icons::Small,
                   Display::Icons::Small, color);

    gfx.setFont(&FreeSans9pt7b);
    gfx.setTextColor(color);
    gfx.setCursor(iconX + Display::Icons::Small + Display::Padding::P2,
                  y + textOffset + kMenuItemHeight / 2);
    gfx.print(option.name);
}

}  // namespace

namespace MenuUI {

void draw(Adafruit_GFX& gfx, int rawCurrentOption, int numOptions,
          const MenuItem* options, int shownOption) {
    if (numOptions <= 0 || options == nullptr) return;
    const int currentOption = normalizeOption(rawCurrentOption, numOptions);
    const bool wholePage = shownOption == kNothingShown;

    if (wholePage) clearScreen(gfx);

    if (numOptions <= kVisibleItems) {
        const int leftOption = normalizeOption(shownOption, numOptions);
        for (int i = 0; i < numOptions; i++) {
            if (!wholePage && i != currentOption && i != leftOption) continue;
            drawMenuItem(gfx, i, options[i], i == currentOption);
        }
        return;
    }

    // The items move past the selection, so each of them looks different.
    drawScrollBar(gfx, currentOption, numOptions - 1);
    for (int i = 0; i < kVisibleItems; i++) {
        const int optionIndex =
            (currentOption - kVisibleItems / 2 + i + numOptions) % numOptions;
        drawMenuItem(gfx, i, options[optionIndex],
                     optionIndex == currentOption);
    }
}

}  // namespace MenuUI
