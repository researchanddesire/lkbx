#pragma once

#include <cstddef>
#include <cstdint>

// Waits until everything written to the USB console has left its queue
// (services/radHil.cpp, rig builds only; rad-app#2961).
//
// The driver can stop sending with a reader on the other end: it takes the PC
// for gone when a few of its time marks are missed, and then only the next write
// starts it again. A queue that has not moved for kStillMs is therefore started
// again by the wait itself.
//
// With no reader the queue never empties. Such a wait ends after kLimitMs, and
// the ones after it do not wait again until the queue has been seen empty: a box
// without a cable is held up once, not at every record.
class ConsoleDrain {
  public:
    static constexpr uint32_t kLimitMs = 500;
    static constexpr uint32_t kStillMs = 20;

    // `room` returns the free bytes of the queue, `pause` lets a millisecond
    // pass, `restart` has the driver send again. True when the queue is empty.
    template <typename Room, typename Pause, typename Restart>
    bool wait(size_t capacity, Room&& room, Pause&& pause, Restart&& restart) {
        size_t before = 0;
        uint32_t still = 0;
        for (uint32_t waited = 0;; ++waited) {
            const size_t now = room();
            if (now >= capacity) {
                stalled_ = false;
                return true;
            }
            if (stalled_ || waited >= kLimitMs) {
                stalled_ = true;
                return false;
            }
            still = now == before ? still + 1 : 0;
            before = now;
            if (still >= kStillMs) {
                still = 0;
                restart();
            }
            pause();
        }
    }

  private:
    bool stalled_ = false;
};
