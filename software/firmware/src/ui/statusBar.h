#ifndef LOCKBOX_STATUS_BAR_H
#define LOCKBOX_STATUS_BAR_H

// The bar at the top of the screen: Wi-Fi, battery and lock. The idle task
// keeps it up to date (services/idle.cpp); it has no task of its own.
namespace statusBar {

// How often the idle task calls update() while the screen is on.
constexpr unsigned long kLookMs = 250;

// Looks at the box and draws the icons that have changed.
void update();

}  // namespace statusBar

#endif  // LOCKBOX_STATUS_BAR_H
