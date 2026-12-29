#ifndef LOCKBOX_MOTOR_H
#define LOCKBOX_MOTOR_H

#include "Arduino.h"
#include "constants/Pins.h"
#include "services/ina.h"
#include "services/settings.h"

class Motor {
    // A motor must have a ina219 sensor to measure the current

    bool isInverted = false;

  private:
    void watchCurrent();
    // What the current watch does, on its own task or, when that cannot be
    // created, on the caller's.
    void runCurrentWatch();
    void waitForLock(); 
    void waitForUnlock();

    // Task handler for currentWatchTask
    TaskHandle_t currentWatchTaskHandler = nullptr;

  public:
    Motor();

    int lockId = 0;
    uint32_t lockCount = 0;
    uint32_t unlockCount = 0;
    PowerSensor *ina = nullptr;

    void calibrate(bool force = false);
    void syncToState();
    void lock(bool saveState = true);
    void unlock(bool saveState = true);
    static void clear();
    // Whether the motor is switched on, in either direction.
    static bool isDriven();

    // is the device's state locked or unlocked.
    static bool isStateLocked();
    static bool isPaddleLocked();
    static bool isPaddleUnlocked();
    // Whether any of the three paddle sensors sees a magnet. None does when
    // the paddle is all the way open (utils/openedPaddle.h).
    static bool isMagnetAtPaddle();
    bool isCalibrated = false;
};

#endif  // LOCKBOX_MOTOR_H
