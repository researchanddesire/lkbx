#ifndef LOCKBOX_INA_H
#define LOCKBOX_INA_H

#include <Adafruit_INA219.h>
#include <Wire.h>

#include "constants/Pins.h"

// The INA219 on the I2C bus, which measures the battery and the motor's
// current. One task at a time: a call waits until the one before it is over.
//
// The watch of a motor movement reads it every 50 ms, while the battery icon,
// the state reports and the Bluetooth telemetry read it from other tasks. The
// Arduino core's Wire library cannot tell those tasks apart in the middle of a
// reading: it notes that a reading has begun, and only then whose it is. A task
// that looks in between takes the reading for its own, gives back a lock that
// it does not hold, and the box restarts in the middle of the movement (Test
// Rig, rad-app#3623). So nothing else in the firmware may use Wire or the sensor's
// library (software/scripts/test_power_sensor.py).
class PowerSensor {
  public:
    bool begin(TwoWire *wire);
    void powerSave(bool on);
    float getBusVoltage_V();
    float getCurrent_mA();
    float getPower_mW();

  private:
    Adafruit_INA219 sensor;
};

extern PowerSensor ina;
extern bool inaReady;

void initINA();

#endif  // LOCKBOX_INA_H
