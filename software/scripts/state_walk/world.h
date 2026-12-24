#pragma once

// The world around the box: everything standins.h and the firmware's own
// headers only declare. walk.cpp includes this after the firmware's sources.
// See README.md.
//
// A step that depends on something outside the box (does the dashboard answer,
// what does it say, is Wi-Fi there) asks choose() for it. The walk plays the
// step once for every answer.

namespace walk {

// The walk itself is wrong, or the firmware uses something it has no stand-in
// for: stop at once instead of drawing conclusions.
[[noreturn]] inline void stopWalk(const std::string &why) {
    fprintf(stderr, "state walk: %s\n", why.c_str());
    exit(2);
}

// ── Time ────────────────────────────────────────────────────────────────────
//
// The clock stands still. Stored times are one of a few values around kNow,
// and a step of its own moves one of them into the past (walk.cpp). The box's
// uptime starts every step at the same value and runs only within the step.

constexpr uint64_t kMinute = 60 * 1000;
constexpr uint64_t kHour = 60 * kMinute;
constexpr uint64_t kDay = 24 * kHour;
constexpr uint64_t kNow = 1800000000000ULL;
constexpr uint32_t kUptime = 10 * 1000 * 1000;
constexpr uint32_t kAMinuteAgo = kUptime - kMinute;
inline uint32_t uptime = kUptime;

// ── Tasks ───────────────────────────────────────────────────────────────────

struct TaskEnded {};   // vTaskDelete(nullptr)
struct PassOver {};    // a task that runs on has finished one round
struct JobWaits {};    // the sign-in task waits for the network or the broker
struct Restarted {};   // esp_restart(), a finished update or deep sleep

enum Job : uint8_t {
    HELLO,
    PREFLIGHT_SCREEN,
    WIFI_CHECK,
    WIFI_CONNECT,
    UPDATES_AT_BOOT,
    CLOCK,
    SIGN_IN,
    PAIRING_CHECK,
    PAIRING_POLL,
    BOOT_READ,
    CALIBRATION,
    COUNTDOWN,
    BREAK_TIME,
    UPDATE_CHECK,
    UPDATE,
    JOBS,
    NO_JOB = JOBS,
};

struct JobEntry {
    const TaskParams &task;
    TaskHandle_t &handle;
};
inline const JobEntry kJobs[JOBS] = {
    {Tasks::drawHello, TaskHandles::drawHello},
    {Tasks::preflightScreen, TaskHandles::preflightScreen},
    {Tasks::checkWifi, TaskHandles::checkWifi},
    {Tasks::wifiConnect, TaskHandles::wifiConnect},
    {Tasks::checkUpdates, TaskHandles::checkUpdates},
    {Tasks::syncClock, TaskHandles::syncClock},
    {Tasks::mqttConnect, TaskHandles::mqttConnect},
    {Tasks::pairingCheck, TaskHandles::pairingCheck},
    {Tasks::pairingPoll, TaskHandles::pairingPoll},
    {Tasks::syncLockState, TaskHandles::syncLockState},
    {Tasks::calibrate, TaskHandles::calibrate},
    {Tasks::unlockTimer, TaskHandles::unlockTimer},
    {Tasks::breakTimer, TaskHandles::breakTimer},
    {Tasks::updateCheck, TaskHandles::updateCheck},
    {Tasks::update, TaskHandles::update},
};
inline TaskFunction_t jobFunctions[JOBS] = {};
inline Job playing = NO_JOB;

inline TaskHandle_t handleOf(Job job) {
    return reinterpret_cast<TaskHandle_t>(static_cast<uintptr_t>(job) + 1);
}

// How far the sign-in task got when the box had to go on without it.
enum class SignIn : uint8_t {
    NOT_RUNNING,
    STARTED,           // at boot, before its page has gone on
    WAITS_FOR_ANSWER,  // no network, or the dashboard did not sign the box in
    WAITS_FOR_BROKER,  // signed in, the broker has not answered yet
};

// ── The world itself ────────────────────────────────────────────────────────

struct World {
    uint32_t running = 0;  // the jobs under way, one bit each
    SignIn signIn = SignIn::NOT_RUNNING;
    bool online = false;
    bool paddleClosed = false;
    bool backplateOn = true;
    bool motorJammed = false;     // the paddle stays where it is
    bool magnetsMisread = false;  // the closed paddle reads open
    bool motorA = false, motorB = false;
};
inline World world;

inline bool runs(Job job) { return (world.running >> job) & 1u; }
inline void ended(Job job) {
    world.running &= ~(1u << job);
    // Some tasks leave their handle behind; nothing looks at those again.
    if (job != SIGN_IN) kJobs[job].handle = nullptr;
}

// What happened while a step was played.
struct StepLog {
    bool opened = false;  // the paddle went from closed to open, if only briefly
    bool closed = false;
    const char *broken = nullptr;  // a rule about the firmware's own helpers
};
inline StepLog stepLog;
inline void breaksRule(const char *what) {
    if (stepLog.broken == nullptr) stepLog.broken = what;
}

// ── Answers from outside ────────────────────────────────────────────────────

enum class Ask : uint8_t {
    NETWORK,    // is the box on Wi-Fi after a restart
    DASHBOARD,  // does the dashboard answer at all
    SIGN_IN,    // does it sign the box in
    BROKER,     // does the broker let the box in within 30 seconds
    SESSION,    // what the dashboard says about the session
    QUESTION,   // what it answers to "may this box open"
    UPDATES,    // what the check for an update finds
    INSTALL,    // does the update install
    CABLE,      // is the box on USB power when it is told to sleep
    PAIRING,    // is the box paired with an account
    ASKS,
};

// One answer per question within a step, however often the step asks.
struct Choices {
    std::vector<uint8_t> script;
    std::vector<uint8_t> options;
    size_t at = 0;
    int8_t made[static_cast<size_t>(Ask::ASKS)];

