#ifndef LOCKBOX_FIRST_SETUP_H
#define LOCKBOX_FIRST_SETUP_H

// Whether the first setup of a box is over.
//
// While it is not, every start begins on the welcome page, which waits for a
// press for as long as it takes, and a network or a dashboard that cannot be
// reached stops the start on an error page. A box that has been set up skips
// all of that and goes on to its session.
//
// Only "Don't show again" on the welcome page used to end the first setup. A
// box whose owner pressed Next instead was a new box at every start: after a
// restart, a wake from sleep or an update it stood on the welcome page, with
// a lock stored and its paddle closed, and neither its timer nor the
// dashboard could open it until somebody pressed a button (rad-app#4114).
//
// So what the box has been used for counts as well. A box that is paired has
// been set up. A box that holds a lock is in use, and has to get back to that
// lock by itself. This is worked out at every start from what is stored
// anyway, so it holds for boxes that were set up long before this rule.
namespace firstSetup {

struct Stored {
    // False when the settings could not be read.
    bool read = false;
    // "Don't show again" was chosen, or the box has been paired
    // (`lockbox/hasOnboarded`).
    bool finished = false;
    // `lockbox/isPaired`. The dashboard's restart command clears it, which is
    // why pairing also stores `finished`.
    bool paired = false;
    // `lockbox/isLocked`. A lock only counts while it lasts: a box that was
    // tried out before it was sold still welcomes its owner.
    bool locked = false;
};

// Settings that cannot be read count as a finished setup: a new box then
// begins on its Wi-Fi setup page, but a locked one is never held up.
constexpr bool isOver(const Stored& stored) {
    return !stored.read || stored.finished || stored.paired || stored.locked;
}

}  // namespace firstSetup

#endif  // LOCKBOX_FIRST_SETUP_H
