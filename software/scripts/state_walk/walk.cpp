// Walks through every situation the Lockbox's state machine can get into and
// checks a few rules in each of them. See README.md.
//
// This is one program with the firmware's own sources, unchanged, and the box
// around them from standins.h and world.h.

#include "standins.h"

#include "state/LKBX.h"
#include "services/helpers/initMQTT.h"

#include "constants/Pins.cpp"
#include "motor/Motor.cpp"
#include "tasks/TaskParams.cpp"
#include "utils/clockCorrection.cpp"
#include "state/LKBX.cpp"
#include "state/LKBX.break.cpp"
#include "state/LKBX.menu.cpp"
#include "state/LKBX.chaster.cpp"
#include "state/LKBX.acceptLock.cpp"
#include "state/LKBX.wifi.cpp"

LKBX *lkbx = nullptr;

#include "world.h"

#include <deque>
#include <map>
#include <optional>

namespace walk {

static BufferedDisplay screen;
static AiEsp32RotaryEncoder dial;
alignas(Motor) static unsigned char motorMemory[sizeof(Motor)];
alignas(LKBX) static unsigned char boxMemory[sizeof(LKBX)];
static Motor *const motor = reinterpret_cast<Motor *>(motorMemory);

// ── Pages ───────────────────────────────────────────────────────────────────

template <class Policy>
sml::back::sm_impl<Policy> coreOf(const sml::back::sm<Policy> &);
using MachineCore = decltype(coreOf(*lkbx->sm));
constexpr int kPages = sml::aux::size<MachineCore::states_t>::value;
static std::string pageNames[kPages];

static auto &pageNumber() {
    return sml::aux::get<MachineCore>(lkbx->sm->sub_sms_).current_state_[0];
}
static void learnPageNames() {
    const auto here = pageNumber();
    for (int page = 0; page < kPages; ++page) {
        pageNumber() = page;
        lkbx->sm->visit_current_states(
            [page](auto state) { pageNames[page] = state.c_str(); });
    }
    pageNumber() = here;
}

// Pages by name, or by the start of their names ("lockMenu*").
class Pages {
  public:
    Pages(std::initializer_list<const char *> names) : names_(names) {}
    bool operator[](int page) {
        if (names_.size() != 0) find();
        return in_[page];
    }
    bool here() { return (*this)[pageNumber()]; }

  private:
    void find() {
        for (const std::string name : names_) {
            const bool start = name.back() == '*';
            const size_t length = name.size() - (start ? 1 : 0);
            bool found = false;
            for (int page = 0; page < kPages; ++page) {
                if (start ? pageNames[page].compare(0, length, name, 0,
                                                    length) == 0
                          : pageNames[page] == name) {
                    in_[page] = found = true;
                }
            }
            if (!found) stopWalk("no page called " + name);
        }
        names_.clear();
    }
    std::vector<const char *> names_;
    std::array<bool, kPages> in_{};
};

// ── Stored settings, for the rules and the steps ────────────────────────────

static bool storedFlag(bool session, const char *key, bool otherwise = false) {
    const int place = settingPlace(session, key);
    return settings.kinds[place] == Settings::FLAG ? settings.values[place] != 0
                                                   : otherwise;
}
static uint64_t storedNumber(bool session, const char *key) {
    const int place = settingPlace(session, key);
    return settings.kinds[place] == Settings::NUMBER ? settings.values[place]
                                                     : 0;
}
static std::string storedText(bool session, const char *key) {
    const int place = settingPlace(session, key);
    return settings.kinds[place] == Settings::TEXT
               ? textOf(settings.values[place])
               : std::string();
}
static void store(bool session, const char *key, Settings::Kind kind,
                  uint64_t value) {
    const int place = settingPlace(session, key);
    settings.kinds[place] = kind;
    settings.values[place] = value;
}

// ── A situation ─────────────────────────────────────────────────────────────
//
// Everything the next step depends on. The box and its machine are copied
// whole, so that a new field cannot be forgotten here.

static int delaySetBy = 0;  // the page that asked for the delayed Done

struct Situation {
    LKBX box = *lkbx;
    Motor motorState = *motor;
    Settings stored = settings;
    World around = world;
    naturalUnlock::Tracker opening = naturalUnlock::tracker;
    emergencyReport::Owed report = emergencyReport::owed;
    AskInFlight asking = ask;
    HttpPending *reading = stateReadPending;
    esp_mqtt_client_handle_t client = mqttClient;
    long delay = delayTimeout;
    int delayPage = delaySetBy;
    bool clock = isTimeSynced;
    bool connected = mqttConnected;

