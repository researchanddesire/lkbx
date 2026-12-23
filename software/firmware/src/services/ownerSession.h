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
// Only a build with owner control has such sessions. In the others every
// function here is an inline one that says so, and the callers need no check
// of their own.
//
// A function that ends in "Locked" expects the caller to hold
// preferencesMutex with no namespace open. The others take it.
namespace ownerSession {

// The session a report names instead of the owner's, which the dashboard does
// not know. An empty id would stand for whatever the dashboard has for this
// box.
constexpr char kNotTheDashboards[] = "00000000-0000-0000-0000-000000000000";

// What a report to the dashboard says about the owner's session.
struct Report {
    // The stored session is or was the owner's: the report names
    // kNotTheDashboards and carries no dates.
    bool owners = false;
    // The app that uses the box, while it does.
    String inUseBy;
};

#if LKBX_OWNER

// --- The owner's requests, on rad-ble's task ---

// Decides on an owner.session command and stores what it changes, in one go.
// On GO and WITHDRAWN the caller tells the state machine.
Verdict apply(const Request &request, bool paddleLocked);

// For owner.status.
Stored read();

// --- Whose session it is ---

// Whether the box holds a session the owner started, or shows its offer.
bool holdsLocked();
bool holds();

// Whether the stored session is the owner's, or was until a moment ago. None
// of the dashboard's is stored over it, and none is cleared: the reports about
// its end come first, and then the box asks the dashboard again (tidy).
bool storedLocked();

Report reportLocked();

// --- Its course ---

// The wearer accepts the offer on the screen. False when it is gone or could
// not be stored: the box must not lock then.
bool accept();

// The session or the offer ends this way. Before anything else is stored and
// before the motor moves, so that a box that loses power in between knows how
// it ended. False when the box holds none that can end this way: only an offer
// is declined or runs out, and only a session reaches the end of its time.
bool end(End end);
bool endLocked(End end);

// The check after a motor movement saw the paddle open: a session the owner
// unlocked is over now.
void paddleOpened();

// Drops what is left of a session that has ended. True when the dashboard has
// to be asked what it has for the box, because it counts again. A box without
// an account has nobody to ask.
bool tidy();

// The same with the preferences taken: true when there was something. The
// wearer starts a lock of their own, and it must not take over the settings of
// an owner's session that has ended.
bool dropEndedLocked();

// The owner is being removed, and with it whatever is stored of its sessions.
// False while the box is locked for one.
bool dropLocked();

// The wearer of a box that is locked for the owner gets emergency unlock back.
void allowEmergencyUnlockLocked();

// --- Its time ---

// The box writes down how much time is left until the end, with every change of
// the end, at every start and every ten minutes in between (kNoteEveryMs). That
// is what a box goes on with that has lost its clock: its clock counts from 1970
// then, and says nothing about an end on a real date.

// Once, before anything can set the clock. Settles what a loss of power
// interrupted, and puts the times in order when the clock is gone.
void checkAtStart();

// The clock jumped by these, one after the other (utils/clockCorrection.cpp).
// `moved` says whether a stored time changed. False when flash did not take
// the new times: the jumps stand, and the caller comes back with them.
bool moveTimesLocked(const std::int64_t *jumpsMs, std::size_t count,
                     bool madeInThisRun, bool &moved);

// Whether the box is locked for the owner, so that it keeps the note up to
// date while it sleeps, too (services/sleep.cpp).
bool keepsTime();

// Whether the session goes on with the time from the note, because the clock
// its end was made on is gone. For the locked page.
bool missesClockLocked();

// Writes the note now. False when flash or the settings did not take it.
bool noteTime();

// The note every ten minutes, from the activity log task. The first comes five
// seconds after the start, in case that did not get its own written, and one
// that failed is tried again as soon.
void serviceTime();

#else

inline Verdict apply(const Request &, bool) {
    return Verdict::STORAGE_BUSY;
}
// Named, because GCC 8.4 cannot build a Stored from a bare {} here.
inline Stored read() { return Stored{}; }
inline bool holdsLocked() { return false; }
inline bool holds() { return false; }
inline bool storedLocked() { return false; }
inline Report reportLocked() { return {}; }
inline bool accept() { return false; }
inline bool end(End) { return false; }
inline bool endLocked(End) { return false; }
inline void paddleOpened() {}
inline bool tidy() { return false; }
inline bool dropEndedLocked() { return false; }
inline bool dropLocked() { return true; }
inline void allowEmergencyUnlockLocked() {}
inline void checkAtStart() {}
inline bool moveTimesLocked(const std::int64_t *, std::size_t, bool,
                            bool &moved) {
    moved = false;
    return true;
}
inline bool keepsTime() { return false; }
inline bool missesClockLocked() { return false; }
inline bool noteTime() { return true; }
inline void serviceTime() {}

#endif

}  // namespace ownerSession

#endif  // LOCKBOX_SERVICES_OWNER_SESSION_H
