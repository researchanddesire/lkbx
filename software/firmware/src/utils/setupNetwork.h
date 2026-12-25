#ifndef LOCKBOX_SETUP_NETWORK_H
#define LOCKBOX_SETUP_NETWORK_H

#include <stdint.h>

// The Wi-Fi setup pages show a QR code for the box's own setup network. That
// network cannot stay on for good: it is open to anyone near, and the box is
// off the broker for as long as it is on. So it closes after a while, and when
// Exit is pressed on the phone's setup page. The page stays on the box, and it
// used to keep the QR code of a network that was gone: a customer who came
// back to first setup after seven minutes lit the screen, scanned the code,
// and the phone could not join (rad-app#3639).
//
// - The time limit starts over with every touch of the box, as it does with
//   every page a phone asks for. The screen goes dark long before it is over,
//   so a page that a touch has lit has its network.
// - When the network has closed, the page says so instead of showing the code.
// - A touch opens the network again. Only a touch: a message from the
//   dashboard lights the screen too, and would otherwise take a box that
//   nobody uses off the broker each time.
//
// A touch is a button, the dial, the paddle or the cable: lastTouch in
// services/lastInteraction.h. This is the rule only; services/wm.cpp opens the
// network and draws the page. No Arduino dependencies, so it is unit-tested
// natively. See test/test_setup_network.

namespace setupNetwork {
    // How long the network stays on after the last touch of the box and the
    // last page a phone has asked for.
    constexpr uint32_t kUnattendedS = 400;
    // A press can also leave the page, and is dealt with in the same moment.
    // The network is opened again only when the page is still up this long
    // after the touch.
    constexpr uint32_t kSettleMs = 300;
}  // namespace setupNetwork

// An open setup network and the touches it has seen.
class OpenSetupNetwork {
  public:
    // `touchedMs`: when the box was last touched.
    explicit OpenSetupNetwork(uint32_t touchedMs) : touchedMs_(touchedMs) {}

    // The time limit for WiFiManager's next pass, in seconds. Without one, 0,
    // WiFiManager starts its clock over, so a touch gets one such pass.
    uint32_t timeLimitS(uint32_t touchedMs) {
        if (touchedMs == touchedMs_) return setupNetwork::kUnattendedS;
        touchedMs_ = touchedMs;
        return 0;
    }

    // The last touch it has seen. One that comes while the network is closing
    // is newer, and opens it again.
    uint32_t touchedMs() const { return touchedMs_; }

  private:
    uint32_t touchedMs_;
};

// A setup page whose network has closed.
class ClosedSetupPage {
  public:
    // `touchedMs`: the last touch the network had seen when it closed.
    void closed(uint32_t touchedMs) {
        closed_ = true;
        touchedMs_ = touchedMs;
    }

    // The page was left, or its network is being opened again.
    void done() { closed_ = false; }

    bool isClosed() const { return closed_; }

    // Whether the network should be opened again now.
    bool openAgain(uint32_t touchedMs, uint32_t nowMs) const {
        return closed_ && touchedMs != touchedMs_ &&
               static_cast<uint32_t>(nowMs - touchedMs) >=
                   setupNetwork::kSettleMs;
    }

  private:
    bool closed_ = false;
    uint32_t touchedMs_ = 0;
};

#endif  // LOCKBOX_SETUP_NETWORK_H
