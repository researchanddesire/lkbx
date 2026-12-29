#ifndef LOCKBOX_BLE_SESSION_POLICY_H
#define LOCKBOX_BLE_SESSION_POLICY_H

#include <stdint.h>
#include <string.h>

#include "bleUpdatePolicy.h"

// What a Bluetooth client may learn about the session, and when it may change
// the box's Wi-Fi network. Staging and production builds take requests only
// from a paired phone or computer (BleControlPolicy.h), but the wearer can
// pair one too, so both rules hold for every client on every build.
//
// 1. While a session hides its timer (session/isTimeDisp false), no Bluetooth
//    read reports its end or the time left: `session.lockEnd`, the `lockEnd`
//    of `session.definition` and of the Motion surface read 0, and the
//    Essential surface's `lockTimeRemainingMs` is null. This is the rule the
//    screen follows ("While a session hides its timer" in AGENTS.md).
//    `timeDisplay` still says the timer is hidden.
// 2. The saved Wi-Fi network is not replaced or erased over Bluetooth
//    (rad-ble's own `wifi.configure`, `wifi.connect` and `wifi.forget`, which
//    never reach the Lockbox's command handler) while the box is locked or
//    holds a locked or break session: a box taken off its network cannot be
//    reached by the dashboard, and a Chaster session never opens offline.
//    rad-ble asks `authorizeRequest` (services/rad_ble.cpp) before running
//    them. First setup and an open box with no session are unchanged, and
//    `wifi.scan` and `wifi.status` stay available.
// 3. A box that is switched to Bluetooth only (services/bluetoothOnly.h) has
//    its Wi-Fi off, and no Bluetooth client turns it on: a scan would, and so
//    would a network. `wifi.status` stays available.
// 4. Nor while the box joins the network saved on its setup page
//    (services/setupJoin.h): until that has ended the driver keeps what it is
//    given in RAM only, and puts the box's own network back over it.
//
// No Arduino dependencies, so it is unit-tested on the host
// (test_ble_session_policy).

namespace bleSession {

// The end of the lock as a Bluetooth read reports it: 0 while the timer is
// hidden.
constexpr uint64_t visibleLockEnd(uint64_t lockEnd, bool timeDisplayed) {
    return timeDisplayed ? lockEnd : 0;
}

// Whether a Bluetooth read may report the time left.
constexpr bool remainingTimeVisible(bool timeDisplayed) {
    return timeDisplayed;
}

// rad-ble operations that replace or erase the saved Wi-Fi network.
inline bool changesWifiNetwork(const char* operation) {
    return operation != nullptr &&
           (strcmp(operation, "wifi.configure") == 0 ||
            strcmp(operation, "wifi.connect") == 0 ||
            strcmp(operation, "wifi.forget") == 0);
}

// rad-ble operations that turn Wi-Fi on.
inline bool needsWifi(const char* operation) {
    return changesWifiNetwork(operation) ||
           (operation != nullptr && strcmp(operation, "wifi.scan") == 0);
}

enum class Verdict {
    allowed,
    sessionHeld,  // the box is locked or holds a locked or break session
    storageBusy,  // the stored lock state could not be read
    wifiOff,      // the box is switched to Bluetooth only
    joining,      // the box is joining the network saved on its setup page
};

// `box` needs storageRead, storedLocked and sessionHeld (readStoredLock in
// services/rad_ble.cpp); the rest is not used. `joining`: setupJoin::running().
inline Verdict wifiChangeVerdict(const char* operation,
                                 const bleUpdate::BoxState& box,
                                 bool joining) {
    if (!changesWifiNetwork(operation)) return Verdict::allowed;
    if (!box.storageRead) return Verdict::storageBusy;
    if (box.storedLocked || box.sessionHeld) return Verdict::sessionHeld;
    if (joining) return Verdict::joining;
    return Verdict::allowed;
}

// rad-ble result codes and the message shown to the client.
inline const char* code(Verdict verdict) {
    switch (verdict) {
        case Verdict::allowed: return "";
        case Verdict::sessionHeld: return "invalid_state";
        case Verdict::storageBusy:
        case Verdict::joining: return "busy";
        case Verdict::wifiOff: return "invalid_state";
    }
    return "invalid_state";
}

inline const char* message(Verdict verdict) {
    switch (verdict) {
        case Verdict::allowed: return "";
        case Verdict::sessionHeld:
            return "Wi-Fi can be changed over Bluetooth only while the box is "
                   "unlocked with no session";
        case Verdict::storageBusy:
            return "Could not read the lock state; try again";
        case Verdict::wifiOff:
            return "Wi-Fi is off: this box is switched to Bluetooth only";
        case Verdict::joining:
            return "The box is joining the network saved on its setup page; "
                   "try again in a minute";
    }
    return "Refused";
}

}  // namespace bleSession

#endif  // LOCKBOX_BLE_SESSION_POLICY_H
