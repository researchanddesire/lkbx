#ifndef LOCKBOX_LOCAL_LOCK_H
#define LOCKBOX_LOCAL_LOCK_H

#include "BleControlPolicy.h"
#include "constants/PerferenceKeys.h"

// A lock that the wearer starts on the box follows the box's own rules: its
// time is shown, nobody holds it, and it opens at its own end. A session from
// the dashboard has no say in it. So a local lock takes that session's rules
// out of the session namespace when it starts, and a start of the box that
// finds a local lock does the same.
//
// The session's name stays stored, because the reports go by it.
//
// An offer of the box's owner that comes while the wearer presses Lock stands
// beside that lock until it is answered (services/ownerSession.h). Its rules
// stay with it: nobody sends them a second time. They go with the offer.
//
// The caller holds preferencesMutex and has the session namespace open for
// writing. No Arduino dependencies (software/scripts/test_clock_correction.py).
template <typename Store>
inline void dropSessionRules(Store& session) {
    if (lockbox::security::kOwnerControlEnabled &&
        session.isKey(Keys::Session::ownerApp))
        return;
    for (const char* key :
         {Keys::Session::isFrozen, Keys::Session::frozenAt,
          Keys::Session::freezeReason, Keys::Session::isTimeDisp,
          Keys::Session::displayElapsedTime,
          Keys::Session::chasterControlled}) {
        // The core logs an error when it removes a key that is not there.
        if (session.isKey(key)) session.remove(key);
    }
}

#endif  // LOCKBOX_LOCAL_LOCK_H
