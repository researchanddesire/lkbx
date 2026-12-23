#include "ina.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "constants/LogTags.h"

PowerSensor ina;
bool inaReady = false;

namespace {

SemaphoreHandle_t sensorMutex = xSemaphoreCreateMutex();

// Holds the sensor for one call. A call is over in a few milliseconds, and in
// 50 ms per message when the bus does not answer, so the wait has no limit.
class SensorTurn {
  public:
    SensorTurn() { xSemaphoreTake(sensorMutex, portMAX_DELAY); }
    ~SensorTurn() { xSemaphoreGive(sensorMutex); }
    SensorTurn(const SensorTurn &) = delete;
    SensorTurn &operator=(const SensorTurn &) = delete;
};

}  // namespace

bool PowerSensor::begin(TwoWire *wire) {
    SensorTurn turn;
    return sensor.begin(wire);
}

void PowerSensor::powerSave(bool on) {
    SensorTurn turn;
    sensor.powerSave(on);
}

float PowerSensor::getBusVoltage_V() {
    SensorTurn turn;
    return sensor.getBusVoltage_V();
}

float PowerSensor::getCurrent_mA() {
    SensorTurn turn;
    return sensor.getCurrent_mA();
}

float PowerSensor::getPower_mW() {
    SensorTurn turn;
    return sensor.getPower_mW();
}

void initINA() {
    // Initialize I2C for INA219
    Wire.begin(Pins::INA::data, Pins::INA::clock);

    #ifdef NO_INA219_INSTALLED
        return;
    #endif

    for (int attempts = 0; attempts < 10; attempts++) {
        if (ina.begin(&Wire)) {
            ina.powerSave(false);
            inaReady = true;
            return;
        }
        ESP_LOGW(INA_TAG, "Failed to find INA219 chip, attempt %d/10", attempts + 1);
        delay(10);
    }

    ESP_LOGE(INA_TAG, "INA219 not found after 10 attempts, battery monitoring disabled");
}
