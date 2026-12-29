#ifndef LOCKBOX_BREAK_TIMING_H
#define LOCKBOX_BREAK_TIMING_H

#include <cstdint>

// Pure break-timing helpers, factored out of startBreakTimerTask so the logic
// can be unit-tested natively (no hardware). See test/test_break.

// Wait one regularity period from lock start before the first break, then
// from the end of the most recent break. `breakFrom` stands in for a break from
// before the box lost its clock: the wait is over then
// (utils/ownerSession.h). Clamp elapsed cooldowns for display.
inline uint64_t breakCooldownRemaining(uint64_t breakLast, uint64_t lockStart,
                                       uint64_t breakReg, uint64_t now,
                                       uint64_t breakFrom = 0) {
    const uint64_t availableAt = breakLast > 0   ? breakLast + breakReg
                                 : breakFrom > 0 ? breakFrom
                                                 : lockStart + breakReg;
    return now < availableAt ? availableAt - now : 0;
}

// Decide whether to resume a previously-started break (vs. start a fresh one)
// after a wake-from-sleep. A break is resumable whenever it was active and we
// have a persisted start time -- EVEN IF the break window has already elapsed,
// in which case the countdown is negative and the UI shows the "you are over
// your break" screen.
//
// NOTE: intentionally does NOT check expiry. A stale `now < breakStart +
// breakMax` clause here was the cause of the "break restarts at full time on
// wake" bug; it mirrors the same clause removed from isOnActiveBreak in 3649fb9.
inline bool shouldResumeBreak(bool wasActiveBreak, uint64_t savedBreakStart) {
    return wasActiveBreak && savedBreakStart > 0;
}

// The least a break has left when it is counted from a start in the past.
constexpr uint64_t kShortestBreakLeftMs = 60000;

// When a break that opens the box now began. Chaster counts a hygiene opening
// from the moment it opened there, and the dashboard reports that moment with
// the break (`reportedStart`). A box that was asleep or offline opens minutes
// later. Counted from its own opening, its page promised time that Chaster
// does not give, and a wearer who came back with minutes left was late there.
//
// The box still counts from its own opening when there is no such date (a
// break the wearer starts on the box, or one no box has opened for yet) and
// when the date cannot be this break's: ahead of the box's clock, or no later
// than its last moment on a break. The same goes for a start so long ago that
// next to nothing is left: the return is late on Chaster whatever the wearer
// does, and the paddle must not close on them seconds after it has opened.
inline uint64_t breakOpenedAt(uint64_t reportedStart, uint64_t breakLast,
                              uint64_t breakMax, uint64_t now) {
    if (reportedStart == 0 || reportedStart >= now) return now;
    if (reportedStart <= breakLast) return now;
    if (now - reportedStart + kShortestBreakLeftMs > breakMax) return now;
    return reportedStart;
}

// Milliseconds remaining in the break window. Negative means the user is over
// their break (drives the red "YOU ARE LATE" screen).
inline int64_t breakTimeRemaining(uint64_t breakStart, uint64_t breakMax,
                                  uint64_t now) {
    return static_cast<int64_t>(breakStart + breakMax) -
           static_cast<int64_t>(now);
}

// What one tick of the break page does once the break's time is up. The
// missed break is reported once. The break then ends, which locks the box
// again, unless the dashboard has asked the wearer to end it: that request
// waits for the wearer's answer. A break that is already over when its page
// starts (a box that restarted, or woke, after the deadline) is reported and
// ended the same way on its first tick.
struct BreakExpiry {
    bool reportMissed = false;
    bool endBreak = false;
};

inline BreakExpiry breakExpiryStep(int64_t timeRemaining, bool missedReported,
                                   bool endRequested) {
    BreakExpiry step;
    if (timeRemaining > 0) return step;
    step.reportMissed = !missedReported;
    step.endBreak = !endRequested;
    return step;
}

// Whether the entire lock window has ended (now is strictly past lockEnd). Used
// as a defense-in-depth guard so the device won't (re)start or keep a break for
// a session whose lock has already finished -- even if the server still reports
// "break". A lockEnd of 0 means "unknown" and is never treated as over. Callers
// MUST gate on a trusted clock (isTimeSynced) before acting on this.
inline bool isLockWindowOver(uint64_t lockEnd, uint64_t now) {
    return lockEnd > 0 && now > lockEnd;
}

// Floor for the post-break cooldown (ms): how long after a break ends the device
// ignores a SERVER-pushed break. Larger than the server-propagation window so the
// stale-"break" echo of a just-ended break is caught even when breakReg is
// small/zero; small enough not to interfere with genuinely new breaks.
constexpr uint64_t kServerBreakCooldownFloorMs = 60000;

