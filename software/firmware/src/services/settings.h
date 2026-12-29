#ifndef LOCKBOX_SETTINGS_H
#define LOCKBOX_SETTINGS_H

#include <Preferences.h>

#include <mutex>

#include "BleControlPolicy.h"

extern SemaphoreHandle_t preferencesMutex;

struct SessionTiming {
    uint64_t lockStart = 0;
    uint64_t lockEnd = 0;
    uint64_t breakStart = 0;
    uint64_t breakMax = 0;
    bool breakActive = false;
    bool frozen = false;
    uint64_t frozenAt = 0;
    String freezeReason;
    // session/isTimeDisp: false while the session hides its timer.
    bool timeDisplayed = true;
};

// All access, including the session cache, is protected by preferencesMutex.
class LockboxPreferences : public Preferences {
   public:
    // `ownerApp` also gets the app that started the session as the owner of
    // the box, empty for every other session (services/ownerSession).
    bool getSessionIdentity(String& id, String& state,
                            String* ownerApp = nullptr);
    bool getLockedState();
    bool getSessionTiming(SessionTiming& timing);
    // A string that may not be stored, such as the freeze reason: empty when
    // the key is missing, without the Arduino core's error line
    // (utils/storedString.h). The key's namespace must be open.
    String getStoredString(const char* key);
    // session/breakMax, less what the box had used of the break when it lost
    // its clock (utils/ownerSession.h). The namespace must be open.
    uint64_t getBreakLength();
    size_t putBool(const char* key, bool value);
    size_t putULong64(const char* key, uint64_t value);
    size_t putString(const char* key, const char* value);
    size_t putString(const char* key, String value);
    bool clear();
    bool remove(const char* key);

   private:
    bool sessionIdentityCached = false;
    String cachedSessionId;
    String cachedLockState;
#if LKBX_OWNER
    String cachedOwnerApp;
#endif
    bool lockedStateCached = false;
    bool cachedLocked = false;
    bool sessionTimingCached = false;
    SessionTiming cachedTiming;
    void invalidatePollingCache();
};

extern LockboxPreferences preferences;

#endif  // LOCKBOX_SETTINGS_H
