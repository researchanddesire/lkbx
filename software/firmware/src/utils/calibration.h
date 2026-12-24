#ifndef LOCKBOX_CALIBRATION_H
#define LOCKBOX_CALIBRATION_H

// What a calibration tells about a box.
//
// Boxes differ in two ways, and each has a stored setting: which way their
// motor turns (isMotorInverted), and which of two pins their right button is
// on (isButtonInverted, Pins::setButtonSwapped). Calibration tries both: it
// waits for a press of the right button, then drives the paddle to locked and
// to open and looks after each movement.
//
// It tries them with the settings the box has. So the result says whether
// those settings are right, and not what they are. On a calibrated box whose
// motor turns the other way round, the paddle does close at "lock", because
// the setting already makes up for the motor. Taking that for a motor that
// turns the usual way lost the setting: Calibrate on an error page turned such
// a box round, and calibrating it once more turned it back (rad-app#3772).
//
// No Arduino dependencies, so it is unit-tested natively. See
// test/test_calibration.

namespace calibration {
    struct MotorResult {
        bool inverted;
        // False when the two movements did not go opposite ways, which says
        // nothing about the direction: the paddle is stuck, or a sensor is.
        bool calibrated;
    };

    // `inverted` is the setting the two movements ran with.
    constexpr MotorResult judgeMotor(bool inverted, bool closedByLock,
                                     bool openedByUnlock) {
        if (closedByLock && openedByUnlock) return {inverted, true};
        if (!closedByLock && !openedByUnlock) return {!inverted, true};
        return {inverted, false};
    }

    // `swapped` is the setting the two pins have while the press is awaited.
    constexpr bool judgeButton(bool swapped, bool pressedOnMotorPin) {
        return pressedOnMotorPin ? !swapped : swapped;
    }
}  // namespace calibration

#endif  // LOCKBOX_CALIBRATION_H
