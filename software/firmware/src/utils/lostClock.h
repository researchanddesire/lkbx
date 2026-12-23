#ifndef LOCKBOX_LOST_CLOCK_H
#define LOCKBOX_LOST_CLOCK_H

#include <cstdint>

// A box that has lost all its power starts with its clock at 1970, and stays
// there until the dashboard gives it the time. An end it stored before that is
// decades ahead then, so on a box without Wi-Fi it would never come. These are
// the rules for an end that nobody else can tell the box about again: the one
// of a timer the wearer started on the box, and the one of the day after an
// emergency unlock (services/localEnds.h). A session of the box's owner has
// more times than its end, with rules of its own (utils/ownerSession.h).
//
// No Arduino dependencies, so it is unit-tested on the host (test_lost_clock).
namespace lostClock {

// 2000-01-01. A clock that was never set counts up from 1970.
constexpr std::uint64_t kSetClockFromMs = 946684800000ULL;

// Whether two times are from the same kind of clock. An end and the clock are
// not for a moment when the box gets its time: the clock is at a real date
// then, and the end still counts from 1970 until it has followed.
constexpr bool sameClock(std::uint64_t a, std::uint64_t b) {
    return (a >= kSetClockFromMs) == (b >= kSetClockFromMs);
}

constexpr bool timeIsUp(std::uint64_t endMs, std::uint64_t nowMs) {
    return endMs <= nowMs && sameClock(endMs, nowMs);
}

// The same for a page that counts down. Without an end there is nothing to
// wait for, whatever the clock says.
constexpr bool countedDown(std::uint64_t endMs, std::uint64_t nowMs) {
    return endMs == 0 || timeIsUp(endMs, nowMs);
}

// How often the box writes down what is left while it is awake, and how soon
// it tries again when that failed. A box in deep sleep wakes for it as well,
// less often (utils/timerSleep.h).
constexpr std::uint32_t kNoteEveryMs = 10 * 60 * 1000;
constexpr std::uint32_t kNoteAgainMs = 5 * 1000;

struct End {
    // What the box goes by.
    std::uint64_t atMs = 0;
    // What was left until then when the box last wrote it down. 0 stands for a
    // note that is missing.
    std::uint64_t leftMs = 0;
    // The end from before the clock was lost, for when the time comes back. 0
    // while the clock is not lost.
    std::uint64_t keptMs = 0;
};

// Writes down what is left. Never 0. An end that has not followed the clock
// yet says nothing, so the note stays as it is.
inline void note(End &end, std::uint64_t nowMs) {
    if (!sameClock(end.atMs, nowMs)) return;
    end.leftMs = end.atMs > nowMs ? end.atMs - nowMs : 1;
}

// Looked at when the box starts, and with every new note: puts an end in order
// that the clock has left behind. `wholeMs` is how long it was set for, 0 when
// that is not known. True when the end changed and has to be stored.
//
// Further ahead than what was left means that the clock went back. The box
// does not know how long it was without power, so it goes on with the time
// from the note, and the end moves away by as long as the box was off. A box
// that got the time and started again before the end had followed it takes the
// kept end, or else the note.
inline bool settle(End &end, std::uint64_t wholeMs, std::uint64_t nowMs) {
    if (end.atMs == 0) return false;
    const bool clockSet = nowMs >= kSetClockFromMs;
    const bool realEnd = end.atMs >= kSetClockFromMs;
    std::uint64_t leftMs = end.leftMs;
    if (wholeMs != 0 && (leftMs == 0 || leftMs > wholeMs)) leftMs = wholeMs;

    if (clockSet && !realEnd) {
        // Without a note either, nothing says that there is time left.
        end.atMs = end.keptMs != 0 ? end.keptMs : nowMs + leftMs;
        end.keptMs = 0;
        return true;
    }
    if (clockSet && end.keptMs != 0) {
        // The end is back already, only this was not done with yet.
        end.keptMs = 0;
        return true;
    }
    if (leftMs == 0 || end.atMs <= nowMs + leftMs) return false;
    if (!clockSet && realEnd) end.keptMs = end.atMs;
    end.atMs = nowMs + leftMs;
    return true;
}

// The clock was set and jumped by `jumpMs`. The end from before the clock was
// lost counts again. Any other end moves along when it was taken from a clock
// that was never set, or in this run of the box (`madeInThisRun`); a real date
// from before is right as it is (rad-app#3575). A real date that meets the
// jump from a clock that was never set has made it already.
//
// True when the end changed and has to be stored.
inline bool correct(End &end, std::int64_t jumpMs, bool madeInThisRun) {
    if (end.atMs == 0) return false;
    if (end.keptMs != 0) {
        end.atMs = end.keptMs;
        end.keptMs = 0;
        return true;
    }
    const bool fromNeverSet =
        jumpMs >= static_cast<std::int64_t>(kSetClockFromMs);
    if (end.atMs >= kSetClockFromMs && (!madeInThisRun || fromNeverSet))
        return false;
    const std::int64_t moved = static_cast<std::int64_t>(end.atMs) + jumpMs;
    end.atMs = moved > 0 ? static_cast<std::uint64_t>(moved) : 1;
    return true;
}

}  // namespace lostClock

#endif  // LOCKBOX_LOST_CLOCK_H