    void restart() {
        at = 0;
        memset(made, -1, sizeof(made));
    }
    void begin() {
        script.clear();
        options.clear();
        restart();
    }
    int choose(Ask ask, int count) {
        int8_t &answer = made[static_cast<size_t>(ask)];
        if (answer >= 0) return answer;
        if (at == script.size()) {
            script.push_back(0);
            options.push_back(static_cast<uint8_t>(count));
        }
        answer = static_cast<int8_t>(script[at++]);
        return answer;
    }
    // The next set of answers to the same step; false after the last.
    bool next() {
        script.resize(at);
        options.resize(at);
        while (!script.empty() && script.back() + 1 >= options.back()) {
            script.pop_back();
            options.pop_back();
        }
        if (script.empty()) return false;
        ++script.back();
        restart();
        return true;
    }
};
inline Choices choices;

inline bool dashboardAnswers() { return choices.choose(Ask::DASHBOARD, 2) == 0; }

// What the dashboard can say about the session when the box asks for it: set
// by the walk (walk.cpp).
inline int sessionBodies = 0;
inline std::function<std::string(int)> sessionBody;

// ── Settings in flash ───────────────────────────────────────────────────────

Settings settings;

// The firmware names a setting by the address of its key, a constant with one
// address in this program.
struct Places {
    struct Entry {
        bool session;
        const char *key;
    };
    std::vector<Entry> entries;
    std::unordered_map<const void *, int> found[2];
};
inline Places places;

int settingPlace(bool session, const char *key) {
    auto &found = places.found[session];
    const auto known = found.find(key);
    if (known != found.end()) return known->second;
    if (places.entries.size() == Settings::kPlaces) stopWalk("too many settings");
    for (const Places::Entry &entry : places.entries) {
        if (entry.session == session && strcmp(entry.key, key) == 0) {
            stopWalk(std::string("two addresses for the setting ") + key);
        }
    }
    places.entries.push_back({session, key});
    const int place = static_cast<int>(places.entries.size()) - 1;
    found.emplace(key, place);
    return place;
}

struct Texts {
    std::unordered_map<std::string, uint64_t> numbers;
    std::vector<const std::string *> texts;
};
inline Texts texts;
uint64_t textNumber(const char *text) {
    const auto entry = texts.numbers.emplace(text, texts.texts.size());
    if (entry.second) texts.texts.push_back(&entry.first->first);
    return entry.first->second;
}
const std::string &textOf(uint64_t number) { return *texts.texts.at(number); }

inline bool settingsTaken = false;

// ── The waiting sign-in task ────────────────────────────────────────────────
//
// It can wait for minutes while the box is used. To go on, the real function
// is played again from its beginning up to the point where it waited, with the
// same answers, and there the situation it now wakes up in is put into place.

inline SignIn retracing = SignIn::NOT_RUNNING;
inline std::function<void()> wakeUp;

inline void clientEvent(esp_mqtt_event_id_t id, std::string topic = "",
                        std::string data = "") {
    esp_mqtt_event_t event{};
    event.event_id = id;
    event.client = mqttClient;
    event.data = data.data();
    event.data_len = event.total_data_len = static_cast<int>(data.size());
    event.topic = topic.data();
    event.topic_len = static_cast<int>(topic.size());
    event.msg_id = 1;
    mqtt_event_handler(nullptr, nullptr, id, &event);
}

inline void waitInSignIn(uint32_t ms) {
    const bool booting = lkbx->sm->is("init.preflight.mqttConnecting"_s);
    const bool signedIn = mqttClient != nullptr;
    if (retracing == SignIn::NOT_RUNNING && signedIn && !mqttConnected) {
        // Polling for the broker's answer. At boot the page waits for it.
        // Later on the answer is a step of its own.
        if (!booting) {
            world.signIn = SignIn::WAITS_FOR_BROKER;
            throw JobWaits{};
        }
        if (ms == 500 && choices.choose(Ask::BROKER, 2) == 0) {
            clientEvent(MQTT_EVENT_CONNECTED);
        }
    }
    if (ms < 5000 || booting) return;
    if (retracing != SignIn::NOT_RUNNING) {
        retracing = SignIn::NOT_RUNNING;
        wakeUp();
        return;
    }
    world.signIn = SignIn::WAITS_FOR_ANSWER;
    throw JobWaits{};
}

}  // namespace walk

