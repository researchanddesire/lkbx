#ifndef LOCKBOX_SERVICES_OWNER_SESSION_H
#define LOCKBOX_SERVICES_OWNER_SESSION_H

#include <Arduino.h>

#include <cstdint>

#include "BleControlPolicy.h"
#include "utils/ownerSession.h"

// The session the owner of this Lockbox started (services/owner.h), in flash.
// The rules are in utils/ownerSession.h.
//
// It is stored with the same keys as a session of the dashboard, so the
// locked pages, the breaks and the emergency unlock treat it like any other.
// session/ownerApp marks it as the owner's. Two things are different while
// the box holds one: the dashboard's word for the box is not applied, and the
// box keeps the time by its own clock, as for a local timer.
//
// The mark stays when the session has ended, until the reports about its end
// have been built (tidy): a report without a session would end whatever the
// dashboard has for this box.
//
// Only a build with owner control (kOwnerControlEnabled) has such sessions.
// The inline functions ask that constant first, so that the other builds do
// not even link the rest; a caller of any other function asks it itself.
//
// A function that ends in "Locked" expects the caller to hold
// preferencesMutex with no namespace open. The others take it.
namespace ownerSession {

// --- The owner's requests, on rad-ble's task ---

// Decides on an owner.session command and stores what it changes, in one go.
// On GO the caller tells the state machine.
Verdict apply(const Request &request, bool connected, bool paddleLocked);

// For owner.status.
Stored read();

// --- Whose session it is ---

// Implementation of holdsLocked and holds.
bool heldLocked();
bool held();

// Whether the box holds a session the owner started, or shows its offer.
inline bool holdsLocked() {
    return lockbox::security::kOwnerControlEnabled && heldLocked();
}
inline bool holds() {
    return lockbox::security::kOwnerControlEnabled && held();
}

// What a report to the dashboard says about it.
struct Report {
    // The stored session is or was the owner's. The dashboard does not know
    // it: the report names no session of its own and carries no dates.
    bool owners = false;
    // The app that uses the box, while it does.
    String inUseBy;
};
Report readReportLocked();
inline Report reportLocked() {
    return lockbox::security::kOwnerControlEnabled ? readReportLocked()
                                                   : Report{};
}

// --- Its course ---

// The wearer accepts the offer on the screen. False when it is gone or could
// not be stored: the box must not lock then.
bool accept();

// The session or the offer ends this way. Before anything else is stored and
// before the motor moves, so that a box that loses power in between knows how
// it ended. False when the box holds none.
bool endLocked(End end);

// The check after a motor movement saw the paddle open: a session the owner
// unlocked is over now.
void paddleOpened();

// Drops what is left of a session that has ended. True when there was
// something: the dashboard counts again, and has to be asked what it has for
// the box. Only from a page of an open box.
bool tidy();

// The wearer starts a lock of their own: it must not take over the settings
// of an owner's session that has ended.
void dropEndedLocked();

// The owner is being removed, and with it whatever is stored of its sessions.
// False while the box is locked for one.
bool dropLocked();

// --- Its time ---

// Once, before anything can set the clock. Settles what a loss of power
// interrupted, and starts the stored duration again when the clock is gone.
void checkAtStart();

// The clock jumped by `jumpMs` (utils/clockCorrection.cpp). True when a stored
// time changed.
bool moveTimesLocked(std::int64_t jumpMs, bool madeInThisRun);

}  // namespace ownerSession

#endif  // LOCKBOX_SERVICES_OWNER_SESSION_H
