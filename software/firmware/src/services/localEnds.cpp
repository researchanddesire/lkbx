#include "services/localEnds.h"

#include <Arduino.h>
#include <esp_log.h>

#include <initializer_list>

#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "services/settings.h"
#include "utils/clockCorrection.h"
#include "utils/lostClock.h"

namespace localEnds {
namespace {

using lostClock::End;

// Where one of the two stands in flash.
struct Place {
    const char *space;
    const char *end;
    const char *left;
    const char *kept;
    // How long it was set for, when that is always the same.
    std::uint64_t wholeMs;
};
constexpr Place kTimer{Keys::session, Keys::Session::lockEnd,
                       Keys::Session::timeLeft, Keys::Session::keptEnd, 0};
constexpr Place kLockout{Keys::base, Keys::Base::emergencyEnd,
                         Keys::Base::emergencyLeft, Keys::Base::emergencyKept,
                         24ULL * 60 * 60 * 1000};

bool runsLocked(const Place &place) {
    preferences.begin(Keys::base);
    const bool runs =
        &place == &kLockout
            ? preferences.getBool(Keys::Base::isEBlocked, false)
            : preferences.getBool(Keys::Base::isLocked, false) &&
                  preferences.getBool(Keys::Base::isLocalPlay, false) &&
                  preferences.getBool(Keys::Base::isLockTimer, false);
    preferences.end();
    return runs;
}

// The next two want the namespace of the end open.
End readEnd(const Place &place) {
    End end;
    end.atMs = preferences.getULong64(place.end, 0);
    end.leftMs = preferences.getULong64(place.left, 0);
    end.keptMs = preferences.getULong64(place.kept, 0);
    return end;
}

bool put(const char *key, std::uint64_t before, std::uint64_t value) {
    return before == value ||
           preferences.putULong64(key, value) == sizeof(value);
}

// Power can go between any two writes, and the next start has to find an end
// it can go on with: the kept end is written before the end it stands for
// changes, and removed once that is back.
bool writeEnd(const Place &place, const End &before, const End &end) {
    const bool stored =
        (end.keptMs == 0 || put(place.kept, before.keptMs, end.keptMs)) &&
        put(place.left, before.leftMs, end.leftMs) &&
        put(place.end, before.atMs, end.atMs);
    if (stored && end.keptMs == 0 && before.keptMs != 0)
        preferences.remove(place.kept);
    return stored;
}

bool startLocked(const Place &place, std::uint64_t endMs,
                 std::uint64_t durationMs) {
    preferences.begin(place.space, false);
    if (preferences.isKey(place.kept)) preferences.remove(place.kept);
    const bool stored =
        preferences.putULong64(place.left, durationMs) == sizeof(durationMs) &&
        preferences.putULong64(place.end, endMs) == sizeof(endMs) &&
        preferences.getULong64(place.end, 0) == endMs;
    preferences.end();
    return stored;
}

// Puts the end in order when the clock is gone, and writes down what is left.
bool settleLocked(const Place &place) {
    const auto nowMs = static_cast<std::uint64_t>(currentWallClockMs());
    preferences.begin(place.space, false);
    const End before = readEnd(place);
    End end = before;
    const bool changed = lostClock::settle(end, place.wholeMs, nowMs);
    lostClock::note(end, nowMs);
    const bool stored = end.atMs == 0 || writeEnd(place, before, end);
    preferences.end();
    if (changed) {
        ESP_LOGW(CLOCK_CORRECTION_TAG, "The clock went back: %s is %llu -> %llu",
                 place.end, static_cast<unsigned long long>(before.atMs),
                 static_cast<unsigned long long>(end.atMs));
    }
    if (!stored) {
        ESP_LOGE(CLOCK_CORRECTION_TAG, "Could not write down the time until %s",
                 place.end);
    }
    return stored;
}

bool settleBothLocked() {
    bool stored = true;
    for (const Place *place : {&kTimer, &kLockout}) {
        if (runsLocked(*place)) stored = settleLocked(*place) && stored;
    }
    return stored;
}

bool takePreferences() {
    return xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) == pdTRUE;
}

}  // namespace

bool storeTimerLocked(std::uint64_t endMs, std::uint64_t durationMs) {
    return startLocked(kTimer, endMs, durationMs);
}

bool startLockoutLocked(std::uint64_t durationMs) {
    // The end moves with the clock when that is set while the lockout runs.
    const ClockMark mark = markClock();
    const std::uint64_t endMs =
        static_cast<std::uint64_t>(currentWallClockMs()) + durationMs;
    // The flag goes in last, so there is never a lockout without its end.
    const bool stored = startLocked(kLockout, endMs, durationMs);
    preferences.begin(Keys::base, false);
    preferences.putBool(Keys::Base::isEBlocked, true);
    preferences.end();
    adoptClockMark(mark);
    ESP_LOGI(CLOCK_CORRECTION_TAG, "The emergency lockout runs until %llu",
             static_cast<unsigned long long>(endMs));
    return stored;
}

void checkAtStart() {
    xSemaphoreTake(preferencesMutex, portMAX_DELAY);
    settleBothLocked();
    xSemaphoreGive(preferencesMutex);
}

bool anyLocked() { return runsLocked(kTimer) || runsLocked(kLockout); }

bool moveLocked(const std::int64_t *jumpsMs, std::size_t count,
                bool madeInThisRun, bool &moved) {
    moved = false;
    bool stored = true;
    const auto nowMs = static_cast<std::uint64_t>(currentWallClockMs());
    for (const Place *place : {&kTimer, &kLockout}) {
        if (!runsLocked(*place)) continue;
        preferences.begin(place->space, false);
        const End before = readEnd(*place);
        End end = before;
        bool changed = false;
        for (std::size_t i = 0; i < count; i++)
            changed |= lostClock::correct(end, jumpsMs[i], madeInThisRun);
        lostClock::note(end, nowMs);
        stored = writeEnd(*place, before, end) && stored;
        preferences.end();
        moved |= changed;
        if (changed) {
            ESP_LOGI(CLOCK_CORRECTION_TAG, "Moved %s with the clock: %llu -> %llu",
                     place->end, static_cast<unsigned long long>(before.atMs),
                     static_cast<unsigned long long>(end.atMs));
        }
    }
    return stored;
}

bool missesClockLocked() {
    if (!runsLocked(kTimer)) return false;
    preferences.begin(kTimer.space);
    const bool misses = preferences.getULong64(kTimer.kept, 0) != 0;
    preferences.end();
    return misses;
}

bool keepsTime() {
    // Without the settings it may be: the box only wakes once too often then.
    if (!takePreferences()) return true;
    const bool keeps = anyLocked();
    xSemaphoreGive(preferencesMutex);
    return keeps;
}

bool noteTime() {
    if (!takePreferences()) return false;
    const bool noted = settleBothLocked();
    xSemaphoreGive(preferencesMutex);
    return noted;
}

void serviceTime() {
    static std::uint32_t lookedAt = millis();
    static std::uint32_t waitMs = lostClock::kNoteAgainMs;
    if (static_cast<std::uint32_t>(millis() - lookedAt) < waitMs) return;
    lookedAt = millis();
    // A clock that was set a moment ago takes the end along first.
    processPendingLocalTimerClockCorrections();
    waitMs = noteTime() ? lostClock::kNoteEveryMs : lostClock::kNoteAgainMs;
}

}  // namespace localEnds
