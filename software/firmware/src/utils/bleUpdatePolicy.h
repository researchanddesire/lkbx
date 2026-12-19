#ifndef LOCKBOX_BLE_UPDATE_POLICY_H
#define LOCKBOX_BLE_UPDATE_POLICY_H

#include <string.h>

// When the box accepts a firmware update over Bluetooth (the rad-ble direct
// OTA channel) and a restart asked for over Bluetooth. rad-ble asks before
// either through `otaSafetyHandler` (`prepareOta` in services/rad_ble.cpp),
// naming the component it is about to write ("application", "filesystem") or
// "restart".
//
// Staging and production builds leave the direct OTA channel out: only the
// development profiles define LKBX_BLE_DIRECT_OTA. Firmware reaches those
// builds over Wi-Fi from the dashboard, or over USB. A development build that
// has the channel still takes an update only on an open, idle box with no
// session: the home menu or its settings, nothing stored as locked, no locked
// or break session stored, and the paddle open.
//
// A restart keeps its old rule (not while the motor moves, not on a low
// battery): lock state, session and deadline are in NVS and a boot restores
// them.
//
// No Arduino dependencies, so it is unit-tested on the host
// (test_ble_update_policy).

namespace bleUpdate {

#if defined(LKBX_BLE_DIRECT_OTA) && !defined(VERSIONDEV)
#error "LKBX_BLE_DIRECT_OTA is for development builds (VERSIONDEV) only"
#endif

#if defined(LKBX_BLE_DIRECT_OTA)
constexpr bool kDirectOtaBuilt = true;
#else
constexpr bool kDirectOtaBuilt = false;
#endif

constexpr float kMinBatteryVolts = 3.5f;

struct BoxState {
    // The state machine's current state, e.g. "home.idle".
    const char* state = "";
    bool usbPowered = false;
    bool batteryKnown = false;
    float batteryVolts = 0.0f;
    // Read from NVS under the preferences mutex. storageRead is false when
    // the mutex could not be had; then nothing below is known.
    bool storageRead = false;
    bool storedLocked = false;  // lockbox/isLocked
    bool sessionHeld = false;   // session lock state locked, break or break_ending
    bool paddleLocked = false;  // the paddle sensors read locked
};

enum class Verdict {
    allowed,
    unavailable,   // this build has no direct OTA channel
    motorMoving,   // locking, unlocking or an emergency unlock is under way
    batteryLow,    // on battery and under kMinBatteryVolts
    notIdle,       // not on the home menu or its settings
    locked,        // locked, a session is held, or the paddle reads locked
    storageBusy,   // the stored lock state could not be read
};

inline bool startsWith(const char* text, const char* prefix) {
    return text != nullptr && strncmp(text, prefix, strlen(prefix)) == 0;
}

inline bool same(const char* text, const char* expected) {
    return text != nullptr && strcmp(text, expected) == 0;
}

inline bool isRestart(const char* component) {
    return same(component, "restart");
}

inline bool motorMoving(const char* state) {
    return startsWith(state, "locking") || startsWith(state, "unlocking") ||
           startsWith(state, "emergency.unlock");
}

inline bool batteryLow(const BoxState& box) {
    return !box.usbPowered && box.batteryKnown &&
           box.batteryVolts < kMinBatteryVolts;
}

// The session lock states that keep the box shut (Str::Protocol).
inline bool sessionKeepsBoxShut(const char* lockState) {
    return same(lockState, "locked") || same(lockState, "break") ||
           same(lockState, "break_ending");
}

inline Verdict restartVerdict(const BoxState& box) {
    if (motorMoving(box.state)) return Verdict::motorMoving;
    if (batteryLow(box)) return Verdict::batteryLow;
    return Verdict::allowed;
}

inline Verdict directOtaVerdict(const BoxState& box,
                                bool built = kDirectOtaBuilt) {
    if (!built) return Verdict::unavailable;
    if (motorMoving(box.state)) return Verdict::motorMoving;
    if (!same(box.state, "home.idle") && !same(box.state, "home.settings"))
        return Verdict::notIdle;
    if (!box.storageRead) return Verdict::storageBusy;
    if (box.storedLocked || box.sessionHeld || box.paddleLocked)
        return Verdict::locked;
    if (batteryLow(box)) return Verdict::batteryLow;
    return Verdict::allowed;
}

// Anything that is not a restart is treated as a firmware write, including a
// component this firmware does not know.
inline Verdict verdict(const char* component, const BoxState& box,
                       bool built = kDirectOtaBuilt) {
    return isRestart(component) ? restartVerdict(box)
                                : directOtaVerdict(box, built);
}

// rad-ble result codes and the message shown to the client.
inline const char* code(Verdict verdict) {
    switch (verdict) {
        case Verdict::allowed: return "";
        case Verdict::unavailable: return "ota_unavailable";
        case Verdict::motorMoving: return "invalid_state";
        case Verdict::batteryLow: return "preflight_failed";
        case Verdict::notIdle: return "invalid_state";
        case Verdict::locked: return "invalid_state";
        case Verdict::storageBusy: return "busy";
    }
    return "invalid_state";
}

inline const char* message(Verdict verdict) {
    switch (verdict) {
        case Verdict::allowed: return "";
        case Verdict::unavailable:
            return "Bluetooth firmware updates are not available on this build";
        case Verdict::motorMoving:
            return "Wait for lockbox motion to stop";
        case Verdict::batteryLow: return "Battery is too low";
        case Verdict::notIdle:
            return "Open the home menu before a Bluetooth firmware update";
        case Verdict::locked:
            return "The box must be unlocked with no session for a Bluetooth "
                   "firmware update";
        case Verdict::storageBusy:
            return "Could not read the lock state; try again";
    }
    return "Refused";
}

}  // namespace bleUpdate

#endif  // LOCKBOX_BLE_UPDATE_POLICY_H
