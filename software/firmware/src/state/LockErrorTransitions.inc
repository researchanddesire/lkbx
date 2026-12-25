// Production Boost.SML rows, included inside make_transition_table in LKBX.h
// and in the native fixture with hardware actions replaced by counters. See
// test/test_lock_error.
//
// The check after a lock failed: the paddle did not close (E-LOCK-1), or the
// box found no backplate (E-LOCK-3). The paddle is told to open, so the box is
// open, but the lock it could not close is still stored. Retry closes it once
// more; Restart does so by way of the boot.
//
// The dashboard can end that session while the page is up. Its clear ends the
// stored lock before the event is sent (clearState), so nothing is left to
// close: the event leads home, by way of the check that confirms the open
// paddle and reports UNLOCKED, as from any other page. Retry does the same
// when the stored lock has ended and no event came. Both pages used to drop
// the event, and Retry had rows for a stored lock only: E-LOCK-1 then stayed
// up, with a button that did nothing, until the box was restarted, calibrated
// or got a new lock (rad-app#3635).
//
// A stored lock that cannot be read counts as running, as on the unlock error
// page: Retry then restarts the box, which restores the lock if there is one.
"locking.preflight"_s + error[isError(ErrorT::CANNOT_LOCK)] / (movePaddleToUnlock) = "locking.errorLock"_s,
"locking.errorLock"_s + on_entry<_> / (drawErrorLockQR),
"locking.errorLock"_s + buttonPress[isLockedTimer] / (lockTimerAction) = "locking"_s,
"locking.errorLock"_s + buttonPress[isLocked] / (lockAction) = "locking"_s,
"locking.errorLock"_s + buttonPress[isStoredLockEnded] / (clearLocalPlay, unlockAction) = "locking"_s,
"locking.errorLock"_s + buttonPress = "restart"_s,
"locking.errorLock"_s + backPress / clearCalibration = "calibrate"_s,
"locking.errorLock"_s + forceUpdate = "update"_s,
"locking.errorLock"_s + unlock / (clearLocalPlay, unlockAction) = "locking"_s,

"locking.preflight"_s + error[isError(ErrorT::NO_BACKPLATE)] / (movePaddleToUnlock) = "locking.errorBackplate"_s,
"locking.errorBackplate"_s + on_entry<_> / (movePaddleToUnlock, drawErrorNoBackplateQR),
"locking.errorBackplate"_s + buttonPress = "restart"_s,
"locking.errorBackplate"_s + backPress / clearCalibration = "calibrate"_s,
"locking.errorBackplate"_s + forceUpdate = "update"_s,
"locking.errorBackplate"_s + unlock / (clearLocalPlay, unlockAction) = "locking"_s,
