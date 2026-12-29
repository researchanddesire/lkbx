
#include "settings.h"

#include "BleControlPolicy.h"
#include "constants/PerferenceKeys.h"
#include "utils/storedString.h"

SemaphoreHandle_t preferencesMutex = xSemaphoreCreateMutex();

LockboxPreferences preferences;

void LockboxPreferences::invalidatePollingCache() {
    lockedStateCached = false;
    sessionTimingCached = false;
}

bool LockboxPreferences::getLockedState() {
    if (!lockedStateCached) {
        if (!begin(Keys::base)) return false;
        cachedLocked = getBool(Keys::Base::isLocked, false);
        end();
        lockedStateCached = true;
    }
    return cachedLocked;
}

bool LockboxPreferences::getSessionTiming(SessionTiming& timing) {
    if (!sessionTimingCached) {
        if (!begin(Keys::session)) return false;
        cachedTiming.lockStart = getULong64(Keys::Session::lockStart, 0);
        cachedTiming.lockEnd = getULong64(Keys::Session::lockEnd, 0);
        cachedTiming.breakStart = getULong64(Keys::Session::breakStart, 0);
        cachedTiming.breakMax = getBreakLength();
        cachedTiming.breakActive = getBool(Keys::Session::isActiveBreak, false);
        cachedTiming.frozen = getBool(Keys::Session::isFrozen, false);
        cachedTiming.frozenAt = getULong64(Keys::Session::frozenAt, 0);
        cachedTiming.freezeReason = getStoredString(Keys::Session::freezeReason);
        cachedTiming.timeDisplayed = getBool(Keys::Session::isTimeDisp, true);
        end();
        sessionTimingCached = true;
    }
    timing = cachedTiming;
    return true;
}

String LockboxPreferences::getStoredString(const char* key) {
    return storedStringOrEmpty(*this, key);
}

uint64_t LockboxPreferences::getBreakLength() {
    const uint64_t length = getULong64(Keys::Session::breakMax, 0);
    if (!lockbox::security::kOwnerControlEnabled) return length;
    const uint64_t used = getULong64(Keys::Session::breakUsed, 0);
    return used < length ? length - used : 0;
}

size_t LockboxPreferences::putBool(const char* key, bool value) {
    invalidatePollingCache();
    return Preferences::putBool(key, value);
}

size_t LockboxPreferences::putULong64(const char* key, uint64_t value) {
    invalidatePollingCache();
    return Preferences::putULong64(key, value);
}

bool LockboxPreferences::getSessionIdentity(String& id, String& state,
                                            String* ownerApp) {
    // Activity polling must not reopen/read NVS until a write invalidates it.
    if (!sessionIdentityCached) {
        if (!begin(Keys::session)) return false;
        cachedSessionId = isKey(Keys::Session::sessionId)
            ? getString(Keys::Session::sessionId, "") : String();
        cachedLockState = isKey(Keys::Session::lockState)
            ? getString(Keys::Session::lockState, "") : String();
#if LKBX_OWNER
        cachedOwnerApp = getStoredString(Keys::Session::ownerApp);
#endif
        end();
        sessionIdentityCached = true;
    }
    id = cachedSessionId;
    state = cachedLockState;
    if (ownerApp != nullptr) {
#if LKBX_OWNER
        *ownerApp = cachedOwnerApp;
#else
        *ownerApp = "";
#endif
    }
    return true;
}

// Invalidate centrally so every session writer (sync, accept, decline, unlock,
// and clear) is covered, including callers added after this cache.
size_t LockboxPreferences::putString(const char* key, const char* value) {
    invalidatePollingCache();
    sessionIdentityCached = false;
    return Preferences::putString(key, value);
}

size_t LockboxPreferences::putString(const char* key, String value) {
    return putString(key, value.c_str());
}

bool LockboxPreferences::clear() {
    invalidatePollingCache();
    sessionIdentityCached = false;
    return Preferences::clear();
}

bool LockboxPreferences::remove(const char* key) {
    invalidatePollingCache();
    sessionIdentityCached = false;
    return Preferences::remove(key);
}
