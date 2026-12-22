#ifndef LOCKBOX_PRESS_PAIR_H
#define LOCKBOX_PRESS_PAIR_H

#include <stdint.h>

// Two quick presses of a button have always counted as one: the button
// library waited 400 ms after every release for a second press, and a second
// press did what a single one does. So every press was answered 400 ms late,
// for a gesture that does nothing of its own.
//
// Now a press is answered as soon as the button is let go, and the second
// press of a quick pair is left out here instead. That still matters: the
// first press has already changed the page, and a second one that got through
// would press Enter on the new page, which on the timer page locks the box.
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_press_pair.
class PressPair {
  public:
    // A press that begins this soon after the last one was let go belongs to
    // it (the button library's own click time).
    static constexpr uint32_t kPairMs = 400;

    // The button went down.
    void down(uint32_t nowMs) {
        second_ = released_ && static_cast<uint32_t>(nowMs - releasedMs_) < kPairMs;
    }

    // The button was let go after a short press. True when the press counts.
    // The press after a pair counts again, so fast pressing gives one press
    // for every two, as it always has.
    bool counts(uint32_t nowMs) {
        const bool second = second_;
        second_ = false;
        released_ = !second;
        releasedMs_ = nowMs;
        return !second;
    }

  private:
    uint32_t releasedMs_ = 0;
    bool released_ = false;
    bool second_ = false;
};

#endif  // LOCKBOX_PRESS_PAIR_H
