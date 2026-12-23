#ifndef LOCKBOX_BLUETOOTH_ONLY_H
#define LOCKBOX_BLUETOOTH_ONLY_H

#include <stdint.h>

#include "BleControlPolicy.h"

// Settings > Bluetooth Only, for a box with an owner (services/owner.h). The
// owner's app reaches such a box at any time, also when nobody has pressed a
// button for days: it never goes into deep sleep while its battery is good
// (services/doze.h). In return Wi-Fi stays off, so the dashboard does not
// reach it, and no update either.
//
// The choice is made on the box and holds from the next start: the page
// restarts the box. It is stored with the owner, and goes with the owner.
namespace bluetoothOnly {

#if LKBX_BLUETOOTH_ONLY

// Once in setup(), when the owner is known and before Wi-Fi starts. With
// Bluetooth only, nothing ever sets the clock of a box that has lost all its
// power, so the wearer's own timer and the day after an emergency unlock go on
// here with what was left of them (utils/lostClock.h).
void load();

// Whether this run of the box is one with Bluetooth only. Any task.
bool on();

// For the next start. False when flash did not take it.
bool store(bool wanted);

// The next start will be another one than this: the choice has changed, or
// its owner has gone. Any task.
bool restartDue();

// The wearer has started a timer of their own. Call with preferencesMutex
// held, once its end is stored.
void noteTimerLocked(uint64_t endMs, uint64_t durationMs);

// Writes down every ten minutes what is left. Called all the time by the
// activity log task.
void serviceTimes();

#else

inline void load() {}
constexpr bool on() { return false; }
constexpr bool store(bool) { return false; }
constexpr bool restartDue() { return false; }
inline void noteTimerLocked(uint64_t, uint64_t) {}
inline void serviceTimes() {}

#endif  // LKBX_BLUETOOTH_ONLY

}  // namespace bluetoothOnly

#endif  // LOCKBOX_BLUETOOTH_ONLY_H