    void putBack() const {
        lkbx->~LKBX();
        new (lkbx) LKBX(box);
        *motor = motorState;
        settings = stored;
        world = around;
        naturalUnlock::tracker = opening;
        emergencyReport::owed = report;
        ask = asking;
        stateReadPending = reading;
        mqttClient = client;
        delayTimeout = delay;
        delaySetBy = delayPage;
        isTimeSynced = clock;
        mqttConnected = connected;
        for (int job = 0; job < JOBS; ++job) {
            kJobs[job].handle =
                runs(static_cast<Job>(job)) ? handleOf(static_cast<Job>(job))
                                            : nullptr;
        }
        uptime = kUptime;
    }
};

// Private without the word, so standins.h does not open it.
template <bool Motor::*field>
struct Opened {
    friend bool isInverted(const Motor &motor) { return motor.*field; }
};
bool isInverted(const Motor &motor);
template struct Opened<&Motor::isInverted>;

// Uptimes, counters and drawing details that make no difference to what the
// box does next get one value, so that the same situation is recognised.
static void tidy() {
    static Pages menuPages{"home.idle", "home.settings", "lockMenu"};
    static Pages timerPage{"timer"};
    static Pages bootPages{"init*"};
    LKBX &box = *lkbx;

    // Every time the box remembers was a minute ago.
    box.offerStartedMs = box.decisionPublishedMs = box.breakCooldownUpdatedMs =
        box.unlockTimerCheckedMs = box.countdownWatchedMs = kAMinuteAgo;
    if (box.emergencyWaitSinceMs != 0) box.emergencyWaitSinceMs = kAMinuteAgo;
    if (box.clockRetryStartedMs != 0) box.clockRetryStartedMs = kAMinuteAgo;
    if (delayTimeout > 1) {
        delayTimeout = 1;
        delaySetBy = pageNumber();
    } else if (delayTimeout <= 0) {
        delayTimeout = delaySetBy = 0;
    }

    // Which pass of a task looked when only matters within the step.
    box.unlockTimerMissing = false;
    box.countdownNeedsWatch = false;
    box.menuVisit = 0;
    box.menuWatch = box.pairingWatch = MissingTask();

    // Only for drawing and for reports.
    box.lockedPageOnScreen = lockedPage::Page::NONE;
    box.askOutcome = AskOutcome::UNANSWERED;
    box.askChasterUnavailable = false;
    box.askReason[0] = '\0';
    box.welcomePageShown = box.bleForgetOk = false;
    box.timerPage = LKBX::TimerPage::DIAL;
    box.logger.stateChangeMessagePending = false;
    lockedReport::tracker.clear();
    decisionReport::tracker.clear();
    unsentReport::holder.clear();

    // Left over from a page that has gone.
    dial.value = 0;
    if (!menuPages.here()) {
        box.activeMenu = nullptr;
        box.menuSize = 0;
    }
    if (!timerPage.here()) box.duration = 0;
    if (!bootPages.here()) {
        box.initNeedsPairing = box.initPairingStatusKnown = false;
    }

    // The motor's movements are counted; only the last one can be waited for.
    naturalUnlock::Tracker &opening = naturalUnlock::tracker;
    using Stage = naturalUnlock::Tracker::Stage;
    if (opening.stage == Stage::OPENING) {
        if (opening.movement == motor->lockId) {
            opening.movement = 1;
        } else {
            opening.clear();
        }
    } else if (opening.stage == Stage::ACCEPTED) {
        opening.acceptedMs = kUptime;
    }
    motor->lockId = 1;
    motor->lockCount = motor->unlockCount = 0;

    // Questions are numbered; so are the reads of the state.
    if (ask.pending == nullptr && !ask.toSend) {
        ask = AskInFlight();
        box.askOrder = kNoAskOrder;
        box.askAction = AskAction::UNLOCK;
    } else {
        ask.sendAtMs = kAMinuteAgo;
        ask.order = nextAskOrder(kNoAskOrder, ask.action);
        box.askOrder = ask.order;
    }
    StateRead &read = box.stateReadPlan;
    read.wanted_ = read.inFlight_ ? (read.wanted_ != read.attemptFor_ ? 2 : 1)
                                  : (read.pending() ? 1 : 0);
    read.attemptFor_ = read.inFlight_ ? 1 : 0;
    read.served_ = 0;
    read.failures_ = 0;
    read.attemptedMs_ = kAMinuteAgo;

    emergencyReport::Owed &owed = emergencyReport::owed;
    owed.lastAttemptMs_ = kAMinuteAgo;
    owed.attempts_ = 0;
}

struct Key {
    uint64_t a = 0x9E3779B97F4A7C15ULL, b = 0xC2B2AE3D27D4EB4FULL;
    void add(uint64_t value) {
        a = (a ^ value) * 0x9FB21C651E98DF25ULL;
        a ^= a >> 32;
        b = (b + value + (b << 6)) * 0xD6E8FEB86659FD93ULL;
        b ^= b >> 29;
    }
    bool operator==(const Key &other) const {
        return a == other.a && b == other.b;
    }
};
struct KeyHash {
    size_t operator()(const Key &key) const { return key.a ^ key.b; }
};

static Key keyOfHere() {
    // A setting that is missing reads like these, whoever asks.
    static const auto readsAsNothing = [](int place) {
        const Places::Entry &entry = places.entries[place];
        if (settings.kinds[place] == Settings::TEXT) {
            return textOf(settings.values[place]).empty();
        }
        return settings.values[place] == 0 &&
               strcmp(entry.key, Keys::Session::isTimeDisp) != 0 &&
               strcmp(entry.key, Keys::Session::isEUnlock) != 0;
    };
    static const int report = settingPlace(false, Keys::Base::emergencyReport);

    const LKBX &box = *lkbx;
    Key key;
    key.add(pageNumber());
    for (size_t place = 0; place < places.entries.size(); ++place) {
        const bool nothing = settings.kinds[place] == Settings::NOTHING ||
                             readsAsNothing(static_cast<int>(place));
        key.add(nothing ? 0 : settings.kinds[place]);
        // The report's text says when it was written and nothing else new.
        key.add(nothing || static_cast<int>(place) == report
                    ? 0
                    : settings.values[place]);
    }
    key.add(world.running);
    uint64_t flags = 0;
    const auto flag = [&flags](bool value) { flags = flags << 1 | value; };
    flag(world.online);
    flag(world.paddleClosed);
    flag(world.backplateOn);
    flag(world.motorJammed);
    flag(world.magnetsMisread);
    flag(world.motorA);
    flag(world.motorB);
    flag(isTimeSynced);
    flag(mqttConnected);
    flag(mqttClient != nullptr);
    flag(Pins::isButtonSwapped());
    flag(isInverted(*motor));
    flag(motor->isCalibrated);
    flag(naturalUnlock::tracker.held);
    flag(ask.toSend);
    flag(ask.pending != nullptr);
    flag(ask.chaster);
    flag(ask.sendAttempts > 1);
    flag(stateReadPending != nullptr);
    flag(box.stateReadPlan.inFlight_);
    flag(box.initNeedsPairing);
    flag(box.initPairingStatusKnown);
    flag(box.emergencyReportLoaded);
    flag(box.emergencyAckToRecord);
    flag(box.emergencyStateAsked);
    flag(box.emergencyWaitSinceMs != 0);
    flag(box.clockRetryStartedMs != 0);
    flag(box.pendingWifiSsid.isEmpty());
    flag(box.offerSessionId.isEmpty());
    flag(box.duration != 0);
    const emergencyReport::Owed &owed = emergencyReport::owed;
    flag(owed.owed_);
    flag(owed.forSession_);
    flag(owed.mayBeSent_);
    flag(owed.acknowledged_);
    flag(owed.toRecord_);
    flag(owed.sentOnce_);
    flag(owed.msgId_ >= 0);
    flag(owed.stored_.empty());
    key.add(flags);
    key.add(static_cast<uint64_t>(world.signIn));
    key.add(static_cast<uint64_t>(naturalUnlock::tracker.stage));
    key.add(box.stateReadPlan.wanted_);
    key.add(static_cast<uint64_t>(ask.action));
    key.add(textNumber(ask.sessionId.c_str()));
    key.add(textNumber(box.offerSessionId.c_str()));
    key.add(static_cast<uint64_t>(delayTimeout) << 32 | delaySetBy);
    key.add(box.menuSize);
    for (int entry = 0; entry < box.menuSize; ++entry) {
        key.add(static_cast<uint64_t>(box.activeMenu[entry].id));
    }
    return key;
}

// ── Playing on ──────────────────────────────────────────────────────────────

static void play(Job job) {
    playing = job;
    try {
        jobFunctions[job](lkbx);
        stopWalk("a task has returned");
    } catch (const TaskEnded &) {
        ended(job);
        if (job == SIGN_IN) world.signIn = SignIn::NOT_RUNNING;
    } catch (const PassOver &) {
    } catch (const JobWaits &) {
    }
    playing = NO_JOB;
}

// What the box does within a tenth of a second after every step: tasks notice
// that their page has gone, and the delay task hands over what the step asked
// it for. Answers and delayed events are steps of their own.
static void settle() {
    static Pages countdownPages{"locked.timer",    "locked.ready*",
                                "locked.frozen",   "lockMenu",
                                "lockMenu.sleep",  "lockMenu.vote",
                                "emergency.blocked"};
    static Pages breakPage{"locked.break"};
    static Pages pairingPages{"pairing", "init.preflight.pairingPrompt"};
    for (int pass = 0; pass < 3; ++pass) {
        const int before = pageNumber();
        if (runs(COUNTDOWN) && !countdownPages.here()) ended(COUNTDOWN);
        if (runs(PAIRING_POLL) && !pairingPages.here()) ended(PAIRING_POLL);
        if (runs(BREAK_TIME) && !breakPage.here()) {
            ended(BREAK_TIME);
            stampBreakEnd();
        }
        uptime += 100;
        lkbx->serviceBootSteps();
        lkbx->serviceChasterAsk();
        lkbx->serviceStateRead();
        if (pageNumber() == before) return;
    }
    stopWalk("the box does not settle on " + pageNames[pageNumber()]);
}

// Power on, up to the page that asks whether the box is paired. Nobody can do
// anything to the box before that, so this is one step.
static std::optional<Situation> signingIn;
static void boot() {
    static Pages earlyPages{"init",
                            "init.preflight",
                            "init.preflight.wifiCheck",
                            "init.preflight.wifiConnecting",
                            "init.preflight.updateCheck",
                            "init.preflight.datetimeSync",
                            "init.preflight.mqttConnecting"};
    playing = NO_JOB;
    settingsTaken = false;
    preferences.end();
    world.running = 0;
    world.signIn = SignIn::NOT_RUNNING;
    world.motorA = world.motorB = false;
    for (const JobEntry &job : kJobs) job.handle = nullptr;
    naturalUnlock::tracker.clear();
    emergencyReport::owed = emergencyReport::Owed();
    ask = AskInFlight();
    stateReadPending = nullptr;
    delayTimeout = 0;
    isTimeSynced = mqttConnected = bootHttpDone = false;
    mqttClient = nullptr;
    world.online = choices.choose(Ask::NETWORK, 2) == 0;
    new (motor) Motor();
    if (lkbx != nullptr) lkbx->~LKBX();
    lkbx = reinterpret_cast<LKBX *>(boxMemory);
    new (lkbx) LKBX(screen, dial, *motor, mqttClient);
    if (pageNames[0].empty()) learnPageNames();
    while (earlyPages.here()) {
        settle();
        int job = 0;
        while (job < JOBS && !runs(static_cast<Job>(job))) ++job;
        if (job == JOBS) stopWalk("nothing goes on at boot");
        if (job == SIGN_IN && !signingIn) {
            tidy();
            signingIn.emplace();
        }
        play(static_cast<Job>(job));
    }
}

// The sign-in task wakes up where it waited (waitInSignIn).
static void goOnWithSignIn() {
    const Situation here;
    const SignIn waitedFor = world.signIn;
    signingIn->putBack();
    retracing = waitedFor;
    wakeUp = [&here] { here.putBack(); };
    play(SIGN_IN);
    if (retracing != SignIn::NOT_RUNNING) stopWalk("the sign-in took another way");
}

// ── What the dashboard says ─────────────────────────────────────────────────

struct Terms {
    bool timeShown = true;
    bool chaster = false;
    bool breaks = true;
    bool keyholderBreaks = false;
    bool emergency = true;
    bool timer = true;  // false: a lock without an end
    uint64_t breakEvery = 0;
};
static Terms terms;

enum class Said : uint8_t {
    OFFER,
    LOCKED,           // its end ahead
    LOCKED_TIME_UP,   // its end a minute ago
    LOCKED_NO_END,
    FROZEN,
    HELD,             // Chaster would not let it open yet
    BREAK,            // without a date: no box has opened for it yet
    BREAK_NEW,        // began just now
    BREAK_OLD,        // began three minutes ago
    BREAK_ENDING,
    CLEAR,            // the session the box holds is over
    CLEAR_UNNAMED,
    CLEAR_OTHER,
    OTHER_OFFER,      // the same for another session
    OTHER_LOCKED,
};
static const char *const kSaid[] = {
    "a lock is offered",
    "locked, time left",
    "locked, time is up",
    "locked, no end",
    "locked and frozen",
    "locked, held for Chaster",
    "a break",
    "a break that began now",
    "a break that began three minutes ago",
    "the break should end",
    "the session is over",
    "a session is over, no name",
    "another session is over",
    "another lock is offered",
    "locked in another session",
};

constexpr uint64_t kLockTime = 3 * kHour;
constexpr uint64_t kBreakTime = 30 * kMinute;

static std::string json(bool value) { return value ? "true" : "false"; }

// One session as the dashboard sends it, over the broker or as an answer.
static std::string sessionJson(Said said, bool overBroker) {
    const bool other = said == Said::OTHER_OFFER || said == Said::OTHER_LOCKED;
    const bool offer = said == Said::OFFER || said == Said::OTHER_OFFER;
    const bool frozen = said == Said::FROZEN || said == Said::HELD;
    const char *state =
        offer                                                 ? "pending"
        : said >= Said::BREAK && said <= Said::BREAK_OLD      ? "break"
        : said == Said::BREAK_ENDING                          ? "break_ending"
                                                              : "locked";
    // The dashboard repeats the start the box has reported.
    uint64_t start = storedNumber(true, Keys::Session::lockStart);
    if (start == 0 || other) start = kNow;
    const uint64_t end = offer || said == Said::LOCKED_NO_END || !terms.timer
                             ? 0
                         : said == Said::LOCKED_TIME_UP ? kNow - kMinute
                                                        : kNow + kLockTime;
    const uint64_t breakStart = said == Said::BREAK_NEW   ? kNow
                                : said == Said::BREAK_OLD ? kNow - 3 * kMinute
                                                          : 0;
    std::string text = std::string("\"sessionId\":\"") + (other ? "S2" : "S1") +
                       "\",\"lockState\":\"" + state + "\"";
    const auto number = [&text](const char *name, uint64_t value) {
        text += std::string(",\"") + name + "\":" + std::to_string(value);
    };
    const auto truth = [&text](const char *name, bool value) {
        text += std::string(",\"") + name + "\":" + json(value);
    };
    number("lockStart", offer ? 0 : start);
    number("lockEnd", end);
    number("duration", overBroker ? kLockTime / 1000 : kLockTime);
    number("breakMax", kBreakTime);
    number("breakReg", terms.breakEvery);
    number("breakLast", 0);
    number("breakStart", breakStart);
    truth("isBreak", terms.breaks);
    truth("breakKeyholderOnly", terms.keyholderBreaks);
    truth("isEUnlock", terms.emergency);
    truth("isTimeDisp", terms.timeShown);
    truth("chasterControlled", terms.chaster);
    truth("isFrozen", frozen);
    if (frozen) {
        number("frozenAt", kNow - kHour);
        text += std::string(",\"freezeReason\":\"") +
                (said == Said::HELD ? "Waiting for Chaster: a vote" : "Pause") +
                "\"";
    }
    return text;
}

static std::vector<Said> messages, answers;

static void hear(Said said) {
    std::string text = "{\"type\":\"sync\",";
    if (said >= Said::CLEAR && said <= Said::CLEAR_OTHER) {
        text += "\"clear\":true";
        if (said == Said::CLEAR) text += ",\"sessionId\":\"S1\"";
        if (said == Said::CLEAR_OTHER) text += ",\"sessionId\":\"S9\"";
    } else {
        text += sessionJson(said, true);
    }
    clientEvent(MQTT_EVENT_DATA, "box", text + "}");
}

// ── Steps ───────────────────────────────────────────────────────────────────

enum class Act : uint8_t {
    PRESS,              // which: the menu entry
    BACK,
    DIAL,               // the wearer sets a time on the timer page
    DELAYED_DONE,
    JOB,                // which: the job
    QUESTION_ANSWERED,
    STATE_READ,
    SIGN_IN_GOES_ON,
    LOOK_AFTER,         // checkPendingStateChange, every 100 ms on the box
    OFFER_TIMES_OUT,
    JOINED_WIFI,        // on a page with the setup portal
    WIFI_LOST,
    WIFI_BACK,
    BROKER_ANSWERS,     // the first connection comes late
    REPORT_ARRIVED,     // the broker has the emergency report
    MESSAGE,            // which: Said
    TIME_PASSES,        // which: a row of kTimes
    ACCEPTED_LAPSES,
    POWER_CYCLE,
    FAULT,              // which: motor jams, magnets misread; again: it works
};
struct Step {
    Act act;
    uint8_t which;
};

// The stored times and what they become when time passes.
struct Passing {
    const char *name;
    bool session;
    const char *key;
    uint64_t from, to;
};
static const Passing kTimes[] = {
    {"the lock's time runs out", true, Keys::Session::lockEnd,
     kNow + kLockTime, kNow - kMinute},
    {"the lock is a day old", true, Keys::Session::lockStart, kNow,
     kNow - kDay},
    {"two minutes after the break", true, Keys::Session::breakLast, kNow,
     kNow - 2 * kMinute},
    {"ten hours after the break", true, Keys::Session::breakLast,
     kNow - 2 * kMinute, kNow - 10 * kHour},
    {"the break's time runs out", true, Keys::Session::breakStart, kNow,
     kNow - kBreakTime - kMinute},
    {"the lockout's time runs out", false, Keys::Base::emergencyEnd,
     kNow + kDay, kNow - kMinute},
};

static bool withFaults = false;

static void stepsFrom(std::vector<Step> &steps) {
    static Pages portalPages{"wmConfig",     "lockMenu.wifi",
                             "update.wifi",  "emergency.wifi",
                             "pairing.wifi", "init.preflight.wifiSetup"};
    static Pages timerPage{"timer"};
    static Pages offerPage{"acceptLock"};
    static Pages breakPage{"locked.break"};
    steps.clear();
    const auto add = [&steps](Act act, int which = 0) {
        steps.push_back({act, static_cast<uint8_t>(which)});
    };
    for (int entry = 0; entry < max(1, lkbx->menuSize); ++entry) {
        add(Act::PRESS, entry);
    }
    add(Act::BACK);
    if (timerPage.here() && lkbx->duration == 0) add(Act::DIAL);
    if (delayTimeout != 0) add(Act::DELAYED_DONE);
    for (int job = 0; job < JOBS; ++job) {
        if (job != SIGN_IN && runs(static_cast<Job>(job))) add(Act::JOB, job);
    }
    if (ask.pending != nullptr) add(Act::QUESTION_ANSWERED);
    if (stateReadPending != nullptr) add(Act::STATE_READ);
    if (world.signIn == SignIn::WAITS_FOR_ANSWER && world.online) {
        add(Act::SIGN_IN_GOES_ON);
    }
    if (world.signIn == SignIn::WAITS_FOR_BROKER) {
        if (mqttConnected) {
            add(Act::SIGN_IN_GOES_ON);
        } else if (world.online) {
            add(Act::BROKER_ANSWERS);
        }
    }
    add(Act::LOOK_AFTER);
    if (offerPage.here()) add(Act::OFFER_TIMES_OUT);
    if (portalPages.here()) add(Act::JOINED_WIFI);
    add(world.online ? Act::WIFI_LOST : Act::WIFI_BACK);
    if (mqttConnected) {
        if (emergencyReport::owed.msgId_ >= 0) add(Act::REPORT_ARRIVED);
        for (const Said said : messages) {
            add(Act::MESSAGE, static_cast<int>(said));
        }
    }
    for (size_t row = 0; row < std::size(kTimes); ++row) {
        const Passing &time = kTimes[row];
        if (storedNumber(time.session, time.key) != time.from) continue;
        // The break page writes this one down again and again.
        if (time.key == Keys::Session::breakLast && breakPage.here()) continue;
        add(Act::TIME_PASSES, static_cast<int>(row));
    }
    if (naturalUnlock::tracker.isAccepted(uptime)) add(Act::ACCEPTED_LAPSES);
    add(Act::POWER_CYCLE);
    if (withFaults) {
        add(Act::FAULT, 0);
        add(Act::FAULT, 1);
    }
}

static void connectAgain() {
    clientEvent(MQTT_EVENT_CONNECTED);
    lkbx->confirmServerClear();
}

static void playStep(Step step) {
    LKBX &box = *lkbx;
    switch (step.act) {
        case Act::PRESS:
            dial.value = step.which;
            box.sm->process_event(ButtonPress{});
            break;
        case Act::BACK:
            box.sm->process_event(BackPress{});
            break;
        case Act::DIAL:
            box.duration = kLockTime;
            break;
        case Act::DELAYED_DONE:
            delayTimeout = 0;
            box.sm->process_event(Done{});
            break;
        case Act::JOB:
            play(static_cast<Job>(step.which));
            break;
        case Act::QUESTION_ANSWERED:
            answered = &question;
            box.serviceChasterAsk();
            break;
        case Act::STATE_READ:
            answered = &stateRead;
            box.serviceStateRead();
            break;
        case Act::SIGN_IN_GOES_ON:
            goOnWithSignIn();
            break;
        case Act::OFFER_TIMES_OUT:
            box.offerStartedMs = uptime - 5 * kMinute;
            box.checkPendingStateChange();
            break;
        case Act::LOOK_AFTER:
            // A missing task is started again at the second look.
            box.checkPendingStateChange();
            uptime += 2001;
            box.checkPendingStateChange();
            break;
        case Act::JOINED_WIFI:
            if (!world.online) {
                world.online = true;
                if (mqttClient != nullptr) connectAgain();
            }
            box.sm->process_event(WifiConnected{});
            break;
        case Act::WIFI_LOST:
            world.online = false;
            if (mqttConnected) clientEvent(MQTT_EVENT_DISCONNECTED);
            break;
        case Act::WIFI_BACK:
            world.online = true;
            // The first connection is the sign-in task's.
            if (mqttClient != nullptr &&
                world.signIn != SignIn::WAITS_FOR_BROKER) {
                connectAgain();
            }
            break;
        case Act::BROKER_ANSWERS:
            clientEvent(MQTT_EVENT_CONNECTED);
            break;
        case Act::REPORT_ARRIVED:
            clientEvent(MQTT_EVENT_PUBLISHED);
            break;
        case Act::MESSAGE:
            hear(static_cast<Said>(step.which));
            break;
        case Act::TIME_PASSES: {
            const Passing &time = kTimes[step.which];
            store(time.session, time.key, Settings::NUMBER, time.to);
            break;
        }
        case Act::ACCEPTED_LAPSES:
            naturalUnlock::tracker.clear();
            break;
        case Act::POWER_CYCLE:
            throw Restarted{};
        case Act::FAULT:
            if (step.which == 0) {
                world.motorJammed = !world.motorJammed;
            } else {
                world.magnetsMisread = !world.magnetsMisread;
            }
            break;
    }
}

static bool restarted = false;  // within the last step
static void take(Step step) {
    stepLog = StepLog();
    restarted = false;
    answered = nullptr;
    try {
        playStep(step);
        answered = nullptr;
        settle();
    } catch (const Restarted &) {
        answered = nullptr;
        retracing = SignIn::NOT_RUNNING;
        restarted = true;
        boot();
        settle();
    }
    tidy();
}

static std::string describe(Step step) {
    static const char *const kJobNames[JOBS] = {
        "the first page is over", "the loading page is over",
        "the look for saved Wi-Fi", "the Wi-Fi connection",
        "the update check at boot", "the clock", "the sign-in",
        "the pairing check", "a look for the pairing", "the read at boot",
        "the calibration", "a pass of the countdown", "a pass of the break",
        "the update check", "the update"};
    switch (step.act) {
        case Act::PRESS:
            return lkbx->menuSize > 0
                       ? std::string("the wearer picks ") +
                             lkbx->activeMenu[step.which].name
                       : "the wearer presses the right button";
        case Act::BACK: return "the wearer presses the left button";
        case Act::DIAL: return "the wearer sets three hours";
        case Act::DELAYED_DONE: return "the delay is over";
        case Act::JOB: return kJobNames[step.which];
        case Act::QUESTION_ANSWERED: return "the question is answered";
        case Act::STATE_READ: return "the state is read";
        case Act::SIGN_IN_GOES_ON: return "the sign-in task goes on";
        case Act::LOOK_AFTER: return "the box looks after itself";
        case Act::OFFER_TIMES_OUT: return "the offer is five minutes old";
        case Act::JOINED_WIFI: return "the box joins a network";
        case Act::WIFI_LOST: return "Wi-Fi is gone";
        case Act::WIFI_BACK: return "Wi-Fi is back";
        case Act::BROKER_ANSWERS: return "the broker lets the box in";
        case Act::REPORT_ARRIVED: return "the emergency report has arrived";
        case Act::MESSAGE:
            return std::string("the dashboard sends: ") + kSaid[step.which];
        case Act::TIME_PASSES: return kTimes[step.which].name;
        case Act::ACCEPTED_LAPSES: return "15 seconds pass";
        case Act::POWER_CYCLE: return "the box restarts";
        case Act::FAULT:
            return step.which == 0 ? "the motor jams, or runs again"
                                   : "the magnets misread, or read again";
    }
    return "";
}
static std::string describeChoices() {
    static const char *const kAnswers[static_cast<size_t>(Ask::ASKS)][5] = {
        {"Wi-Fi", "no Wi-Fi"},
        {"", "no answer"},
        {"", "sign-in refused"},
        {"", "the broker is silent"},
        {},
        {"granted", "refused", "no such session", "Chaster is out of reach",
         "no answer"},
        {"up to date", "check failed", "an update"},
        {"installed", "failed"},
        {"", "on the cable"},
        {"", "not paired"},
    };
    std::string text;
    for (size_t kind = 0; kind < static_cast<size_t>(Ask::ASKS); ++kind) {
        const int made = choices.made[kind];
        if (made < 0) continue;
        const std::string answer =
            kind == static_cast<size_t>(Ask::SESSION)
                ? kSaid[static_cast<int>(answers[made])]
                : kAnswers[kind][made];
        if (!answer.empty()) text += (text.empty() ? "" : ", ") + answer;
    }
    return text.empty() ? text : " (" + text + ")";
}

}  // namespace walk

