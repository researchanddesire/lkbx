#ifndef LOCKBOX_CLOCK_CORRECTION_H
#define LOCKBOX_CLOCK_CORRECTION_H

#include <stdint.h>

struct ClockSnapshot {
    int64_t wallMs;
    int64_t monotonicMs;
};

static constexpr int64_t CLOCK_CORRECTION_THRESHOLD_MS = 5000;

int64_t currentWallClockMs();
int64_t currentMonotonicMs();
ClockSnapshot captureClockSnapshot();

// A clock that has never been set counts up from 1970; a set one is past this.
static constexpr uint64_t kSetClockFromMs = 946684800000ULL;  // 2000-01-01

// Returns false when the wall clock has not been set yet (year < 2000),
// which happens before the first NTP sync.
bool isWallClockSet();

// Whether the stored end of a local timer from before this start of the box
// moves when the clock is corrected. An end taken from a clock that had never
// been set counts from 1970 and moves with it. One taken from a set clock is
// a real date and stays: after a full power loss it is still in NVS while the
// clock starts at 1970 again, and the jump to the dashboard's time would put
// it decades ahead (rad-app#3575).
constexpr bool storedEndMovesWithClock(uint64_t storedEndMs) {
    return storedEndMs < kSetClockFromMs;
}

void beginNtpClockCorrectionWindow();
bool recordNtpClockCorrection(const char* source);

// Stores the deadline of a local timer that starts now. True only once the
// deadline is in NVS: the caller must not lock on false (a zero or oversized
// duration, or a write that did not take).
bool saveLocalLockTimerDuration(uint64_t durationMs);
bool processPendingLocalTimerClockCorrections();
uint32_t localTimerCorrectionVersion();

// An owner's session goes by the box's own clock too (services/ownerSession),
// so its end moves like that of a local timer. Whoever takes a new end from
// the clock marks the moment before it reads the clock, and adopts the mark
// once the end is stored, without giving preferencesMutex back in between.
struct ClockMark {
    int64_t monotonicMs = 0;
    uint32_t latestCorrection = 0;
};
ClockMark markClock();
void adoptClockMark(const ClockMark& mark);

void resetClockCorrectionForTest();

#endif  // LOCKBOX_CLOCK_CORRECTION_H
