#pragma once

#include <cstdint>
#include <functional>

// USB host detection also protects benches whose VBUS sense line is absent.
bool sleepPowerConnected();
void initSerialWake();
void enterSleep(uint64_t wakeDelayMs,
                const std::function<void()>& beforeDeepSleep = {});
// The first thing of every start. A box that woke only to write down the time
// left (utils/timerSleep.h kNoteWakeMs) does so and sleeps on, before anything
// touches the motor, the screen or the radio. For every other start it returns.
void sleepOnAfterNote();
