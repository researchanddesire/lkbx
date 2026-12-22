// Exact production transitions, also exercised by the native dispatch tests
// (test/test_break_wake). After a restart or a wake from deep sleep the boot
// sync routes the box to its session. A break the box is on (its own record,
// utils/heldLock.h breakRecordStands) is resumed whether the dashboard reports
// the break, reports the lock, or cannot be reached; the break page then
// accepts End Break (BreakEndTransitions.inc).
"init.preflight.syncLockState"_s + lock [isOnActiveBreak] / stopLoadingAnimation = "locked.break"_s,
"init.preflight.syncLockState"_s + lock / (stopLoadingAnimation, lockAction) = "locking"_s,
"init.preflight.syncLockState"_s + locktimer [isOnActiveBreak] / stopLoadingAnimation = "locked.break"_s,
"init.preflight.syncLockState"_s + locktimer / (stopLoadingAnimation, lockTimerAction) = "locking"_s,
"init.preflight.syncLockState"_s + lockOffered / (stopLoadingAnimation, movePaddleToUnlock) = "acceptLock"_s,
"init.preflight.syncLockState"_s + breakE / stopLoadingAnimation = "locked.break"_s,
"init.preflight.syncLockState"_s + done / stopLoadingAnimation = "home"_s,

"home"_s [isLockOffered] / movePaddleToUnlock = "acceptLock"_s,
"home"_s [isEmergencyBlocked] / (clearLocalPlay, unlockAction) = "emergency.blocked"_s,
"home"_s [isOnActiveBreak] = "locked.break"_s,
"home"_s [isLockedTimer] / lockTimerAction = "locking"_s,
"home"_s [isLocked] / lockAction = "locking"_s,
"home"_s [always] = "home.idle"_s,
