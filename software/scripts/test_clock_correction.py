#!/usr/bin/env python3
"""Play clock corrections with the real clockCorrection.cpp, localEnds.cpp and
settings.cpp.

The preferences are an in-memory fake that outlives a restart, as NVS does;
the wall clock and the monotonic clock are driven by the test.
"""
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_settings_cache import FAKE_PREFERENCES

ROOT = Path(__file__).resolve().parents[1] / "firmware"

FAKE_ARDUINO = r'''
#pragma once
#include "Preferences.h"
#define PROGMEM
#define pdTRUE 1
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY 0x7fffffff
extern bool preferencesBusy;
inline int xSemaphoreTake(void*, int) { return preferencesBusy ? 0 : pdTRUE; }
inline void xSemaphoreGive(void*) {}
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(mux) (void)(mux)
#define portEXIT_CRITICAL(mux) (void)(mux)
#define ESP_LOGI(tag, ...) (void)(tag)
#define ESP_LOGW(tag, ...) (void)(tag)
#define ESP_LOGE(tag, ...) (void)(tag)
#define ESP_LOGD(tag, ...) (void)(tag)
extern int64_t monotonicUs;
inline uint32_t millis() { return uint32_t(monotonicUs / 1000); }
'''

FAKE_TIMER = r'''
#pragma once
#include <cstdint>
extern int64_t monotonicUs;
inline int64_t esp_timer_get_time() { return monotonicUs; }
'''

CORRECTION_TEST = r'''
#include <cassert>
#include <ctime>

#include "Arduino.h"
#include "constants/PerferenceKeys.h"
#include "services/localEnds.h"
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

namespace {
constexpr int64_t kSecond = 1000, kMinute = 60 * kSecond, kHour = 60 * kMinute;
constexpr int64_t kNow = 1797950000000;  // December 2026

void pass(int64_t ms) { wallMs += ms; monotonicUs += ms * 1000; }

// The box starts again. A clock of 0 is a full power loss; otherwise the
// clock went on (a restart, or a wake from deep sleep).
void start(int64_t clockMs) {
  resetClockCorrectionForTest();
  wallMs = clockMs;
  monotonicUs = 0;
  pass(4 * kSecond);
  localEnds::checkAtStart();
}

// The dashboard's time arrives, as updateTime() takes it.
bool setClock(int64_t realMs) {
  beginNtpClockCorrectionWindow();
  pass(kSecond);
  wallMs = realMs;
  recordNtpClockCorrection("test");
  return processPendingLocalTimerClockCorrections();
}

uint64_t storedEnd() {
  preferences.begin(Keys::session);
  const uint64_t end = preferences.getULong64(Keys::Session::lockEnd, 0);
  preferences.end();
  return end;
}

int64_t left() { return static_cast<int64_t>(storedEnd()) - wallMs; }

// The wearer starts a timer, and the paddle locks.
void lockFor(uint64_t durationMs) {
  assert(saveLocalLockTimerDuration(durationMs));
  preferences.begin(Keys::base);
  preferences.putBool(Keys::Base::isLocked, true);
  preferences.end();
}

void clearPreferences() {
  for (const char* name : {Keys::base, Keys::session}) {
    preferences.begin(name);
    preferences.clear();
    preferences.end();
  }
}

// A timer from before a full power loss ends when it always would have.
void timerOutlivesPowerLoss() {
  clearPreferences();
  start(kNow);
  lockFor(3 * kHour);
  const uint64_t end = storedEnd();
  assert(end == static_cast<uint64_t>(wallMs + 3 * kHour));

  // Until the time arrives it goes on with what was left.
  start(0);
  assert(!isWallClockSet());
  assert(left() == 3 * kHour);
  const uint32_t version = localTimerCorrectionVersion();
  assert(setClock(kNow + 10 * kMinute));
  assert(isWallClockSet());
  assert(storedEnd() == end);
  assert(left() == 3 * kHour + 4 * kSecond - 10 * kMinute);
  assert(localTimerCorrectionVersion() == version + 1);

  // The correction has been dealt with: it is not looked at again.
  assert(!processPendingLocalTimerClockCorrections());
  assert(storedEnd() == end);

  // The timer ran out while the box had no power.
  start(0);
  assert(setClock(kNow + 24 * kHour));
  assert(storedEnd() == end && left() < 0);
}

// The clock of a sleeping box drifts; the end of its timer does not.
void timerOutlivesDrift() {
  for (const int64_t drift : {-3 * kMinute, 3 * kMinute}) {
    clearPreferences();
    start(kNow);
    lockFor(24 * kHour);
    const uint64_t end = storedEnd();
    for (int64_t hours : {5, 10, 15}) {
      start(kNow + hours * kHour + drift);
      assert(!setClock(kNow + hours * kHour));
      assert(storedEnd() == end);
      start(wallMs);
      assert(storedEnd() == end);
    }
  }
}

// A box that has never been online starts a timer on a clock from 1970. That
// end only means something on that clock, so it moves with it.
void timerOnUnsetClockMoves() {
  for (const bool restarted : {false, true}) {
    clearPreferences();
    start(0);
    lockFor(3 * kHour);
    pass(kHour);
    // A restart, or a wake from deep sleep, keeps the clock.
    if (restarted) start(wallMs);
    const int64_t before = left();
    assert(setClock(kNow));
    // One second went by while the time was fetched.
    assert(left() == before - kSecond);
    assert(!processPendingLocalTimerClockCorrections());
    assert(left() == before - kSecond);
  }
}

// Within one run of the box a timer keeps the time it has left, whichever way
// the clock goes, and a timer started after the jump is left alone.
void timerOfThisRunKeepsItsTime() {
  for (const int64_t jump : {-50 * kMinute, 50 * kMinute}) {
    clearPreferences();
    start(kNow);
    lockFor(3 * kHour);
    assert(setClock(wallMs + kSecond + jump));
    assert(left() == 3 * kHour - kSecond);

    clearPreferences();
    start(kNow);
    assert(!setClock(wallMs + kSecond + jump));
    lockFor(3 * kHour);
    assert(!processPendingLocalTimerClockCorrections());
    assert(left() == 3 * kHour);
  }
}

// The preferences can be busy for longer than the correction waits: it stays
// owed, for a timer that moves and for one that does not.
void busyPreferencesAreTriedAgain() {
  clearPreferences();
  start(0);
  lockFor(3 * kHour);
  preferencesBusy = true;
  assert(!setClock(kNow));
  preferencesBusy = false;
  assert(processPendingLocalTimerClockCorrections());
  assert(left() == 3 * kHour - kSecond);

  const uint64_t end = storedEnd();
  start(0);
  preferencesBusy = true;
  assert(!setClock(kNow + kHour));
  assert(storedEnd() != end);
  preferencesBusy = false;
  assert(processPendingLocalTimerClockCorrections());
  assert(storedEnd() == end);
}

// The end of a session from the dashboard is the dashboard's to move.
void dashboardTimerStays() {
  clearPreferences();
  start(kNow);
  preferences.begin(Keys::base);
  preferences.putBool(Keys::Base::isLocked, true);
  preferences.putBool(Keys::Base::isLockTimer, true);
  preferences.end();
  preferences.begin(Keys::session);
  preferences.putULong64(Keys::Session::lockEnd, 5000);
  preferences.end();
  assert(!setClock(wallMs + kHour));
  assert(storedEnd() == 5000);
}

// A timer the wearer starts on the box follows its own rules only: nobody
// holds it, its time is shown, and nobody else decides about its end.
void localTimerHasItsOwnRules() {
  clearPreferences();
  start(kNow);
  preferences.begin(Keys::session);
  preferences.putString(Keys::Session::sessionId, "session-1");
  preferences.putString(Keys::Session::lockState, "locked");
  preferences.putBool(Keys::Session::isFrozen, true);
  preferences.putULong64(Keys::Session::frozenAt, kNow - kHour);
  preferences.putString(Keys::Session::freezeReason, "Held");
  preferences.putBool(Keys::Session::isTimeDisp, false);
  preferences.putBool(Keys::Session::displayElapsedTime, true);
  preferences.putBool(Keys::Session::chasterControlled, true);
  preferences.end();
  SessionTiming timing;
  assert(preferences.getSessionTiming(timing) && timing.frozen);

  assert(saveLocalLockTimerDuration(3 * kHour));
  assert(left() == 3 * kHour);
  assert(preferences.getSessionTiming(timing));
  assert(!timing.frozen && timing.frozenAt == 0 && timing.timeDisplayed);
  assert(timing.freezeReason == String(""));
  preferences.begin(Keys::session);
  assert(!preferences.getBool(Keys::Session::displayElapsedTime, false));
  assert(!preferences.getBool(Keys::Session::chasterControlled, false));
  // Which session it was is still known.
  assert(preferences.getString(Keys::Session::sessionId, "") == String("session-1"));
  preferences.end();
}
}  // namespace

int main() {
  timerOutlivesPowerLoss();
  timerOutlivesDrift();
  timerOnUnsetClockMoves();
  timerOfThisRunKeepsItsTime();
  busyPreferencesAreTriedAgain();
  dashboardTimerStays();
  localTimerHasItsOwnRules();
}
'''


