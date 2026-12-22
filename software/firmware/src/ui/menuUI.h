#ifndef LOCKBOX_MENUUI_H
#define LOCKBOX_MENUUI_H

#include <Adafruit_GFX.h>

#include "structs/MenuItem.h"

namespace MenuUI {

// No item of this menu is on the page yet.
constexpr int kNothingShown = -1;

// Draws the menu for a dial value. Call it inside a DisplayFrame
// (services/display.h). shownOption is the dial value the page shows this
// very menu for: then only the items that look different now are drawn, and
// the page is not cleared. With kNothingShown it is cleared and drawn whole.
void draw(Adafruit_GFX& gfx, int rawCurrentOption, int numOptions,
          const MenuItem* options, int shownOption = kNothingShown);

}  // namespace MenuUI

#endif  // LOCKBOX_MENUUI_H
