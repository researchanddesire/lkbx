#pragma once

#include <cstddef>
#include <cstdint>

// Waits until everything written to the USB console has left its queue
// (services/radHil.cpp, rig builds only; rad-app#2961).
//
// With no reader on the other end the queue never empties. Such a wait ends
// after kLimitMs, and the ones after it do not wait again until the queue has
// been seen empty: a box without a cable is held up once, not at every record.
class ConsoleDrain {
  public:
    static constexpr uint32_t kLimitMs = 500;

    // `room` returns the free bytes of the queue, `pause` lets a millisecond
    // pass. True when the queue is empty.
    template <typename Room, typename Pause>
    bool wait(size_t capacity, Room&& room, Pause&& pause) {
        for (uint32_t waited = 0;; ++waited) {
            if (room() >= capacity) {
                stalled_ = false;
                return true;
            }
            if (stalled_ || waited >= kLimitMs) {
                stalled_ = true;
                return false;
            }
            pause();
        }
    }

  private:
    bool stalled_ = false;
};
