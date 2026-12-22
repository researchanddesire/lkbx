#ifndef LOCKBOX_LOCKED_PAGE_H
#define LOCKBOX_LOCKED_PAGE_H

#include <cstdint>

// Which locked page is on the screen, and when the countdown task must draw
// it again (rad-app#3417).
//
// A sync moves the box between the countdown page ("locked.timer") and the
// held page ("locked.frozen") on the task that received it: the MQTT task for
// the dashboard, the Bluetooth task on the bench. The page's entry action
// (LKBX::drawLockedActions) draws it, but it waits only 100 ms for the
// display, and the countdown task holds the display about that long while it
// puts its 320 x 48 band on the screen. The sync bumps the freeze display
// version just before it moves the state, which is what starts that band. An
// entry that found the display busy drew nothing, the screen kept the old
// page, and the countdown then drew the held band over the old padlock: no
// FROZEN heading and no snowflake (Test Rig, 15 Dec 2026). Only a hold that
// changed kind was ever drawn again, because the countdown task repainted
// when the page's heading no longer matched the hold.
//
// So the box records which of these pages it last put on the screen, and the
// countdown task, which runs on both, draws the page again whenever the
// screen does not show the one its state wants. Waiting longer for the
// display would not do: the entry runs on a task that holds the state
// machine's lock.
namespace lockedPage {

enum class Page : uint8_t {
    NONE,     // not drawn, or a draw that could not get the display
    LOCKED,   // the padlock page of "locked" and "locked.timer"
    FROZEN,   // the held page: FROZEN by Chaster and a snowflake
    WAITING,  // the held page: WAITING for Chaster and an hourglass
};

// The page drawLockedActions draws in "locked.frozen", chosen by the hold's
// reason, and the padlock page everywhere else.
constexpr Page drawnFor(bool inFrozenState, bool unlockHold) {
    return !inFrozenState ? Page::LOCKED
                          : (unlockHold ? Page::WAITING : Page::FROZEN);
}

// The page the countdown task wants on the screen. onTimerPage is
// "locked.timer"; heldPageShown is "locked.frozen" while its hold is shown
// (a hidden timer's unlock hold is not shown before its deadline, and the
// countdown then leaves the held page by itself). Every other page (the lock
// menu, Ready to unlock, a break, the lockout page) draws itself: NONE.
constexpr Page wanted(bool onTimerPage, bool heldPageShown, bool unlockHold) {
    return heldPageShown ? drawnFor(true, unlockHold)
                         : (onTimerPage ? Page::LOCKED : Page::NONE);
}

// Whether the countdown task draws the page again. A page that is already on
// the screen is not: a held page is static and must not be redrawn every
// pass.
constexpr bool needsRepaint(Page wantedPage, Page onScreen) {
    return wantedPage != Page::NONE && wantedPage != onScreen;
}

// Whether the countdown's band belongs on the page that is on the screen.
// The countdown works out its band (the held time at y 96 under a held
// page's heading, or the live time at the top of the padlock page) from the
// settings it last read, then waits for the display. A sync applied on
// another task meanwhile changes the page, and a band worked out for the old
// page landed on the new one: after an unfreeze the held time and its reason
// stayed across the padlock's shackle (Test Rig, 15 Dec 2026). With the
// display held, the band is put on the screen only when the page it was
// worked out for is the one drawn; otherwise the next pass reads the
// settings again. The lockout page is not one of these pages and is not
// checked.
constexpr bool bandFits(bool heldBand, Page onScreen) {
    return heldBand ? (onScreen == Page::FROZEN || onScreen == Page::WAITING)
                    : onScreen == Page::LOCKED;
}

// What a draw does once it holds the display. An entry action (repaint
// false) always draws its state's page. The countdown task's repaint draws
// only while the box is still on one of these two pages, so it never covers
// a page another task has moved to since it looked, and only when no other
// draw has put that page up meanwhile.
struct Paint {
    bool draw;
    Page page;
};

constexpr Paint paint(bool repaint, bool onTimerPage, bool inFrozenState,
                      bool unlockHold, Page onScreen) {
    const Page page = drawnFor(inFrozenState, unlockHold);
    if (!repaint) return {true, page};
    if (!onTimerPage && !inFrozenState) return {false, onScreen};
    return {page != onScreen, page};
}

}  // namespace lockedPage

#endif
