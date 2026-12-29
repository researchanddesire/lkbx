#include "services/ownerSession.h"

#if LKBX_OWNER

#include <esp_log.h>

#include <cstdio>
#include <string>

#include "LockboxDuration.h"
#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "constants/strings.h"
#include "services/settings.h"
#include "ui/offerText.h"
#include "utils/clockCorrection.h"
#include "utils/heldLock.h"

namespace ownerSession {
namespace {

// session/ownerApp when the owner's name could not be read. Never empty: the
// key marks the session.
constexpr char kUnnamedApp[] = "The app";

bool takePreferences() {
    return xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) == pdTRUE;
}

// How a session of the owner ended goes in one text with its id, because
// flash takes each write as a whole or not at all: "4b7c1..." is End::OWNER of
// the session "b7c1...".
void noteLocked(const char *id, End end) {
    char text[1 + kIdChars + 1];
    std::snprintf(text, sizeof(text), "%c%s",
                  static_cast<char>('0' + static_cast<unsigned>(end)), id);
    preferences.begin(Keys::owner, false);
    const bool stored =
        preferences.putString(Keys::Owner::lastSession, text) > 0;
    preferences.end();
    // Only the status misses it. The session ends all the same.
    if (!stored) {
        ESP_LOGE(OWNER_SESSION_TAG, "Could not note how the session ended");
    }
}

void readNote(const String &text, Stored &box) {
    if (text.length() < 2) return;
    const unsigned end = static_cast<unsigned>(text[0] - '0');
    if (end > static_cast<unsigned>(End::EMERGENCY)) return;
    box.lastEnd = static_cast<End>(end);
    std::snprintf(box.lastId, sizeof(box.lastId), "%s", text.c_str() + 1);
}

Stored readLocked() {
    Stored box;
    if (!preferences.begin(Keys::base)) return box;
    box.locked = preferences.getBool(Keys::Base::isLocked, false);
    box.localPlay = preferences.getBool(Keys::Base::isLocalPlay, false);
    box.lockout = preferences.getBool(Keys::Base::isEBlocked, false);
    const bool lockHeld = preferences.getBool(Keys::Base::lockHeld, false);
    const String emergencyEnded =
        preferences.getStoredString(Keys::Base::emergencySession);
    preferences.end();

    if (!preferences.begin(Keys::session)) return box;
    const String id = preferences.getStoredString(Keys::Session::sessionId);
    const String state = preferences.getStoredString(Keys::Session::lockState);
    std::snprintf(box.id, sizeof(box.id), "%s", id.c_str());
    box.byOwner = preferences.isKey(Keys::Session::ownerApp);
    box.phase = phaseOf(state.c_str());
    box.breakEnding = state == Str::Protocol::BREAK_ENDING;
    box.onBreak = breakRecordStands(
        preferences.getBool(Keys::Session::isActiveBreak, false), box.locked,
        lockHeld);
    box.duration = preferences.getULong64(Keys::Session::duration, 0);
    box.lockEnd = preferences.getULong64(Keys::Session::lockEnd, 0);
    box.emergencyUnlock = preferences.getBool(Keys::Session::isEUnlock, true);
    box.timeDisplay = preferences.getBool(Keys::Session::isTimeDisp, true);
    box.clockLost = preferences.getBool(Keys::Session::clockLost, false);
    preferences.end();
    box.endedByEmergency = id.length() > 0 && id == emergencyEnded;

    if (!preferences.begin(Keys::owner)) return box;
    box.hasOwner = preferences.isKey(Keys::Owner::key);
    readNote(preferences.getStoredString(Keys::Owner::lastSession), box);
    preferences.end();
    box.read = true;
    return box;
}

// The offer takes the place of the stored session. One of the dashboard's
// that has ended is set aside (Aside). What is aside already stays: the
// owner's last session is still in its place then.
bool setAsideLocked(const Stored &box) {
    if (box.byOwner || box.phase != Phase::ENDED || box.id[0] == '\0')
        return true;
    Aside aside;
    std::snprintf(aside.id, sizeof(aside.id), "%s", box.id);
    aside.lockEnd = box.lockEnd;
    preferences.begin(Keys::session);
    aside.completed = preferences.getStoredString(Keys::Session::lockState) ==
                      Str::Protocol::COMPLETED;
    aside.lockStart = preferences.getULong64(Keys::Session::lockStart, 0);
    preferences.end();

    char text[kAsideTextBytes];
    writeAside(aside, text);
    preferences.begin(Keys::owner, false);
    const bool stored = preferences.putString(Keys::Owner::aside, text) > 0;
    preferences.end();
    return stored;
}

// Nothing of the owner's session is stored any more. Power can go at any
// write, so this can be repeated from the start (checkAtStart), and it leaves
// a session alone that came in the meantime. The dates beside a lock of the
// wearer's are that lock's.
void putBackLocked(bool besideLock) {
    preferences.begin(Keys::owner);
    const String text = preferences.getStoredString(Keys::Owner::aside);
    preferences.end();
    if (text.length() == 0) return;

    Aside aside;
    const bool readable = readAside(text.c_str(), aside);
    bool settled = true;
    preferences.begin(Keys::session, false);
    const String state = preferences.getStoredString(Keys::Session::lockState);
    // Without a state there is no session, only what a removal that was cut
    // short has left behind.
    const bool vacant =
        state.length() == 0 ||
        (phaseOf(state.c_str()) == Phase::ENDED &&
         preferences.getStoredString(Keys::Session::sessionId) == aside.id);
    if (readable && vacant) {
        if (!besideLock) {
            if (state.length() == 0) preferences.clear();
            preferences.putULong64(Keys::Session::lockStart, aside.lockStart);
            preferences.putULong64(Keys::Session::lockEnd, aside.lockEnd);
        }
        settled =
            preferences.putString(Keys::Session::sessionId, aside.id) > 0 &&
            preferences.putString(Keys::Session::lockState,
                                  aside.completed ? Str::Protocol::COMPLETED
                                                  : Str::Protocol::ABANDONED) >
                0;
    }
    preferences.end();
    if (!settled) return;
    preferences.begin(Keys::owner, false);
    preferences.remove(Keys::Owner::aside);
    preferences.end();
}

// Flash drops the keys one by one. An offer that loses its mark first would
// pass for one of the dashboard's, so it stops being an offer before that.
void clearSessionLocked() {
    preferences.begin(Keys::session, false);
    if (preferences.isKey(Keys::Session::lockState)) {
        preferences.putString(Keys::Session::lockState,
                              Str::Protocol::ABANDONED);
    }
    preferences.clear();
    preferences.end();
}

// --- The session's times, with its namespace open ---

Times readTimes() {
    Times times;
    times.lockStart = preferences.getULong64(Keys::Session::lockStart, 0);
    times.lockEnd = preferences.getULong64(Keys::Session::lockEnd, 0);
    times.breakStart = preferences.getULong64(Keys::Session::breakStart, 0);
    times.breakLast = preferences.getULong64(Keys::Session::breakLast, 0);
    times.keptStart = preferences.getULong64(Keys::Session::keptStart, 0);
    times.keptEnd = preferences.getULong64(Keys::Session::keptEnd, 0);
    times.clockLost = preferences.getBool(Keys::Session::clockLost, false);
    times.timeLeft = preferences.getULong64(Keys::Session::timeLeft, 0);
    times.breakUsed = preferences.getULong64(Keys::Session::breakUsed, 0);
    times.breakFrom = preferences.getULong64(Keys::Session::breakFrom, 0);
    return times;
}

// Writes what changed. Power can go at any write, and the next start finds the
// times as far as they got. So the end comes last: what replaces it is there by
// then, the kept end, the note and the mark. The kept end is removed after the
// end is back. What was used of a break is forgotten when power goes between
// its two writes, never counted twice.
bool storeTimes(const Times &before, const Times &times) {
    const auto put = [](const char *key, std::uint64_t from,
                        std::uint64_t to) {
        return from == to || preferences.putULong64(key, to) > 0;
    };
    const auto mark = [&before, &times](bool lost) {
        return before.clockLost == times.clockLost || times.clockLost != lost ||
               preferences.putBool(Keys::Session::clockLost, lost) > 0;
    };
    const bool stored =
        (times.keptEnd == 0 ||
         (put(Keys::Session::keptStart, before.keptStart, times.keptStart) &&
          put(Keys::Session::keptEnd, before.keptEnd, times.keptEnd))) &&
        put(Keys::Session::timeLeft, before.timeLeft, times.timeLeft) &&
        mark(true) &&
        put(Keys::Session::breakFrom, before.breakFrom, times.breakFrom) &&
        put(Keys::Session::breakLast, before.breakLast, times.breakLast) &&
        put(Keys::Session::breakUsed, before.breakUsed, times.breakUsed) &&
        put(Keys::Session::breakStart, before.breakStart, times.breakStart) &&
        put(Keys::Session::lockStart, before.lockStart, times.lockStart) &&
        put(Keys::Session::lockEnd, before.lockEnd, times.lockEnd) &&
        mark(false);
    if (stored && times.keptEnd == 0 && before.keptEnd != 0) {
        preferences.remove(Keys::Session::keptEnd);
        preferences.remove(Keys::Session::keptStart);
    }
    return stored;
}

// Puts the times in order when the clock is gone (restartAfterClockLoss), and
// writes down what is left until the end. False when flash did not take it:
// the caller comes back for it.
bool settleTimes(const Stored &box, std::uint64_t nowMs) {
    preferences.begin(Keys::session, false);
    const Times before = readTimes();
    Times times = before;
    const bool restarted = restartAfterClockLoss(
        times, box.duration, nowMs,
        preferences.getULong64(Keys::Session::breakReg, 0));
    // The break page stamps this as well, while it is up.
    if (box.onBreak && times.breakStart != 0) times.breakLast = nowMs;
    noteTimeLeft(times, nowMs);
    const bool stored = storeTimes(before, times);
    preferences.end();
    if (restarted) {
        ESP_LOGW(OWNER_SESSION_TAG,
                 "The clock went back: the owner's session goes on with the "
                 "time that was left");
    }
    if (!stored) {
        ESP_LOGE(OWNER_SESSION_TAG,
                 "Could not write down the time left; trying again");
    }
    return stored;
}

// --- What a command changes ---

bool storeOfferLocked(const Request &offer, const Stored &box) {
    if (!setAsideLocked(box)) return false;
    preferences.begin(Keys::owner);
    String app = preferences.getStoredString(Keys::Owner::name);
    preferences.end();
    if (app.length() == 0) app = kUnnamedApp;
    // Who the box says it is from. A name with nothing the screen can draw
    // counts as none.
    const std::string requestedBy =
        offerText::clean(std::string(offer.requestedBy));

    preferences.begin(Keys::session, false);
    preferences.clear();
    bool stored =
        preferences.putString(Keys::Session::ownerApp, app) > 0 &&
        preferences.putString(Keys::Session::sessionId, offer.id) > 0 &&
        preferences.putString(Keys::Session::requestedBy,
                              requestedBy.empty() ? app.c_str()
                                                  : requestedBy.c_str()) > 0 &&
        (offer.lockName[0] == '\0' ||
         preferences.putString(Keys::Session::lockName, offer.lockName) > 0) &&
        preferences.putULong64(Keys::Session::duration, offer.duration) > 0 &&
        preferences.putBool(Keys::Session::isEUnlock, offer.emergencyUnlock) >
            0 &&
        preferences.putBool(Keys::Session::isBreak, offer.breakEnabled) > 0 &&
        preferences.putULong64(Keys::Session::breakMax, offer.breakMax) > 0 &&
        preferences.putULong64(Keys::Session::breakReg,
                               offer.breakRegularity) > 0 &&
        preferences.putBool(Keys::Session::breakKeyholderOnly,
                            offer.breakKeyholderOnly) > 0 &&
        preferences.putBool(Keys::Session::isTimeDisp, offer.timeDisplay) >
            0 &&
        preferences.putBool(Keys::Session::displayElapsedTime,
                            offer.displayElapsedTime) > 0;
    // Last: this is what makes it an offer.
    stored = stored && preferences.putString(Keys::Session::lockState,
                                             Str::Protocol::PENDING) > 0;
    if (!stored) preferences.clear();
    preferences.end();
    if (!stored) putBackLocked(false);
    return stored;
}

bool storeTimeLocked(const Request &request, std::uint64_t nowMs) {
    preferences.begin(Keys::session, false);
    const Times before = readTimes();
    Times times = before;
    setTimeLeft(times, request.duration, nowMs);
    // The duration goes before the end: an end further away than the duration
    // means that the clock went back (restartAfterClockLoss).
    const bool stored =
        (!request.emergencyUnlock ||
         preferences.putBool(Keys::Session::isEUnlock, true) > 0) &&
        preferences.putULong64(Keys::Session::duration, request.duration) >
            0 &&
        storeTimes(before, times);
    preferences.end();
    return stored;
}

bool storeStateLocked(const char *state) {
    preferences.begin(Keys::session, false);
    const bool stored =
        preferences.putString(Keys::Session::lockState, state) > 0;
    preferences.end();
    return stored;
}

// The offer is gone. The wearer's own lock, started while the offer was being
// stored, goes on (holderOf). Its end stays then, and of the offer everything
// goes that would change how that lock looks: what makes it an offer first,
// and the mark last, so that the next start can finish an interrupted removal
// (checkAtStart).
bool closeOfferLocked(const Stored &box) {
    if (!box.localPlay) return storeStateLocked(Str::Protocol::ABANDONED);
    preferences.begin(Keys::session, false);
    bool removed = true;
    for (const char *key :
         {Keys::Session::lockState, Keys::Session::sessionId,
          Keys::Session::requestedBy, Keys::Session::lockName,
          Keys::Session::isTimeDisp, Keys::Session::displayElapsedTime,
          Keys::Session::ownerApp}) {
        if (preferences.isKey(key)) removed = preferences.remove(key) && removed;
    }
    preferences.end();
    if (removed) putBackLocked(true);
    return removed;
}

// Everything the owner's session has left behind, but for the wearer's own
// lock beside it.
bool removeLocked(const Stored &box) {
    if (box.localPlay) return closeOfferLocked(box);
    clearSessionLocked();
    putBackLocked(false);
    return true;
}

void finishLocked(const Stored &box, End end) {
    noteLocked(box.id, end);
    if (box.phase == Phase::OFFERED) {
        closeOfferLocked(box);
    } else {
        storeStateLocked(Str::Protocol::COMPLETED);
    }
    ESP_LOGI(OWNER_SESSION_TAG, "The owner's session ended: %s", endText(end));
}

bool storeLocked(const Request &request, const Stored &box,
                 std::uint64_t nowMs) {
    switch (request.action) {
        case Action::OFFER: return storeOfferLocked(request, box);
        case Action::SET_TIME: return storeTimeLocked(request, nowMs);
        // The break page stores the break.
        case Action::BREAK: return true;
        // The break page looks at it, and asks the wearer.
        case Action::BREAK_END:
            return storeStateLocked(Str::Protocol::BREAK_ENDING);
        case Action::UNLOCK: break;
    }
    // The motor tries once more to open a box that holds nothing.
    if (holderOf(box) != Holder::OWNER) return true;
    noteLocked(box.id, End::OWNER);
    // A running session is over when its paddle has opened (paddleOpened).
    return box.phase != Phase::OFFERED || closeOfferLocked(box);
}

}  // namespace