// True if a server-pushed break should be ignored because the device finished a
// break too recently (the stale echo of the one you just ended). breakLast == 0
// (no break recorded) never suppresses.
inline bool isWithinBreakCooldown(uint64_t breakLast, uint64_t cooldownMs,
                                  uint64_t now) {
    return breakLast > 0 && now < breakLast + cooldownMs;
}

// A server-pushed break is the stale echo of the break the device just ended
// only inside the fixed floor. The wearer's break interval (breakReg) must not
// widen that window: a keyholder may open the lock inside the interval, and
// timing is the only thing that tells a keyholder opening from an echo.
inline bool isServerBreakEcho(uint64_t breakLast, uint64_t now) {
    return isWithinBreakCooldown(breakLast, kServerBreakCooldownFloorMs, now);
}

// How much of that floor is left, in ms; 0 when it is over.
inline uint64_t serverBreakEchoLeft(uint64_t breakLast, uint64_t now) {
    return isServerBreakEcho(breakLast, now)
               ? breakLast + kServerBreakCooldownFloorMs - now
               : 0;
}

// The dashboard dates the break it reports: `breakStart` is when that break
// began (the box's own start once the box has reported it, Chaster's opening
// time for a break Chaster started) and 0 for a break no box has opened for
// yet. The box stamps breakLast for as long as it is on a break. So a reported
// break that began no later than the box's last moment on a break is one the
// box has already taken and closed, however long ago: the dashboard has not
// yet heard, or could not record, that it ended. Opening for it again would
// open a locked box on every restart and reconnect until the dashboard caught
// up. Only for a box that is not on a break now; an unknown start (0) says
// nothing and leaves the decision to the echo floor above.
inline bool isServerBreakAlreadyTaken(uint64_t serverBreakStart,
                                      uint64_t breakLast) {
    return serverBreakStart > 0 && breakLast > 0 &&
           serverBreakStart <= breakLast;
}

// Whether a break the dashboard reports must not open a box that is locked:
// it is the echo of the break just ended, or one already taken.
inline bool isStaleServerBreak(uint64_t serverBreakStart, uint64_t breakLast,
                               uint64_t now) {
    return isServerBreakEcho(breakLast, now) ||
           isServerBreakAlreadyTaken(serverBreakStart, breakLast);
}

// Chaster dates its openings on its own clock, a second or two away from the
// box's, and can write down a break taken on the box a moment after the box
// has closed again. The openings by somebody else that came within a minute of
// a break came six seconds after it or later (90 days of production).
constexpr uint64_t kBreakDateMarginMs = 3000;

// Whether a break the box lets go by inside the echo floor may be a new one,
// so that it is worth a second look once the floor is over
// (utils/secondLook.h). One without a date may be.
inline bool mayBeANewBreak(uint64_t serverBreakStart, uint64_t breakLast) {
    return serverBreakStart == 0 ||
           serverBreakStart > breakLast + kBreakDateMarginMs;
}

// Outcome of the wearer pressing the break button.
enum class BreakPreflight : uint8_t {
    ALLOWED,
    NOT_ENABLED,
    KEYHOLDER_ONLY,
    TOO_SOON,
};

// Whether breaks are allowed when the stored session has no `isBreak` flag
// (a session stored by older firmware, or a partial write). The dashboard sends
// the flag with every session, so a missing flag grants nothing: the wearer
// gets only the breaks the keyholder allowed. The lock menu reads the flag the
// same way.
inline constexpr bool kBreakAllowedWhenUnset = false;

// Whether a wearer-initiated break may start. Keyholder-only is checked before
// the interval so the wearer never sees a countdown to a break they cannot
// take. Server-pushed breaks never go through this check.
inline BreakPreflight evaluateBreakPreflight(bool isBreak, bool keyholderOnly,
                                             uint64_t breakLast,
                                             uint64_t lockStart,
                                             uint64_t breakReg, uint64_t now,
                                             uint64_t breakFrom = 0) {
    if (!isBreak) return BreakPreflight::NOT_ENABLED;
    if (keyholderOnly) return BreakPreflight::KEYHOLDER_ONLY;
    if (breakCooldownRemaining(breakLast, lockStart, breakReg, now,
                               breakFrom) > 0) {
        return BreakPreflight::TOO_SOON;
    }
    return BreakPreflight::ALLOWED;
}

#endif  // LOCKBOX_BREAK_TIMING_H
