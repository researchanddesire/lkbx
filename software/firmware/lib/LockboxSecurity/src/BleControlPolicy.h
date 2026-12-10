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
