// Exact production transitions, also exercised by the native dispatch tests.
// A dashboard request bypasses the local preflight page, so report the break
// from the common entry after startBreakTimer persists its timing metadata.
"locked"_s + breakE = "locked.break"_s,
"locked.timer"_s + breakE = "locked.break"_s,
"lockMenu"_s + breakE = "locked.break"_s,
"locked.breakPreflight"_s + breakE = "locked.break"_s,
// Two pages are a locked box's at times only: Wi-Fi Settings when it was
// opened from the lock menu, and the unlock error page while the session runs
// on (UnlockErrorTransitions.inc).
"wmConfig"_s + breakE[isLocked] = "locked.break"_s,
"locking.errorUnlock"_s + breakE[isLocked] = "locked.break"_s,
"locked.break"_s + on_entry<_> / (movePaddleToUnlock, startBreakTimer,
                                logBreakStarted, clearLockedReport,
                                sendMessage(Str::Protocol::BREAK)),
