#include "trustedClock.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_sntp.h>
#include <soc/soc.h>
#include "ClockAuthority.h"

namespace {
portMUX_TYPE clockMux = portMUX_INITIALIZER_UNLOCKED;
lockbox::security::ClockAuthority authority;
uint32_t clockEpoch = 0;
uint64_t hintMs = 0;

SemaphoreHandle_t operationMutex() {
    static SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    return mutex;
}

SemaphoreHandle_t networkTimeMutex() {
    static SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    return mutex;
}

int64_t systemWallMs() {
    timeval tv{};
    gettimeofday(&tv, nullptr);
    return int64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

int setSystemMs(int64_t ms) {
    timeval tv{};
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return settimeofday(&tv, nullptr);
}

// The system clock runs on through a restart and through deep sleep. What
// ClockAuthority knows about it does not, so a time check also notes here, in
// memory that lasts as long as the clock does, that its hint is on the system
// clock and what the box's own clock read at that moment. Nothing initialises
// the note: after a loss of power it holds anything, which the seal shows.
struct ClockNote {
    uint32_t state;
    uint32_t seal;
    int64_t ownMs;
    int64_t hintMs;
};

// The note stands at the very end of the RTC memory. ESP-IDF keeps the running
// clock at the start of it, wherever the linker leaves room, and the first
// start after an update looks for the clock where the new version keeps it. A
// variable of ours in front of it (RTC_NOINIT_ATTR, RTC_DATA_ATTR) would move
// it, and that start would run on a random date (../../clock_memory_check.py).
volatile ClockNote& clockNote = *reinterpret_cast<volatile ClockNote*>(
    SOC_RTC_DATA_HIGH - sizeof(ClockNote));

constexpr uint32_t kOwnClock = 0;
constexpr uint32_t kHintOnClock = 0x48494E54;
// The system clock is being set and may read either date.
constexpr uint32_t kChanging = 0x4D4F5645;

uint32_t sealOf(int64_t ownMs, int64_t hintMs) {
    uint64_t mixed = uint64_t(ownMs) * 0x9E3779B97F4A7C15ULL;
    mixed = (mixed ^ uint64_t(hintMs)) * 0xC2B2AE3D27D4EB4FULL;
    return uint32_t(mixed >> 32);
}

bool putHintOnClock(int64_t ownMs, int64_t hint) {
    clockNote.state = kOwnClock;
    clockNote.ownMs = ownMs;
    clockNote.hintMs = hint;
    clockNote.seal = sealOf(ownMs, hint);
    clockNote.state = kChanging;
    const bool set = setSystemMs(hint) == 0;
    clockNote.state = kHintOnClock;
    return set;
}
}

void settleClockAfterRestart() {
    const uint32_t state = clockNote.state;
    const int64_t ownMs = clockNote.ownMs;
    const int64_t hint = clockNote.hintMs;
    const bool noted = (state == kHintOnClock || state == kChanging) &&
                       clockNote.seal == sealOf(ownMs, hint);
    const int64_t now = systemWallMs();
    // A clock behind the hint has lost its power since: it is unset anyway.
    if (noted && now >= hint) {
        clockNote.state = kChanging;
        // Which of two dates a clock reads that was just being set cannot be
        // told, so it counts as unset, as after a loss of power.
        setSystemMs(state == kHintOnClock ? ownMs + (now - hint) : 0);
    } else if (now < 0) {
        // No date of this box, so it counts as unset too. Compared with the
        // end of a lock it would read as a date after it.
        setSystemMs(0);
    }
    clockNote.state = kOwnClock;
}

NetworkTimeTransaction::NetworkTimeTransaction() {
    const auto mutex = networkTimeMutex();
    acquired_ = mutex && xSemaphoreTake(mutex, 0) == pdTRUE;
}

NetworkTimeTransaction::~NetworkTimeTransaction() {
    if (acquired_) xSemaphoreGive(networkTimeMutex());
}

int lockboxGetTimeOfDay(timeval* tv, void*) {
    if (!tv) return -1;
    for (;;) {
        portENTER_CRITICAL(&clockMux);
        const uint32_t epoch = clockEpoch;
        const auto snapshot = authority;
        portEXIT_CRITICAL(&clockMux);
        const int64_t wall = systemWallMs();
        const int64_t mono = esp_timer_get_time() / 1000;
        portENTER_CRITICAL(&clockMux);
        const bool unchanged = epoch == clockEpoch;
        portEXIT_CRITICAL(&clockMux);
        if (!unchanged) continue;
        const int64_t value = snapshot.read(wall, mono);
        tv->tv_sec = value / 1000;
        tv->tv_usec = (value % 1000) * 1000;
        return 0;
    }
}

time_t lockboxTime(time_t* out) {
    timeval tv{};
    lockboxGetTimeOfDay(&tv);
    if (out) *out = tv.tv_sec;
    return tv.tv_sec;
}

void clearNetworkTimeHint() {
    portENTER_CRITICAL(&clockMux);
    hintMs = 0;
    portEXIT_CRITICAL(&clockMux);
}

uint64_t networkTimeHintMs() {
    portENTER_CRITICAL(&clockMux);
    const uint64_t value = hintMs;
    portEXIT_CRITICAL(&clockMux);
    return value;
}

// Override ESP-IDF's weak hook: SNTP must never set the application clock.
extern "C" void sntp_sync_time(struct timeval* tv) {
    if (!tv || tv->tv_sec < 1704067200 || tv->tv_sec > 4102444799 ||
        tv->tv_usec < 0 || tv->tv_usec >= 1000000) return;
    portENTER_CRITICAL(&clockMux);
    hintMs = uint64_t(tv->tv_sec) * 1000 + tv->tv_usec / 1000;
    portEXIT_CRITICAL(&clockMux);
    sntp_set_sync_status(SNTP_SYNC_STATUS_COMPLETED);
}

bool beginTlsClockBootstrap(uint64_t hint) {
    const auto mutex = operationMutex();
    if (!mutex || xSemaphoreTake(mutex, 0) != pdTRUE) return false;
    // Keep ownership through finish. Another bootstrap cannot capture the
    // temporary TLS clock as its own application baseline.
    const int64_t wall = systemWallMs();
    const int64_t mono = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&clockMux);
    const bool accepted = authority.begin(wall, mono);
    if (accepted) ++clockEpoch;
    portEXIT_CRITICAL(&clockMux);
    if (!accepted) { xSemaphoreGive(mutex); return false; }
    if (hint && (hint < 1704067200000ULL || hint > 4102444799999ULL ||
                 !putHintOnClock(wall, hint))) {
        finishTlsClockBootstrap(0);
        return false;
    }
    return true;
}

bool finishTlsClockBootstrap(uint64_t authenticatedTimeMs) {
    const auto mutex = operationMutex();
    if (!mutex || xSemaphoreGetMutexHolder(mutex) != xTaskGetCurrentTaskHandle()) return false;
    timeval previous{};
    lockboxGetTimeOfDay(&previous);
    const bool valid = authenticatedTimeMs >= 1704067200000ULL &&
                       authenticatedTimeMs <= 4102444799999ULL;
    const int64_t value = valid ? int64_t(authenticatedTimeMs)
                               : int64_t(previous.tv_sec) * 1000 + previous.tv_usec / 1000;
    if (clockNote.state == kHintOnClock) clockNote.state = kChanging;
    const bool saved = setSystemMs(value) == 0;
    if (!saved) settimeofday(&previous, nullptr);
    clockNote.state = kOwnClock;
    portENTER_CRITICAL(&clockMux);
    authority.finish();
    ++clockEpoch;
    portEXIT_CRITICAL(&clockMux);
    xSemaphoreGive(mutex);
    return valid && saved;
}
