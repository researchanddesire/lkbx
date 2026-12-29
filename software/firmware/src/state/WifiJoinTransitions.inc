// What a Wi-Fi setup page says while the box joins the network saved on the
// phone, and after it could not (LKBX::drawWifiJoin, ui/wifiJoinText.h).
// Included in the table in LKBX.h and dispatched as is by
// test/test_wifi_join_pages.
//
// Every setup page needs its line: the page stays up, its setup network stays
// on, and a line without a target draws it again without entering it, which
// would open another setup network. A page that has been left in the meantime
// drops the event. The network's task draws nothing itself: only the state
// machine knows that the page is still up while it draws.
"init.preflight.wifiSetup"_s + event<WifiJoinChanged> / drawWifiJoin,
"pairing.wifi"_s + event<WifiJoinChanged> / drawWifiJoin,
"lockMenu.wifi"_s + event<WifiJoinChanged> / drawWifiJoin,
"emergency.wifi"_s + event<WifiJoinChanged> / drawWifiJoin,
"wmConfig"_s + event<WifiJoinChanged> / drawWifiJoin,
"update.wifi"_s + event<WifiJoinChanged> / drawWifiJoin,
