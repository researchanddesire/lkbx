// Exact production transitions, also exercised by the native dispatch tests
// (test/test_break_wake). The break page ends on the wearer's End Break, and
// on its own deadline (the break task's Done, after it has reported the break
// missed) unless the dashboard has asked the wearer to end it.
"locked.break"_s + done[!isBreakEndRequested] / (clearActiveBreak, movePaddleToLock) = "locking"_s,
"locked.break"_s + buttonPress[acceptBreakEnd] / movePaddleToLock = "locking"_s,
