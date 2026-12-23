#!/usr/bin/env python3
"""Play the wearer's own timer and the emergency lockout with the real
services/localEnds.cpp, on a box that loses its clock.

The preferences are the in-memory fake of test_settings_cache.py. They outlive
a restart, as NVS does, and power can go at any single write. The wall clock
and the monotonic clock are driven by the test.
"""
import unittest

from test_clock_correction import run_with_firmware_clock

STORE_TEST = r'''
#include <cassert>
#include <ctime>
#include <functional>

#include "Arduino.h"
#include "constants/PerferenceKeys.h"
#include "services/localEnds.h"
#include "services/settings.h"
#include "utils/clockCorrection.h"
#include "utils/emergencyLockout.h"
#include "utils/lostClock.h"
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
constexpr int64_t kDay = 24 * kHour;
constexpr int64_t kNow = 1797950000000;  // December 2026
// A start until the ends are looked at, and an awake box's step from one note
// to the next.
constexpr int64_t kStart = 4 * kSecond;
constexpr int64_t kNote = 10 * kMinute;

void pass(int64_t ms) { wallMs += ms; monotonicUs += ms * 1000; }
// The same for a box that is awake: its activity log task runs all the time.
void run(int64_t ms) {
  for (; ms > 0; ms -= kMinute) {
    pass(ms < kMinute ? ms : kMinute);
    localEnds::serviceTime();
  }
}

// The box starts. A clock of 0 is a full loss of power; otherwise the clock
// went on (a restart, or a wake from deep sleep).
void start(int64_t clockMs) {
  resetClockCorrectionForTest();
  preferences.writesLeft = -1;
  wallMs = clockMs;
  monotonicUs = 0;
  pass(kStart);
  localEnds::checkAtStart();
}
void losePower() { start(0); }

// The dashboard's time arrives, as updateTime() takes it.
void setClock(int64_t realMs) {
  beginNtpClockCorrectionWindow();
  pass(kSecond);
  wallMs = realMs;
  recordNtpClockCorrection("test");
  processPendingLocalTimerClockCorrections();
}

void setFlag(const char* key, bool value) {
  preferences.begin(Keys::base);
  preferences.putBool(key, value);
  preferences.end();
}
bool flag(const char* key) {
  preferences.begin(Keys::base);
  const bool value = preferences.getBool(key, false);
  preferences.end();
  return value;
}
uint64_t number(const char* space, const char* key) {
  preferences.begin(space);
  const uint64_t value = preferences.getULong64(key, 0);
  preferences.end();
  return value;
}

void newBox(int64_t clockMs) {
  preferencesBusy = false;
  preferences = LockboxPreferences();
  start(clockMs);
}

// The two that a box keeps time for by itself.
struct Kind {
  // Starts it for this long; false when flash did not take it.
  std::function<bool(int64_t)> begin;
  std::function<int64_t()> end;
};
int64_t left(const Kind& kind) { return kind.end() - wallMs; }

const Kind kTimer{
    [](int64_t ms) {
      if (!saveLocalLockTimerDuration(ms)) return false;
      setFlag(Keys::Base::isLocked, true);
      return true;
    },
    [] {
      return static_cast<int64_t>(
          number(Keys::session, Keys::Session::lockEnd));
    }};
const Kind kLockout{
    [](int64_t ms) { return localEnds::startLockoutLocked(ms); },
    [] {
      return static_cast<int64_t>(number(Keys::base, Keys::Base::emergencyEnd));
    }};

bool lockoutRuns() {
  return emergencyLockoutRunning(flag(Keys::Base::isEBlocked), kLockout.end(),
                                 wallMs);
}

// All power goes, and there is no Wi-Fi: the box goes on with what was left.
// It has to be ten minutes more at the most.
void withoutAClockItGoesOn(const Kind& kind) {
  newBox(kNow);
  assert(kind.begin(kDay));
  const int64_t end = kind.end();
  assert(end == wallMs + kDay);
  run(5 * kHour + 7 * kMinute);
  const int64_t wasLeft = left(kind);
  assert(!localEnds::missesClockLocked());

  losePower();
  assert(left(kind) >= wasLeft && left(kind) <= wasLeft + kNote);
  assert(localEnds::missesClockLocked() == (&kind == &kTimer));

  // And again, and again. The box is off for hours each time, which do not
  // count, and nothing is lost of the time it ran.
  for (int i = 0; i < 3; i++) {
    const int64_t before = left(kind);
    run(2 * kHour + 3 * kMinute);
    losePower();
    const int64_t gone = before - left(kind);
    assert(gone <= 2 * kHour + 3 * kMinute && gone >= 2 * kHour - kNote);
  }

  // Back online the real end counts.
  setClock(kNow + 20 * kHour);
  assert(kind.end() == end);
  assert(!localEnds::missesClockLocked());
  start(wallMs);
  assert(kind.end() == end);

  // It comes, wherever the clock is.
  losePower();
  run(left(kind) + kMinute);
  assert(lostClock::timeIsUp(kind.end(), wallMs));
  losePower();
  run(kMinute);
  assert(lostClock::timeIsUp(kind.end(), wallMs));
  setClock(kNow + 20 * kHour + kMinute);
  assert(kind.end() == end && !lostClock::timeIsUp(end, wallMs));
}

// Started on a clock that was never set, or lost: its length is what counts.
void withoutAClockItCanStart(const Kind& kind) {
  newBox(0);
  assert(kind.begin(kDay));
  run(2 * kHour);
  const int64_t before = left(kind);
  assert(before == kDay - 2 * kHour);
  setClock(kNow);
  assert(left(kind) == before - kSecond);
  assert(!localEnds::missesClockLocked());
  run(kHour);
  start(wallMs);
  assert(left(kind) == before - kSecond - kHour - kStart);

  // The time arrives after another loss of power.
  newBox(0);
  assert(kind.begin(kDay));
  run(2 * kHour);
  losePower();
  assert(left(kind) >= kDay - 2 * kHour &&
         left(kind) <= kDay - 2 * kHour + kNote);
  assert(!localEnds::missesClockLocked());
  const int64_t then = left(kind);
  setClock(kNow);
  assert(left(kind) == then - kSecond);

  // It was over before the time arrived, and stays over.
  newBox(0);
  assert(kind.begin(kHour));
  run(2 * kHour);
  assert(lostClock::timeIsUp(kind.end(), wallMs));
  setClock(kNow);
  assert(lostClock::timeIsUp(kind.end(), wallMs));
}

// Within one run of the box it keeps the time it has left, whichever way the
// clock goes. One that starts after the jump is left alone.
void withinOneRunItKeepsItsTime(const Kind& kind) {
  for (const int64_t jump : {-50 * kMinute, 50 * kMinute}) {
    newBox(kNow);
    assert(kind.begin(kDay));
    setClock(wallMs + kSecond + jump);
    assert(left(kind) == kDay - kSecond);

    newBox(kNow);
    setClock(wallMs + kSecond + jump);
    assert(kind.begin(kDay));
    assert(!processPendingLocalTimerClockCorrections());
    assert(left(kind) == kDay);
  }
}

// The settings can be busy when the time arrives, and the box can start again
// before the end has followed the clock.
void theTimeArrivesAtABadMoment(const Kind& kind) {
  enum class Made { IN_THIS_RUN, BEFORE_THIS_START, WITH_THE_TIME };
  for (const Made made :
       {Made::IN_THIS_RUN, Made::BEFORE_THIS_START, Made::WITH_THE_TIME}) {
    for (const bool noted : {false, true}) {
      newBox(made == Made::WITH_THE_TIME ? kNow : 0);
      assert(kind.begin(kDay));
      const int64_t end = kind.end();
      run(3 * kHour);
      if (made != Made::IN_THIS_RUN) losePower();
      const int64_t before = left(kind);

      preferencesBusy = true;
      setClock(kNow + 5 * kHour);
      preferencesBusy = false;
      // Never over because the clock is ahead of it.
      assert(!lostClock::timeIsUp(kind.end(), wallMs));
      // The activity log task can come first, or the box starts again.
      if (noted) assert(localEnds::noteTime());
      else start(wallMs);
      // The note counts then, which is ten minutes old at the most.
      const auto rightEnd = [&] {
        return made == Made::WITH_THE_TIME
                   ? kind.end() == end
                   : left(kind) <= before + kNote &&
                         left(kind) >= before - kStart;
      };
      assert(rightEnd());
      processPendingLocalTimerClockCorrections();
      assert(rightEnd());
      const int64_t then = kind.end();
      run(kHour);
      start(wallMs);
      assert(kind.end() == then);
    }
  }
}

// A box that got this firmware while the lockout ran has no note of it. The
// first start writes one, and without the clock it is a day at the most.
void aLockoutFromAnOlderFirmware() {
  for (const bool started : {true, false}) {
    newBox(kNow);
    assert(kLockout.begin(kDay));
    preferences.begin(Keys::base);
    preferences.remove(Keys::Base::emergencyLeft);
    preferences.end();
    pass(20 * kHour);
    if (started) start(wallMs);
    losePower();
    assert(lockoutRuns());
    assert(left(kLockout) == (started ? 4 * kHour - kStart : kDay));
  }
}

// Only what the box itself keeps time for is written down, and a box that has
// nothing of the kind never writes.
void nothingElseIsTouched() {
  newBox(kNow);
  const auto quiet = [] {
    const auto before = preferences.values;
    preferences.writesLeft = 0;
    assert(!localEnds::keepsTime());
    assert(localEnds::noteTime());
    localEnds::checkAtStart();
    bool moved = true;
    const int64_t jump = kHour;
    assert(localEnds::moveLocked(&jump, 1, false, moved) && !moved);
    preferences.writesLeft = -1;
    assert(preferences.values == before);
  };
  quiet();

  // A session from the dashboard, or of the box's owner.
  setFlag(Keys::Base::isLocked, true);
  setFlag(Keys::Base::isLockTimer, true);
  preferences.begin(Keys::session);
  preferences.putULong64(Keys::Session::lockEnd, kNow + kDay);
  preferences.putULong64(Keys::Session::timeLeft, 5);
  preferences.putULong64(Keys::Session::keptEnd, 6);
  preferences.end();
  quiet();
  losePower();
  assert(kTimer.end() == kNow + kDay);
  assert(!localEnds::missesClockLocked());

  // A timer that has ended: the paddle is open.
  newBox(kNow);
  assert(kTimer.begin(kHour));
  assert(localEnds::keepsTime());
  setFlag(Keys::Base::isLocked, false);
  quiet();

  // A lockout that has ended.
  assert(kLockout.begin(kDay));
  assert(lockoutRuns() && localEnds::keepsTime());
  run(kDay);
  assert(!lockoutRuns());
  setFlag(Keys::Base::isEBlocked, false);
  quiet();
}

// Ten minutes apart, and nothing in between.
void flashIsWrittenEveryTenMinutes(const Kind& kind) {
  newBox(kNow);
  assert(kind.begin(kDay));
  int writes = 0;
  auto before = preferences.values;
  for (int i = 0; i < 60 * 10; i++) {
    pass(6 * kSecond);
    localEnds::serviceTime();
    if (preferences.values != before) writes++;
    before = preferences.values;
  }
  assert(writes >= 5 && writes <= 7);

  // A note that fails is tried again soon.
  run(kNote);
  preferences.failWrite = true;
  assert(!localEnds::noteTime());
  preferences.failWrite = false;
}

// What was kept for the last one says nothing about the next one.
void aNewOneStartsAfresh(const Kind& kind) {
  newBox(kNow);
  assert(kind.begin(kDay));
  losePower();
  assert(kind.begin(kHour));
  assert(left(kind) == kHour);
  assert(!localEnds::missesClockLocked());
  losePower();
  assert(left(kind) == kHour);
  setClock(kNow + kHour);
  assert(left(kind) == kHour - kSecond);
}

// Power can go at every single write. Whatever is stored then, the next start
// goes on with the right time: with what was left, ten minutes more at the
// most, and with the real end once the time is back.
void powerGoesAtAnyWrite(const Kind& kind) {
  struct Step {
    const char* what;
    std::function<void()> before;
    std::function<void()> cut;
    int64_t ranMs;
    bool started;
  };
  const Step steps[] = {
      {"it starts", [] {}, [&] { kind.begin(kDay); }, 0, false},
      {"it starts again after a lost clock",
       [&] {
         assert(kind.begin(3 * kDay));
         run(kHour);
         losePower();
         // That one is over.
         setFlag(Keys::Base::isLocked, false);
         setFlag(Keys::Base::isEBlocked, false);
         start(kNow + kHour);
       },
       [&] { kind.begin(kDay); }, 0, false},
      {"the note", [&] { assert(kind.begin(kDay)); pass(kNote); },
       [] { localEnds::noteTime(); }, kNote, true},
      {"a start without the clock",
       [&] {
         assert(kind.begin(kDay));
         run(kHour);
         resetClockCorrectionForTest();
         wallMs = kStart;
         monotonicUs = kStart * 1000;
       },
       [] { localEnds::checkAtStart(); }, kHour, true},
      {"the time comes back",
       [&] {
         assert(kind.begin(kDay));
         run(kHour);
         losePower();
         beginNtpClockCorrectionWindow();
         pass(kSecond);
         wallMs = kNow + 2 * kHour;
         recordNtpClockCorrection("test");
       },
       [] { processPendingLocalTimerClockCorrections(); }, 2 * kHour, true},
  };
  for (const Step& step : steps) {
    for (const bool clockLost : {true, false}) {
      int writes = 0;
      for (bool finished = false; !finished; writes++) {
        assert(writes < 20);
        newBox(kNow);
        const int64_t begunAt = wallMs;
        step.before();
        const int64_t end = step.started ? begunAt + kDay : wallMs + kDay;
        const bool atWall = wallMs > kNow;
        preferences.writesLeft = writes;
        try {
          step.cut();
          finished = true;
        } catch (const Preferences::PowerLoss&) {
        }
        preferences.writesLeft = -1;

        // The same power cut, or a restart in that moment.
        if (!clockLost && !atWall) continue;
        start(clockLost ? 0 : wallMs);
        const bool runs = &kind == &kTimer ? flag(Keys::Base::isLocked)
                                           : flag(Keys::Base::isEBlocked);
        if (!step.started && !runs) {
          // It never began: nothing is left behind that looks like one.
          assert(!localEnds::keepsTime());
          continue;
        }
        if (clockLost) {
          assert(left(kind) <= kDay - step.ranMs + kNote + kHour);
          assert(left(kind) >= kDay - step.ranMs - kNote);
          setClock(kNow + 3 * kHour);
        }
        assert(kind.end() == end);
        assert(!localEnds::missesClockLocked());
        assert(localEnds::noteTime() && kind.end() == end);
      }
      assert(writes > 1);
    }
  }
}
}  // namespace

int main() {
  nothingElseIsTouched();
  aLockoutFromAnOlderFirmware();
  for (const Kind* kind : {&kTimer, &kLockout}) {
    withoutAClockItGoesOn(*kind);
    withoutAClockItCanStart(*kind);
    withinOneRunItKeepsItsTime(*kind);
    theTimeArrivesAtABadMoment(*kind);
    flashIsWrittenEveryTenMinutes(*kind);
    aNewOneStartsAfresh(*kind);
    powerGoesAtAnyWrite(*kind);
  }
}
'''


class LocalEndsStoreTests(unittest.TestCase):
    def test_the_box_keeps_the_time_of_a_timer_and_of_the_lockout(self):
        # A build with owner control treats them the same.
        for flags in ((), ("-DLKBX_OWNER_CONTROL",)):
            with self.subTest(flags=flags):
                run_with_firmware_clock(STORE_TEST, *flags)


if __name__ == "__main__":
    unittest.main()
