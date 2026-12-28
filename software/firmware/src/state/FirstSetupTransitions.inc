// Production Boost.SML rows, included inside make_transition_table in LKBX.h
// and in the native fixture. See test/test_first_setup.
//
// The way of a start from the logo to the session read. Two kinds of page on
// it wait for a press: the welcome page and the error pages, which are for a
// first setup only (hasFinishedOnboarding, utils/firstSetup.h), and the pages
// that ask for something the box can do without, its Wi-Fi network and its
// pairing. A box with a stored lock stops on none of them: its timer, its
// break and the dashboard all wait behind this way, so it goes on as if
// Continue had been pressed. Its lock menu has Wi-Fi Settings.
"init.preflight"_s + done[!hasFinishedOnboarding] = "init.preflight.welcome"_s,
"init.preflight"_s + done = "init.preflight.wifiCheck"_s,

"init.preflight.welcome"_s + buttonPress = "init.preflight.wifiCheck"_s,
"init.preflight.welcome"_s + backPress / (setOnboardingComplete) = "init.preflight.wifiCheck"_s,
// BLE provisioning: skip the portal and connect directly
"init.preflight.welcome"_s + wifi / (setOnboardingComplete, saveWifiSync) = "init.preflight.wifiConnecting"_s,

"init.preflight.wifiCheck"_s + done[hasSavedWifiCredentials] = "init.preflight.wifiConnecting"_s,
"init.preflight.wifiCheck"_s + done[isStoredLockEnded] = "init.preflight.wifiSetup"_s,
"init.preflight.wifiCheck"_s + done = "init.preflight.updateCheck"_s,

"init.preflight.wifiConnecting"_s + done = "init.preflight.updateCheck"_s,
// Returning devices must resume their saved timer and local
// controls even when the network cannot be reached on wake.
"init.preflight.wifiConnecting"_s + error[hasFinishedOnboarding] = "init.preflight.datetimeSync"_s,
"init.preflight.wifiConnecting"_s + error[isError(ErrorT::WIFI_NETWORK_UNREACHABLE)] = "init.preflight.wifiErrorNetwork"_s,
"init.preflight.wifiConnecting"_s + error[isError(ErrorT::WIFI_AUTH_FAILED)] = "init.preflight.wifiErrorAuth"_s,
"init.preflight.wifiConnecting"_s + error[isError(ErrorT::WIFI_NO_IP)] = "init.preflight.wifiErrorNoIp"_s,
"init.preflight.wifiConnecting"_s + error[isError(ErrorT::SERVER_UNREACHABLE)] = "init.preflight.wifiErrorServer"_s,

"init.preflight.wifiSetup"_s + wifiConnected = "init.preflight.wifiConnecting"_s,
"init.preflight.wifiSetup"_s + buttonPress = "init.preflight.updateCheck"_s,

"init.preflight.updateCheck"_s + done = "init.preflight.datetimeSync"_s,
"init.preflight.updateCheck"_s + forceUpdate / holdStart = "update"_s,
"init.preflight.datetimeSync"_s + done = "init.preflight.mqttConnecting"_s,

"init.preflight.mqttConnecting"_s + done = "init.preflight.pairingCheck"_s,
"init.preflight.mqttConnecting"_s + error[hasFinishedOnboarding && isMqttConnectionError] = "init.preflight.pairingCheck"_s,
"init.preflight.mqttConnecting"_s + error[isError(ErrorT::AUTH_RATE_LIMITED)] = "init.preflight.authRateLimited"_s,
"init.preflight.mqttConnecting"_s + error[isError(ErrorT::DASHBOARD_SIGN_IN_FAILED)] = "init.preflight.signInFailed"_s,
"init.preflight.mqttConnecting"_s + error[isError(ErrorT::DEVICE_KEY_FAILED)] = "init.preflight.deviceKeyFailed"_s,
"init.preflight.mqttConnecting"_s + error[isMqttConnectionError] = "init.preflight.mqttError"_s,

"init.preflight.pairingCheck"_s + done[needsPairing && isStoredLockEnded] = "init.preflight.pairingPrompt"_s,
"init.preflight.pairingCheck"_s + done = "init.preflight.syncLockState"_s,
"init.preflight.pairingCheck"_s + error[hasFinishedOnboarding] = "init.preflight.syncLockState"_s,
"init.preflight.pairingCheck"_s + error = "init.preflight.wifiErrorServer"_s,

// Paired: the setup is over, whichever button ended the welcome page.
"init.preflight.pairingPrompt"_s + event<PairingConfirmed> / (setOnboardingComplete) = "init.preflight.pairingSuccess"_s,
"init.preflight.pairingPrompt"_s + buttonPress = "init.preflight.syncLockState"_s,
"init.preflight.pairingSuccess"_s + done = "init.preflight.syncLockState"_s,
