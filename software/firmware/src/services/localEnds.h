#ifndef LOCKBOX_LOCAL_ENDS_H
#define LOCKBOX_LOCAL_ENDS_H

#include <cstddef>
#include <cstdint>

// Two ends that nobody but the box knows: the one of a timer the wearer
// started on it, and the one of the day after an emergency unlock. The
// dashboard cannot give them back to a box that has lost its clock with all
// its power, so the box writes down how much is left, and goes on with that
// until it has the time again. The rules are in utils/lostClock.h; the session
// of an owner has its own (services/ownerSession.h).
//
// A function that ends in "Locked" expects the caller to hold
// preferencesMutex with no namespace open. The others take it.
namespace localEnds {

// The end of a new timer (utils/clockCorrection.h saveLocalLockTimerDuration).
// What was written down for an earlier one goes. False when flash did not take
// all of it.
bool storeTimerLocked(std::uint64_t endMs, std::uint64_t durationMs);

// An emergency unlock: the box stays open for `durationMs` from now. False
// when flash did not take all of it.
bool startLockoutLocked(std::uint64_t durationMs);

// Once at every start, before anything can set the clock.
void checkAtStart();

// Whether one of the two is running, so that its end has to follow the clock.
bool anyLocked();

// The clock jumped by these, one after the other (utils/clockCorrection.cpp).
// `moved` says whether an end changed. False when flash did not take it: the
// jumps stand, and the caller comes back with them.
bool moveLocked(const std::int64_t *jumpsMs, std::size_t count,
                bool madeInThisRun, bool &moved);

// Whether the wearer's timer goes on with the time from the note, because the
// clock its end was made on is gone. For the locked page.
bool missesClockLocked();

// Whether the box keeps the note up to date while it sleeps, too
// (services/sleep.cpp).
bool keepsTime();

// Writes the note now. False when flash or the settings did not take it.
bool noteTime();

// The note every ten minutes, from the activity log task. One that failed is
// tried again five seconds later.
void serviceTime();

}  // namespace localEnds

#endif  // LOCKBOX_LOCAL_ENDS_H
