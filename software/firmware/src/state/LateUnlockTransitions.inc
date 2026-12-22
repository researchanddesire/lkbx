// Production Boost.SML rows, included inside make_transition_table in LKBX.h
// and in the native fixture with hardware actions replaced by counters.
//
// The dashboard's unlock can arrive while the wearer has any page open. The
// stored lock is cleared before the event is sent (clearState), so a page
// that does not take it leaves the box shut with nothing stored as locked:
// it opened only after a restart (rad-app#3576).
//
// The break pages are pages of a locked box, so they open it like the lock
// menu does.
"locked.breaking"_s + unlock / (clearLocalPlay, unlockAction) = "locking"_s,
"locked.breakError"_s + unlock / (clearLocalPlay, unlockAction) = "locking"_s,
"locked.breakCooldown"_s + unlock / (clearLocalPlay, unlockAction) = "locking"_s,

// These pages are also reached with an open box, where every read of the
// state that finds no session sends the same event. It must not move the
// motor or take the page away then, so they look at the paddle, as the boot
// does (syncLockStateOnBootTask).
"wmConfig"_s + unlock[isPaddleLocked] / (clearLocalPlay, unlockAction) = "locking"_s,
"wmConfig.error"_s + unlock[isPaddleLocked] / (clearLocalPlay, unlockAction) = "locking"_s,
"update.none"_s + unlock[isPaddleLocked] / (clearLocalPlay, unlockAction) = "locking"_s,
"update.checkFailed"_s + unlock[isPaddleLocked] / (clearLocalPlay, unlockAction) = "locking"_s,
