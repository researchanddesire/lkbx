#pragma once

#include <RadBle.h>

#include "BleControlPolicy.h"
#include "utils/blePairingUi.h"

extern radble::Server radBleServer;

// Staging and production builds require passkey pairing; development builds
// stay open unless built with LKBX_BLE_REQUIRE_PAIRING (BleControlPolicy.h).
inline constexpr radble::Security kBleSecurity =
    lockbox::security::kBlePairingRequired ? radble::Security::Paired
                                           : radble::Security::Open;

// What the pairing pages show. The NimBLE host task writes it through the
// rad-ble pairing callbacks; the delay task reads it (LKBX::serviceBlePairing).
extern blePairing::Ui blePairingUi;

bool initRadBle(NimBLEServer* server);
bool startBle();
bool stopBle();
bool isBlePaused();

// Starts advertising again when it has ended without a client. Called from
// the delay task (utils/advertisingKeeper.h).
void serviceBleAdvertising();
