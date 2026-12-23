#ifndef LOCKBOX_TIME_LINE_H
#define LOCKBOX_TIME_LINE_H

#include <cstdint>

#include "constants/strings.h"

// What the countdown task (LKBX::runUnlockTimer) writes on the time line of
// the locked pages and of the E-LOCK-20 lockout page when no freeze holds the
// session (rad-app#3414).
//
// The clock counts as verified only after the dashboard's HTTPS date
// (isTimeSynced). Until then the time left cannot be trusted, so the line
// says what is missing instead of a time. It used to say "Connect Wi-Fi to
// see time remaining" whenever the clock was not verified, and that came
// after the hidden-timer choice and replaced it:
// - a session that hides its time said the time would show once Wi-Fi was
//   connected;
// - with Wi-Fi up and the dashboard not answered yet (unreachable, or a slow
//   first sync after a power cut) it asked for Wi-Fi while the status bar
//   showed Wi-Fi connected.
//
// Now a hidden timer always reads "Time Hidden", and a visible one asks for
// Wi-Fi only while Wi-Fi is down.
namespace timeLine {

enum class Shows : uint8_t {
    TIME,           // the countdown, or the elapsed time
    TIME_HIDDEN,    // Str::Screen::TIME_HIDDEN
    CONNECT_WIFI,   // Str::Screen::WIFI_FOR_TIME
    CLOCK_NOT_SET,  // Str::Screen::CLOCK_FOR_TIME
};

constexpr Shows choose(bool timeDisplayed, bool clockVerified, bool wifiUp) {
    if (!timeDisplayed) return Shows::TIME_HIDDEN;
    if (clockVerified) return Shows::TIME;
    return wifiUp ? Shows::CLOCK_NOT_SET : Shows::CONNECT_WIFI;
}

// A notice is drawn in the text face (FreeSans 9 pt) instead of the time's.
constexpr bool isNotice(Shows shows) {
    return shows == Shows::CONNECT_WIFI || shows == Shows::CLOCK_NOT_SET;
}

// The line's fixed text, or nullptr when it shows the time itself.
inline const char* fixedText(Shows shows) {
    switch (shows) {
        case Shows::TIME_HIDDEN:
            return Str::Screen::TIME_HIDDEN;
        case Shows::CONNECT_WIFI:
            return Str::Screen::WIFI_FOR_TIME;
        case Shows::CLOCK_NOT_SET:
            return Str::Screen::CLOCK_FOR_TIME;
        case Shows::TIME:
        default:
            return nullptr;
    }
}

// What stands under the time left once the box has lost its clock in the
// middle of an owner's session. The box goes on with the time it had written
// down then, which can be more than is really left. Once it is online it gets
// the time back, and with it the real end. A box with Bluetooth only never is
// (services/bluetoothOnly.h).
inline const char* clockLostText(bool wifiUp, bool wifiStaysOff = false) {
    if (wifiStaysOff) return Str::Screen::CLOCK_LOST;
    return wifiUp ? Str::Screen::CLOCK_LOST_WAIT
                  : Str::Screen::CLOCK_LOST_WIFI;
}

}  // namespace timeLine

#endif  // LOCKBOX_TIME_LINE_H
