#!/usr/bin/env python3
"""One task at a time reads the battery and motor sensor.

The Arduino core's Wire library notes that a reading has begun and only then
whose it is. A second task that looks in between gives back a lock it does not
hold, and the box restarts (rad-app#3623, Test Rig: the watch of a motor movement
and the Bluetooth telemetry). So `PowerSensor` lets one call in at a time, and
nothing else uses the library. This runs the firmware's own file with one
thread for each of its calls.
"""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"

STAND_INS = {
    "Wire.h": """
#pragma once
struct TwoWire { bool begin(int, int) { return true; } };
inline TwoWire Wire;
""",
    "Adafruit_INA219.h": """
#pragma once
#include <atomic>
#include <chrono>
#include <thread>
#include "Wire.h"
// Counts how many threads are inside the library at once.
struct Adafruit_INA219 {
    static inline std::atomic<int> inside{0}, most{0}, calls{0};
    float message() {
        const int now = ++inside;
        for (int seen = most; now > seen && !most.compare_exchange_weak(seen, now);) {}
        std::this_thread::sleep_for(std::chrono::microseconds(50));
        --inside;
        return static_cast<float>(++calls);
    }
    bool begin(TwoWire*) { return message() > 0; }
    void powerSave(bool) { message(); }
    float getBusVoltage_V() { return message(); }
    float getCurrent_mA() { return message(); }
    float getPower_mW() { return message(); }
};
""",
    "freertos/FreeRTOS.h": """
#pragma once
#include <mutex>
constexpr unsigned portMAX_DELAY = 0xffffffff;
constexpr int pdTRUE = 1;
""",
    "freertos/semphr.h": """
#pragma once
#include "FreeRTOS.h"
using SemaphoreHandle_t = std::mutex*;
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new std::mutex; }
inline int xSemaphoreTake(SemaphoreHandle_t mutex, unsigned) { @TAKE@ return pdTRUE; }
inline int xSemaphoreGive(SemaphoreHandle_t mutex) { @GIVE@ return pdTRUE; }
""",
    "main.cpp": """
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGE(...) ((void)0)
#include <cstdio>
#include <vector>
inline void delay(int) {}
#include "services/ina.cpp"
int main() {
    initINA();
    if (!inaReady) return 2;
    std::vector<std::thread> tasks;
    const auto repeat = [&tasks](auto call) {
        tasks.emplace_back([call] { for (int i = 0; i < 100; i++) call(); });
    };
    repeat([] { ina.getBusVoltage_V(); });
    repeat([] { ina.getCurrent_mA(); });
    repeat([] { ina.getPower_mW(); });
    repeat([] { ina.powerSave(true); });
    repeat([] { ina.begin(&Wire); });
    for (auto &task : tasks) task.join();
    std::printf("%d calls, at most %d at once\\n", Adafruit_INA219::calls.load(),
                Adafruit_INA219::most.load());
    return Adafruit_INA219::most == 1 ? 0 : 1;
}
""",
}


def run(take="mutex->lock();", give="mutex->unlock();"):
    with tempfile.TemporaryDirectory() as directory:
        folder = Path(directory)
        (folder / "freertos").mkdir()
        for name, text in STAND_INS.items():
            (folder / name).write_text(
                text.replace("@TAKE@", take).replace("@GIVE@", give), encoding="utf-8")
        program = folder / "sensor"
        subprocess.run([
            "c++", "-std=c++17", "-pthread", f"-I{folder}", f"-I{FIRMWARE / 'src'}",
            str(folder / "main.cpp"), "-o", str(program)], check=True)
        return subprocess.run([str(program)], capture_output=True, text=True, timeout=20)


class PowerSensorTests(unittest.TestCase):
    def test_one_call_at_a_time(self):
        result = run()
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_the_stand_in_notices_two_calls_at_once(self):
        result = run(take="(void)mutex;", give="(void)mutex;")
        self.assertEqual(result.returncode, 1, result.stdout)

    def test_nothing_else_uses_the_bus_or_the_library(self):
        found = set()
        for folder in ("src", "lib"):
            for path in (FIRMWARE / folder).rglob("*"):
                if path.suffix not in {".h", ".hpp", ".cpp", ".inc"}:
                    continue
                text = re.sub(r"//[^\n]*|/\*.*?\*/", "", path.read_text(encoding="utf-8"),
                              flags=re.S)
                if re.search(r"\bAdafruit_INA219\b|\bWire\b|\bTwoWire\b", text):
                    found.add(path.relative_to(FIRMWARE).as_posix())
        self.assertEqual(found, {"src/services/ina.h", "src/services/ina.cpp"})


if __name__ == "__main__":
    unittest.main()
