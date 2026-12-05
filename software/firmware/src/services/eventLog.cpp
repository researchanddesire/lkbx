#include "eventLog.h"

#include <Arduino.h>
#include <esp_log.h>
#include <esp_random.h>

#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "services/serverOnline.h"
#include "services/settings.h"
#include "utils/clockCorrection.h"

namespace eventLog {
namespace {

using lockbox::events::Event;
using lockbox::events::EventLog;
using lockbox::events::Observation;
using lockbox::events::Outcome;
using lockbox::events::PendingSource;

// Which source each task acts for, by task handle. Not thread_local: on
// ESP-IDF that reserves a TLS block at the top of every task's stack, and the
// stacks on this board are sized to the byte. A task that ends clears its
// entry first (SourceScope), so a new task that reuses its handle starts
// with none.
struct TaskSource {
    TaskHandle_t task = nullptr;
    EventSource source = EventSource::unknown;
};
constexpr std::size_t kTaskSources = 12;
TaskSource taskSources[kTaskSources];
portMUX_TYPE taskSourceMux = portMUX_INITIALIZER_UNLOCKED;

EventSource currentSource() {
    const TaskHandle_t self = xTaskGetCurrentTaskHandle();
    EventSource source = EventSource::unknown;
    portENTER_CRITICAL(&taskSourceMux);
    for (const TaskSource &entry : taskSources) {
        if (entry.task == self) {
            source = entry.source;
            break;
        }
    }
    portEXIT_CRITICAL(&taskSourceMux);
    return source;
}

void setCurrentSource(EventSource source) {
    const TaskHandle_t self = xTaskGetCurrentTaskHandle();
    bool stored = source == EventSource::unknown;
    portENTER_CRITICAL(&taskSourceMux);
    TaskSource *own = nullptr;
    TaskSource *unused = nullptr;
    for (TaskSource &entry : taskSources) {
        if (entry.task == self) own = &entry;
        else if (entry.task == nullptr && unused == nullptr) unused = &entry;
    }
    if (source == EventSource::unknown) {
        if (own != nullptr) *own = TaskSource{};
    } else if (own != nullptr || unused != nullptr) {
        TaskSource &entry = own != nullptr ? *own : *unused;
        entry.task = self;
        entry.source = source;
        stored = true;
    }
    portEXIT_CRITICAL(&taskSourceMux);
    // Only the label is lost: the event is logged as "unknown".
    if (!stored) ESP_LOGW(EVENT_LOG_TAG, "No room to note a task's source");
}

// Read and written with the preferences mutex held.
EventLog eventLogState;

// Written in state machine actions, read where the check runs.
PendingSource pendingSource;
portMUX_TYPE pendingMux = portMUX_INITIALIZER_UNLOCKED;

class PreferencesStore final : public lockbox::events::Store {
 public:
    bool read(const char *key, std::uint64_t &value) override {
        value = preferences.getULong64(key, 0);
        return true;
    }
    bool write(const char *key, std::uint64_t value) override {
        return preferences.putULong64(key, value) == sizeof(value);
    }
};

std::uint16_t freshLogId() {
    const auto id = static_cast<std::uint16_t>(esp_random() & 0xFFFFU);
    return id != 0 ? id : 1;
}

// With the preferences mutex held and the namespace open.
bool ensureLoaded(PreferencesStore &store) {
    if (eventLogState.loaded()) return true;
    if (eventLogState.load(store, freshLogId())) {
        ESP_LOGI(EVENT_LOG_TAG, "Event log %u: events %lu to %lu",
                 static_cast<unsigned>(eventLogState.logId()),
                 static_cast<unsigned long>(eventLogState.oldest()),
                 static_cast<unsigned long>(eventLogState.newest()));
        return true;
    }
    ESP_LOGE(EVENT_LOG_TAG, "Could not read the event log");
    return false;
}

void observe(Observation observation) {
    EventSource source;
    const std::uint32_t nowMs = millis();
    const EventSource current = currentSource();
    portENTER_CRITICAL(&pendingMux);
    source = pendingSource.take(current, nowMs);
    portEXIT_CRITICAL(&pendingMux);

    // UTC seconds, or 0 while the clock has never been set.
    std::uint32_t time = 0;
    if (isWallClockSet()) {
        const int64_t wallMs = currentWallClockMs();
        if (wallMs > 0 && wallMs / 1000 <= static_cast<int64_t>(UINT32_MAX)) {
            time = static_cast<std::uint32_t>(wallMs / 1000);
        }
    }
    const bool synced = isTimeSynced.load(std::memory_order_acquire);

    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        ESP_LOGE(EVENT_LOG_TAG, "Preferences busy; observation %u not logged",
                 static_cast<unsigned>(observation));
        return;
    }
    Outcome outcome = Outcome::failed;
    Event event;
    PreferencesStore store;
    // A phase the log already holds is the common case (every entry of the
    // home page, every check of a held lock): it does not open the namespace.
    bool changes = true;
    if (eventLogState.loaded()) {
        const auto decision =
            lockbox::events::decide(eventLogState.phase(), observation);
        changes = decision.record || decision.next != eventLogState.phase();
    }
    if (!changes) {
        outcome = Outcome::unchanged;
    } else if (preferences.begin(Keys::events, false)) {
        if (ensureLoaded(store)) {
            outcome = eventLogState.observe(store, observation, source, time,
                                            synced, &event);
        }
        preferences.end();
    }
    const auto phase = static_cast<unsigned>(eventLogState.phase());
    xSemaphoreGive(preferencesMutex);

    switch (outcome) {
        case Outcome::recorded:
            ESP_LOGI(EVENT_LOG_TAG, "Event %lu: %s (%s)%s",
                     static_cast<unsigned long>(event.seq),
                     lockbox::events::typeName(event.type),
                     lockbox::events::sourceName(event.source),
                     event.clockSynced ? "" : ", clock not verified");
            break;
        case Outcome::adopted:
            ESP_LOGI(EVENT_LOG_TAG, "Event log starts in phase %u", phase);
            break;
        case Outcome::failed:
            ESP_LOGE(EVENT_LOG_TAG, "Could not store observation %u",
                     static_cast<unsigned>(observation));
            break;
        case Outcome::unchanged:
        default:
            break;
    }
}

}  // namespace

SourceScope::SourceScope(EventSource source) : previous_(currentSource()) {
    setCurrentSource(source);
}

SourceScope::~SourceScope() { setCurrentSource(previous_); }

void setTaskSource(EventSource source) { setCurrentSource(source); }

void noteMotorCommand() {
    const std::uint32_t nowMs = millis();
    const EventSource source = currentSource();
    portENTER_CRITICAL(&pendingMux);
    pendingSource.note(source, nowMs);
    portEXIT_CRITICAL(&pendingMux);
}

void observeLocked(bool timed) {
    observe(timed ? Observation::timerLocked : Observation::locked);
}

void observeOpen() { observe(Observation::open); }

void observeBreak() { observe(Observation::breakStarted); }

void recordEmergency() { observe(Observation::emergency); }

bool readPage(std::uint32_t after, std::size_t limit, char *out,
              std::size_t size) {
    if (out == nullptr || size == 0) return false;
    out[0] = '\0';
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(250)) != pdTRUE) {
        return false;
    }
    std::size_t length = 0;
    PreferencesStore store;
    if (preferences.begin(Keys::events, false)) {
        if (ensureLoaded(store)) {
            length = eventLogState.page(store, after, limit, out, size);
        }
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    return length > 0;
}

}  // namespace eventLog
