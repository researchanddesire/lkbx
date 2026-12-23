#!/usr/bin/env python3
"""Play the times that only a box's own clock ends with the real
services/bluetoothOnly.cpp.

A box that is switched to Bluetooth only never gets the time back after it has
lost all its power. The preferences are the in-memory fake of
test_settings_cache.py: they outlive a restart, and power can go at any write.
"""
import unittest

from test_clock_correction import ROOT, run_with_firmware_clock

TIMES_TEST = r'''
#include <cassert>
#include <ctime>

#include "Arduino.h"
#include "constants/PerferenceKeys.h"
#include "services/bluetoothOnly.h"
#include "services/owner.h"
#include "services/settings.h"
#include "utils/clockCorrection.h"
#include "utils/trustedClock.h"

bool preferencesBusy = false;
int64_t monotonicUs = 0;
int64_t wallMs = 0;

int lockboxGetTimeOfDay(timeval* tv, void*) {
  tv->tv_sec = wallMs / 1000;
  tv->tv_usec = (wallMs % 1000) * 1000;
  return 0;
}
time_t lockboxTime(time_t* out) {
  const time_t now = wallMs / 1000;
  if (out) *out = now;
  return now;
}

bool boxOwner::hasStoredKey() { return true; }

namespace {
constexpr int64_t kSecond = 1000, kMinute = 60 * kSecond, kHour = 60 * kMinute;
constexpr int64_t kNow = 1797950000000;  // December 2026
// The longest that a note can be out of date while the box is awake.
constexpr int64_t kNoteAge = 11 * kMinute;

void pass(int64_t ms) { wallMs += ms; monotonicUs += ms * 1000; }
void run(int64_t ms) {
  for (; ms > 0; ms -= kMinute) {
    pass(ms < kMinute ? ms : kMinute);
    bluetoothOnly::serviceTimes();
  }
}

// The box starts. A clock of 0 is a full loss of power; otherwise the clock
// went on.
void start(int64_t clockMs) {
  resetClockCorrectionForTest();
  preferences.writesLeft = -1;
  wallMs = clockMs;
  pass(4 * kSecond);
  bluetoothOnly::load();
}

uint64_t stored(const char* space, const char* key) {
  preferences.begin(space);
  const uint64_t value = preferences.getULong64(key, 0);
  preferences.end();
  return value;
}
void set(const char* key, bool value) {
  preferences.begin(Keys::base);
  preferences.putBool(key, value);
  preferences.end();
}
int64_t timerLeft() {
  return static_cast<int64_t>(stored(Keys::session, Keys::Session::lockEnd)) -
         wallMs;
}
int64_t lockoutLeft() {
  return static_cast<int64_t>(stored(Keys::base, Keys::Base::emergencyEnd)) -
         wallMs;
}

void newBox(bool switchedOver) {
  preferences.writesLeft = -1;
  preferences.values.clear();
  if (switchedOver) assert(bluetoothOnly::store(true));
  start(kNow);
  assert(bluetoothOnly::on() == switchedOver);
}
void lockFor(int64_t ms) {
  assert(saveLocalLockTimerDuration(ms));
  set(Keys::Base::isLocked, true);
}
void emergencyUnlock() {
  set(Keys::Base::isLocked, false);
  preferences.begin(Keys::base);
  preferences.putULong64(Keys::Base::emergencyEnd, wallMs + 24 * kHour);
  preferences.putBool(Keys::Base::isEBlocked, true);
  preferences.end();
}

void aTimerGoesOnWithWhatWasLeft() {
  newBox(true);
  lockFor(5 * kHour);
  int64_t before = timerLeft();
  for (int cut = 0; cut < 8; ++cut) {
    run(30 * kMinute);
    assert(timerLeft() == before - 30 * kMinute);
    before = timerLeft();
    start(0);
    assert(timerLeft() >= before && timerLeft() <= before + kNoteAge);
    before = timerLeft();
  }
  // A start whose clock went on leaves the end alone.
  start(wallMs + kMinute);
  assert(timerLeft() == before - kMinute - 4 * kSecond);
}

void theDayAfterAnEmergencyUnlockGoesOnToo() {
  newBox(true);
  emergencyUnlock();
  // Before there is a note at all, it is the whole day.
  start(0);
  assert(lockoutLeft() == 24 * kHour);
  run(20 * kHour);
  start(0);
  assert(lockoutLeft() >= 4 * kHour && lockoutLeft() <= 4 * kHour + kNoteAge);
  run(5 * kHour);
  assert(lockoutLeft() < 0);
  start(0);
  assert(lockoutLeft() <= 0);

  // What was left of that day says nothing about the next one.
  start(kNow);
  emergencyUnlock();
  start(0);
  assert(lockoutLeft() == 24 * kHour);
}

void aNewTimerForgetsTheOneBefore() {
  newBox(true);
  lockFor(kHour);
  run(50 * kMinute);
  lockFor(8 * kHour);
  start(0);
  assert(timerLeft() == 8 * kHour);
}

// The dashboard gives any other box its time back: nothing is touched, and
// nothing is written.
void otherBoxesAreLeftAlone() {
  newBox(false);
  lockFor(5 * kHour);
  emergencyUnlock();
  set(Keys::Base::isLocked, true);
  const auto before = preferences.values;
  run(kHour);
  start(0);
  assert(preferences.values == before);
}

void settingsThatAreBusyAreTriedAgain() {
  for (int more = 0; more < 10; ++more) {
    newBox(true);
    lockFor(5 * kHour);
    preferencesBusy = true;
    run(kHour + more * kMinute);
    preferencesBusy = false;
    run(kMinute);
    const int64_t before = timerLeft();
    start(0);
    assert(timerLeft() == before);
  }
}

// Power goes again at any write of a start without a clock.
void powerGoesAtAnyWrite() {
  for (int writes = 0;; ++writes) {
    newBox(true);
    emergencyUnlock();
    run(4 * kHour);
    lockFor(5 * kHour);
    run(kHour);
    resetClockCorrectionForTest();
    preferences.writesLeft = writes;
    wallMs = 0;
    pass(4 * kSecond);
    bool lost = false;
    try {
      bluetoothOnly::load();
    } catch (const Preferences::PowerLoss&) {
      lost = true;
    }
    start(0);
    assert(timerLeft() >= 4 * kHour && timerLeft() <= 4 * kHour + kNoteAge);
    assert(lockoutLeft() >= 19 * kHour &&
           lockoutLeft() <= 19 * kHour + kNoteAge);
    if (!lost) {
      assert(writes == 4);
      break;
    }
  }
}
}  // namespace

int main() {
  aTimerGoesOnWithWhatWasLeft();
  theDayAfterAnEmergencyUnlockGoesOnToo();
  aNewTimerForgetsTheOneBefore();
  otherBoxesAreLeftAlone();
  settingsThatAreBusyAreTriedAgain();
  powerGoesAtAnyWrite();
}
'''


class BluetoothOnlyTimesTests(unittest.TestCase):
    def test_they_go_on_without_the_clock(self):
        run_with_firmware_clock(
            TIMES_TEST, "-DLKBX_OWNER_CONTROL", "-DLKBX_BLUETOOTH_ONLY_MODE",
            str(ROOT / "src/services/bluetoothOnly.cpp"),
            headers=[("ArduinoJson.h", "#pragma once\nclass JsonObjectConst;\n")])


if __name__ == "__main__":
    unittest.main()
