#ifndef LOCKBOX_OWNER_SESSION_RULES_H
#define LOCKBOX_OWNER_SESSION_RULES_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Sessions the owner's app starts over Bluetooth (protocol/lkbx-owner-v1.json
// in RadBLE, "session" and "status"): who is in charge of the box, what the
// owner may do now, what the status says, and what a lost clock does to the
// time left. services/ownerSession.h reads and writes the flash behind it.
//
// The first session wins, and only the one who started it changes or ends it.
// While the box holds a session from the dashboard or one the wearer started,
// the owner can only read. While it holds the owner's, the dashboard's word
// for the box is not applied.
//
// No Arduino dependencies, so it is unit-tested on the host
// (test_owner_session).
namespace ownerSession {

constexpr std::uint64_t kSecondMs = 1000ULL;
constexpr std::uint64_t kMinuteMs = 60 * kSecondMs;
constexpr std::uint64_t kDayMs = 24 * 60 * kMinuteMs;

// The limits of the contract.
constexpr std::uint64_t kDurationMinMs = kMinuteMs;
constexpr std::uint64_t kDurationMaxMs = 365 * kDayMs;
// While the wearer has no emergency unlock.
constexpr std::uint64_t kLockedInMaxMs = 7 * kDayMs;
constexpr std::uint64_t kBreakMinMs = kMinuteMs;
constexpr std::uint64_t kBreakMaxMs = kDayMs;
// When the offer does not say. It also counts for the breaks that only the
// owner starts.
constexpr std::uint64_t kBreakDefaultMs = 30 * kMinuteMs;
constexpr std::uint64_t kBreakRegularityMaxMs = 365 * kDayMs;
constexpr std::size_t kIdChars = 36;
constexpr std::size_t kNameBytes = 32;

enum class Action : std::uint8_t { OFFER, SET_TIME, BREAK, BREAK_END, UNLOCK };

// One owner.session command, as parse() (ownerSessionRequest.h) found it.
struct Request {
    Action action = Action::OFFER;
    char id[kIdChars + 1] = "";
    // offer: from the moment the wearer accepts. setTime: from now.
    std::uint64_t duration = 0;
    // offer: whether the wearer can open the box in an emergency. setTime:
    // true switches that on.
    bool emergencyUnlock = false;
    bool breakEnabled = false;
    std::uint64_t breakMax = kBreakDefaultMs;
    std::uint64_t breakRegularity = 0;
    bool breakKeyholderOnly = false;
    bool timeDisplay = true;
    bool displayElapsedTime = false;
    char lockName[kNameBytes + 1] = "";
    char requestedBy[kNameBytes + 1] = "";
};

// 2000-01-01. A clock that was never set counts up from 1970.
constexpr std::uint64_t kSetClockFromMs = 946684800000ULL;

// Whether two times are from the same kind of clock. The end and the clock are
// not for a moment when the box gets its time: the clock is at a real date
// then, and the end still counts from 1970 until it has followed.
inline bool sameClock(std::uint64_t a, std::uint64_t b) {
    return (a >= kSetClockFromMs) == (b >= kSetClockFromMs);
}

inline bool timeIsUp(std::uint64_t lockEnd, std::uint64_t nowMs) {
    return lockEnd <= nowMs && sameClock(lockEnd, nowMs);
}

// How the owner's last session ended. The numbers are stored with its id
// (owner/lastSession), so they stay as they are.
enum class End : std::uint8_t {
    NONE = 0,
    DECLINED = 1,   // the wearer declined the offer
    TIMEOUT = 2,    // nobody answered it
    TIMER = 3,      // the time was up and the box opened
    OWNER = 4,      // the owner unlocked it or withdrew the offer
    EMERGENCY = 5,  // the wearer used emergency unlock
};

// What session/lockState says, as far as these rules care.
enum class Phase : std::uint8_t { NONE, OFFERED, RUNNING, ENDED };

inline bool same(const char *a, const char *b) {
    return a != nullptr && b != nullptr && std::strcmp(a, b) == 0;
}

inline Phase phaseOf(const char *lockState) {
    if (same(lockState, "pending")) return Phase::OFFERED;
    if (same(lockState, "locked") || same(lockState, "break") ||
        same(lockState, "break_ending"))
        return Phase::RUNNING;
    if (same(lockState, "abandoned") || same(lockState, "completed"))
        return Phase::ENDED;
    return Phase::NONE;
}

// What flash says about the box, read in one go.
struct Stored {
    // False when it could not be read: then nothing below counts.
    bool read = false;
    // The box has an owner now.
    bool hasOwner = false;

