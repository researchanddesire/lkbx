#ifndef LOCKBOX_LOST_CLOCK_H
#define LOCKBOX_LOST_CLOCK_H

#include <stdint.h>

// A box that has lost all its power starts with a clock at 1970, and an end it
// stored before that is decades ahead. The dashboard's time puts the clock
// right again (utils/clockCorrection.h), but never on a box that is switched
// to Bluetooth only (services/bluetoothOnly.h). Such a box writes down now and
// then how much is left, as it does for a session of the owner
// (utils/ownerSession.h), and goes on with that.
//
// No Arduino dependencies, so it is unit-tested natively (test/test_lost_clock).
namespace lostClock {

// How much was left until an end. It counts for that end only: what was left
// of an earlier lock says nothing about a new one.
struct Note {
    uint64_t endMs = 0;
    uint64_t leftMs = 0;
};

constexpr Note note(uint64_t endMs, uint64_t nowMs) {
    return Note{endMs, endMs > nowMs ? endMs - nowMs : 0};
}

// Looked at when the box starts: the smaller of what the clock says and what
// the box wrote down. An end without a note goes by the time it was set for
// (`wholeMs`), or stays when that is not known either (0).
constexpr uint64_t endAfterStart(uint64_t endMs, const Note& noted,
                                 uint64_t wholeMs, uint64_t nowMs) {
    const bool known = noted.endMs == endMs;
    if (!known && wholeMs == 0) return endMs;
    const uint64_t leftMs = known ? noted.leftMs : wholeMs;
    return endMs > nowMs + leftMs ? nowMs + leftMs : endMs;
}

}  // namespace lostClock

#endif  // LOCKBOX_LOST_CLOCK_H