// ── Chip ────────────────────────────────────────────────────────────────────

uint32_t millis() { return walk::uptime; }

int lockboxGetTimeOfDay(struct timeval *tv, void *) {
    tv->tv_sec = walk::kNow / 1000;
    tv->tv_usec = 0;
    return 0;
}
time_t lockboxTime(time_t *out) {
    const time_t now = walk::kNow / 1000;
    if (out != nullptr) *out = now;
    return now;
}

int digitalRead(int pin) {
    using walk::world;
    if (pin == Pins::Magnetics::tmr1 || pin == Pins::Magnetics::tmr2 ||
        pin == Pins::Magnetics::tmr3) {
        return world.paddleClosed && !world.magnetsMisread ? LOW : HIGH;
    }
    if (pin == Pins::Magnetics::hall1 || pin == Pins::Magnetics::hall2) {
        return world.backplateOn ? LOW : HIGH;
    }
    if (pin == Pins::Buttons::buttonEnter) {
        // The calibration waits for a press: every second look finds one.
        static bool level = false;
        level = !level;
        return level ? HIGH : LOW;
    }
    return LOW;
}

void digitalWrite(int pin, int level) {
    using walk::world;
    if (pin != Pins::MOTOR::A && pin != Pins::MOTOR::B) return;
    (pin == Pins::MOTOR::A ? world.motorA : world.motorB) = level == HIGH;
    if (world.motorA == world.motorB || world.motorJammed) return;
    if (world.motorA && world.paddleClosed) walk::stepLog.opened = true;
    if (world.motorB && !world.paddleClosed) walk::stepLog.closed = true;
    world.paddleClosed = world.motorB;
}

void esp_restart() { throw walk::Restarted{}; }
void enterSleep(uint64_t wakeDelayMs, const std::function<void()> &before) {
    if (wakeDelayMs == 1 || walk::choices.choose(walk::Ask::CABLE, 2) == 1) {
        return;
    }
    if (before) before();
    throw walk::Restarted{};
}

// ── FreeRTOS ────────────────────────────────────────────────────────────────