    bool locked = false;
    bool localPlay = false;
    // A break record that stands (utils/heldLock.h).
    bool onBreak = false;
    // The day after an emergency unlock.
    bool lockout = false;

    // The stored session, whoever started it.
    bool byOwner = false;
    Phase phase = Phase::NONE;
    bool breakEnding = false;
    // The dashboard's session an emergency unlock ended, which the dashboard
    // has not cleared yet (utils/emergencyRecord.h).
    bool endedByEmergency = false;
    char id[kIdChars + 1] = "";
    std::uint64_t duration = 0;
    std::uint64_t lockEnd = 0;
    bool emergencyUnlock = true;
    bool timeDisplay = true;
    // The box lost its clock during the session and went on with the time that
    // was left when it last wrote it down.
    bool clockLost = false;

    // The owner's last session that ended.
    char lastId[kIdChars + 1] = "";
    End lastEnd = End::NONE;
};

enum class Holder : std::uint8_t { NOBODY, OWNER, WEARER, DASHBOARD };

inline Holder holderOf(const Stored &box) {
    // The wearer can press Lock while the offer is being stored. The box
    // shows the offer then, and goes on with the wearer's lock when it is
    // declined.
    if (box.byOwner && box.phase == Phase::OFFERED) return Holder::OWNER;
    // Set when the wearer starts a lock, a moment before the box is locked.
    if (box.localPlay) return Holder::WEARER;
    // A box that is still locked for the owner is the owner's to open,
    // whatever else is stored.
    if (box.byOwner) {
        return box.locked || box.phase == Phase::RUNNING ? Holder::OWNER
                                                         : Holder::NOBODY;
    }
    if (box.locked) return Holder::DASHBOARD;
    return (box.phase == Phase::OFFERED || box.phase == Phase::RUNNING) &&
                   box.id[0] != '\0' && !box.endedByEmergency
               ? Holder::DASHBOARD
               : Holder::NOBODY;
}

// What the box is doing besides, for the decision.
struct Now {
    std::uint64_t ms = 0;
    bool paddleLocked = false;
};

enum class Verdict : std::uint8_t {
    GO,             // carry it out
    WITHDRAWN,      // the offer is gone: take it off the screen
    DONE,           // it is so already
    STORAGE_BUSY,   // the stored state could not be read
    NO_OWNER,       // nobody to take commands from
    HELD_BY_OTHER,  // the dashboard's session, or the wearer's own
    OCCUPIED,       // the page on the screen does not take it now
    SESSION_RUNS,   // another offer while the owner's session is not over
    LOCKOUT,        // the day after an emergency unlock
    NO_SESSION,     // not the session the box holds
    NOT_ACCEPTED,   // still an offer
    NOT_ON_BREAK,
    TIME_IS_UP,     // no break any more: the box opens at the press of a button
    TOO_LONG,       // more than seven days without emergency unlock
    NOT_STORED,     // could not be saved, so it was not carried out
};

inline Verdict decide(const Request &request, const Stored &box,
                      const Now &now) {
    if (!box.read) return Verdict::STORAGE_BUSY;
    // Nobody signed the command then, or the owner was removed after its
    // signature was checked.
    if (!box.hasOwner) return Verdict::NO_OWNER;
    const Holder holder = holderOf(box);
    if (holder == Holder::WEARER || holder == Holder::DASHBOARD)
        return Verdict::HELD_BY_OTHER;
    const bool held = holder == Holder::OWNER && same(request.id, box.id);
    const bool over = !held && same(request.id, box.lastId);

    if (request.action == Action::OFFER) {
        // The answer to an offer can get lost, so the same one again is
        // fine, also once it has ended: the status says how.
        if (held || over) return Verdict::DONE;
        if (holder == Holder::OWNER) return Verdict::SESSION_RUNS;
        return box.lockout ? Verdict::LOCKOUT : Verdict::GO;
    }

    if (request.action == Action::UNLOCK) {
        if (held) {
            return box.phase == Phase::OFFERED ? Verdict::WITHDRAWN
                                               : Verdict::GO;
        }
        if (!over) return Verdict::NO_SESSION;
        // The motor may try again when the paddle did not open.
        return holder == Holder::NOBODY && now.paddleLocked ? Verdict::GO
                                                            : Verdict::DONE;
    }

    if (!held) return Verdict::NO_SESSION;
    if (box.phase == Phase::OFFERED) return Verdict::NOT_ACCEPTED;
    switch (request.action) {
        case Action::SET_TIME:
            return !box.emergencyUnlock && !request.emergencyUnlock &&
                           request.duration > kLockedInMaxMs
                       ? Verdict::TOO_LONG
                       : Verdict::GO;
        case Action::BREAK:
            if (box.onBreak) return Verdict::DONE;
            return timeIsUp(box.lockEnd, now.ms) ? Verdict::TIME_IS_UP
                                                 : Verdict::GO;
        case Action::BREAK_END:
            if (!box.onBreak) return Verdict::NOT_ON_BREAK;
            return box.breakEnding ? Verdict::DONE : Verdict::GO;
        default: return Verdict::NO_SESSION;
    }
}

// Whether the command changes anything: a command that is repeated does not.
inline bool changes(Verdict verdict) {
    return verdict == Verdict::GO || verdict == Verdict::WITHDRAWN;
}

inline bool succeeded(Verdict verdict) {
    return changes(verdict) || verdict == Verdict::DONE;
}

// The error code of the contract, and a sentence for whoever reads the log of
// the app.
inline const char *code(Verdict verdict) {
    switch (verdict) {
        case Verdict::GO:
        case Verdict::WITHDRAWN:
        case Verdict::DONE: return "";
        case Verdict::STORAGE_BUSY:
        case Verdict::HELD_BY_OTHER:
        case Verdict::OCCUPIED: return "busy";
        case Verdict::TOO_LONG: return "invalid_value";
        case Verdict::NOT_STORED: return "storage_failed";
        default: return "invalid_state";
    }
}

inline const char *message(Verdict verdict) {
    switch (verdict) {
        case Verdict::GO:
        case Verdict::WITHDRAWN:
        case Verdict::DONE: return "";
        case Verdict::STORAGE_BUSY:
            return "Could not read the lock state; try again";
        case Verdict::NO_OWNER: return "This Lockbox has no owner";
        case Verdict::HELD_BY_OTHER:
            return "The box holds a session that is not the owner's";
        case Verdict::OCCUPIED:
            return "The box is busy; open its home menu and try again";
        case Verdict::SESSION_RUNS:
            return "The owner's last session has not ended";
        case Verdict::LOCKOUT:
            return "No new session within a day of an emergency unlock";
        case Verdict::NO_SESSION: return "The box holds no such session";
        case Verdict::NOT_ACCEPTED:
            return "The wearer has not accepted the session yet";
        case Verdict::NOT_ON_BREAK: return "The box is not on a break";
        case Verdict::TIME_IS_UP: return "The time is up; unlock instead";
        case Verdict::TOO_LONG:
            return "At most 7 days while emergency unlock is off";
        case Verdict::NOT_STORED: return "Could not save the change";
    }
    return "Refused";
}

// --- What the dashboard has not heard yet ---

// A session of the dashboard's that ended on this box: the wearer declined
// it, or opened the box at the end of its time. The box repeats its report
// until the dashboard clears the session (utils/decisionReport.h), however
// long that takes, and does not take the session up again (boxEndedSession).
// An offer of the owner takes its place in flash, so the box sets it aside
// for as long, and puts it back when the owner's session is over.
struct Aside {
    bool completed = false;  // or declined
    std::uint64_t lockStart = 0;
    std::uint64_t lockEnd = 0;
    char id[kIdChars + 1] = "";
};

// In one text, because flash takes each write as a whole or not at all.
constexpr std::size_t kAsideTextBytes = 1 + 20 + 1 + 20 + 1 + kIdChars + 1;

inline void writeAside(const Aside &aside, char (&text)[kAsideTextBytes]) {
    std::snprintf(text, sizeof(text), "%c%llu,%llu,%s",
                  aside.completed ? 'c' : 'd',
                  static_cast<unsigned long long>(aside.lockStart),
                  static_cast<unsigned long long>(aside.lockEnd), aside.id);
}

inline bool readAside(const char *text, Aside &aside) {
    if (text == nullptr || (text[0] != 'c' && text[0] != 'd')) return false;
    aside.completed = text[0] == 'c';
    char *next = nullptr;
    aside.lockStart = std::strtoull(text + 1, &next, 10);
    if (*next != ',') return false;
    aside.lockEnd = std::strtoull(next + 1, &next, 10);
    if (*next != ',') return false;
    std::snprintf(aside.id, sizeof(aside.id), "%s", next + 1);
    return aside.id[0] != '\0';
}

// --- The status ---

enum class State : std::uint8_t {
    OPEN,
    OFFERED,
    LOCKED,
    BREAK,
    READY,
    LOCKOUT,
    IN_USE,
};

inline State stateOf(const Stored &box, std::uint64_t nowMs) {
    switch (holderOf(box)) {
        case Holder::WEARER:
        case Holder::DASHBOARD: return State::IN_USE;
        case Holder::NOBODY: return box.lockout ? State::LOCKOUT : State::OPEN;
        case Holder::OWNER: break;
    }
    if (box.phase == Phase::OFFERED) return State::OFFERED;
    if (box.onBreak) return State::BREAK;
    return timeIsUp(box.lockEnd, nowMs) ? State::READY : State::LOCKED;
}

inline const char *stateText(State state) {
    switch (state) {
        case State::OPEN: return "open";
        case State::OFFERED: return "offered";
        case State::LOCKED: return "locked";
        case State::BREAK: return "break";
        case State::READY: return "ready";
        case State::LOCKOUT: return "lockout";
        case State::IN_USE: return "in_use";
    }
    return "open";
}

inline const char *endText(End end) {
    switch (end) {
        case End::NONE: return "";
        case End::DECLINED: return "declined";
        case End::TIMEOUT: return "timeout";
        case End::TIMER: return "timer";
        case End::OWNER: return "owner";
        case End::EMERGENCY: return "emergency";
    }
    return "";
}

struct Sensors {
    bool paddleLocked = false;
    bool backplateClosed = false;
};

// The longest status, of an offer that hides nothing. Signed and with the
// longest name of a page around it, twice, it still has to fit a RAD BLE
// answer (services/rad_ble.cpp).
constexpr std::size_t kStatusTextChars = 182;
constexpr std::size_t kStatusTextBytes = kStatusTextChars + 1;

// Writes the status as JSON in the order of the contract. Every text in it is
// one of the words above or an id, which has only letters, digits and "-"
// (parse). Returns its length, 0 when it does not fit.
inline std::size_t writeStatus(const Stored &box, std::uint64_t nowMs,
                               const Sensors &sensors, std::uint32_t event,
                               char *output, std::size_t capacity) {
    const State state = stateOf(box, nowMs);
    const bool held = holderOf(box) == Holder::OWNER;

    // "null" while the session hides its timer: this must not tell it.
    char left[24] = "null";
    if (held && box.timeDisplay) {
        const std::uint64_t ms = state == State::OFFERED ? box.duration
                                 : box.lockEnd > nowMs   ? box.lockEnd - nowMs
                                                         : 0;
        std::snprintf(left, sizeof(left), "%llu",
                      static_cast<unsigned long long>(ms));
    }
    // The wearer can always open a lock of their own, and a box that holds
    // nothing.
    const bool emergency = held || (state == State::IN_USE && !box.localPlay)
                               ? box.emergencyUnlock
                               : true;

    const int length = std::snprintf(
        output, capacity,
        "{\"state\":\"%s\",\"sessionId\":\"%s\",\"paddle\":%s,"
        "\"backplate\":%s,\"left\":%s,\"emergency\":\"%s\",\"clock\":%s,"
        "\"event\":%lu,\"end\":\"%s\"}",
        stateText(state), held ? box.id : box.lastId,
        sensors.paddleLocked ? "true" : "false",
        sensors.backplateClosed ? "true" : "false", left,
        emergency ? "on" : "off", held && box.clockLost ? "false" : "true",
        static_cast<unsigned long>(event),
        endText(held ? End::NONE : box.lastEnd));
    return length > 0 && static_cast<std::size_t>(length) < capacity
               ? static_cast<std::size_t>(length)
               : 0;
}

// --- The clock ---

// The stored times of the owner's session. 0 stands for "not set".
struct Times {
    std::uint64_t lockStart = 0;
    std::uint64_t lockEnd = 0;
    std::uint64_t breakStart = 0;
    std::uint64_t breakLast = 0;
    // What was left until lockEnd when the box last wrote it down
    // (noteTimeLeft). No clock is needed to read it.
    std::uint64_t timeLeft = 0;
    // What the clock took with it: how much of the break the box is on was
    // used before, and when the wait for the next break is over. The second
    // stands in for breakLast, until the next break.
    std::uint64_t breakUsed = 0;
    std::uint64_t breakFrom = 0;
    // The start and end from before the clock was lost, for when the
    // dashboard's time comes back.
    std::uint64_t keptStart = 0;
    std::uint64_t keptEnd = 0;
    bool clockLost = false;
};

// How often the box writes down the time left while it is awake, and how soon
// it tries again when that failed (services/ownerSession.h serviceTime). A box
// in deep sleep wakes for it as well, less often (utils/timerSleep.h).
constexpr std::uint32_t kNoteEveryMs = 10 * kMinuteMs;
constexpr std::uint32_t kNoteAgainMs = 5 * kSecondMs;

// Called with every change of the end, at every start and every ten minutes.
// Never 0, which would stand for a note that is missing. An end that has not
// followed the clock yet says nothing, so the note stays as it is.
inline void noteTimeLeft(Times &times, std::uint64_t nowMs) {
    if (!sameClock(times.lockEnd, nowMs)) return;
    times.timeLeft = times.lockEnd > nowMs ? times.lockEnd - nowMs : 1;
}

// A note that is missing or cannot be read counts as the whole duration, which
// no session exceeds.
inline std::uint64_t notedTimeLeft(const Times &times,
                                   std::uint64_t durationMs) {
    return times.timeLeft != 0 && times.timeLeft < durationMs ? times.timeLeft
                                                              : durationMs;
}

// Looked at when the box starts: the time left is the smaller of what the clock
// says and what the box last wrote down.
//
// More by the clock means that the clock went back. That is a box that lost all
// power: its clock is at 1970, and an end on a real date would never come. It
// does not know how long it was off, so it goes on with the time from the note,
// and the status says so. A stamp from the future says the same, for a box that
// lost power again before it got as far as a new note. When the time comes
// back, the kept end counts again (correctTimes). A box that started again
// before that was stored has the time, and an end from 1970: the kept end
// counts then too, or the note.
//
// A break the box is on goes on with what was left of it, and so does the wait
// for the next one, which is `breakEveryMs` from the start of the lock or the
// end of the last break.
//
// True when the times changed and have to be stored.
inline bool restartAfterClockLoss(Times &times, std::uint64_t durationMs,
                                  std::uint64_t nowMs,
                                  std::uint64_t breakEveryMs = 0) {
    const std::uint64_t left = notedTimeLeft(times, durationMs);
    const bool tooFar = times.lockEnd > nowMs + left;
    const bool neverSet = nowMs < kSetClockFromMs;
    const bool realEnd = times.lockEnd >= kSetClockFromMs;
    const bool fromTheFuture =
        neverSet && (times.lockStart > nowMs || times.breakStart > nowMs ||
                     times.breakLast > nowMs);
    const bool timeIsBack = !neverSet && !realEnd;
    if (!tooFar && !fromTheFuture && !timeIsBack) return false;
    if (neverSet || timeIsBack) {
        if (realEnd) times.keptEnd = times.lockEnd;
        // A start that lost power half way has kept it already.
        if (realEnd && times.lockStart >= kSetClockFromMs)
            times.keptStart = times.lockStart;
        if (times.breakStart != 0) {
            // Stamped every few seconds of a break, so the difference is what
            // was used of it. Two clocks say nothing: a start that lost power
            // half way had written one of the two.
            if (times.breakLast > times.breakStart &&
                sameClock(times.breakLast, times.breakStart))
                times.breakUsed += times.breakLast - times.breakStart;
            times.breakStart = nowMs;
            times.breakLast = nowMs;
        } else {
            const std::uint64_t from =
                times.breakLast != 0   ? times.breakLast + breakEveryMs
                : times.breakFrom != 0 ? times.breakFrom
                                       : times.lockStart + breakEveryMs;
            // The moment of the note, on the clock the end is from. A wait on
            // another clock was carried over by a start that lost power half
            // way.
            const std::uint64_t noted =
                !sameClock(from, times.lockEnd) ? nowMs
                : times.lockEnd > left          ? times.lockEnd - left
                                                : 0;
            const std::uint64_t wait = from > noted ? from - noted : 0;
            times.breakFrom =
                nowMs + (wait < breakEveryMs ? wait : breakEveryMs);
            times.breakLast = 0;
        }
        times.lockStart = nowMs;
        times.clockLost = neverSet;
    }
    if (timeIsBack && times.keptEnd != 0) {
        times.lockStart = times.keptStart;
        times.lockEnd = times.keptEnd;
        times.keptStart = 0;
        times.keptEnd = 0;
    } else if (tooFar || timeIsBack) {
        times.lockEnd = nowMs + left;
    }
    return true;
}

// The clock was set and jumped by `jumpMs`. A time moves with it when it was
// taken from a clock that was never set, or in this run of the box
// (`madeInThisRun`); a real date from before is right as it is
// (utils/clockCorrection.h has the same rule for a local timer). A real date
// that meets the jump from a clock that was never set has made it already:
// flash took only some of the times when they were moved the first time.
//
// True when the times changed and have to be stored.
inline bool correctTimes(Times &times, std::int64_t jumpMs,
                         bool madeInThisRun) {
    const bool fromNeverSet =
        jumpMs >= static_cast<std::int64_t>(kSetClockFromMs);
    const auto moved = [&](std::uint64_t time) -> std::uint64_t {
        if (time == 0 || (time >= kSetClockFromMs &&
                          (!madeInThisRun || fromNeverSet)))
            return time;
        const std::int64_t result = static_cast<std::int64_t>(time) + jumpMs;
        return result > 0 ? static_cast<std::uint64_t>(result) : 1;
    };
    const Times before = times;
    times.breakStart = moved(times.breakStart);
    times.breakLast = moved(times.breakLast);
    times.breakFrom = moved(times.breakFrom);
    if (times.keptEnd != 0) {
        times.lockStart = times.keptStart;
        times.lockEnd = times.keptEnd;
        times.keptStart = 0;
        times.keptEnd = 0;
        times.clockLost = false;
    } else {
        times.lockStart = moved(times.lockStart);
        times.lockEnd = moved(times.lockEnd);
    }
    return times.lockStart != before.lockStart ||
           times.lockEnd != before.lockEnd ||
           times.breakStart != before.breakStart ||
           times.breakLast != before.breakLast ||
           times.breakFrom != before.breakFrom;
}

// The owner sets the time left to `durationMs`, which has passed parse(). That
// replaces the end from before the clock was lost as well.
inline void setTimeLeft(Times &times, std::uint64_t durationMs,
                        std::uint64_t nowMs) {
    times.lockEnd = nowMs + durationMs;
    times.timeLeft = durationMs;
    times.keptStart = 0;
    times.keptEnd = 0;
    times.clockLost = false;
}

}  // namespace ownerSession

#endif  // LOCKBOX_OWNER_SESSION_RULES_H
