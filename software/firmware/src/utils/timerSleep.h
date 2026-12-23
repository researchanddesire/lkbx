#ifndef LOCKBOX_TIMER_SLEEP_H
#define LOCKBOX_TIMER_SLEEP_H

#include <cstdint>

#include "chasterAsk.h"
#include "heldLock.h"

// Zero allows indefinite sleep only when no timer is active. One keeps an
// expired or nearly expired timer awake, including when its deadline is absent.
inline uint64_t timerSleepDelayMs(bool active, uint64_t deadline,
                                  uint64_t now, uint64_t wakeMargin) {
    if (!active) return 0;
    if (deadline <= now || deadline - now <= wakeMargin) return 1;
    return deadline - now - wakeMargin;
}

// How long before its deadline a sleeping box wakes itself. A visible countdown
// wakes early, so its last minutes run on screen. A hidden timer the wearer
// started on the box wakes at the deadline itself, where it releases itself: a
// box that lights up early says the end is near. A hidden timer the dashboard
// decides does not wake for its deadline at all (storedSleepDelayMs).
inline uint64_t timerWakeMarginMs(bool timerDisplayed, uint64_t wakeMargin) {
    return timerDisplayed ? wakeMargin : 0;
}

// How long before a break's deadline a sleeping box wakes itself, and stays
// up until the break has ended. A press on a box in deep sleep only restarts it:
// the break page and its End Break button come back after the box has joined
// Wi-Fi, signed in and read the dashboard, which can take minutes on a slow
// network, and on boxes whose Enter button calibrated onto GPIO46 (not an RTC
// pin) Enter cannot wake the box at all. A wearer who returns in the last
// minutes of a break must find the box already up on its break page. The
// break page always shows its countdown, so waking early gives nothing away.
constexpr uint64_t kBreakWakeMarginMs = 10ULL * 60ULL * 1000ULL;

// A box asleep on a break wakes at least once a day, whatever the break's
// length: the timer wake is armed in microseconds (enterSleep), which a
// corrupt or absurd breakMax must not overflow.
constexpr uint64_t kBreakSleepCapMs = 24ULL * 60ULL * 60ULL * 1000ULL;

// The wake delay for a break the box is on, in the terms of timerSleepDelayMs.
// Inside the margin the box stays up, and for one more margin after the
// deadline, which is when the break page ends the break, or reports it missed
// and waits for the wearer's answer to a dashboard request to end it. A break
// still standing after that (that request unanswered, or a break page whose
// task never started) no longer keeps the box up: it sleeps until a press, as
// before. So does a break with no recorded start, whose end is unknown.
inline uint64_t breakSleepDelayMs(bool onBreak, uint64_t breakStart,
                                  uint64_t breakMax, uint64_t now,
                                  uint64_t wakeMargin) {
    if (!onBreak || breakStart == 0) return 0;
    const uint64_t deadline = breakMax > UINT64_MAX - breakStart
                                  ? UINT64_MAX
                                  : breakStart + breakMax;
    if (deadline <= now) return now - deadline < wakeMargin ? 1 : 0;
    const uint64_t delay = timerSleepDelayMs(true, deadline, now, wakeMargin);
    return delay < kBreakSleepCapMs ? delay : kBreakSleepCapMs;
}

// The sooner of two wake delays. Zero means "no wake needed", one "stay
// awake", which is always the soonest.
inline uint64_t soonerSleepDelayMs(uint64_t a, uint64_t b) {
    if (a == 0) return b;
    if (b == 0) return a;
    return a < b ? a : b;
}

// What a sleeping box has stored about its deadlines (savedTimerSleep.h).
struct StoredSleepDeadlines {
    bool emergency = false;
    uint64_t emergencyEnd = 0;
    bool locked = false;
    bool lockTimer = false;
    uint64_t lockEnd = 0;
    bool timerDisplayed = true;
    // The dashboard decides when the session ends (asksBeforeUnlock).
    bool asksDashboard = false;
    // The break record (session/isActiveBreak) and the held-lock mark: a
    // record beside a held lock is left over and wakes nothing.
    bool activeBreak = false;
    bool lockHeld = false;
    uint64_t breakStart = 0;
    uint64_t breakMax = 0;
};

// How long a box may sleep before it must wake for one of its deadlines: the
// emergency lockout or the lock timer (as before), and the end of a break the
// box is on. Zero sleeps until a press, one keeps the box awake.
//
// A hidden timer the dashboard decides wakes nothing, before or after its
// deadline: nothing happens there until the wearer chooses Unlock, and a box
// that wakes, or stops sleeping, at the deadline says the time is up
// (endKeptFromWearer).
inline uint64_t storedSleepDelayMs(const StoredSleepDeadlines &s, uint64_t now,
                                   uint64_t timerWakeMargin) {
    // The emergency countdown is always shown.
    const bool timerActive =
        s.emergency ||
        (s.locked && s.lockTimer &&
         !endKeptFromWearer(s.timerDisplayed, s.asksDashboard));
    const uint64_t timerDelay = timerSleepDelayMs(
        timerActive, s.emergency ? s.emergencyEnd : s.lockEnd, now,
        timerWakeMarginMs(s.emergency || s.timerDisplayed, timerWakeMargin));
    const uint64_t breakDelay = breakSleepDelayMs(
        breakRecordStands(s.activeBreak, s.locked, s.lockHeld), s.breakStart,
        s.breakMax, now, kBreakWakeMarginMs);
    return soonerSleepDelayMs(timerDelay, breakDelay);
}

// How long a box sleeps in one go that holds a session of its owner, runs a
// local timer or is in the emergency lockout. A box that loses its clock goes
// on with the time left it last wrote down, and it cannot write in deep sleep.
// So it wakes this often for the note alone, with its screen dark, and sleeps
// on (services/sleep.cpp sleepOnAfterNote).
constexpr uint64_t kNoteWakeMs = 4ULL * 60ULL * 60ULL * 1000ULL;

struct SleepLeg {
    uint64_t wakeAfterMs = 0;  // zero sleeps until a press
    bool forNote = false;
};

// The next stretch of a sleep of `wakeDelayMs`, in the terms of
// storedSleepDelayMs.
inline SleepLeg nextSleepLeg(uint64_t wakeDelayMs, bool keepsTime) {
    if (!keepsTime || (wakeDelayMs != 0 && wakeDelayMs <= kNoteWakeMs))
        return {wakeDelayMs, false};
    return {kNoteWakeMs, true};
}

#endif
