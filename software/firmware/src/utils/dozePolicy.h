#ifndef LOCKBOX_DOZE_POLICY_H
#define LOCKBOX_DOZE_POLICY_H

#include <stdint.h>

// When a box that is switched to Bluetooth only dozes, and how its tasks wait
// meanwhile (services/doze.h). Decisions only, without Arduino, so they are
// unit-tested natively. See test/test_doze_policy.
namespace dozePolicy {

// --- When ---

struct Box {
    // The screen has gone dark (IdleState::PSEUDO_SLEEP).
    bool dark = false;
    bool usbPowered = false;
    bool buttonHeld = false;
    bool motorRuns = false;
    // Something else asked for a look since the last one (doze::wake).
    bool stirred = false;
};

// Whether the box has to stay awake at this moment. With USB power it always
// does: the cable gives it all it needs, and sleep would end its serial port.
constexpr bool busy(const Box& box) {
    return !box.dark || box.usbPowered || box.buttonHeld || box.motorRuns ||
           box.stirred;
}

// It dozes once it has not been busy for this long. A press that ends the
// doze is followed at the usual pace until it is let go and counts.
constexpr uint32_t kAwakeForMs = 3000;

constexpr bool dozes(uint32_t busyAtMs, uint32_t nowMs) {
    return nowMs - busyAtMs >= kAwakeForMs;
}

// --- How the tasks wait ---

// Every task that looks at something many times a second looks once a second
// while the box dozes, and all of them in the same moment, the whole second of
// the box's uptime: the chip then wakes once for all.
constexpr uint32_t kPassMs = 1000;

// A task that was a moment early, or took long, skips to the pass after next.
constexpr uint32_t kShortestWaitMs = 200;

constexpr uint32_t waitMs(uint32_t uptimeMs) {
    const uint32_t left = kPassMs - uptimeMs % kPassMs;
    return left < kShortestWaitMs ? left + kPassMs : left;
}

// --- An app that stays connected ---

// A connected app calls many times a second, and the box listens to every call.
// For a doze it asks to listen to every sixteenth only, so about once a second,
// as often as it looks around. A message of the app waits for that long then.
// Awake, it listens to every call again. The app's phone or computer decides,
// so these are values that phones accept: the time between two calls in
// 1.25 ms, and how long silence may last until the connection counts as lost in
// 10 ms.
struct Connection {
    uint16_t shortestInterval;
    uint16_t longestInterval;
    uint16_t missedCalls;
    uint16_t timeout;
};

constexpr Connection kDozingConnection{36, 48, 15, 600};
constexpr Connection kAwakeConnection{24, 48, 0, 600};

// --- A box that hangs ---

// The idle task looks around with the others, and only it can end a doze. A box
// in which it has not done so for this long hangs, and nobody would reach it
// any more, by Bluetooth or by a button. Any other task that still looks around
// restarts the box then, like any other restart: its clock goes on, and so the
// lock keeps its end.
constexpr uint32_t kHangsAfterMs = 30000;

constexpr bool hangs(uint32_t lookedAtMs, uint32_t nowMs) {
    return nowMs - lookedAtMs >= kHangsAfterMs;
}

// The chip's RTC watchdog is there for a box without such a task. It counts
// while the chip sleeps. Its first try keeps the clock too, but cannot reach a
// chip that is asleep. The second one does, and loses the clock.
constexpr uint32_t kWatchdogAfterMs = 40000;
constexpr uint32_t kWatchdogAgainAfterMs = 2000;

// The same watchdog sees to it that a restart takes no longer than this.
constexpr uint32_t kRestartsWithinMs = 1000;

// --- The battery ---

// Light sleep takes far more than deep sleep. Once the battery is low the box
// goes into deep sleep as it always did, and only a press brings it back: a
// battery that ran empty would also stop the clock the lock goes by.
constexpr float kLowBatteryVolts = 3.5f;

// Under this it is no battery but a sensor that did not answer.
constexpr float kNoBatteryVolts = 1.0f;

constexpr uint32_t kBatteryEveryMs = 60000;

constexpr bool batteryLow(float volts) {
    return volts >= kNoBatteryVolts && volts < kLowBatteryVolts;
}

// --- Advertising ---

// Between two advertisements, in units of 0.625 ms. 1022.5 ms is the interval
// of the ones that phones look out for that is nearest to a second.
constexpr uint16_t kAdvertisingUnits = 1636;

}  // namespace dozePolicy

#endif  // LOCKBOX_DOZE_POLICY_H
