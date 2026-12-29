// A box that is switched to Bluetooth only (services/bluetoothOnly.h).
// Included at the top of the table in LKBX.h on builds with the mode
// (LKBX_BLUETOOTH_ONLY): the first row whose guard holds is taken, so these
// go before the rows for every other box. Dispatched as is by
// test/test_bluetooth_only.

// The start leaves out all that needs Wi-Fi: the welcome page, the connection,
// the update check, the sign-in and the pairing with an account. The box goes
// by what it has stored.
"init.preflight"_s + done[isBluetoothOnly] = "init.preflight.datetimeSync"_s,
"init.preflight.datetimeSync"_s + done[isBluetoothOnly] = "init.preflight.syncLockState"_s,

// The page after an emergency unlock offers no Wi-Fi Setup.
"emergency.blocked"_s + buttonPress[isBluetoothOnly] / [] {},