Verdict apply(const Request &request, bool paddleLocked) {
    if (!takePreferences()) return Verdict::STORAGE_BUSY;
    const ClockMark mark = markClock();
    const auto nowMs = static_cast<std::uint64_t>(currentWallClockMs());
    const Stored box = readLocked();
    Verdict verdict = decide(request, box, {nowMs, paddleLocked});
    if (changes(verdict)) {
        if (!storeLocked(request, box, nowMs)) {
            verdict = Verdict::NOT_STORED;
        } else if (request.action == Action::SET_TIME) {
            adoptClockMark(mark);
        }
    }
    xSemaphoreGive(preferencesMutex);
    return verdict;
}

Stored read() {
    if (!takePreferences()) return Stored{};
    const Stored box = readLocked();
    xSemaphoreGive(preferencesMutex);
    return box;
}

bool holdsLocked() {
    // Both are cached, so that asking costs no read of flash.
    String id;
    String state;
    String app;
    if (!preferences.getSessionIdentity(id, state, &app) || app.length() == 0)
        return false;
    const Phase phase = phaseOf(state.c_str());
    return phase == Phase::OFFERED || phase == Phase::RUNNING ||
           preferences.getLockedState();
}

bool storedLocked() { return reportLocked().owners; }

bool holds() {
    if (!takePreferences()) return false;
    const bool held = holdsLocked();
    xSemaphoreGive(preferencesMutex);
    return held;
}