void vTaskDelay(TickType_t ms) {
    walk::uptime += ms;
    const bool roundOver =
        (walk::playing == walk::COUNTDOWN && (ms == 100 || ms == 1000)) ||
        (walk::playing == walk::BREAK_TIME && ms == 250) ||
        (walk::playing == walk::PAIRING_POLL && ms == 1000);
    if (roundOver) throw walk::PassOver{};
    if (walk::playing == walk::SIGN_IN) walk::waitInSignIn(ms);
}

void vTaskDelete(TaskHandle_t task) {
    if (task == nullptr) throw walk::TaskEnded{};
    if (task != walk::handleOf(walk::SIGN_IN)) {
        walk::stopWalk("a task ends another one that the walk does not expect");
    }
    walk::ended(walk::SIGN_IN);
    walk::world.signIn = walk::SignIn::NOT_RUNNING;
}

TaskHandle_t xTaskGetCurrentTaskHandle() {
    return walk::handleOf(walk::playing);
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t function, const char *name,
                                   uint32_t, void *, UBaseType_t,
                                   TaskHandle_t *handle, BaseType_t) {
    // It only switches the motor off once the paddle has reached its end.
    if (strcmp(name, Tasks::currentWatch.name) == 0) {
        Motor::clear();
        return pdPASS;
    }
    // It only draws.
    if (strcmp(name, Tasks::drawMenu.name) == 0) return pdPASS;
    for (int job = 0; job < walk::JOBS; ++job) {
        const walk::JobEntry &entry = walk::kJobs[job];
        if (strcmp(name, entry.task.name) != 0) continue;
        if (handle != &entry.handle) {
            walk::stopWalk(std::string("another handle for the task ") + name);
        }
        if (walk::runs(static_cast<walk::Job>(job))) {
            walk::breaksRule("a task is started a second time");
        }
        walk::jobFunctions[job] = function;
        walk::world.running |= 1u << job;
        *handle = walk::handleOf(static_cast<walk::Job>(job));
        if (job == walk::SIGN_IN) {
            walk::world.signIn = walk::SignIn::STARTED;
        }
        return pdPASS;
    }
    walk::stopWalk(std::string("no job for the task ") + name);
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t) {
    if (walk::settingsTaken) {
        walk::breaksRule("the settings are taken while they are taken");
        return pdFALSE;
    }
    walk::settingsTaken = true;
    return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t) {
    walk::settingsTaken = false;
    return pdTRUE;
}

// ── services/settings.cpp ───────────────────────────────────────────────────

SemaphoreHandle_t preferencesMutex = nullptr;
LockboxPreferences preferences;

bool LockboxPreferences::begin(const char *name, bool readOnly) {
    if (open_ != Open::NO) {
        walk::breaksRule("the settings are opened while they are open");
        return false;
    }
    session_ = strcmp(name, Keys::session) == 0;
    if (!session_ && strcmp(name, Keys::base) != 0) {
        walk::stopWalk(std::string("no settings called ") + name);
    }
    open_ = readOnly ? Open::READ : Open::WRITE;
    return true;
}
void LockboxPreferences::end() { open_ = Open::NO; }