def run_with_firmware_clock(test, *flags):
    """Builds `test` with the firmware's settings, clock correction, local
    ends and owner session, against the fakes above, and runs it."""
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        (temp / "Preferences.h").write_text(FAKE_PREFERENCES)
        (temp / "Arduino.h").write_text(FAKE_ARDUINO)
        (temp / "esp_log.h").write_text("#pragma once\n")
        (temp / "esp_timer.h").write_text(FAKE_TIMER)
        (temp / "test.cpp").write_text(test)
        subprocess.run([
            "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", *flags,
            f"-I{temp}", f"-I{ROOT / 'src'}",
            f"-I{ROOT / 'lib/LockboxSecurity/src'}",
            str(temp / "test.cpp"),
            str(ROOT / "src/services/settings.cpp"),
            str(ROOT / "src/services/localEnds.cpp"),
            str(ROOT / "src/services/ownerSession.cpp"),
            str(ROOT / "src/utils/clockCorrection.cpp"),
            "-o", str(temp / "test"),
        ], check=True)
        subprocess.run([str(temp / "test")], check=True)


class ClockCorrectionTests(unittest.TestCase):
    def test_a_correction_moves_only_an_end_made_on_that_clock(self):
        # A build with owner control treats a local timer the same.
        for flags in ((), ("-DLKBX_OWNER_CONTROL",)):
            with self.subTest(flags=flags):
                run_with_firmware_clock(CORRECTION_TEST, *flags)

    def test_every_local_lock_follows_its_own_rules(self):
        # The timer is played above. The lock without an end and a start of
        # the box that finds a local lock are read here.
        places = {
            "src/utils/clockCorrection.cpp": "if (stored) dropSessionRules(preferences);",
            "src/state/Actions.h": "auto setLocalPlay = []() {",
            "src/state/LKBX.wifi.cpp": "if (keepsLocalSession) {",
        }
        for name, start in places.items():
            with self.subTest(name):
                source = (ROOT / name).read_text()
                self.assertEqual(source.count("dropSessionRules("), 1)
                after = source[source.index(start):]
                self.assertIn("dropSessionRules(preferences)", after[:500])


if __name__ == "__main__":
    unittest.main()
