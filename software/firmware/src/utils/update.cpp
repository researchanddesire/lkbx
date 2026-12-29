#include "utils/update.h"

#include <atomic>

#include "services/newVersion.h"
#include "services/tlsTurn.h"

namespace {

firmware::Decision pendingFirmwareDecision;
bool pendingFirmwareDecisionValid = false;
bool pendingFirmwareAttemptRecorded = false;
// The application image hash the offer's verified signature vouches for. Set
// only by a check whose offer passed provenance::stageUpdate.
std::string pendingSignedApplicationSha256;
// The dashboard has answered in this start.
std::atomic<bool> dashboardAnswered{false};

std::string runningFirmwareHash() {
    const esp_partition_t *running = esp_ota_get_running_partition();
    std::uint8_t digest[32] = {};
    if (running == nullptr ||
        esp_partition_get_sha256(running, digest) != ESP_OK) {
        return {};
    }
    return firmware::sha256Hex(digest);
}

std::uint32_t physicalFlashSize() {
    std::uint32_t size = 0;
    if (esp_flash_get_physical_size(nullptr, &size) != ESP_OK || size == 0) {
        size = ESP.getFlashChipSize();
    }
    return size;
}

std::uint32_t nextOtaSlotSize() {
    const esp_partition_t *partition =
        esp_ota_get_next_update_partition(nullptr);
    return partition == nullptr ? 0 : partition->size;
}

bool recordPendingFirmwareAttempt() {
    if (pendingFirmwareAttemptRecorded) return true;
    if (!pendingFirmwareDecisionValid ||
        !pendingFirmwareDecision.shouldUpdate ||
        pendingFirmwareDecision.releaseId.empty()) {
        return false;
    }

    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) return false;
    bool stored = false;
    if (preferences.begin(Keys::base, false)) {
        const String releaseId = pendingFirmwareDecision.releaseId.c_str();
        const String previous =
            preferences.getString(Keys::Base::otaFailRelease, "");
        const std::uint32_t previousCount =
            preferences.getUInt(Keys::Base::otaFailCount, 0);
        const std::uint32_t nextCount =
            previous == releaseId ? previousCount + 1 : 1;
        const String targetVersion =
            pendingFirmwareDecision.nextHopVersion.c_str();
        const String assignedTrack =
            pendingFirmwareDecision.assignedTrack.c_str();
        stored = preferences.putString(Keys::Base::otaFailRelease, releaseId) >
                     0 &&
                 preferences.putString(Keys::Base::otaFailVersion,
                                       targetVersion) > 0 &&
                 preferences.putString(Keys::Base::otaFailTrack,
                                       assignedTrack) > 0 &&
                 preferences.putBool(Keys::Base::otaInstalled, false) > 0;
        if (stored) {
            if (pendingFirmwareDecision.buildSha.empty()) {
                preferences.remove(Keys::Base::otaFailBuild);
            } else {
                stored =
                    preferences.putString(
                        Keys::Base::otaFailBuild,
                        pendingFirmwareDecision.buildSha.c_str()) > 0;
            }
        }
        if (stored) {
            preferences.putUInt(Keys::Base::otaFailCount, nextCount);
            ESP_LOGI(OTA_TAG,
                     "Recorded OTA attempt release=%s track=%s version=%s attempt=%lu",
                     releaseId.c_str(),
                     assignedTrack.c_str(),
                     targetVersion.c_str(),
                     static_cast<unsigned long>(nextCount));
        }
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    pendingFirmwareAttemptRecorded = stored;
    return stored;
}

void clearFailedFirmwareRelease() {
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) return;
    if (preferences.begin(Keys::base, false)) {
        preferences.remove(Keys::Base::otaFailRelease);
        preferences.remove(Keys::Base::otaFailCount);
        preferences.remove(Keys::Base::otaFailBuild);
        preferences.remove(Keys::Base::otaFailVersion);
        preferences.remove(Keys::Base::otaFailTrack);
        preferences.remove(Keys::Base::otaInstalled);
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    pendingFirmwareAttemptRecorded = false;
}

void markPendingFirmwareInstalled() {
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGW(OTA_TAG,
                 "Unable to record completed OTA write; retry guard remains active");
        return;
    }
    bool stored = false;
    if (preferences.begin(Keys::base, false)) {
        stored = preferences.putBool(Keys::Base::otaInstalled, true) > 0;
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    if (!stored) {
        ESP_LOGW(OTA_TAG,
                 "Unable to record completed OTA write; retry guard remains active");
    }
}

void clearCompletedFirmwareAttemptIfRunning() {
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) return;
    bool shouldClear = false;
    if (preferences.begin(Keys::base, false)) {
        const bool installed =
            preferences.getBool(Keys::Base::otaInstalled, false);
        const String expectedBuild =
            preferences.getString(Keys::Base::otaFailBuild, "");
        const String expectedVersion =
            preferences.getString(Keys::Base::otaFailVersion, "");
        const String expectedTrack =
            preferences.getString(Keys::Base::otaFailTrack, "");
        shouldClear =
            installed &&
            firmware::runningReleaseMatchesAttempt(
                expectedTrack.c_str(), FIRMWARE_TRACK,
                expectedVersion.c_str(), VERSION, expectedBuild.c_str(),
                FIRMWARE_BUILD_SHA);
        if (installed && !shouldClear) {
            ESP_LOGW(OTA_TAG,
                     "Running build does not match completed OTA attempt; retry guard remains active");
        }
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    if (shouldClear) {
        ESP_LOGI(OTA_TAG,
                 "Healthy boot matches completed OTA attempt; clearing retry guard");
        clearFailedFirmwareRelease();
    }
}

bool automaticUpdateIsSuppressed() {
    if (!pendingFirmwareDecisionValid ||
        !pendingFirmwareDecision.shouldUpdate ||
        pendingFirmwareDecision.releaseId.empty()) {
        return false;
    }

    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) != pdTRUE) return true;
    bool suppressed = false;
    if (preferences.begin(Keys::base, false)) {
        const String failedRelease =
            preferences.getString(Keys::Base::otaFailRelease, "");
        const String offeredRelease = pendingFirmwareDecision.releaseId.c_str();
        if (failedRelease == offeredRelease) {
            const std::uint32_t attempts =
                preferences.getUInt(Keys::Base::otaFailCount, 1);
            ESP_LOGW(OTA_TAG,
                     "Skipping automatic retry for failed release=%s attempts=%lu; manual retry remains available",
                     offeredRelease.c_str(),
                     static_cast<unsigned long>(attempts));
            suppressed = true;
        } else if (!failedRelease.isEmpty()) {
            // A new immutable release is a safe new automatic attempt.
            preferences.remove(Keys::Base::otaFailRelease);
            preferences.remove(Keys::Base::otaFailCount);
            preferences.remove(Keys::Base::otaFailBuild);
            preferences.remove(Keys::Base::otaFailVersion);
            preferences.remove(Keys::Base::otaFailTrack);
            preferences.remove(Keys::Base::otaInstalled);
        }
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    return suppressed;
}

