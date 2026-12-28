#ifndef LOCKBOX_EMERGENCY_LOCKOUT_H
#define LOCKBOX_EMERGENCY_LOCKOUT_H

#include <stdint.h>

#include "lostClock.h"

// Whether the emergency lockout is still running: its flag is set and its
// stored end is still ahead on the box's clock (the clock the countdown task
// uses). An end that has not followed the clock yet is not over either. An end
// of 0 is not a running lockout, so a flag without an end behaves as it always
// did. No Arduino dependencies, so it is unit-tested on the host
// (test_emergency_machine).
inline bool emergencyLockoutRunning(bool lockout, uint64_t endMs,
                                    uint64_t nowMs) {
    return lockout && endMs != 0 && !lostClock::timeIsUp(endMs, nowMs);
}

#endif  // LOCKBOX_EMERGENCY_LOCKOUT_H
