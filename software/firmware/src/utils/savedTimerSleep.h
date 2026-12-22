#ifndef LOCKBOX_SAVED_TIMER_SLEEP_H
#define LOCKBOX_SAVED_TIMER_SLEEP_H

#include <sys/time.h>

#include "utils/trustedClock.h"

#include "constants/PerferenceKeys.h"
#include "services/lastInteraction.h"
#include "services/ownerSession.h"
#include "services/settings.h"
#include "utils/timerSleep.h"

// The countdown and break tasks may stop when the state machine enters sleep.
// Read their persisted deadlines instead of the tasks' mutable caches.
inline uint64_t savedTimerSleepDelayMs() {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE)
        return 1;

    StoredSleepDeadlines stored;
    preferences.begin(Keys::base);
    stored.emergency = preferences.getBool(Keys::Base::isEBlocked, false);
    stored.emergencyEnd = preferences.getULong64(Keys::Base::emergencyEnd, 0);
    stored.locked = preferences.getBool(Keys::Base::isLocked, false);
    stored.lockTimer = preferences.getBool(Keys::Base::isLockTimer, false);
    stored.lockHeld = preferences.getBool(Keys::Base::lockHeld, false);
    const bool localPlay = preferences.getBool(Keys::Base::isLocalPlay, false);
    preferences.end();
    preferences.begin(Keys::session);
    stored.lockEnd = preferences.getULong64(Keys::Session::lockEnd, 0);
    stored.timerDisplayed = preferences.getBool(Keys::Session::isTimeDisp, true);
    stored.activeBreak = preferences.getBool(Keys::Session::isActiveBreak, false);
    stored.breakStart = preferences.getULong64(Keys::Session::breakStart, 0);
    stored.breakMax = preferences.getULong64(Keys::Session::breakMax, 0);
    // As the asksDashboardBeforeUnlock guard reads it.
    const bool chaster =
        preferences.getBool(Keys::Session::chasterControlled, false);
    const bool hasSession =
        preferences.isKey(Keys::Session::sessionId) &&
        !preferences.getString(Keys::Session::sessionId, "").isEmpty();
    preferences.end();
    stored.asksDashboard = asksBeforeUnlock(
        chaster, hasSession && !localPlay && !ownerSession::holdsLocked());
    xSemaphoreGive(preferencesMutex);

    struct timeval tv{};
    lockboxGetTimeOfDay(&tv, nullptr);
    const uint64_t now = static_cast<uint64_t>(tv.tv_sec) * 1000ULL +
                         static_cast<uint64_t>(tv.tv_usec) / 1000ULL;
    return storedSleepDelayMs(stored, now, PSEUDO_SLEEP_TIMEOUT);
}

#endif
