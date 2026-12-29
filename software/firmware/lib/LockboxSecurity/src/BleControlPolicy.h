#pragma once

#include <string_view>

namespace lockbox::security {

// Whether a Bluetooth client may change the box: lock or unlock it, start,
// apply or clear a session, start or end a break, press its buttons, turn its
// dial, move it between pages, write its settings or ask it to update.
//
// Staging and production builds take none of these requests: their RAD BLE
// service answers reads only, and the legacy characteristic takes nothing but
// Wi-Fi setup on the welcome page (LegacyBleInput.h). Development builds keep
// the control surface for bench work. Open it on other builds only together
// with client authentication.
#if defined(VERSIONDEV)
inline constexpr bool kBleControlEnabled = true;
#else
inline constexpr bool kBleControlEnabled = false;
#endif

// Whether Bluetooth clients must pair with the box (rad-ble
// Security::Paired). A phone or computer pairs by typing the six-digit code
// the box shows on its Bluetooth Pairing page (Settings), or on the welcome
// page during first setup; until then it can read only the protocol info and
// the device name. Staging and production builds require it. Development
// builds stay open for bench tools that cannot type a code, unless they are
// built with LKBX_BLE_REQUIRE_PAIRING to try the pairing pages.
#if !defined(VERSIONDEV) || defined(LKBX_BLE_REQUIRE_PAIRING)
#define LKBX_BLE_PAIRING 1
#else
#define LKBX_BLE_PAIRING 0
#endif
inline constexpr bool kBlePairingRequired = LKBX_BLE_PAIRING != 0;

// Whether an app can become the owner of the box and control it with signed
// commands (OwnerKey.h, OwnerCommands.h and OwnerClaim.h, services/owner.h).
// Staging and production builds leave it out for now: they list none of its
// paths and answer that they do not know them. Development builds have it, and
// so does a build made with LKBX_OWNER_CONTROL to measure it on the bench.
#if defined(VERSIONDEV) || defined(LKBX_OWNER_CONTROL)
#define LKBX_OWNER 1
#else
#define LKBX_OWNER 0
#endif
inline constexpr bool kOwnerControlEnabled = LKBX_OWNER != 0;

// Whether a box with an owner can be switched to Bluetooth only, so that its
// owner's app reaches it at any time: Wi-Fi stays off, and on battery the box
// rests in light sleep and keeps advertising, where it would go into deep
// sleep otherwise (services/bluetoothOnly.h, services/doze.h).
//
// No staging or production profile has it, and no ordinary development
// profile either: it also needs the SDK settings in
// sdkconfig.bluetooth-only.defaults, which every build without it must not
// have. The profile development-r8-bluetooth-only brings both.
#if defined(LKBX_BLUETOOTH_ONLY_MODE)
#if !LKBX_OWNER
#error "LKBX_BLUETOOTH_ONLY_MODE needs owner control (LKBX_OWNER_CONTROL)"
#endif
#define LKBX_BLUETOOTH_ONLY 1
#else
#define LKBX_BLUETOOTH_ONLY 0
#endif
inline constexpr bool kBluetoothOnlyEnabled = LKBX_BLUETOOTH_ONLY != 0;

// RAD BLE operations that reach the product's command handler and change
// nothing on the box.
constexpr bool bleOperationOnlyReads(std::string_view operation) {
    return operation == "sensor.read" || operation == "setting.read";
}

// Whether the product's command handler may act on a RAD BLE operation.
// Everything that is not a read is refused unless this build takes Bluetooth
// control.
constexpr bool bleOperationAllowed(std::string_view operation,
                                   bool controlEnabled = kBleControlEnabled) {
    return controlEnabled || bleOperationOnlyReads(operation);
}

}  // namespace lockbox::security
