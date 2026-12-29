#include "sleep.h"

#include <Arduino.h>
#include <esp_sleep.h>

#include "constants/Pins.h"
#include "display.h"
#include "ina.h"
#include "lastInteraction.h"
#include "localEnds.h"
#include "motor/Motor.h"
#include "ownerSession.h"
#include "utils/idleTarget.h"
#include "utils/savedTimerSleep.h"
#include "utils/timerSleep.h"

// The box sleeps until it has to write down the time left, and this button
// wakes it as well. -1 when the next wake is a start like any other. Only deep
// sleep keeps the value; every other restart sets it back.
//
// RTC_SLOW_ATTR and not RTC_DATA_ATTR, which comes in front of the variables
// ESP-IDF keeps the running clock in: they would move, and a box would start
// an update that is built that way with a clock that reads any date.
RTC_SLOW_ATTR static int noteWakeButton = -1;

static bool keepsTime() {
    return ownerSession::keepsTime() || localEnds::keepsTime();
}

static bool noteTime() {
    const bool noted = ownerSession::noteTime();
    return localEnds::noteTime() && noted;
}

// EXT0 retains the active-low button; EXT1 independently wakes on VBUS. USB
// itself is powered off in deep sleep, so cable insertion must wake through the
// RTC-capable power-sense pin instead. Either one wakes a box at once that
// falls asleep with the button down or the cable in.
static bool armWake(int button, uint64_t wakeDelayMs) {
    return esp_sleep_enable_ext0_wakeup(gpio_num_t(button), 0) == ESP_OK &&
           esp_sleep_enable_ext1_wakeup(1ULL << Pins::Power::usbDetect,
                                        ESP_EXT1_WAKEUP_ANY_HIGH) == ESP_OK &&
           (wakeDelayMs == 0 ||
            esp_sleep_enable_timer_wakeup(wakeDelayMs * 1000ULL) == ESP_OK);
}

bool sleepPowerConnected() {
    return digitalRead(Pins::Power::usbDetect) == HIGH || HWCDC::isPlugged();
}

void initSerialWake() {
    // These callbacks run on the Arduino event task. Do not consume RX bytes:
    // the screen console and other serial clients still need their commands.
    Serial.onEvent([](void*, esp_event_base_t, int32_t event, void*) {
        if (event == ARDUINO_HW_CDC_RX_EVENT ||
            event == ARDUINO_HW_CDC_BUS_RESET_EVENT ||
            event == ARDUINO_HW_CDC_CONNECTED_EVENT) {
            setNotIdle("serial");
        }
    });
}

void enterSleep(uint64_t wakeDelayMs,
                const std::function<void()>& beforeDeepSleep) {
    const auto interaction = lastInteraction;
    auto pseudoSleep = []() {
        // Keep the idle task at pseudo sleep until the next real interaction.
        // On battery it may still progress to deep sleep after the normal delay.
        lastInteraction = millis() - PSEUDO_SLEEP_TIMEOUT;
        idleState = IdleState::PSEUDO_SLEEP;
    };
    if (!deepSleepAllowed(sleepPowerConnected(), wakeDelayMs)) {
        pseudoSleep();
        return;
    }

    const int button = Pins::Buttons::buttonEnter <= 21
                           ? Pins::Buttons::buttonEnter
                           : Pins::Buttons::buttonBack;
    const SleepLeg leg = nextSleepLeg(wakeDelayMs, keepsTime());
    // A note that cannot be written is tried again the next time round.
    if (!armWake(button, leg.wakeAfterMs) || !noteTime()) {
        pseudoSleep();
        return;
    }

    if (beforeDeepSleep) beforeDeepSleep();
    // Power or serial activity can arrive while preparing sleep or publishing.
    if (lastInteraction != interaction) return;
    if (sleepPowerConnected()) {
        pseudoSleep();
        return;
    }

    ledcWrite(0, 0);
    Motor::clear();
    ina.powerSave(true);
    display.writeCommand(ST77XX_SLPIN);

    // Leave the panel reset deasserted until the final check, allowing a late
    // serial/power wake to resume the display without reinitializing it.
    if (sleepPowerConnected() || lastInteraction != interaction) {
        display.writeCommand(ST77XX_SLPOUT);
        delay(120);
        ina.powerSave(false);
        ledcWrite(0, 255);
        setNotIdle("sleep cancelled");
        return;
    }
    pinMode(Pins::Display::TFT_RESET, OUTPUT);
    digitalWrite(Pins::Display::TFT_RESET, LOW);
    noteWakeButton = leg.forNote ? button : -1;
    esp_deep_sleep_start();
}

void sleepOnAfterNote() {
    const int button = noteWakeButton;
    noteWakeButton = -1;
    if (button < 0 || esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER)
        return;
    if (!noteTime()) return;
    const uint64_t wakeDelayMs = savedTimerSleepDelayMs();
    const SleepLeg leg = nextSleepLeg(wakeDelayMs, keepsTime());
    if (!deepSleepAllowed(false, wakeDelayMs) ||
        !armWake(button, leg.wakeAfterMs))
        return;
    if (leg.forNote) noteWakeButton = button;
    esp_deep_sleep_start();
}
