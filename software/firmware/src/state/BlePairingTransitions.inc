// Bluetooth pairing (LKBX.blePairing.cpp). Included in the table in LKBX.h
// and dispatched as is by test/test_ble_pairing_ui.
//
// Settings > Bluetooth Pairing opens a two-minute window for one phone or
// computer to pair, and only for a press of the box's own buttons. Leaving
// the page closes it. Retry opens a new window once one has closed without a
// pairing; any other press leaves.
"blePairing"_s + on_entry<_> / openBlePairingPage,
"blePairing"_s + sml::on_exit<_> / closeBlePairing,
"blePairing"_s + event<BlePairingChanged> / drawBlePairing,
"blePairing"_s + buttonPress [blePairingCanRetry] = "blePairing"_s,
"blePairing"_s + buttonPress = "home.settings"_s,
"blePairing"_s + backPress = "home.settings"_s,

// Forget Bluetooth asks first, then removes every pairing.
"bleForget"_s + on_entry<_> / drawBleForgetConfirm,
"bleForget"_s + buttonPress / forgetBlePairings = "bleForget.done"_s,
"bleForget"_s + backPress = "home.settings"_s,
"bleForget.done"_s + on_entry<_> / drawBleForgotten,
"bleForget.done"_s + buttonPress = "home.settings"_s,
"bleForget.done"_s + backPress = "home.settings"_s,

// First setup has no menu to open a window from: the welcome page keeps one
// open (its entry opens the first) until a phone or computer has paired, and
// shows the code over the page. Leaving the page closes it.
"init.preflight.welcome"_s + sml::on_exit<_> / closeBlePairing,
"init.preflight.welcome"_s + event<BlePairingChanged> / drawWelcomeBlePairing,
"init.preflight.welcome"_s + event<BlePairingReopen> / openWelcomeBlePairing,