bool LockboxPreferences::isKey(const char *key) {
    return open_ != Open::NO &&
           walk::settings.kinds[walk::settingPlace(session_, key)] !=
               walk::Settings::NOTHING;
}
bool LockboxPreferences::getBool(const char *key, bool otherwise) {
    const int place = walk::settingPlace(session_, key);
    return open_ != Open::NO &&
                   walk::settings.kinds[place] == walk::Settings::FLAG
               ? walk::settings.values[place] != 0
               : otherwise;
}
uint64_t LockboxPreferences::getULong64(const char *key, uint64_t otherwise) {
    const int place = walk::settingPlace(session_, key);
    return open_ != Open::NO &&
                   walk::settings.kinds[place] == walk::Settings::NUMBER
               ? walk::settings.values[place]
               : otherwise;
}
String LockboxPreferences::getString(const char *key, const char *otherwise) {
    const int place = walk::settingPlace(session_, key);
    return open_ != Open::NO &&
                   walk::settings.kinds[place] == walk::Settings::TEXT
               ? String(walk::textOf(walk::settings.values[place]).c_str())
               : String(otherwise);
}
bool LockboxPreferences::put(const char *key, walk::Settings::Kind kind,
                             uint64_t value) {
    if (open_ != Open::WRITE) return false;
    const int place = walk::settingPlace(session_, key);
    walk::settings.kinds[place] = kind;
    walk::settings.values[place] = value;
    return true;
}
size_t LockboxPreferences::putBool(const char *key, bool value) {
    return put(key, walk::Settings::FLAG, value) ? 1 : 0;
}
size_t LockboxPreferences::putInt(const char *key, int value) {
    return put(key, walk::Settings::NUMBER, static_cast<uint64_t>(value)) ? 4
                                                                          : 0;
}
size_t LockboxPreferences::putULong64(const char *key, uint64_t value) {
    return put(key, walk::Settings::NUMBER, value) ? 8 : 0;
}
size_t LockboxPreferences::putString(const char *key, const char *value) {
    return put(key, walk::Settings::TEXT, walk::textNumber(value))
               ? strlen(value)
               : 0;
}
size_t LockboxPreferences::putString(const char *key, const String &value) {
    return putString(key, value.c_str());
}
bool LockboxPreferences::remove(const char *key) {
    return put(key, walk::Settings::NOTHING, 0);
}
bool LockboxPreferences::clear() {
    if (open_ != Open::WRITE) return false;
    for (size_t place = 0; place < walk::places.entries.size(); ++place) {
        if (walk::places.entries[place].session != session_) continue;
        walk::settings.kinds[place] = walk::Settings::NOTHING;
        walk::settings.values[place] = 0;
    }
    return true;
}
String LockboxPreferences::getStoredString(const char *key) {
    return isKey(key) ? getString(key, "") : String();
}
bool LockboxPreferences::getSessionIdentity(String &id, String &state) {
    if (!begin(Keys::session)) return false;
    id = getStoredString(Keys::Session::sessionId);
    state = getStoredString(Keys::Session::lockState);
    end();
    return true;
}
bool LockboxPreferences::getLockedState() {
    if (!begin(Keys::base)) return false;
    const bool locked = getBool(Keys::Base::isLocked, false);
    end();
    return locked;
}

// ── Wi-Fi, dashboard, broker ────────────────────────────────────────────────

WiFiManager wm;
bool WiFiManager::getWiFiIsSaved() { return true; }
wl_status_t WiFiClass::status() {
    using walk::SignIn;
    if (walk::retracing != SignIn::NOT_RUNNING) {
        return walk::retracing == SignIn::WAITS_FOR_BROKER ? WL_CONNECTED
                                                           : WL_DISCONNECTED;
    }
    return walk::world.online ? WL_CONNECTED : WL_DISCONNECTED;
}
void requestWifiPortal() {}

struct HttpPending {};
namespace walk {
inline HttpPending question, stateRead;
// The request whose answer arrives in this step.
inline HttpPending *answered = nullptr;

inline int request(const String &url, String *payload) {
    const auto is = [&url](const char *path) { return url.endsWith(path); };
    auto answer = [payload](const char *text) {
        if (payload != nullptr) *payload = text;
        return 200;
    };
    if (is("/api/lockbox/auth")) {
        const char *signedIn =
            "{\"clientId\":\"box\",\"username\":\"box\",\"password\":\"box\","
            "\"sessionId\":\"box\",\"pairingCode\":\"ABC123\",\"hueShift\":0,"
            "\"isPaired\":true}";
        if (retracing == SignIn::WAITS_FOR_BROKER) return answer(signedIn);
        if (!dashboardAnswers()) return -1;
        if (choices.choose(Ask::SIGN_IN, 2) == 0) return answer(signedIn);
        answer("{}");
        return 401;
    }
    if (!dashboardAnswers()) return -1;
    if (is(Str::Api::LOCKBOX_IS_PAIRED)) {
        if (choices.choose(Ask::PAIRING, 2) == 1) return 418;
        return answer(
            (std::string("{\"macAddress\":\"") + getMacAddresss().c_str() +
             "\"}").c_str());
    }
    if (is(Str::Api::HEALTH_CHECK)) return answer("{}");
    if (url.startsWith(String(RAD_SERVER) + Str::Api::LOCKBOX_STATE)) {
        return answer(
            sessionBody(choices.choose(Ask::SESSION, sessionBodies)).c_str());
    }
    stopWalk(std::string("no answer for ") + url.c_str());
}
}  // namespace walk

