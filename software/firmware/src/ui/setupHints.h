#ifndef LOCKBOX_SETUP_HINTS_H
#define LOCKBOX_SETUP_HINTS_H

#include "constants/strings.h"
#include "structs/Action.h"

// The button hints of the first-setup error pages and of first setup's Wi-Fi
// Setup page (the init.preflight.* states in state/LKBX.h). Each hint names
// what its button does on that page (rad-app#3408). Every error page used to
// show "< Retry" and "Skip >", but nothing skipped: Enter opened Wi-Fi Setup
// or tried the sign-in again. E-LOCK-999 had Continue on the left and Back on
// the right while Enter continued, and first setup's Wi-Fi Setup showed a Back
// hint that no transition answers.
//
// What the buttons do, from the transition table:
// - E-LOCK-10 (network, Wi-Fi login, no IP) and E-LOCK-12 (server): Enter
//   opens Wi-Fi Setup (init.preflight.wifiSetup); Back runs the Wi-Fi step
//   again (init.preflight.wifiCheck).
// - E-LOCK-11, E-LOCK-13 and E-LOCK-14 (sign-in): Enter tries the sign-in
//   again (init.preflight.mqttConnecting); Back starts over at the Wi-Fi step
//   (init.preflight.wifiCheck).
// - E-LOCK-999: Enter continues to the sign-in (init.preflight.mqttConnecting);
//   Back returns to the Wi-Fi step.
// - Wi-Fi Setup during first setup: Enter continues (init.preflight.updateCheck)
//   and a Wi-Fi connection carries on by itself; Back has no transition, so no
//   Back hint is drawn. The other Wi-Fi Setup pages keep their Back.
namespace setupHints {

enum class Page {
    WIFI_ERROR,         // E-LOCK-10 network / Wi-Fi login / no IP, E-LOCK-12
    SIGN_IN_ERROR,      // E-LOCK-11, E-LOCK-13, E-LOCK-14
    DEVICE_KEY_FAILED,  // E-LOCK-999
    WIFI_SETUP,         // first setup's Wi-Fi Setup
};

struct Hints {
    Action right;  // Enter
    Action left;   // Back
};

inline Hints forPage(Page page) {
    switch (page) {
        case Page::WIFI_ERROR:
            return {Action{Str::Action::WIFI}, Action{Str::Action::RETRY}};
        case Page::SIGN_IN_ERROR:
            return {Action{Str::Action::RETRY},
                    Action{Str::Action::START_OVER}};
        case Page::DEVICE_KEY_FAILED:
            return {Action{Str::Action::CONTINUE}, Action{Str::Action::BACK}};
        case Page::WIFI_SETUP:
        default:
            return {Action{Str::Action::CONTINUE},
                    Action{Str::Action::BACK, false, false}};
    }
}

}  // namespace setupHints

#endif  // LOCKBOX_SETUP_HINTS_H
