#ifndef LOCKBOX_MOTOR_WATCH_H
#define LOCKBOX_MOTOR_WATCH_H

// The end of a motor movement: the motor stays powered for up to a second
// more, so the paddle is pressed home against its stop, and is switched off at
// the current limit or when the second is over.
//
// A newer movement takes the motor over, and the watch of the one before then
// ends without touching it. It used to look for that only before each wait of
// 50 ms, and to read the current and switch the motor off after it. A movement
// that began during the wait was switched off as it started: a lock accepted
// about 0.2 s after its offer had opened the paddle did not close it, and the
// box showed E-LOCK-1 (rad-app#3634). So the watch looks after every wait, and
// again after the current was read, right before it switches the motor off.
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_motor_watch.

namespace motorWatch {
    constexpr int kStepMs = 50;
    constexpr int kPressMs = 1000;
    // The average of the last three readings that counts as the stop.
    constexpr float kLimitMilliamps = 50;

    // Watches the movement that `movement()` names now. `wait()` lets kStepMs
    // pass, `milliamps()` reads the motor's current, `switchOff()` takes the
    // power off the motor.
    template <typename Movement, typename Wait, typename Milliamps,
              typename SwitchOff>
    void run(Movement movement, Wait wait, Milliamps milliamps,
             SwitchOff switchOff) {
        const int watched = movement();
        float readings[3] = {0, 0, 0};
        bool isOff = false;

        for (int elapsedMs = 0; elapsedMs < kPressMs; elapsedMs += kStepMs) {
            wait();
            if (movement() != watched) return;
            if (isOff) continue;

            readings[0] = readings[1];
            readings[1] = readings[2];
            readings[2] = milliamps();
            const float average = (readings[0] + readings[1] + readings[2]) / 3;
            if (average <= kLimitMilliamps) continue;

            if (movement() != watched) return;
            switchOff();
            isOff = true;
        }

        if (!isOff) switchOff();
    }
}  // namespace motorWatch

#endif  // LOCKBOX_MOTOR_WATCH_H