int get(const String &url, String *payload, int, int) {
    return walk::request(url, payload);
}
int getWithDeviceSecret(const String &url, const String &, String *payload,
                        int, int) {
    return walk::request(url, payload);
}
int getWithDeviceToken(const String &url, const String &, String *, int, int) {
    walk::stopWalk(std::string("no answer for ") + url.c_str());
}
int post(const String &url, const String &, String *payload, int, int) {
    return walk::request(url, payload);
}
int post(const String &url, const JsonDocument &, String *payload, int, int) {
    return walk::request(url, payload);
}
HttpPending *postDetached(const String &, const JsonDocument &, int) {
    return &walk::question;
}
HttpPending *getDetachedWithDeviceSecret(const String &, const String &, int) {
    return &walk::stateRead;
}
HttpPending *getDetachedWithDeviceToken(const String &, const String &, int) {
    return &walk::stateRead;
}
bool takeHttpResult(HttpPending *&pending, int &code, String *payload) {
    if (pending != walk::answered) return false;
    if (pending == &walk::stateRead) {
        code = walk::request(
            String(RAD_SERVER) + Str::Api::LOCKBOX_STATE + "box", payload);
    } else {
        // Granted, refused, "I know no such session", "Chaster does not
        // answer", or no answer at all.
        static const char *const kAnswers[] = {
            "true}", "false,\"reason\":\"Not yet\"}",
            "false,\"code\":\"no_session\"}",
            "false,\"code\":\"unavailable\"}"};
        const int said = walk::choices.choose(walk::Ask::QUESTION, 5);
        code = said == 4 ? -1 : 200;
        if (said != 4) {
            *payload = String("{\"ok\":true,\"sessionId\":\"") +
                       ask.sessionId + "\",\"action\":\"" +
                       askActionText(ask.action) + "\",\"allowed\":" +
                       kAnswers[said];
        }
    }
    pending = nullptr;
    return true;
}
void abandonHttp(HttpPending *&pending) { pending = nullptr; }
bool stopHttpWorker() { return true; }

bool mqttConnected = false;
volatile bool bootHttpDone = false;
esp_mqtt_client_handle_t mqttClient = nullptr;
const char *mqtt_server = "broker.test";
const int mqtt_port = 8883;
std::atomic<bool> isTimeSynced{false};

esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *) {
    static char client;
    return reinterpret_cast<esp_mqtt_client_handle_t>(&client);
}
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t) { return ESP_OK; }
int esp_mqtt_client_enqueue(esp_mqtt_client_handle_t, const char *,
                            const char *, int, int, int, bool) {
    return 1;
}
void destroyMqtt() {
    mqttClient = nullptr;
    mqttConnected = false;
}
void rememberMqttSettings(const esp_mqtt_client_config_t &, const char *) {}
void retryMqttStartLater() {}
void noteMqttLink(bool) {}
bool mqttStopRequested() { return false; }
const String &mqttClientId() {
    static const String id("box");
    return id;
}
bool applyLastWill(const String &) { return true; }
void trustBroker(esp_mqtt_client_config_t &) {}

bool updateTime() {
    if (WiFiClass::status() != WL_CONNECTED || !walk::dashboardAnswers()) {
        return false;
    }
    isTimeSynced = true;
    return true;
}

// ── services/deviceIdentity.cpp and the pairing code ────────────────────────

String deviceSecretForRequest() { return "secret"; }
String deviceTokenForRequest() { return ""; }
String deviceIdForRequest() { return ""; }
bool signedInWithV2() { return false; }
void noteSignIn(bool) {}
void applyAuthCommandKey(const String &) {}
String cloudTopic() { return "box"; }
bool openCloudCommand(const char *, const char *frame, size_t,
                      String &command) {
    command = frame;
    return true;
}
String sealCloudReport(const char *, lockbox::security::ReportKind,
                       const String &report) {
    return report;
}
String lastWillForConnection(const char *, const char *,
                             const String &plainWill) {
    return plainWill;
}
DeviceKeyOutcome prepareDeviceKey() { return DeviceKeyOutcome::unavailable; }

