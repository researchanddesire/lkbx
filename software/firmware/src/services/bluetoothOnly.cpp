#include "services/bluetoothOnly.h"

#if LKBX_BLUETOOTH_ONLY

#include <esp_log.h>

#include <atomic>

#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "services/owner.h"
#include "services/settings.h"

namespace bluetoothOnly {
namespace {

// Written once, before any other task that reads it exists.
bool chosen = false;
std::atomic<bool> nextStart{false};

}  // namespace

void load() {
    xSemaphoreTake(preferencesMutex, portMAX_DELAY);
    preferences.begin(Keys::owner);
    const bool stored = preferences.getBool(Keys::Owner::bluetoothOnly, false);
    preferences.end();
    chosen = stored && boxOwner::exists();
    xSemaphoreGive(preferencesMutex);

    nextStart = chosen;
    if (chosen) ESP_LOGI(BLE_TAG, "Bluetooth only: Wi-Fi stays off");
}

bool on() { return chosen; }

bool store(bool wanted) {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }
    preferences.begin(Keys::owner, false);
    preferences.putBool(Keys::Owner::bluetoothOnly, wanted);
    const bool stored =
        preferences.getBool(Keys::Owner::bluetoothOnly, false) == wanted;
    preferences.end();
    xSemaphoreGive(preferencesMutex);
    if (stored) nextStart = wanted;
    return stored;
}

bool restartDue() { return (nextStart && boxOwner::exists()) != chosen; }

}  // namespace bluetoothOnly

#endif  // LKBX_BLUETOOTH_ONLY
