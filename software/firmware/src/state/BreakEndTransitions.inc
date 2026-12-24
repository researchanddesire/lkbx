// Exact production transitions, also exercised by the native dispatch tests
// (test/test_break_wake). The break page ends on the wearer's End Break, and
// on its own deadline (the break task's BREAK_OVER, after it has reported the
// break missed) unless the dashboard has asked the wearer to end it.
//
// The page takes no Done. The page before it may have been left while its Done
// was still to come (delayTimeout in LKBX.cpp, a boot step's task), and that one
// must not end a break that has only begun.
"locked.break"_s + error[isError(ErrorT::BREAK_OVER) && !isBreakEndRequested] / (clearActiveBreak, movePaddleToLock) = "locking"_s,
"locked.break"_s + buttonPress[acceptBreakEnd] / movePaddleToLock = "locking"_s,
