#ifndef LOCKBOX_SETUP_JOIN_H
#define LOCKBOX_SETUP_JOIN_H

#include <stdint.h>

#include "WifiJoin.h"

// Joins the network that is saved on the phone's Wi-Fi setup page, by the
// rules of WifiJoin. The driver holds the new network in its RAM until the box
// is on it. Until then the flash keeps the box's own network, and the driver
// gets that one back when the login fails or the page is left, so a locked box
// stays on the network the dashboard reaches it on.
//
// Only the setup network's task calls these (services/wm.cpp), except where it
// says otherwise.
namespace setupJoin {

    // Why the station is not on its network (wifi_err_reason_t). The Wi-Fi
    // event task calls it.
    void noteStationLost(uint8_t reason);

    // Tries this network. Without a name it is the one the form shows, with a
    // new password. False when there is no name to look for, or no memory.
    bool save(const char *name, const char *password);

    // Answers the phone: Save, and its question how that went.
    void answerPhone();

    enum class Step : uint8_t {
        NOTHING,
        CHANGED,  // the setup page has something new to say
        JOINED,   // the box is on the new network, and it is stored
    };

    // One step, in every pass of the task. Never waits.
    Step service();

    // The setup page was left, or its network has closed. A login ends with it,
    // and the driver has the box's own network again when this returns. True
    // when the box was taken off that network and is on no other one.
    bool cancel();

    // The driver may hold another network than the box's own, in RAM. For any
    // task.
    bool running();

    // How the last try ended. None while the box still tries.
    WifiJoin::Outcome outcome();

}  // namespace setupJoin

#endif  // LOCKBOX_SETUP_JOIN_H
