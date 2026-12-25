// Production Boost.SML rows, included inside make_transition_table in LKBX.h
// and in the native fixture (test_emergency_machine) with hardware actions
// replaced by counters.
//
// The emergency lockout ends at its stored end (the countdown task sends the
// unlock), when a dashboard clear lifts it (utils/emergencyStore.h clears the
// flag before the unlock is sent), or when the wearer accepts a new lock on
// the box (acceptLock). An unlock, lock or timed lock from anywhere else (an
// MQTT sync, BLE, the reconnect reconcile) is ignored while the lockout
// runs. An offer is still taken to the accept page. A record that cannot be
// read lets the event through, as before.
"emergency.blocked"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"emergency.blocked"_s + unlock[!isEmergencyLockoutRunning] / (clearEBlock, clearLocalPlay, unlockAction) = "home"_s,
"emergency.blocked"_s + lock[!isEmergencyLockoutRunning] / (clearEBlock, clearLocalPlay, lockAction) = "locking"_s,
"emergency.blocked"_s + locktimer[!isEmergencyLockoutRunning] / (clearEBlock, clearLocalPlay, lockTimerAction) = "locking"_s,
"emergency.wifi"_s + lockOffered[isLockOffered] / (clearActiveBreak, movePaddleToUnlock) = "acceptLock"_s,
"emergency.wifi"_s + unlock[!isEmergencyLockoutRunning] / (clearEBlock, clearLocalPlay, unlockAction) = "home"_s,
"emergency.wifi"_s + lock[!isEmergencyLockoutRunning] / (clearEBlock, clearLocalPlay, lockAction) = "locking"_s,
"emergency.wifi"_s + locktimer[!isEmergencyLockoutRunning] / (clearEBlock, clearLocalPlay, lockTimerAction) = "locking"_s,