// The board this firmware was built for, as release provenance names it.
const char *firmwareHardwareVariant() {
#if CONFIG_SPIRAM_MODE_QUAD
    return "r2";
#elif CONFIG_SPIRAM_MODE_OCT
    return "r8";
#else
    return "";
#endif
}

}  // namespace

firmware::DeviceReport currentFirmwareReport() {
    firmware::DeviceReport report;
    report.deviceType = "lkbx";
    report.deviceId = getMacAddresss().c_str();
    report.reportedTrack = FIRMWARE_TRACK;
    report.currentVersion = VERSION;
    report.currentBuild = FIRMWARE_BUILD_SHA;
    report.firmwareHash = runningFirmwareHash();
    report.chip = ESP.getChipModel();
    report.chipRevision = ESP.getChipRevision();
    report.chipCores = ESP.getChipCores();
#if CONFIG_SPIRAM_MODE_QUAD
    report.hardwareRevision = "esp32-s3-n16r2";
#elif CONFIG_SPIRAM_MODE_OCT
    report.hardwareRevision = "esp32-s3-n16r8";
#else
    report.hardwareRevision = "esp32-s3-psram-disabled";
#endif
    report.flashSizeBytes = physicalFlashSize();
    report.otaSlotSizeBytes = nextOtaSlotSize();
    report.psramSizeBytes = ESP.getPsramSize();
    report.partitionLayout = "lkbx-v1";
    firmware::provenance::reconcile(report);
    return report;
}

