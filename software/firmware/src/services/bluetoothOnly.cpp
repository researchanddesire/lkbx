#include "services/bluetoothOnly.h"

#if LKBX_BLUETOOTH_ONLY

#include <esp_log.h>

#include <atomic>

#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "services/owner.h"
#include "services/settings.h"
#include "utils/clockCorrection.h"
#include "utils/lostClock.h"
#include "utils/ownerSession.h"

namespace bluetoothOnly {
namespace {

// The day after an emergency unlock.
constexpr uint64_t kLockoutMs = 24ULL * 60 * 60 * 1000;

// Written once, before any other task that reads it exists.
bool chosen = false;
std::atomic<bool> nextStart{false};

// One of the two times that only the clock of this box ends.
struct Watched {
    const char* space;
    const char* end;
    const char* note;
    uint64_t wholeMs;
};
constexpr Watched kLockout{Keys::base, Keys::Base::emergencyEnd,
                           Keys::Owner::lockoutLeft, kLockoutMs};
// Its note is written with it, so how long it runs in all is not asked for.
constexpr Watched kTimer{Keys::session, Keys::Session::lockEnd,
                         Keys::Owner::timerLeft, 0};

lostClock::Note readNote(const char* key) {
    lostClock::Note note;
    preferences.begin(Keys::owner);
    if (preferences.isKey(key) &&
        preferences.getBytesLength(key) == sizeof(note)) {
        preferences.getBytes(key, &note, sizeof(note));
    }
    preferences.end();
    return note;
}

void writeNote(const char* key, const lostClock::Note& note) {
    preferences.begin(Keys::owner, false);
    preferences.putBytes(key, &note, sizeof(note));
    preferences.end();
}

// Puts the end in order when the clock is gone, and writes down what is left.
// The end goes first: a note that is for another end is not looked at.
void settleLocked(const Watched& time) {
    const uint64_t nowMs = currentWallClockMs();
    const lostClock::Note noted = readNote(time.note);
    preferences.begin(time.space, false);
    const uint64_t stored = preferences.getULong64(time.end, 0);
    const uint64_t endMs =
        lostClock::endAfterStart(stored, noted, time.wholeMs, nowMs);
    if (endMs != stored) {
        ESP_LOGW(CLOCK_CORRECTION_TAG,
                 "The clock was lost: %s goes on with %llu ms", time.end,
                 endMs - nowMs);
        preferences.putULong64(time.end, endMs);
    }
    preferences.end();
    writeNote(time.note, lostClock::note(endMs, nowMs));
}

void settleTimesLocked() {
    preferences.begin(Keys::base);
    const bool lockout = preferences.getBool(Keys::Base::isEBlocked, false);
    const bool ownTimer = preferences.getBool(Keys::Base::isLocked, false) &&
                          preferences.getBool(Keys::Base::isLocalPlay, false) &&
                          preferences.getBool(Keys::Base::isLockTimer, false);
    preferences.end();
    if (lockout) settleLocked(kLockout);
    if (ownTimer) settleLocked(kTimer);
}

}  // namespace

void load() {
    xSemaphoreTake(preferencesMutex, portMAX_DELAY);
    preferences.begin(Keys::owner);
    const bool stored = preferences.getBool(Keys::Owner::bluetoothOnly, false);
    preferences.end();
    chosen = stored && boxOwner::exists();
    if (chosen) settleTimesLocked();
    xSemaphoreGive(preferencesMutex);

    nextStart = chosen;
    if (chosen) ESP_LOGI(BLE_TAG, "Bluetooth only: Wi-Fi stays off");
}

bool on() { return chosen; }

bool store(bool wanted) {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }
    preferences.begin(Keys::owner, false);
    preferences.putBool(Keys::Owner::bluetoothOnly, wanted);
    const bool stored =
        preferences.getBool(Keys::Owner::bluetoothOnly, false) == wanted;
    preferences.end();
    xSemaphoreGive(preferencesMutex);
    if (stored) nextStart = wanted;
    return stored;
}

bool restartDue() { return (nextStart && boxOwner::exists()) != chosen; }

void noteTimerLocked(uint64_t endMs, uint64_t durationMs) {
    if (!chosen) return;
    writeNote(Keys::Owner::timerLeft, lostClock::Note{endMs, durationMs});
}

void serviceTimes() {
    static uint32_t notedAt = millis();
    if (!chosen || millis() - notedAt < ownerSession::kNoteEveryMs) return;
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
    settleTimesLocked();
    xSemaphoreGive(preferencesMutex);
    notedAt = millis();
}

}  // namespace bluetoothOnly

#endif  // LKBX_BLUETOOTH_ONLY
