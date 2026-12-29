#!/usr/bin/env python3
"""A box that is calibrated again keeps working, however it is wired.

Boxes differ in which pin their right button is on (board v1.0 has it on
GPIO46, later ones on GPIO12, and the motor's first pin on the other) and in
which way their motor turns. "Calibrate" on an error page used to turn the
second and later kinds of box round at every other press (rad-app#3772). This
runs the firmware's own calibration, motor and start-up code against a modelled
board and calibrates each of the four kinds several times in a row, with a
restart after each.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"

STAND_INS = {
    "Arduino.h": r"""
#pragma once
#include <cstdint>
#include <map>
#include <string>
#define PROGMEM
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
using TaskHandle_t = void*;
using BaseType_t = int;
constexpr int INPUT = 1, OUTPUT = 3, LOW = 0, HIGH = 1;
constexpr int pdTRUE = 1, pdPASS = 1, portTICK_PERIOD_MS = 1;
constexpr unsigned portMAX_DELAY = 0xffffffff;

// The board: a button that pulls its pin low, and a motor between two pins
// that drives the paddle while they differ.
struct Board {
    int button = 12;        // the pin the right button is really on
    int motor = 46;         // the pin the motor is really on
    bool turnsRound = false;  // the motor is fitted the other way round
    bool stuck = false;
    bool closed = false;
    bool pressed = false;
    int polls = 0;          // looks at the button since the last start
    std::map<int, int> level, mode;

    void drive() {
        if (mode[motor] != OUTPUT || mode[45] != OUTPUT || stuck) return;
        if (level[motor] == level[45]) return;
        closed = (level[45] == HIGH) != turnsRound;
    }
};
extern Board board;
struct Restart {};

inline void pinMode(int pin, int mode) { board.mode[pin] = mode; board.drive(); }
inline void digitalWrite(int pin, int level) {
    // Driving the button's pin does nothing but fight its pull-up.
    board.level[pin] = level;
    board.drive();
}
inline int digitalRead(int pin) {
    if (pin == 17 || pin == 18 || pin == 21) return board.closed ? LOW : HIGH;
    if (pin == board.button) return board.pressed ? LOW : HIGH;
    return LOW;
}
inline void vTaskDelay(int ms) {
    // The wearer presses the right button a second into the page.
    if (ms == 250 && ++board.polls == 4) board.pressed = true;
}
inline void delay(int) {}
inline void vTaskDelete(void*) {}
[[noreturn]] inline void esp_restart() { throw Restart{}; }
// No memory for the watch of a movement, so it runs on the caller's task.
template <typename... Rest>
int xTaskCreatePinnedToCore(void (*)(void*), Rest...) { return 0; }
inline int xSemaphoreTake(int, unsigned) { return pdTRUE; }
inline void xSemaphoreGive(int) {}
""",
    "esp_heap_caps.h": r"""
#pragma once
constexpr int MALLOC_CAP_INTERNAL = 0;
inline unsigned heap_caps_get_largest_free_block(int) { return 0; }
inline unsigned heap_caps_get_free_size(int) { return 0; }
""",
    "services/ina.h": r"""
#pragma once
struct PowerSensor { float getCurrent_mA() { return 120; } };
""",
    "services/settings.h": r"""
#pragma once
#include <Arduino.h>
struct LockboxPreferences {
    std::map<std::string, bool> flash;
    void begin(const char*, bool = false) {}
    void end() {}
    bool getBool(const char* key, bool other) {
        return flash.count(key) ? flash[key] : other;
    }
    void putBool(const char* key, bool value) { flash[key] = value; }
    bool getLockedState() { return getBool("isLocked", false); }
};
extern LockboxPreferences preferences;
extern int preferencesMutex;
""",
    "tasks/TaskParams.h": r"""
#pragma once
#include <Arduino.h>
struct TaskParams { const char* name; int stackSize, priority, core; };
namespace Tasks { constexpr TaskParams currentWatch{"currentWatch", 0, 0, 0}; }
namespace TaskHandles { inline TaskHandle_t currentWatch = nullptr; }
""",
    "main.cpp": r"""
#include <cstdio>
#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "constants/Pins.cpp"
#include "motor/Motor.cpp"

