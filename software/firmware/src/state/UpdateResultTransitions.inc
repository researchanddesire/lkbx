// Production Boost.SML rows, included inside make_transition_table in LKBX.h
// and in the native fixture with the drawing replaced by counters. See
// test/test_update_check.
//
// The Updating page (Settings > Update Device, or an update the dashboard
// pushes) ends on "You're up to date!" only when the dashboard answered that
// no update is due. When the box got no answer, refused the offer (its signed
// provenance did not verify) or could not start the update, it says so
// instead (utils/updateCheck.h): Retry checks again and Back returns home,
// which restores a lock as it does from "You're up to date!" (rad-app#3398).
//
// Those pages wait for a press, so they are not for a start. A start whose own
// check found the update waits on the Updating page (holdStart) and goes on
// from there when nothing gets installed: to the clock, the sign-in and the
// session. The box looks for the update again the next time it starts.
"update"_s + error[startGoesOn] / resumeStart = "init.preflight.datetimeSync"_s,
"update"_s + error[isError(ErrorT::NO_UPDATE_AVAILABLE)] = "update.none"_s,
"update"_s + error[isError(ErrorT::UPDATE_CHECK_FAILED)] = "update.checkFailed"_s,

"update.none"_s + on_entry<_> / (markBootHttpDone, drawNoUpdateQR),
"update.none"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"update.none"_s + buttonPress = "home"_s,
"update.none"_s + backPress = "home"_s,

"update.checkFailed"_s + on_entry<_> / (markBootHttpDone, drawUpdateCheckFailed),
"update.checkFailed"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"update.checkFailed"_s + buttonPress = "update"_s,
"update.checkFailed"_s + backPress = "home"_s,
"update.checkFailed"_s + forceUpdate = "update"_s,
