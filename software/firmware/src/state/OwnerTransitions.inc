// An app that controls the box over Bluetooth (services/owner.h). Included in
// the table in LKBX.h on builds with owner control (LKBX_OWNER), before the
// rows of the pairing page, and dispatched as is by test/test_owner_claim.
//
// Keep this fragment small, like ChasterAskTransitions.inc: every row, state
// and event type adds to the memory the compiler needs for the whole table.
// So the page is told of a change with the pairing pages' own event, and
// Remove Owner uses the two pages of Forget Bluetooth.

// An app asks to control the box. The question comes up over the home menu,
// Settings and Bluetooth Pairing (utils/ownerPolicy.h lets no app ask
// elsewhere), and only a press on the box answers it. The page then waits for
// the app to confirm its key and says how that ended (utils/ownerPage.h).
// Whatever else takes the page away also takes the question back. An offer
// that has been answered takes neither page of this file away: its event can
// arrive a second time, late (rad-app#3630).
"home.idle"_s + event<BlePairingChanged> [ownerAsks] = "ownerClaim"_s,
"home.settings"_s + event<BlePairingChanged> [ownerAsks] = "ownerClaim"_s,
"blePairing"_s + event<BlePairingChanged> [ownerAsks] = "ownerClaim"_s,
"ownerClaim"_s + on_entry<_> / openOwnerPage,
"ownerClaim"_s + event<BlePairingChanged> [ownerPageCloses] = "home"_s,
"ownerClaim"_s + event<BlePairingChanged> / drawOwnerPage,
"ownerClaim"_s + buttonPress [ownerPageIsOver] = "home"_s,
"ownerClaim"_s + buttonPress / allowOwner,
"ownerClaim"_s + backPress / refuseOwner = "home"_s,
"ownerClaim"_s + lockOffered [isLockOffered] / (refuseOwner, clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"ownerClaim"_s + forceUpdate / refuseOwner = "update"_s,

// The lock menu offers Bluetooth Pairing while the box has an owner
// (LKBX::drawEmergencyMenu): an owner with a new phone can only reach a
// locked box once that phone is paired. The page is the one in Settings, and
// everything that can end or change a lock works from it as from the menu.
"lockMenu"_s + buttonPress [(isOption(MenuItemE::BLUETOOTH_PAIRING))] = "lockMenu.pairing"_s,
"lockMenu.pairing"_s + on_entry<_> / openBlePairingPage,
"lockMenu.pairing"_s + event<BlePairingChanged> / drawBlePairing,
"lockMenu.pairing"_s + buttonPress [blePairingCanRetry] = "lockMenu.pairing"_s,
"lockMenu.pairing"_s + buttonPress = "lockMenu"_s,
"lockMenu.pairing"_s + backPress = "lockMenu"_s,
"lockMenu.pairing"_s + lockOffered [isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"lockMenu.pairing"_s + lock / (switchToLock) = "locking"_s,
"lockMenu.pairing"_s + locktimer / (switchToTimer) = "locking"_s,
"lockMenu.pairing"_s + unlock / (clearLocalPlay, unlockAction) = "locking"_s,
"lockMenu.pairing"_s + breakE = "locked.break"_s,
"lockMenu.pairing"_s + timerExpired [acceptLocalTimerUnlock] / (clearLocalPlay, unlockAction) = "locking"_s,
"lockMenu.pairing"_s + timerExpired [showsReadyToUnlock] = "locked.ready"_s,
"lockMenu.pairing"_s + forceUpdate = "update"_s,