Report reportLocked() {
    Report report;
    String id;
    String state;
    String app;
    if (!preferences.getSessionIdentity(id, state, &app)) return report;
    report.owners = app.length() > 0;
    if (holdsLocked()) report.inUseBy = app;
    return report;
}

bool accept() {
    if (!takePreferences()) return false;
    const ClockMark mark = markClock();
    const std::int64_t nowMs = currentWallClockMs();
    const Stored box = readLocked();
    std::uint64_t end = 0;
    bool accepted =
        box.read && box.byOwner && box.phase == Phase::OFFERED &&
        lockbox::security::localTimerDeadline(nowMs, box.duration, end);
    if (accepted) {
        // The end goes in first and is read back, as for a local timer: this
        // lock must have one. So must the time left, which is all a box that
        // loses its clock has to go by.
        preferences.begin(Keys::session, false);
        accepted =
            preferences.putULong64(Keys::Session::timeLeft, box.duration) >
                0 &&
            preferences.getULong64(Keys::Session::timeLeft, 0) ==
                box.duration &&
            preferences.putULong64(Keys::Session::lockEnd, end) > 0 &&
            preferences.getULong64(Keys::Session::lockEnd, 0) == end &&
            preferences.putULong64(Keys::Session::lockStart,
                                   static_cast<std::uint64_t>(nowMs)) > 0 &&
            preferences.putString(Keys::Session::lockState,
                                  Str::Protocol::LOCKED) > 0;
        preferences.end();
    }
    if (accepted) {
        preferences.begin(Keys::base, false);
        preferences.putBool(Keys::Base::isLocalPlay, false);
        preferences.putBool(Keys::Base::isLocked, true);
        preferences.putBool(Keys::Base::isLockTimer, true);
        preferences.end();
        adoptClockMark(mark);
    }
    xSemaphoreGive(preferencesMutex);
    if (!accepted) {
        ESP_LOGW(OWNER_SESSION_TAG, "The offer could not be accepted");
    }
    return accepted;
}

