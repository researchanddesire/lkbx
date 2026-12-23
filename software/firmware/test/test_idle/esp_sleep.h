#pragma once
#include "sleep_fakes.h"
using gpio_num_t = int;
constexpr int ESP_OK = 0;
constexpr int ESP_EXT1_WAKEUP_ANY_HIGH = 1;
inline int esp_sleep_enable_ext0_wakeup(int pin, int level) {
    sleepFake.button = pin;
    sleepFake.buttonLevel = level;
    return sleepFake.wakeError ? -1 : ESP_OK;
}
inline int esp_sleep_enable_ext1_wakeup(uint64_t mask, int) {
    sleepFake.powerMask = mask;
    return sleepFake.wakeError ? -1 : ESP_OK;
}
inline int esp_sleep_enable_timer_wakeup(uint64_t us) {
    sleepFake.timerUs = us;
    return sleepFake.wakeError ? -1 : ESP_OK;
}
constexpr int ESP_SLEEP_WAKEUP_EXT0 = 2;
constexpr int ESP_SLEEP_WAKEUP_EXT1 = 3;
constexpr int ESP_SLEEP_WAKEUP_TIMER = 4;
inline int esp_sleep_get_wakeup_cause() { return sleepFake.wakeCause; }
inline void esp_deep_sleep_start() { ++sleepFake.deepSleeps; }