Board board;
LockboxPreferences preferences;
int preferencesMutex = 0;
struct LKBX { void calibrateButton(); };
@BUTTON@
@PINS@

int failures = 0;
void check(bool ok, const char* what, int round) {
    if (ok) return;
    ++failures;
    std::printf("button on GPIO%d, motor %s, calibration %d: %s\n", board.button,
                board.turnsRound ? "turned round" : "as usual", round, what);
}

// A start: the pins and the motor come from what is stored.
Motor start() {
    static PowerSensor ina;
    board.pressed = false;
    board.polls = 0;
    board.level.clear();
    board.mode.clear();
    Pins::Buttons::buttonEnter = 12;
    Pins::MOTOR::A = 46;
    initPinConfig();
    board.mode[Pins::MOTOR::A] = board.mode[45] = OUTPUT;
    Motor motor;
    motor.ina = &ina;
    return motor;
}

bool stored(const char* key) { return preferences.getBool(key, false); }

// "Calibrate" on an error page and a press of the right button, up to the
// restart at the end.
void calibrate() {
    Motor motor = start();
    preferences.putBool(Keys::Base::isMotorCalibrated, false);
    preferences.putBool(Keys::Base::isButtonCalibrated, false);
    LKBX().calibrateButton();
    try {
        motor.calibrate();
    } catch (const Restart&) {
        return;
    }
    check(false, "did not restart", 0);
}

void checkThatTheBoxWorks(int round) {
    Motor motor = start();
    check(motor.isCalibrated, "is not calibrated", round);
    motor.lock(false);
    check(board.closed, "does not lock", round);
    motor.unlock(false);
    check(!board.closed, "does not unlock", round);
    board.pressed = true;
    check(digitalRead(Pins::Buttons::buttonEnter) == LOW,
          "does not answer its right button", round);
}

int main() {
    for (const int button : {12, 46}) {
        for (const bool turnsRound : {false, true}) {
            board = Board{};
            board.button = button;
            board.motor = button == 12 ? 46 : 12;
            board.turnsRound = turnsRound;
            preferences.flash.clear();
            for (int round = 1; round <= 5; round++) {
                calibrate();
                check(stored(Keys::Base::isButtonInverted) == (button == 46),
                      "has the wrong button pin stored", round);
                check(stored(Keys::Base::isMotorInverted) == turnsRound,
                      "has the wrong direction stored", round);
                checkThatTheBoxWorks(round);
            }

            // A paddle that cannot move leaves the direction as it was.
            for (const bool closed : {false, true}) {
                board.closed = closed;
                board.stuck = true;
                calibrate();
                check(!stored(Keys::Base::isMotorCalibrated),
                      "passed with a stuck paddle", 6);
                check(stored(Keys::Base::isMotorInverted) == turnsRound,
                      "lost its direction to a stuck paddle", 6);
                board.stuck = false;
                calibrate();
                checkThatTheBoxWorks(7);
            }
        }
    }
    return failures == 0 ? 0 : 1;
}
""",
}


def function(path, start):
    source = (FIRMWARE / path).read_text(encoding="utf-8")
    begin = source.index(start)
    return source[begin:source.index("\n}\n", begin) + 3]


class CalibrationWiringTests(unittest.TestCase):
    def test_every_kind_of_box_still_works_after_each_calibration(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            for name, text in STAND_INS.items():
                (folder / name).parent.mkdir(exist_ok=True)
                (folder / name).write_text(
                    text.replace("@BUTTON@", function("src/state/LKBX.cpp",
                                                      "void LKBX::calibrateButton() {"))
                    .replace("@PINS@", function("src/services/board.cpp",
                                                "void initPinConfig() {")),
                    encoding="utf-8")
            program = folder / "wiring"
            subprocess.run([
                "c++", "-std=c++17", f"-I{folder}", f"-I{FIRMWARE / 'src'}",
                str(folder / "main.cpp"), "-o", str(program)], check=True)
            result = subprocess.run([str(program)], capture_output=True, text=True,
                                    timeout=20)
        self.assertEqual(result.returncode, 0, result.stdout)


if __name__ == "__main__":
    unittest.main()