int main() {
    using namespace walk;
    messages = {Said::OFFER, Said::LOCKED, Said::LOCKED_TIME_UP, Said::LOCKED_NO_END, Said::FROZEN, Said::BREAK,
                Said::BREAK_NEW, Said::BREAK_OLD, Said::BREAK_ENDING, Said::CLEAR, Said::CLEAR_UNNAMED, Said::CLEAR_OTHER};
    answers = {Said::OFFER, Said::LOCKED, Said::LOCKED_TIME_UP, Said::FROZEN, Said::BREAK, Said::BREAK_OLD, Said::CLEAR};
    sessionBody = [](int which) {
        return answers[which] == Said::CLEAR ? std::string("{\"ok\":true,\"clear\":true}")
             : "{\"ok\":true,\"data\":{" + sessionJson(answers[which], false) + "}}";
    };
    sessionBodies = answers.size();
    store(false, Keys::Base::hasBeenOnboarded, Settings::FLAG, 1);
    store(false, Keys::Base::isMotorCalibrated, Settings::FLAG, 1);
    store(false, Keys::Base::isButtonCalibrated, Settings::FLAG, 1);

    struct Known { uint32_t parent; Step step; };
    std::unordered_map<Key, uint32_t, KeyHash> known;
    std::deque<Situation> open;
    std::vector<int> pages;
    size_t taken = 0;
    choices.begin();
    do {
        stepLog = StepLog();
        settings = Settings();
        world = World();
        store(false, Keys::Base::hasBeenOnboarded, Settings::FLAG, 1);
        store(false, Keys::Base::isMotorCalibrated, Settings::FLAG, 1);
        store(false, Keys::Base::isButtonCalibrated, Settings::FLAG, 1);
        boot();
        settle();
        tidy();
        printf("start: %s%s\n", pageNames[pageNumber()].c_str(), describeChoices().c_str());
        if (known.emplace(keyOfHere(), known.size()).second) { open.emplace_back(); pages.push_back(pageNumber()); }
    } while (choices.next());
    std::vector<Step> steps;
    const size_t limit = getenv("LIMIT") ? atol(getenv("LIMIT")) : 200000;
    while (!open.empty() && known.size() < limit) {
        const Situation here = std::move(open.front());
        open.pop_front();
        here.putBack();
        stepsFrom(steps);
        for (const Step step : steps) {
            choices.begin();
            do {
                here.putBack();
                take(step);
                ++taken;
                if (known.emplace(keyOfHere(), known.size()).second) { open.emplace_back(); pages.push_back(pageNumber()); }
            } while (choices.next());
        }
    }
    printf("%zu situations, %zu steps, %zu open\n", known.size(), taken, open.size());
    std::map<std::string, int> count;
    for (int p : pages) count[pageNames[p]]++;
    for (auto &c : count) printf("%8d %s\n", c.second, c.first.c_str());
    return 0;
}