// Asks the dashboard whether an update is due and stages a verified offer.
// True only for an offer the box will install. What it found is recorded for
// the Updating page (utils/updateCheck.h): a check that got no answer or an
// offer that was refused is not "up to date".
bool checkDatabaseForUpdate() {
    pendingFirmwareDecisionValid = false;
    pendingSignedApplicationSha256.clear();
    if (WiFi.status() != WL_CONNECTED) {
        updateCheck::record(updateCheck::classify(false, false, false, false));
        return false;
    }

    String error;
    const firmware::DeviceReport report = currentFirmwareReport();
    bool answered = false;
    {
        // One secure connection is set up at a time (utils/tlsGate.h). At
        // boot nothing else is connecting yet; from Settings > Update Device
        // the MQTT client is up and the HTTP worker may have a request open.
        // The wait is bounded and the check then goes ahead, as it always
        // did.
        const TlsTurn turn(TlsUser::UPDATE, tlsGate::kHttpWaitMs);
        answered = firmware::postCheck(RAD_SERVER, report,
                                       pendingFirmwareDecision, error);
    }
    if (!answered) {
        ESP_LOGW(UPDATE_TAG, "Firmware check failed: %s", error.c_str());
        updateCheck::record(updateCheck::classify(true, false, false, false));
        return false;
    }
    firmware::provenance::observeCurrent(report, pendingFirmwareDecision);
    const firmware::UpdateRefusal refusal = firmware::provenance::stageUpdate(
        report, pendingFirmwareDecision, firmwareHardwareVariant(),
        pendingSignedApplicationSha256);
    ESP_LOGI(UPDATE_TAG,
             "Firmware tracks reported=%s assigned=%s update=%s reason=%s target=%s hop=%s release=%s build=%s",
             pendingFirmwareDecision.reportedTrack.c_str(),
             pendingFirmwareDecision.assignedTrack.c_str(),
             pendingFirmwareDecision.shouldUpdate ? "true" : "false",
             pendingFirmwareDecision.reason.c_str(),
             pendingFirmwareDecision.targetVersion.c_str(),
             pendingFirmwareDecision.nextHopVersion.c_str(),
             pendingFirmwareDecision.releaseId.c_str(),
             pendingFirmwareDecision.buildSha.c_str());
    if (refusal != firmware::UpdateRefusal::NONE) {
        // Only a signed release for this board is ever installed (an older
        // one, a rollback, included). The offer is dropped so nothing can
        // install it. It is cleared in place: a whole Decision is about
        // 1.3 KB, too much for a temporary on this task's stack.
        ESP_LOGW(OTA_TAG, "Refusing firmware update release=%s version=%s: %s",
                 pendingFirmwareDecision.releaseId.c_str(),
                 pendingFirmwareDecision.nextHopVersion.c_str(),
                 firmware::describeUpdateRefusal(refusal));
        pendingFirmwareDecision.shouldUpdate = false;
        pendingFirmwareDecision.updateAvailable = false;
        pendingFirmwareDecision.artifactCount = 0;
        std::string().swap(pendingFirmwareDecision.provenance);
        pendingSignedApplicationSha256.clear();
        updateCheck::record(updateCheck::classify(true, true, true, false));
        return false;
    }
    pendingFirmwareDecisionValid = true;
    updateCheck::record(updateCheck::classify(
        true, true, false, pendingFirmwareDecision.shouldUpdate));
    return pendingFirmwareDecision.shouldUpdate;
}

bool shouldForceUpdate() {
#ifdef NO_UPDATE
    return false;
#else
    return checkDatabaseForUpdate() && !automaticUpdateIsSuppressed();
#endif
}

bool firmwareUpdateIsStaged() {
    return pendingFirmwareDecisionValid && pendingFirmwareDecision.shouldUpdate;
}

bool prepareSoftwareUpdate() {
    if (!firmwareUpdateIsStaged() && !checkDatabaseForUpdate()) {
        return false;
    }
    if (!recordPendingFirmwareAttempt()) {
        ESP_LOGE(OTA_TAG,
                 "Refusing OTA because the failure-loop guard could not be persisted");
        updateCheck::record(updateCheck::Outcome::NOT_STARTED);
        return false;
    }
    return true;
}

bool updateSoftware() {
    if (!prepareSoftwareUpdate()) return false;

    String error;
    if (!firmware::installSignedApplication(pendingFirmwareDecision,
                                            pendingSignedApplicationSha256,
                                            error)) {
        ESP_LOGE(OTA_TAG, "OTA failed: %s", error.c_str());
        return false;
    }

    // Keep the retry marker across reboot. It is cleared only once the new
    // version/build has completed the server health check and its trial, so
    // the box can't go back to this image and install the same broken release
    // again at once.
    markPendingFirmwareInstalled();
    newVersion::installedUpdate();
    ESP_LOGI(OTA_TAG, "Firmware hop installed; rebooting");
    delay(250);
    ESP.restart();
    return true;
}

bool confirmRunningFirmwareIfPending() {
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running == nullptr) {
        ESP_LOGW(OTA_TAG, "Unable to identify running OTA partition");
        return false;
    }

    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const esp_err_t stateResult = esp_ota_get_state_partition(running, &state);
    if (stateResult == ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGD(OTA_TAG, "OTA rollback state tracking is not enabled");
        return true;
    }
    if (stateResult != ESP_OK) {
        ESP_LOGW(OTA_TAG, "Unable to read running OTA state: %s",
                 esp_err_to_name(stateResult));
        return false;
    }
    if (state != ESP_OTA_IMG_PENDING_VERIFY) return true;

    const esp_err_t confirmResult = esp_ota_mark_app_valid_cancel_rollback();
    if (confirmResult != ESP_OK) {
        ESP_LOGE(OTA_TAG, "Unable to confirm running OTA image: %s",
                 esp_err_to_name(confirmResult));
        return false;
    }
    ESP_LOGI(OTA_TAG, "Confirmed running OTA image after server health check");
    return true;
}

void finalizeHealthyFirmwareBoot() {
    if (!confirmRunningFirmwareIfPending()) return;
    dashboardAnswered = true;
    if (!newVersion::onTrial()) clearCompletedFirmwareAttemptIfRunning();
}

void finalizeSettledFirmware() {
    if (dashboardAnswered) clearCompletedFirmwareAttemptIfRunning();
}

