#!/usr/bin/env python3
"""Play sessions of the owner with the real services/ownerSession.cpp.

The preferences are the in-memory fake of test_settings_cache.py. They outlive
a restart, as NVS does, and power can go at any single write. The wall clock
and the monotonic clock are driven by the test.
"""
import unittest

from test_clock_correction import run_with_firmware_clock

STORE_TEST = r'''
#include <cassert>
#include <cstring>
#include <ctime>
#include <random>
#include <string>

#include "Arduino.h"
#include "constants/PerferenceKeys.h"
#include "constants/strings.h"
#include "services/ownerSession.h"
#include "services/settings.h"
#include "utils/clockCorrection.h"
#include "utils/localLock.h"
#include "utils/trustedClock.h"

using namespace ownerSession;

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

// --- The box around the service ---

void pass(int64_t ms) { wallMs += ms; monotonicUs += ms * 1000; }
// The same for a box that is awake: its activity log task runs all the time.
void run(int64_t ms) {
  for (; ms > 0; ms -= kMinute) {
    pass(ms < kMinute ? ms : kMinute);
    serviceTime();
  }
}

// The box starts. A clock of 0 is a full loss of power; otherwise the clock
// went on (a restart, or a wake from deep sleep).
void start(int64_t clockMs) {
  resetClockCorrectionForTest();
  preferences.writesLeft = -1;
  wallMs = clockMs;
  monotonicUs = 0;
  pass(4 * kSecond);
  checkAtStart();
}

// The dashboard's time arrives, as updateTime() takes it.
void setClock(int64_t realMs) {
  beginNtpClockCorrectionWindow();
  pass(kSecond);
  wallMs = realMs;
  recordNtpClockCorrection("test");
  processPendingLocalTimerClockCorrections();
}

bool flag(const char* ns, const char* key) {
  preferences.begin(ns);
  const bool value = preferences.getBool(key, false);
  preferences.end();
  return value;
}
void setFlag(const char* ns, const char* key, bool value) {
  preferences.begin(ns);
  preferences.putBool(key, value);
  preferences.end();
}
std::string text(const char* ns, const char* key) {
  preferences.begin(ns);
  const String value = preferences.getStoredString(key);
  preferences.end();
  return value;
}
void setText(const char* ns, const char* key, const char* value) {
  preferences.begin(ns);
  preferences.putString(key, value);
  preferences.end();
}
uint64_t number(const char* key) {
  preferences.begin(Keys::session);
  const uint64_t value = preferences.getULong64(key, 0);
  preferences.end();
  return value;
}
void setNumber(const char* key, uint64_t value) {
  preferences.begin(Keys::session);
  preferences.putULong64(key, value);
  preferences.end();
}
bool sessionStored() {
  for (const auto& entry : preferences.values) {
    if (entry.first.rfind("session/", 0) == 0) return true;
  }
  return false;
}

// Motor::unlock and Motor::lock, as far as flash is concerned.
void motorOpens() {
  setFlag(Keys::base, Keys::Base::lockHeld, false);
  setFlag(Keys::base, Keys::Base::isLocked, false);
}
void lockConfirmed() { setFlag(Keys::base, Keys::Base::lockHeld, true); }

// An open box that has "Sam's app" for its owner, and an account.
void newBox(int64_t clockMs) {
  preferencesBusy = false;
  preferences = LockboxPreferences();
  setText(Keys::owner, Keys::Owner::name, "Sam's app");
  setText(Keys::owner, Keys::Owner::key, "32 random bytes");
  setFlag(Keys::base, Keys::Base::isPaired, true);
  start(clockMs);
}

int64_t left() { return static_cast<int64_t>(read().lockEnd) - wallMs; }
bool inUse() { return !reportLocked().inUseBy.empty(); }

// --- The owner's commands ---

Request command(Action action, const char* id) {
  Request request;
  request.action = action;
  std::snprintf(request.id, sizeof(request.id), "%s", id);
  return request;
}
Request offer(const char* id = "s-1", uint64_t duration = 3 * kHour) {
  Request request = command(Action::OFFER, id);
  request.duration = duration;
  return request;
}
Request setTime(uint64_t duration, const char* id = "s-1") {
  Request request = command(Action::SET_TIME, id);
  request.duration = duration;
  return request;
}
Verdict send(const Request& request, bool paddleLocked = false) {
  return apply(request, paddleLocked);
}

void lockFor(uint64_t duration, const char* id = "s-1") {
  assert(send(offer(id, duration)) == Verdict::GO);
  assert(accept());
  lockConfirmed();
}

// --- The tests ---

void anOfferIsStoredAsItIsMade() {
  newBox(kNow);
  Request request = offer("0b6f3c1e-8a55-4d0e-9a43-6d1f0c2b7e11", 5 * kHour);
  request.emergencyUnlock = true;
  request.breakEnabled = true;
  request.breakMax = 10 * kMinute;
  request.breakRegularity = kHour;
  request.breakKeyholderOnly = true;
  request.timeDisplay = false;
  request.displayElapsedTime = true;
  std::strcpy(request.lockName, "Weekend");
  std::strcpy(request.requestedBy, "Sam");
  assert(send(request) == Verdict::GO);

  assert(text(Keys::session, Keys::Session::sessionId) == request.id);
  assert(text(Keys::session, Keys::Session::ownerApp) == "Sam's app");
  assert(text(Keys::session, Keys::Session::requestedBy) == "Sam");
  assert(text(Keys::session, Keys::Session::lockName) == "Weekend");
  assert(text(Keys::session, Keys::Session::lockState) == "pending");
  assert(number(Keys::Session::duration) == 5 * kHour);
  assert(number(Keys::Session::breakMax) == 10 * kMinute);
  assert(number(Keys::Session::breakReg) == kHour);
  assert(number(Keys::Session::lockEnd) == 0);
  assert(flag(Keys::session, Keys::Session::isBreak));
  assert(flag(Keys::session, Keys::Session::breakKeyholderOnly));
  assert(flag(Keys::session, Keys::Session::isEUnlock));
  assert(!flag(Keys::session, Keys::Session::isTimeDisp));
  assert(flag(Keys::session, Keys::Session::displayElapsedTime));
  assert(!flag(Keys::base, Keys::Base::isLocked));
  assert(holds() && inUse());
  assert(stateOf(read(), wallMs) == State::OFFERED);

  // The answer got lost and the app asks again: nothing is written.
  preferences.writesLeft = 0;
  assert(send(request) == Verdict::DONE);
  assert(send(offer("s-2")) == Verdict::SESSION_RUNS);
  preferences.writesLeft = -1;

  // Nothing of an offer stays for the next one.
  assert(send(command(Action::UNLOCK, request.id)) == Verdict::WITHDRAWN);
  assert(send(offer("s-2")) == Verdict::GO);
  assert(text(Keys::session, Keys::Session::lockName).empty());
  assert(flag(Keys::session, Keys::Session::isTimeDisp));
  assert(!flag(Keys::session, Keys::Session::isEUnlock));
  assert(!flag(Keys::session, Keys::Session::isBreak));
  assert(number(Keys::Session::breakMax) == kBreakDefaultMs);
  // Without a name the offer is from the app.
  assert(text(Keys::session, Keys::Session::requestedBy) == "Sam's app");
}

void aNameTheScreenCannotDrawCountsAsNone() {
  newBox(kNow);
  Request request = offer();
  std::strcpy(request.requestedBy, "\xE2\x9D\xA4\xE2\x9D\xA4");  // two hearts
  assert(send(request) == Verdict::GO);
  assert(text(Keys::session, Keys::Session::requestedBy) == "Sam's app");

  // The mark is there also when the owner's name is not.
  newBox(kNow);
  setText(Keys::owner, Keys::Owner::name, "");
  assert(send(offer()) == Verdict::GO);
  assert(holds() && inUse());
}

void aSessionRunsItsCourse() {
  newBox(kNow);
  assert(!accept());
  assert(send(offer()) == Verdict::GO);
  pass(2 * kMinute);
  assert(accept());
  assert(flag(Keys::base, Keys::Base::isLocked));
  assert(flag(Keys::base, Keys::Base::isLockTimer));
  assert(!flag(Keys::base, Keys::Base::isLocalPlay));
  assert(left() == 3 * kHour);
  assert(number(Keys::Session::lockStart) == uint64_t(wallMs));
  assert(!accept());
  lockConfirmed();
  assert(holds() && inUse() && reportLocked().owners);

  // The time the owner sets counts from now.
  pass(kHour);
  assert(left() == 2 * kHour);
  Request longer = setTime(10 * kHour);
  assert(send(longer) == Verdict::GO);
  assert(left() == 10 * kHour && !read().emergencyUnlock);
  longer.emergencyUnlock = true;
  longer.duration = 20 * 24 * kHour;
  assert(send(longer) == Verdict::GO);
  assert(left() == 20 * 24 * kHour && read().emergencyUnlock);

  // A restart changes nothing.
  start(wallMs);
  assert(holds() && left() == 20 * 24 * kHour - 4 * kSecond);

  // The owner opens the box. It is held until the paddle has moved.
  assert(send(command(Action::UNLOCK, "s-1"), true) == Verdict::GO);
  assert(holds() && inUse());
  motorOpens();
  assert(holds());
  paddleOpened();
  assert(!holds() && !inUse());
  // The reports still name no session of the dashboard's.
  assert(reportLocked().owners);
  assert(stateOf(read(), wallMs) == State::OPEN);
  assert(tidy() && !tidy());
  assert(!sessionStored() && !reportLocked().owners);
  const Stored box = read();
  assert(same(box.lastId, "s-1") && box.lastEnd == End::OWNER);
  // The app did not hear the answer and asks again.
  assert(send(command(Action::UNLOCK, "s-1")) == Verdict::DONE);
}

// The paddle did not open: the session goes on, whatever was noted.
void aBlockedPaddleKeepsTheSession() {
  newBox(kNow);
  lockFor(3 * kHour);
  assert(send(command(Action::UNLOCK, "s-1"), true) == Verdict::GO);
  setFlag(Keys::base, Keys::Base::isLocked, false);
  // LKBX::startPreflight finds the paddle locked in, and does not say so.
  assert(holds());
  assert(send(command(Action::UNLOCK, "s-1"), true) == Verdict::GO);
  paddleOpened();
  assert(!holds() && read().lastEnd == End::OWNER);

  // While the paddle still reads locked, the motor may try once more.
  assert(tidy());
  assert(send(command(Action::UNLOCK, "s-1"), true) == Verdict::GO);
  assert(send(command(Action::UNLOCK, "s-1"), false) == Verdict::DONE);
}

void theOtherEnds() {
  const auto endsAs = [](End end) {
    const Stored box = read();
    assert(!holds() && !inUse());
    assert(same(box.lastId, "s-1") && box.lastEnd == end);
    assert(tidy());
    assert(!sessionStored());
  };

  for (const End end : {End::DECLINED, End::TIMEOUT}) {
    newBox(kNow);
    assert(send(offer()) == Verdict::GO);
    assert(endLocked(end));
    assert(!endLocked(end));
    assert(!accept());
    endsAs(end);
  }
  for (const End end : {End::TIMER, End::EMERGENCY}) {
    newBox(kNow);
    lockFor(3 * kHour);
    assert(endLocked(end));
    // Locked for the owner until the box is told otherwise.
    assert(holds());
    motorOpens();
    paddleOpened();
    endsAs(end);
  }
  // The owner takes the offer back.
  newBox(kNow);
  assert(send(offer()) == Verdict::GO);
  assert(send(command(Action::UNLOCK, "s-1")) == Verdict::WITHDRAWN);
  assert(!accept());
  endsAs(End::OWNER);

  // An offer has no time that runs out, and once it is accepted it can be
  // neither declined nor too late.
  newBox(kNow);
  assert(send(offer()) == Verdict::GO);
  assert(!endLocked(End::TIMER) && holds());
  assert(accept());
  for (const End end : {End::DECLINED, End::TIMEOUT}) {
    assert(!endLocked(end));
    assert(holds() && read().lastEnd == End::NONE);
  }

  // Without an account there is no dashboard to ask.
  newBox(kNow);
  setFlag(Keys::base, Keys::Base::isPaired, false);
  assert(send(offer()) == Verdict::GO);
  assert(end(End::DECLINED));
  assert(!tidy() && !sessionStored());

  // There is nothing to end on a box without a session of the owner's.
  newBox(kNow);
  assert(!endLocked(End::TIMER) && !tidy());
  paddleOpened();
  assert(read().lastEnd == End::NONE);
}

void breaks() {
  newBox(kNow);
  lockFor(3 * kHour);
  assert(send(command(Action::BREAK_END, "s-1")) == Verdict::NOT_ON_BREAK);
  assert(send(command(Action::BREAK, "s-1")) == Verdict::GO);
  // LKBX::startBreakTimer.
  setFlag(Keys::base, Keys::Base::lockHeld, false);
  setFlag(Keys::session, Keys::Session::isActiveBreak, true);
  setNumber(Keys::Session::breakStart, wallMs);
  assert(stateOf(read(), wallMs) == State::BREAK);
  assert(send(command(Action::BREAK, "s-1")) == Verdict::DONE);
  assert(send(command(Action::BREAK_END, "s-1")) == Verdict::GO);
  assert(text(Keys::session, Keys::Session::lockState) == "break_ending");
  assert(send(command(Action::BREAK_END, "s-1")) == Verdict::DONE);
  assert(holds());
}

// The first session wins.
void nobodyElsesSessionIsTouched() {
  // The dashboard's.
  newBox(kNow);
  setText(Keys::session, Keys::Session::sessionId, "dashboard");
  setText(Keys::session, Keys::Session::lockState, "locked");
  setFlag(Keys::base, Keys::Base::isLocked, true);
  const auto before = preferences.values;
  for (const Request& request :
       {offer(), setTime(kHour), command(Action::BREAK, "s-1"),
        command(Action::BREAK_END, "s-1"), command(Action::UNLOCK, "s-1"),
        command(Action::UNLOCK, "dashboard")}) {
    assert(send(request, true) == Verdict::HELD_BY_OTHER);
  }
  assert(!accept() && !endLocked(End::TIMER) && !tidy());
  paddleOpened();
  start(wallMs);
  assert(!holds() && !reportLocked().owners);
  assert(preferences.values == before);

  // The wearer's own, from the moment the button is pressed.
  newBox(kNow);
  assert(saveLocalLockTimerDuration(3 * kHour));
  assert(send(offer()) == Verdict::HELD_BY_OTHER);
  assert(stateOf(read(), wallMs) == State::IN_USE);
}

// The wearer presses Lock while the offer is being stored. The box shows the
// offer then, beside a lock that goes on when the offer is not accepted.
void lockByTheWearerDuringAnOffer() {
  Request request = offer();
  request.timeDisplay = false;
  std::snprintf(request.lockName, sizeof(request.lockName), "Evening");
  assert(send(request) == Verdict::GO);
  assert(saveLocalLockTimerDuration(kHour));
  setFlag(Keys::base, Keys::Base::isLocked, true);
  assert(holds() && stateOf(read(), wallMs) == State::OFFERED);
}

// Nothing of the offer is left on the wearer's lock.
bool onlyTheWearersLockIsLeft() {
  const Stored box = read();
  preferences.begin(Keys::session);
  const bool clean = !preferences.isKey(Keys::Session::ownerApp) &&
                     !preferences.isKey(Keys::Session::lockState) &&
                     !preferences.isKey(Keys::Session::sessionId) &&
                     !preferences.isKey(Keys::Session::requestedBy) &&
                     !preferences.isKey(Keys::Session::lockName);
  preferences.end();
  return clean && box.timeDisplay && box.locked && box.localPlay &&
         holderOf(box) == Holder::WEARER && !reportLocked().owners;
}

void declineTheOffer() { assert(end(End::DECLINED)); }
void withdrawTheOffer() {
  assert(send(command(Action::UNLOCK, "s-1"), true) == Verdict::WITHDRAWN);
}

void anOfferMeetsTheWearersOwnLock() {
  newBox(kNow);
  lockByTheWearerDuringAnOffer();
  pass(kMinute);
  assert(accept());
  assert(!flag(Keys::base, Keys::Base::isLocalPlay));
  assert(holds() && left() == 3 * kHour);
  // With the rules it was offered with. The wearer's lock took none of them.
  assert(!read().timeDisplay);

  for (const bool declined : {true, false}) {
    newBox(kNow);
    lockByTheWearerDuringAnOffer();
    pass(kMinute);
    declined ? declineTheOffer() : withdrawTheOffer();
    assert(onlyTheWearersLockIsLeft());
    assert(left() == kHour - kMinute);
    assert(read().lastEnd == (declined ? End::DECLINED : End::OWNER));
    assert(!tidy());
    assert(send(command(Action::UNLOCK, "s-1"), true) ==
           Verdict::HELD_BY_OTHER);
  }

  // The box starts without its clock. Whose lock it is does not change, and
  // the offer's duration is no matter for it.
  newBox(kNow);
  lockByTheWearerDuringAnOffer();
  const uint64_t end = read().lockEnd;
  start(0);
  assert(stateOf(read(), wallMs) == State::OFFERED);
  assert(read().lockEnd == end && !read().clockLost);
  // The start finds a lock of the wearer's (syncLockStateOnBootTask).
  preferences.begin(Keys::session);
  dropSessionRules(preferences);
  preferences.end();
  assert(!read().timeDisplay);

  // A lock the wearer starts later takes nothing over from a session that
  // has ended.
  newBox(kNow);
  Request request = offer();
  request.timeDisplay = false;
  assert(send(request) == Verdict::GO);
  assert(endLocked(End::DECLINED));
  assert(saveLocalLockTimerDuration(kHour));
  assert(!reportLocked().owners && read().timeDisplay && left() == kHour);
}

// The wearer declined an offer of the dashboard's, or opened the box at the
// end of its time, and the dashboard has not said yet that it knows.
constexpr char kDashboards[] = "f0e1d2c3-0000-4000-8000-00000000abcd";
constexpr uint64_t kItsStart = kNow - 5 * kHour, kItsEnd = kNow - kHour;

void endedAtTheDashboards(const char* state) {
  setText(Keys::session, Keys::Session::sessionId, kDashboards);
  setText(Keys::session, Keys::Session::lockName, "Of the dashboard");
  setNumber(Keys::Session::lockStart, kItsStart);
  setNumber(Keys::Session::lockEnd, kItsEnd);
  setText(Keys::session, Keys::Session::lockState, state);
}
bool storedAs(const char* state) {
  return text(Keys::session, Keys::Session::sessionId) == kDashboards &&
         text(Keys::session, Keys::Session::lockState) == state &&
         !storedLocked();
}
bool datesStand() {
  return number(Keys::Session::lockStart) == kItsStart &&
         number(Keys::Session::lockEnd) == kItsEnd;
}
bool nothingAside() {
  return text(Keys::owner, Keys::Owner::aside).empty();
}

void theDashboardsEndedSessionWaits() {
  for (const char* state : {"abandoned", "completed"}) {
    // It comes back when the offer has gone, with what its report says.
    newBox(kNow);
    endedAtTheDashboards(state);
    assert(send(offer()) == Verdict::GO);
    assert(holds() && storedLocked() && !datesStand());
    assert(endLocked(End::DECLINED));
    // Until then nothing of the dashboard's is stored either (saveState).
    assert(!holds() && storedLocked());
    // The next offer can come first: there is still only one to put back.
    assert(send(offer("s-2")) == Verdict::GO);
    assert(endLocked(End::TIMEOUT));
    assert(tidy());
    assert(storedAs(state) && datesStand() && nothingAside());
    assert(text(Keys::session, Keys::Session::lockName).empty());
    assert(!tidy());

    // Over a whole session, a restart included.
    assert(send(offer("s-3")) == Verdict::GO && accept());
    lockConfirmed();
    start(wallMs);
    assert(holds());
    assert(send(command(Action::UNLOCK, "s-3"), true) == Verdict::GO);
    motorOpens();
    paddleOpened();
    assert(tidy());
    assert(storedAs(state) && datesStand() && nothingAside());

    // The dashboard clears it (clearState): nothing comes back.
    preferences.begin(Keys::session);
    preferences.clear();
    preferences.end();
    assert(send(offer("s-4")) == Verdict::GO && end(End::DECLINED) && tidy());
    assert(!sessionStored() && nothingAside());

    // The owner is removed.
    endedAtTheDashboards(state);
    assert(send(offer("s-5")) == Verdict::GO);
    assert(dropLocked());
    assert(storedAs(state) && datesStand() && nothingAside());

    // The wearer starts a lock right after the offer. Its times are its own.
    assert(send(offer("s-6")) == Verdict::GO && end(End::DECLINED));
    assert(saveLocalLockTimerDuration(kHour));
    assert(storedAs(state) && left() == kHour && nothingAside());
  }

  // The wearer's own lock beside the offer keeps its times as well.
  for (const bool declined : {true, false}) {
    newBox(kNow);
    endedAtTheDashboards("abandoned");
    lockByTheWearerDuringAnOffer();
    declined ? declineTheOffer() : withdrawTheOffer();
    assert(storedAs("abandoned") && left() == kHour && nothingAside());
    assert(holderOf(read()) == Holder::WEARER);
  }

  // Not a word is written over it when it could not be set aside.
  newBox(kNow);
  endedAtTheDashboards("completed");
  const auto before = preferences.values;
  preferences.failWrite = true;
  assert(send(offer()) == Verdict::NOT_STORED);
  preferences.failWrite = false;
  assert(preferences.values == before);

  // What is aside never takes the place of another session.
  newBox(kNow);
  endedAtTheDashboards("abandoned");
  assert(send(offer()) == Verdict::GO);
  preferences.begin(Keys::session);
  preferences.clear();
  preferences.end();
  setText(Keys::session, Keys::Session::sessionId, "another");
  setText(Keys::session, Keys::Session::lockState, "pending");
  start(wallMs);
  assert(text(Keys::session, Keys::Session::sessionId) == "another");
  assert(nothingAside());
}

void removingTheOwner() {
  newBox(kNow);
  assert(dropLocked());
  assert(send(offer()) == Verdict::GO);
  assert(dropLocked() && !holds() && !sessionStored());
  lockFor(3 * kHour);
  assert(!dropLocked() && holds());

  // A command whose signature was checked just before the wearer removed the
  // owner comes too late.
  newBox(kNow);
  assert(dropLocked());
  preferences.begin(Keys::owner);
  preferences.clear();
  preferences.end();
  assert(send(offer()) == Verdict::NO_OWNER);
  assert(!holds() && !sessionStored());
}

// A full loss of power, without Wi-Fi: the box cannot know how long it was
// off. It goes on with the time that was left when it last wrote it down, ten
// minutes ago at most, and the status says so.
void theClockIsLost() {
  newBox(kNow);
  lockFor(5 * kDay);
  const uint64_t end = read().lockEnd;
  run(2 * kDay);
  int64_t before = left();

  start(0);
  assert(holds() && read().clockLost && missesClockLocked());
  assert(left() >= before && left() <= before + 10 * kMinute);
  // A restart in between keeps the clock and the time.
  before = left();
  pass(kHour);
  start(wallMs);
  assert(left() == before - kHour - 4 * kSecond);

  // The dashboard's time brings the real end back.
  setClock(kNow + 3 * kDay);
  assert(read().lockEnd == end && !read().clockLost && !missesClockLocked());
  assert(number(Keys::Session::keptEnd) == 0);

  // It can be over by then.
  before = left();
  start(0);
  assert(left() == before);
  setClock(kNow + 9 * kDay);
  assert(read().lockEnd == end && stateOf(read(), wallMs) == State::READY);

  // Again and again without power: no time comes back.
  newBox(kNow);
  lockFor(5 * kDay);
  before = left();
  for (int losses = 0; losses < 20; losses++) {
    run(3 * kHour);
    start(0);
    assert(read().clockLost);
    assert(left() <= before - 3 * kHour + 10 * kMinute);
    before = left();
  }
  assert(before <= 5 * kDay - 20 * (3 * kHour - 10 * kMinute));
  setClock(kNow + 3 * kDay);
  assert(left() == 2 * kDay + 4 * kSecond);

  // The owner sets the time while the clock is lost: that counts, also after
  // the next loss, and what was before does not come back.
  for (const int64_t set : {kHour, 6 * kDay}) {
    start(0);
    assert(send(setTime(set)) == Verdict::GO);
    assert(!read().clockLost && !missesClockLocked() && left() == set);
    run(20 * kMinute);
    before = left();
    start(0);
    assert(read().clockLost && left() >= before);
    assert(left() <= before + 10 * kMinute);
    before = left();
    setClock(kNow + 3 * kDay);
    assert(left() == before - kSecond);
  }

  // Without a note nothing says what was left: the whole duration then.
  newBox(kNow);
  lockFor(5 * kDay);
  run(2 * kDay);
  preferences.begin(Keys::session);
  preferences.remove(Keys::Session::timeLeft);
  preferences.end();
  start(0);
  assert(left() == 5 * kDay && number(Keys::Session::timeLeft) == 5 * kDay);
}

// A box that has never been online counts from 1970.
void theClockWasNeverSet() {
  newBox(0);
  pass(kMinute);
  lockFor(3 * kHour);
  assert(left() == 3 * kHour && !read().clockLost);
  run(kHour);
  start(wallMs);
  const int64_t rest = left();
  assert(rest == 2 * kHour - 4 * kSecond && !read().clockLost);
  // Off and on: no real end is known.
  start(0);
  assert(left() == rest && read().clockLost && !missesClockLocked());
  assert(number(Keys::Session::keptEnd) == 0);
  pass(kHour);
  const int64_t before = left();
  setClock(kNow);
  assert(left() == before - kSecond);
}

// A timer the wearer started has the same two notes (services/localEnds.h).
// What one of them left behind is not taken for the owner's.
void aTimerOfTheWearerLeavesNothingBehind() {
  newBox(kNow);
  setNumber(Keys::Session::keptEnd, kNow + 40 * kDay);
  setNumber(Keys::Session::timeLeft, kMinute);
  start(0);
  lockFor(3 * kHour);
  assert(left() == 3 * kHour && !read().clockLost && !missesClockLocked());
  assert(number(Keys::Session::timeLeft) == 3 * kHour);
  assert(number(Keys::Session::keptEnd) == 0);
  setClock(kNow + kDay);
  assert(left() == 3 * kHour - kSecond);
}

// The break the box is on is not over sooner or later for it, and a wait for
// the next one goes on.
void theClockIsLostAroundABreak() {
  Request request = offer("s-1", 5 * kDay);
  request.breakEnabled = true;
  request.breakMax = 30 * kMinute;
  request.breakRegularity = 12 * kHour;
  const auto used = [] {
    return number(Keys::Session::breakUsed) +
           number(Keys::Session::breakLast) -
           number(Keys::Session::breakStart);
  };

  newBox(kNow);
  assert(send(request) == Verdict::GO && accept());
  lockConfirmed();
  run(5 * kHour);
  start(0);
  // The wait counts from the start of the lock.
  int64_t wait = number(Keys::Session::breakFrom) - wallMs;
  assert(wait >= 7 * kHour - kMinute && wait <= 7 * kHour + 10 * kMinute);

  run(wait);
  assert(send(command(Action::BREAK, "s-1")) == Verdict::GO);
  // LKBX::startBreakTimer, and what the break page writes while it is up.
  setFlag(Keys::base, Keys::Base::lockHeld, false);
  setFlag(Keys::session, Keys::Session::isActiveBreak, true);
  setNumber(Keys::Session::breakStart, wallMs);
  for (int losses = 1; losses <= 3; losses++) {
    for (int stamps = 0; stamps < 60; stamps++) {
      pass(5 * kSecond);
      setNumber(Keys::Session::breakLast, wallMs);
    }
    start(0);
    assert(read().onBreak && used() == static_cast<uint64_t>(losses * 5 * kMinute));
  }
  // Asleep nobody stamps the break: the box does when it wakes for the note.
  pass(10 * kMinute);
  assert(noteTime());
  start(0);
  assert(used() == static_cast<uint64_t>(25 * kMinute));
  // The time comes back: a break on two clocks is still the same break.
  setClock(kNow + kDay);
  assert(used() == static_cast<uint64_t>(25 * kMinute));
  assert(number(Keys::Session::breakStart) >= ownerSession::kSetClockFromMs);

  // The break ends some minutes after the last note, and the clock is lost
  // before the next one: the wait is never longer than the owner said.
  pass(9 * kMinute);
  setFlag(Keys::session, Keys::Session::isActiveBreak, false);
  setNumber(Keys::Session::breakStart, 0);
  setNumber(Keys::Session::breakLast, wallMs);
  start(0);
  wait = number(Keys::Session::breakFrom) - wallMs;
  assert(wait >= 12 * kHour - 10 * kMinute && wait <= 12 * kHour);
}

// Everything a box can go through, in any order. It never opens before the
// real end, and a wearer who leaves it alone is never held longer than for
// the owner's time and ten minutes for every loss of power (four hours for a
// box in deep sleep). When it has the time again it has the real end again.
void anythingInAnyOrder() {
  for (unsigned seed = 0; seed < 400; seed++) {
    std::mt19937 dice(seed);
    const auto below = [&dice](int64_t n) {
      return static_cast<int64_t>(dice() % static_cast<uint64_t>(n));
    };
    int64_t real = kNow + below(kDay);  // the time out there
    const bool online = below(4) != 0;  // before the lock
    newBox(online ? real : 0);
    real += 4 * kSecond;
    const int64_t duration = kHour + below(6 * kDay);
    lockFor(duration);
    int64_t realEnd = real + duration;
    int64_t mostLeft = duration;        // while the box has power
    bool endIsReal = online;            // the box had it on a real date
    uint64_t knownEnd = read().lockEnd;
    bool clockLost = false;

    const auto fail = [&](const char* what) {
      std::fprintf(stderr, "seed %u: %s (left %lld, at most %lld)\n", seed,
                   what, static_cast<long long>(left()),
                   static_cast<long long>(mostLeft));
      assert(false);
    };
    const auto check = [&] {
      if (!holds() || !flag(Keys::base, Keys::Base::isLocked))
        fail("lost its lock");
      if (timeIsUp(read().lockEnd, wallMs) && real < realEnd - 5 * kSecond)
        fail("opens early");
      if (left() > (mostLeft > 0 ? mostLeft : 0) + 5 * kSecond &&
          !(isWallClockSet() && endIsReal && read().lockEnd == knownEnd))
        fail("holds too long");
      if (missesClockLocked() && !clockLost)
        fail("waits for a time that it has");
    };
    const auto powerCut = [&](int64_t unnoted) {
      real += below(3) == 0 ? below(2 * kDay) : below(kHour);
      start(0);
      real += 4 * kSecond;
      mostLeft += unnoted;
      clockLost = true;
    };
    for (int step = 0; step < 40; step++) {
      const int64_t minutes = 1 + below(below(3) == 0 ? 600 : 30);
      switch (below(6)) {
        case 0:  // awake
          run(minutes * kMinute);
          real += minutes * kMinute;
          mostLeft -= minutes * kMinute;
          break;
        case 1:  // deep sleep, four hours at most
          real += (minutes % 240) * kMinute;
          mostLeft -= (minutes % 240) * kMinute;
          pass((minutes % 240) * kMinute);
          if (below(3) == 0) {
            powerCut((minutes % 240) * kMinute + 10 * kMinute);
          } else {
            start(wallMs);
            real += 4 * kSecond;
          }
          break;
        case 2:
          powerCut(10 * kMinute);
          break;
        case 3: {  // power goes again during the start, at any write
          real += below(kHour);
          resetClockCorrectionForTest();
          wallMs = 4 * kSecond;
          monotonicUs = 4 * kSecond * 1000;
          preferences.writesLeft = static_cast<int>(below(12));
          try {
            checkAtStart();
          } catch (const Preferences::PowerLoss&) {
          }
          powerCut(10 * kMinute);
          break;
        }
        case 4:  // online for a moment
          setClock(real + kSecond);
          real += kSecond;
          clockLost = false;
          if (endIsReal) {
            if (read().lockEnd != knownEnd) fail("another end");
          } else {
            knownEnd = read().lockEnd;
            realEnd = static_cast<int64_t>(knownEnd);
            endIsReal = true;
          }
          if (left() > 0 || mostLeft > 0) mostLeft = left();
          break;
        case 5: {  // the owner sets the time
          const int64_t time = kMinute + below(6 * kDay);
          if (send(setTime(time)) != Verdict::GO) fail("refuses the time");
          realEnd = real + time;
          mostLeft = time;
          endIsReal = isWallClockSet();
          knownEnd = read().lockEnd;
          clockLost = false;
          break;
        }
      }
      check();
    }
  }
}

// The clock moves while the box is on: the time left does not change.
void theClockIsCorrected() {
  for (const int64_t jump : {-50 * kMinute, 50 * kMinute}) {
    newBox(kNow);
    lockFor(3 * kHour);
    const uint32_t version = localTimerCorrectionVersion();
    setClock(wallMs + kSecond + jump);
    assert(left() == 3 * kHour - kSecond);
    assert(localTimerCorrectionVersion() == version + 1);
    // Once is enough.
    assert(!processPendingLocalTimerClockCorrections());

    // Before the session starts, or before its time is set, a jump is no
    // matter for it.
    newBox(kNow);
    assert(send(offer()) == Verdict::GO);
    setClock(wallMs + kSecond + jump);
    assert(accept());
    assert(!processPendingLocalTimerClockCorrections());
    assert(left() == 3 * kHour);
  }

  // A session from before a restart ends when it always would have. The
  // clock had fallen behind by then.
  newBox(kNow);
  lockFor(3 * kHour);
  const uint64_t end = read().lockEnd;
  pass(2 * kHour);
  start(wallMs - 3 * kMinute);
  setClock(kNow + 2 * kHour + kMinute);
  assert(read().lockEnd == end);

  // Never longer than its duration, though: a clock that went back further
  // than the session had run is one the box cannot go by.
  newBox(kNow);
  lockFor(3 * kHour);
  start(wallMs - 3 * kMinute);
  assert(left() == 3 * kHour && !read().clockLost);
}

void busyPreferences() {
  newBox(kNow);
  preferencesBusy = true;
  assert(send(offer()) == Verdict::STORAGE_BUSY);
  assert(!accept() && !read().read);
  preferencesBusy = false;
  preferences.failWrite = true;
  assert(send(offer()) == Verdict::NOT_STORED);
  assert(!holds() && !sessionStored());
  preferences.failWrite = false;
  assert(send(offer()) == Verdict::GO);
  preferences.failWrite = true;
  assert(!accept());
  preferences.failWrite = false;
  assert(!flag(Keys::base, Keys::Base::isLocked));
  assert(accept());
  lockConfirmed();
  preferences.failWrite = true;
  assert(send(setTime(kHour)) == Verdict::NOT_STORED);
  preferences.failWrite = false;
  assert(left() == 3 * kHour);

  // What is left could not be written down: that is not forgotten.
  pass(kMinute);
  assert(noteTime());
  const uint64_t noted = number(Keys::Session::timeLeft);
  assert(noted == static_cast<uint64_t>(3 * kHour - kMinute));
  pass(kMinute);
  preferences.failWrite = true;
  assert(!noteTime());
  preferences.failWrite = false;
  preferencesBusy = true;
  assert(!noteTime());
  preferencesBusy = false;
  assert(number(Keys::Session::timeLeft) == noted);
  assert(noteTime());
  assert(number(Keys::Session::timeLeft) == noted - kMinute);
  // It is tried again within seconds, not after ten minutes.
  pass(10 * kMinute);
  preferences.failWrite = true;
  serviceTime();
  preferences.failWrite = false;
  pass(5 * kSecond);
  serviceTime();
  assert(number(Keys::Session::timeLeft) == static_cast<uint64_t>(left()));
}

// A box whose key cannot be read obeys nobody from afar.
void aLostKeyLeavesTheWearerAWayOut() {
  newBox(kNow);
  allowEmergencyUnlockLocked();
  assert(!sessionStored());
  lockFor(3 * kHour);
  assert(!read().emergencyUnlock);
  allowEmergencyUnlockLocked();
  assert(read().emergencyUnlock && holds());

  // Nobody else's session is changed.
  newBox(kNow);
  setText(Keys::session, Keys::Session::sessionId, "theirs");
  setText(Keys::session, Keys::Session::lockState, "locked");
  setFlag(Keys::session, Keys::Session::isEUnlock, false);
  setFlag(Keys::base, Keys::Base::isLocked, true);
  allowEmergencyUnlockLocked();
  assert(!read().emergencyUnlock);
}

// As the break page leaves them in flash.
void tenMinutesOfABreak() {
  setFlag(Keys::base, Keys::Base::lockHeld, false);
  setFlag(Keys::session, Keys::Session::isActiveBreak, true);
  setNumber(Keys::Session::breakStart, wallMs);
  pass(10 * kMinute);
  setNumber(Keys::Session::breakLast, wallMs);
}

// Power goes at every single write of a session, with and without the clock.
// Whatever is left in flash, the box starts as something it can go on from.
void powerGoesAtAnyWrite() {
  // What is left of the lock afterwards is never less than `least`.
  struct Step {
    const char* name;
    void (*before)();
    void (*run)();
    int64_t least = 2 * kHour - kMinute;
  };
  static const Step steps[] = {
      {"offer", [] {}, [] { send(offer()); }},
      {"offer after a session of the dashboard's",
       [] { endedAtTheDashboards("completed"); }, [] { send(offer()); }},
      {"decline after a session of the dashboard's",
       [] { endedAtTheDashboards("completed"); send(offer()); },
       [] { end(End::DECLINED); tidy(); }},
      {"unlock after a session of the dashboard's",
       [] { endedAtTheDashboards("completed"); lockFor(3 * kHour); },
       [] {
         send(command(Action::UNLOCK, "s-1"), true);
         motorOpens();
         paddleOpened();
         tidy();
       }},
      {"accept", [] { send(offer()); }, [] { accept(); }},
      {"withdraw", [] { send(offer()); },
       [] { send(command(Action::UNLOCK, "s-1")); tidy(); }},
      {"decline", [] { send(offer()); }, [] { end(End::DECLINED); tidy(); }},
      {"remove the owner", [] { send(offer()); }, [] { dropLocked(); }},
      {"longer", [] { lockFor(3 * kHour); }, [] { send(setTime(9 * kHour)); }},
      {"shorter", [] { lockFor(3 * kHour); }, [] { send(setTime(kHour)); },
       -kMinute},
      {"note", [] { lockFor(3 * kHour); pass(kMinute); }, [] { noteTime(); }},
      {"unlock", [] { lockFor(3 * kHour); },
       [] {
         send(command(Action::UNLOCK, "s-1"), true);
         motorOpens();
         paddleOpened();
         tidy();
       }},
      {"emergency", [] { lockFor(3 * kHour); },
       [] { endLocked(End::EMERGENCY); motorOpens(); paddleOpened(); tidy(); }},
      {"the clock is lost", [] { lockFor(3 * kHour); },
       [] { wallMs = 4 * kSecond; checkAtStart(); }},
      {"the clock is lost again",
       [] { lockFor(3 * kHour); start(0); run(20 * kMinute); },
       [] { wallMs = 4 * kSecond; checkAtStart(); }},
      {"the clock is lost during a break",
       [] { lockFor(3 * kHour); tenMinutesOfABreak(); },
       [] { wallMs = 4 * kSecond; checkAtStart(); }, kHour},
      {"the clock comes back",
       [] { lockFor(3 * kHour); start(0); },
       [] { setClock(kNow + kHour); }},
      {"the clock comes back during a break",
       [] { lockFor(3 * kHour); tenMinutesOfABreak(); start(0); },
       [] { setClock(kNow + kHour); }, kHour},
  };
  for (const Step& step : steps) {
    for (const int64_t clock : {kNow + kHour, int64_t(0)}) {
      int forgotten = 0;
      for (int writes = 0;; ++writes) {
        newBox(kNow);
        step.before();
        preferences.writesLeft = writes;
        bool lost = false;
        try {
          step.run();
        } catch (const Preferences::PowerLoss&) {
          lost = true;
        }
        start(clock);

        const Stored box = read();
        const bool locked = flag(Keys::base, Keys::Base::isLocked);
        const auto complain = [&](bool fine) {
          if (fine) return;
          std::fprintf(stderr, "%s, power lost at write %d, clock %lld\n",
                       step.name, writes, static_cast<long long>(clock));
          assert(false);
        };
        // A box that is locked for the owner knows until when, and that is
        // never longer than the owner said.
        if (locked) {
          complain(holds() && same(box.id, "s-1"));
          complain(box.lockEnd != 0 && left() <= 9 * kHour);
          complain(left() <= static_cast<int64_t>(box.duration));
          complain(left() >= step.least);
          // All of these locks began with the time set.
          complain(clock != 0 || box.clockLost);
          complain(number(Keys::Session::timeLeft) ==
                   static_cast<uint64_t>(left() > 0 ? left() : 1));
          // Ten minutes of the break are used, also without the clock. A
          // power cut can forget them at one write, and never adds to them.
          if (box.onBreak && clock == 0) {
            const uint64_t used = number(Keys::Session::breakUsed) +
                                  number(Keys::Session::breakLast) -
                                  number(Keys::Session::breakStart);
            if (used == 0) ++forgotten;
            complain(used == static_cast<uint64_t>(10 * kMinute) ||
                     (used == 0 && forgotten == 1));
          }
          complain(send(command(Action::UNLOCK, "s-1"), true) == Verdict::GO);
        } else if (holds()) {
          // An open box holds an offer or nothing.
          complain(box.phase == Phase::OFFERED && same(box.id, "s-1"));
          complain(accept() && left() == 3 * kHour);
        } else {
          // Nothing is left that would pass for a session.
          complain(phaseOf(text(Keys::session, Keys::Session::lockState)
                               .c_str()) != Phase::OFFERED);
          complain(!reportLocked().owners);
          // What the dashboard has not heard yet is there again.
          if (std::strstr(step.name, "of the dashboard's") != nullptr) {
            complain(storedAs("completed") && datesStand() && nothingAside());
          }
          complain(send(offer("s-2")) == Verdict::GO);
        }
        // The answer is never lost: how a session that is gone has ended.
        if (!locked && !box.byOwner &&
            std::strncmp(step.name, "unlock", 6) == 0) {
          complain(box.lastEnd == End::OWNER);
        }
        if (!lost) break;
        assert(writes < 200);
      }
    }
  }
}
// The same for an offer beside the wearer's own lock. That lock stands with
// its end, and it is beside a whole offer or alone, or beside the session of
// the dashboard's that had ended before.
void powerGoesWhileTheOfferBesideALockEnds() {
  for (const int row : {0, 1, 2, 3}) {
    void (*const end)() = row % 2 == 0 ? declineTheOffer : withdrawTheOffer;
    const bool aside = row >= 2;
    for (const int64_t clock : {kNow + kMinute, int64_t(0)}) {
      for (int writes = 0;; ++writes) {
        newBox(kNow);
        if (aside) endedAtTheDashboards("abandoned");
        lockByTheWearerDuringAnOffer();
        const uint64_t lockEnd = read().lockEnd;
        preferences.writesLeft = writes;
        bool lost = false;
        try {
          end();
        } catch (const Preferences::PowerLoss&) {
          lost = true;
        }
        start(clock);
        assert(read().lockEnd == lockEnd);
        if (holds()) {
          assert(lost && !read().timeDisplay);
          assert(text(Keys::session, Keys::Session::lockName) == "Evening");
        } else if (aside) {
          assert(storedAs("abandoned") && nothingAside());
          assert(holderOf(read()) == Holder::WEARER && read().timeDisplay);
        } else {
          assert(onlyTheWearersLockIsLeft());
        }
        if (!lost) break;
        assert(writes < 200);
      }
    }
  }
}
}  // namespace

int main() {
  anOfferIsStoredAsItIsMade();
  aNameTheScreenCannotDrawCountsAsNone();
  aSessionRunsItsCourse();
  aBlockedPaddleKeepsTheSession();
  theOtherEnds();
  breaks();
  nobodyElsesSessionIsTouched();
  anOfferMeetsTheWearersOwnLock();
  theDashboardsEndedSessionWaits();
  removingTheOwner();
  theClockIsLost();
  theClockIsLostAroundABreak();
  theClockWasNeverSet();
  aTimerOfTheWearerLeavesNothingBehind();
  anythingInAnyOrder();
  theClockIsCorrected();
  busyPreferences();
  aLostKeyLeavesTheWearerAWayOut();
  powerGoesAtAnyWrite();
  powerGoesWhileTheOfferBesideALockEnds();
}
'''


class OwnerSessionStoreTests(unittest.TestCase):
    def test_the_owners_session_in_flash(self):
        run_with_firmware_clock(STORE_TEST, "-DLKBX_OWNER_CONTROL")


if __name__ == "__main__":
    unittest.main()
