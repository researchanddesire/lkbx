#include "services/newVersion.h"

#include <Arduino.h>
#include <bootloader_common.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_spi_flash.h>
#include <esp_system.h>
#include <nvs.h>

#include <cstring>
#include <mutex>

#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "constants/Version.h"
#include "services/board.h"
#include "utils/versionTrial.h"

namespace newVersion {
namespace {

std::mutex trialMutex;
VersionTrial trial;
// begin() runs before the log reaches anybody, so service() tells it.
bool told = false;

VersionTrial::Note load() {
    VersionTrial::Note note;
    nvs_handle_t handle;
    if (nvs_open(Keys::trial, NVS_READONLY, &handle) != ESP_OK) return note;
    size_t size = sizeof(note);
    if (nvs_get_blob(handle, Keys::Trial::note, &note, &size) != ESP_OK ||
        size != sizeof(note)) {
        note = VersionTrial::Note();
    }
    nvs_close(handle);
    return note;
}

bool store() {
    nvs_handle_t handle;
    if (nvs_open(Keys::trial, NVS_READWRITE, &handle) != ESP_OK) return false;
    const bool stored =
        nvs_set_blob(handle, Keys::Trial::note, &trial.note(),
                     sizeof(trial.note())) == ESP_OK &&
        nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return stored;
}

uint64_t programOf(const esp_app_desc_t &description) {
    uint64_t program;
    std::memcpy(&program, description.app_elf_sha256, sizeof(program));
    return program;
}

// Whether an update put the running program here. The boot loader starts the
// slot with the highest sequence number. A cable writes number 1 or none; every
// update takes the next one.
bool cameByUpdate() {
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_OTA, nullptr);
    if (partition == nullptr) return false;
    esp_ota_select_entry_t entries[2];
    for (int i = 0; i < 2; ++i) {
        if (esp_partition_read(partition, i * SPI_FLASH_SEC_SIZE, &entries[i],
                               sizeof(entries[i])) != ESP_OK) {
            return false;
        }
    }
    const int active = bootloader_common_get_active_otadata(entries);
    return active >= 0 && entries[active].ota_seq > 1;
}

bool lastRunCrashed() {
    switch (esp_reset_reason()) {
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return true;
        default:
            return false;
    }
}

void goBack(const esp_partition_t *other) {
    // A crash in the middle of a movement leaves the motor's pins as they
    // were, and reading the whole other program takes a second.
    initMotorGPIO();
    const VersionTrial before = trial;
    trial.sentBack();
    if (!store()) {
        trial = before;
        return;
    }
    // Reads the whole program and refuses a damaged one.
    if (esp_ota_set_boot_partition(other) == ESP_OK) esp_restart();
    trial = before;
    trial.staysHere();
    store();
}

}  // namespace

void begin() {
    const std::lock_guard<std::mutex> lock(trialMutex);
    trial = VersionTrial(load());
    const esp_partition_t *other = esp_ota_get_next_update_partition(nullptr);
    esp_app_desc_t description;
    VersionTrial::Start start;
    start.program = programOf(*esp_ota_get_app_description());
    if (other != nullptr &&
        esp_ota_get_partition_description(other, &description) == ESP_OK) {
        start.other = programOf(description);
    }
    start.byUpdate = cameByUpdate();
    start.crashed = lastRunCrashed();
    switch (trial.begin(start)) {
        case VersionTrial::Act::GO_BACK:
            goBack(other);
            break;
        case VersionTrial::Act::STORE:
            store();
            break;
        case VersionTrial::Act::NOTHING:
            break;
    }
}

void startFailed() {
    const std::lock_guard<std::mutex> lock(trialMutex);
    if (trial.startFailed()) store();
}

bool service() {
    const std::lock_guard<std::mutex> lock(trialMutex);
    if (!told) {
        told = true;
        if (trial.onTrial()) {
            ESP_LOGW(OTA_TAG, "%s is new on this box: %u crashes so far",
                     VERSION, static_cast<unsigned>(trial.note().crashes));
        } else if (trial.otherWasBad()) {
            ESP_LOGW(OTA_TAG, "An update kept crashing: the box went back to %s",
                     VERSION);
        }
    }
    if (!trial.onTrial() || millis() < VersionTrial::kSettledMs) return false;
    trial.settle();
    const bool stored = store();
    ESP_LOGI(OTA_TAG, "%s runs well on this box%s", VERSION,
             stored ? "" : ", but that could not be stored");
    return true;
}

void installedUpdate() {
    const std::lock_guard<std::mutex> lock(trialMutex);
    if (trial.settle()) store();
}

bool onTrial() {
    const std::lock_guard<std::mutex> lock(trialMutex);
    return trial.onTrial();
}

}  // namespace newVersion
