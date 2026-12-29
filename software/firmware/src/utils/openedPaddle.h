#ifndef LOCKBOX_OPENED_PADDLE_H
#define LOCKBOX_OPENED_PADDLE_H

#include <mutex>

// What the paddle did while an unlock moved it.
//
// The check after a movement (LKBX::startPreflight) reads the paddle's three
// magnet sensors once, about two seconds after the motor started. A wearer who
// opens the box at once pulls the backplate's magnets past those sensors in
// that very moment, and two sensors that see a magnet are a closed paddle. The
// box then showed "Could not unlock" (E-LOCK-2) after an unlock that had
// worked, pressed the paddle closed on the open box, and kept the session of
// an unlock at the end of its timer (rad-app#4076).
//
// So the paddle is looked at all through the movement, every 50 ms, and the
// check goes by that once the backplate is off. Seen open means that no sensor
// saw a magnet in two looks in a row: the end of the paddle's travel, not a
// place on the way. A paddle that was never seen open stays an error, and so
// does one that reads closed under a backplate that is still on: that box may
// really be shut.
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_opened_paddle.
namespace openedPaddle {

    // Looks in a row without a magnet at any sensor.
    constexpr int kLooks = 2;

    // Used from the task that moves the motor, the current watch and the delay
    // task (the check); every operation holds the mutex.
    class Watch {
      public:
        // The paddle has been told to open. `movement` is the motor's count of
        // movements (Motor::lockId) with this one counted.
        void begin(int movement) {
            std::lock_guard<std::mutex> lock(m);
            opening = movement;
            looks = 0;
        }

        // One look at the sensors. A look during any other movement (one that
        // closes the paddle, or the late end of an older one) says nothing.
        void look(int movement, bool magnetSeen) {
            std::lock_guard<std::mutex> lock(m);
            if (movement != opening || looks >= kLooks) return;
            looks = magnetSeen ? 0 : looks + 1;
        }

        // Whether `movement` is an unlock that opened the paddle.
        bool sawOpen(int movement) const {
            std::lock_guard<std::mutex> lock(m);
            return movement == opening && looks >= kLooks;
        }

      private:
        mutable std::mutex m;
        int opening = -1;
        int looks = 0;
    };

    inline Watch watch;

    // Whether a paddle that reads closed after an unlock is the backplate on
    // its way off. `readsClosed` and `backplateOn` are the sensors now,
    // `opened` is what the watch saw.
    inline bool isBackplatePassing(bool readsClosed, bool backplateOn,
                                   bool opened) {
        return readsClosed && !backplateOn && opened;
    }

}  // namespace openedPaddle

#endif  // LOCKBOX_OPENED_PADDLE_H