void acceptPairingCode(const String &, const String &) {}
String currentPairingCode() { return ""; }
bool pairingCodeRefreshDue() { return false; }
void markPairingCodeRefreshAttempt() {}
void markPairingCodePaired() {}
bool pairingCodeIsPaired() { return true; }

// ── utils/update.cpp ────────────────────────────────────────────────────────

bool shouldForceUpdate() { return false; }
bool firmwareUpdateIsStaged() { return false; }
bool checkDatabaseForUpdate() {
    using updateCheck::Outcome;
    static constexpr Outcome kFound[] = {
        Outcome::UP_TO_DATE, Outcome::NO_ANSWER, Outcome::UPDATE_READY};
    const Outcome found = kFound[walk::choices.choose(walk::Ask::UPDATES, 3)];
    updateCheck::record(found);
    return found == Outcome::UPDATE_READY;
}
bool prepareSoftwareUpdate() { return true; }
bool updateSoftware() {
    if (walk::choices.choose(walk::Ask::INSTALL, 2) == 0) {
        throw walk::Restarted{};
    }
    return false;
}
void finalizeHealthyFirmwareBoot() {}

// ── Helpers without a part in the walk ──────────────────────────────────────

PowerSensor ina;
radble::Server radBleServer;
volatile IdleState idleState = IdleState::NOT_IDLE;
unsigned long sleepDuration = 0;
void setNotIdle(const char *) {}
bool stopIdleTask() { return true; }
bool getStablePaddleLocked() { return isPaddleLocked(); }
void serviceLegacyBle() {}
void serviceBleAdvertising() {}
void hardwareHealthHeartbeat(bool) {}
void hardwareHealthMenuProgress() {}
void hardwareHealthMqttConnected(const char *) {}

namespace eventLog {
SourceScope::SourceScope(EventSource source) : previous_(source) {}
SourceScope::~SourceScope() {}
void setTaskSource(EventSource) {}
void noteMotorCommand() {}
void observeLocked(bool) {}
void observeOpen() {}
void observeOpenPaddle() {}
void observeBreak() {}
void recordEmergency() {}
}  // namespace eventLog

// ── Pages: nothing is drawn ─────────────────────────────────────────────────

void MenuUI::draw(Adafruit_GFX &, int, int, const MenuItem *, int) {}
namespace ui {
TextCanvas::TextCanvas(uint16_t width, uint16_t height)
    : GFXcanvas1(width, height) {}
TextCanvas::~TextCanvas() {}
}  // namespace ui

void LKBX::drawLoadingScreen(const String &, const String &) {}
void LKBX::drawLoadingAnimation() {}
void LKBX::pauseLoadingAnimation() {}
void LKBX::stopLoadingAnimation() {}
void LKBX::setLoadingText(const char *) {}
void LKBX::drawPage(const TextPage *) {}
void LKBX::drawPairingCode(bool) {}
void LKBX::drawNotice(const char *, const String &, const Action &,
                      const Action &) {}
void LKBX::drawAskAnswer() {}
void LKBX::drawAcceptLock() {}
void LKBX::drawVoteQR() {}
void LKBX::drawUpdateCheckFailed() {}
void LKBX::drawBreakEndRequest(const String &) {}
void LKBX::drawQRCode(const String &, const String &, const String &,
                      const String &, const Action &, const Action &, bool) {}
void LKBX::drawLockAnimation() {}
bool LKBX::drawLockedActions() { return true; }
bool LKBX::repaintLockedPage() { return true; }
void LKBX::drawReadyToUnlock() {}
void LKBX::drawTimerConfig() { duration = 0; }
void LKBX::drawTimerUnavailable() { duration = 0; }
void LKBX::drawWelcomePage() {}
void LKBX::openWelcomeBlePairing() {}
void LKBX::openBlePairingPage() {}
void LKBX::drawBlePairingPage() {}
void LKBX::drawWelcomeBlePairing() {}
void LKBX::drawBleForgetConfirm() {}
void LKBX::drawBleForgotten() {}
void LKBX::forgetBlePairings() {}
void LKBX::serviceBlePairing() {}
bool LKBX::blePairingCanRetry() const { return false; }
