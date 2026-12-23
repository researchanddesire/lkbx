// Production Boost.SML rows, included inside make_transition_table in LKBX.h
// and in the native fixture with hardware actions replaced by counters. See
// test/test_lock_offer.
//
// A lock the dashboard offers opens the paddle and the offer page, from any
// page, but only while the stored session still waits for the wearer's answer
// (isLockOffered). One offer can send the event twice: with the message that
// brings it, and from LKBX::checkOfferedLock, which looks for an offer that
// has no page yet. The second waits while the first moves the motor and draws,
// and a press of Accept or Decline can get its turn before it. Taken without
// the look at the session, it opened a box whose wearer had just accepted
// (rad-app#3630).
//
// The offer is stored before the event is sent, so a new one always passes.
// When the session cannot be read the event is dropped, and checkOfferedLock
// sends it again 50 ms later.
//
// Every other page that takes an offer has the same guard, in its own
// fragment. Two rows have none: the offer page only draws itself again, and
// the boot's state read (BootSessionTransitions.inc) has to leave its page on
// this event.
"home.idle"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"home.settings"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"enrolInAlpha"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"pairing"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"pairing.wifi"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"blePairing"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"bleForget"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"bleForget.done"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"home.sleep"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"timer"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locking"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locking.preflight"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locking.errorLock"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locking.errorBackplate"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"permalock.confirm"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.timer"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.ready"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.ready.addTime"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"lockMenu"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.breaking"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.breakPreflight"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.breakError"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.breakCooldown"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"locked.break"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"lockMenu.wifi"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"lockMenu.sleep"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"lockMenu.vote"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"emergency.unlock"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"wmConfig"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"wmConfig.error"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"update.wifi"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
