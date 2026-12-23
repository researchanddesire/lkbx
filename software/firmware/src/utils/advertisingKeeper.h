#ifndef LOCKBOX_ADVERTISING_KEEPER_H
#define LOCKBOX_ADVERTISING_KEEPER_H

#include <stdint.h>

// A box that does not advertise cannot be found over Bluetooth. Advertising
// ends when a client connects, and the disconnect starts it again
// (services/nimble.h). But since NimBLE-Arduino 2.3 NimBLE tells nobody about
// a connection that breaks while it is still being set up: neither a connect
// nor a disconnect comes (ble_gap_conn_broken), nothing started advertising
// again, and the box could not be found until it was restarted. A phone at
// the edge of its range does that, and so does one that connects again right
// after Forget Bluetooth (2026-12-22 rig runs on R2 and R8, rad-app#3618).
//
// So a box that has not advertised for two seconds without a client starts
// again, and again every two seconds while that did not help. The wait covers
// a connection that is being set up.
//
// This is the bookkeeping only; the caller starts advertising
// (serviceBleAdvertising in services/rad_ble.cpp). No Arduino dependencies,
// so it is unit-tested natively. See test/test_advertising_keeper.

namespace advertisingKeeper {
    constexpr uint32_t kOffBeforeStartMs = 2000;
}  // namespace advertisingKeeper

class AdvertisingKeeper {
  public:
    // Called often. `wanted`: the box should be advertising now, because no
    // client is connected and Bluetooth is not paused for an update. True
    // when the caller should start advertising.
    bool due(bool wanted, bool advertising, uint32_t nowMs) {
        if (!wanted || advertising) {
            off_ = false;
            return false;
        }
        if (!off_) {
            off_ = true;
            sinceMs_ = nowMs;
            return false;
        }
        if (static_cast<uint32_t>(nowMs - sinceMs_) <
            advertisingKeeper::kOffBeforeStartMs) {
            return false;
        }
        // The next attempt waits as long again.
        sinceMs_ = nowMs;
        return true;
    }

  private:
    bool off_ = false;
    // When advertising was first seen off, or last started.
    uint32_t sinceMs_ = 0;
};

#endif  // LOCKBOX_ADVERTISING_KEEPER_H
