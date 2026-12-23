#include "services/serialIdentity.h"
#include "board.h"

#include <Arduino.h>

#include "../constants/Pins.h"
#include "../tasks/TaskParams.h"
#include "bluetoothOnly.h"
#include "display.h"
#include "doze.h"
#include "driver/rtc_io.h"
#include "encoder.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "http_worker.h"
#include "hardwareHealth.h"
#include "ina.h"
#include "lastInteraction.h"
#include "localEnds.h"
#include "magnetics.h"
#include "nimble.h"
#include "owner.h"
#include "radHil.h"
#include "services/helpers/initMQTT.h"
#include "settings.h"
#include "sleep.h"
#include "state/LKBX.h"
#include "structs/Version.h"
#include "ui/statusBar.h"
#include "utils/psram.h"
#include "wm.h"

void initPinConfig() {
    bool switchPins = false;

    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::base);
        switchPins = preferences.getBool(Keys::Base::isButtonInverted, false);
        preferences.end();
        xSemaphoreGive(preferencesMutex);
    }

    if (switchPins) {
        Pins::MOTOR::A = 12;
        Pins::Buttons::buttonEnter = 46;
    }
}

void initMotorGPIO() {
    pinMode(48, OUTPUT);
    digitalWrite(48, HIGH);
    delay(50);

    // The motor is off until the state machine restores the stored lock. A
    // restart that is not a power cycle keeps the levels the pins last had,
    // so a restart in the middle of a movement would otherwise leave the
    // motor driven until the first movement of this boot. The level is set
    // before the pin becomes an output.
    const int motorPins[] = {Pins::MOTOR::A, 38, Pins::MOTOR::B, 3};
    for (const int pin : motorPins) {
        digitalWrite(pin, LOW);
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
}

void initPowerDetect() {
    rtc_gpio_deinit(gpio_num_t(Pins::Power::usbDetect));
    pinMode(Pins::Power::usbDetect, INPUT);

    attachInterrupt(
        digitalPinToInterrupt(Pins::Power::usbDetect),
        []() { setNotIdleISR(); }, CHANGE);
}

void initServices() {
    // Before Bluetooth answers anyone: a box that did not know its owner yet
    // would take unsigned requests.
    if (lockbox::security::kOwnerControlEnabled) boxOwner::load();
    bluetoothOnly::load();
    // Before anything can set the clock.
    ownerSession::checkAtStart();
    localEnds::checkAtStart();
    initNimble(lkbx);

    initWM();
    if (!bluetoothOnly::on()) initHttpWorker();
}

void serviceLegacyBle() { serviceLegacyBleQueue(); }

void initButtonGPIO() {
    rtc_gpio_deinit(gpio_num_t(Pins::Buttons::buttonBack));
    rtc_gpio_deinit(gpio_num_t(Pins::Buttons::buttonEnter));
}

void initBoard() {
#if (defined(RAD_HIL_VARIANT) || defined(VERSIONDEV)) && ARDUINO_USB_MODE && ARDUINO_USB_CDC_ON_BOOT
    // Reserve room for a complete health frame plus simultaneous task logs
    // before HWCDC starts its interrupt handler. The 256-byte default can
    // exhaust its queue during a burst and drop part of a record.
#ifdef VERSIONDEV
    constexpr size_t txBytes = 4096; // A full worst-case RLE screen row plus logs.
#else
    constexpr size_t txBytes = kRadHilConsoleBytes;
#endif
    if (Serial.setTxBufferSize(txBytes) != txBytes) abort();
    Serial.setTxTimeoutMs(1000);
#endif
    configureSerialIdentityUsb();
    Serial.begin(115200);
    startSerialIdentity();
    initSerialWake();
    delay(500);
    hardwareHealthBoot();

    initLockboxPsram();

    initVersionString();
    initPinConfig();
    doze::forgetPresses();
    initDisplay();
    initMotorGPIO();
    initPowerDetect();
    initMagnetics();
    initEncoder();
    initINA();
    initServices();
    initButtonGPIO();
    // The idle task goes on with it.
    statusBar::update();
}