bool end(End end) {
    // The caller opens the box next, whether or not this is on record; it
    // waits for the settings as Motor::unlock does.
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) return false;
    const bool ended = endLocked(end);
    xSemaphoreGive(preferencesMutex);
    return ended;
}

bool endLocked(End end) {
    const Stored box = readLocked();
    if (!box.read || holderOf(box) != Holder::OWNER) return false;
    // The answer of the wearer, the five minutes an offer has and the owner's
    // commands come from different tasks. Whichever comes first counts: an
    // accepted offer cannot run out any more.
    const bool offered = box.phase == Phase::OFFERED;
    if ((end == End::DECLINED || end == End::TIMEOUT) && !offered) return false;
    if (end == End::TIMER && offered) return false;
    finishLocked(box, end);
    return true;
}

void paddleOpened() {
    // The paddle is open, and that must be on record.
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) return;
    if (holdsLocked() && !preferences.getLockedState()) {
        const Stored box = readLocked();
        // An offer stands for an open box.
        if (box.read && box.phase == Phase::RUNNING) {
            finishLocked(box, same(box.id, box.lastId) ? box.lastEnd
                                                       : End::OWNER);
        }
    }
    xSemaphoreGive(preferencesMutex);
}

bool tidy() {
    if (!takePreferences()) return false;
    bool asksDashboard = false;
    if (dropEndedLocked()) {
        preferences.begin(Keys::base);
        asksDashboard = preferences.getBool(Keys::Base::isPaired, false);
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    return asksDashboard;
}

bool dropEndedLocked() {
    const Stored box = readLocked();
    if (!box.read || !box.byOwner || holderOf(box) == Holder::OWNER)
        return false;
    removeLocked(box);
    return !box.localPlay;
}

bool dropLocked() {
    const Stored box = readLocked();
    if (!box.read) return false;
    if (!box.byOwner) return true;
    if (box.locked) return false;
    return removeLocked(box);
}

void allowEmergencyUnlockLocked() {
    if (!holdsLocked()) return;
    preferences.begin(Keys::session, false);
    if (!preferences.getBool(Keys::Session::isEUnlock, true))
        preferences.putBool(Keys::Session::isEUnlock, true);
    preferences.end();
}

void checkAtStart() {
    xSemaphoreTake(preferencesMutex, portMAX_DELAY);
    const Stored box = readLocked();
    const bool ownersSession = box.read && holderOf(box) == Holder::OWNER;
    // The end is on record, but the box did not get as far as acting on it.
    const bool noted = same(box.id, box.lastId);
    if (ownersSession && box.phase == Phase::OFFERED) {
        // It goes on the screen again, unless it was on its way out.
        if (noted) removeLocked(box);
    } else if (ownersSession && box.locked) {
        settleTimes(box, static_cast<std::uint64_t>(currentWallClockMs()));
    } else if (ownersSession) {
        // Accepted without getting as far as the lock, or opened.
        if (!noted) noteLocked(box.id, End::DECLINED);
        removeLocked(box);
    } else if (box.read && box.byOwner) {
        removeLocked(box);
    } else if (box.read) {
        putBackLocked(box.localPlay);
    }
    xSemaphoreGive(preferencesMutex);
}

bool moveTimesLocked(const std::int64_t *jumpsMs, std::size_t count,
                     bool madeInThisRun, bool &moved) {
    moved = false;
    preferences.begin(Keys::session, false);
    const Times before = readTimes();
    Times times = before;
    for (std::size_t i = 0; i < count; i++) {
        moved |= correctTimes(times, jumpsMs[i], madeInThisRun);
    }
    noteTimeLeft(times, static_cast<std::uint64_t>(currentWallClockMs()));
    const bool stored = storeTimes(before, times);
    preferences.end();
    if (!stored) {
        ESP_LOGE(OWNER_SESSION_TAG, "Could not move the end of the session");
        return false;
    }
    if (moved) {
        ESP_LOGI(OWNER_SESSION_TAG, "Moved the end of the session: %llu -> %llu",
                 static_cast<unsigned long long>(before.lockEnd),
                 static_cast<unsigned long long>(times.lockEnd));
    }
    return true;
}

bool keepsTime() {
    // Without the settings it may be: the box only wakes once too often then.
    if (!takePreferences()) return true;
    const bool keeps = holdsLocked() && preferences.getLockedState();
    xSemaphoreGive(preferencesMutex);
    return keeps;
}

bool missesClockLocked() {
    if (!holdsLocked()) return false;
    preferences.begin(Keys::session);
    // Only a box that had the time gets its end back when it is online.
    const bool misses = preferences.getULong64(Keys::Session::keptEnd, 0) != 0;
    preferences.end();
    return misses;
}

bool noteTime() {
    if (!takePreferences()) return false;
    const Stored box = readLocked();
    const bool noted =
        box.read &&
        (!box.locked || holderOf(box) != Holder::OWNER ||
         settleTimes(box, static_cast<std::uint64_t>(currentWallClockMs())));
    xSemaphoreGive(preferencesMutex);
    return noted;
}

void serviceTime() {
    static std::uint32_t lookedAt = millis();
    static std::uint32_t waitMs = kNoteAgainMs;
    if (static_cast<std::uint32_t>(millis() - lookedAt) < waitMs) return;
    lookedAt = millis();
    waitMs = noteTime() ? kNoteEveryMs : kNoteAgainMs;
}

}  // namespace ownerSession

#endif  // LKBX_OWNER
