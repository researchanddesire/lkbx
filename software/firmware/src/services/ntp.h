#ifndef LOCKBOX_NTP_H
#define LOCKBOX_NTP_H

#include "utils/trustedClock.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_log.h>
#include <esp_sntp.h>
#include <freertos/task.h>

#include "constants/LogTags.h"
#include "constants/strings.h"
#include "machine.h"
#include "serverOnline.h"
#include "tasks/TaskParams.h"
#include "utils/clockCorrection.h"
#include "utils/syncState.h"

// SNTP supplies a bounded TLS calendar hint only. The strong sntp_sync_time
// hook stores it without advancing the application clock. Only a successful
// verified HTTPS response can make that date authoritative for lock deadlines.
// True means the dashboard's health check has just answered 200 with its date,
// so a caller that also needs to know that the dashboard is there has its
// answer and does not set up a second secure connection for it.
static bool updateTime() {
    constexpr uint32_t kHintWaitMs = 10000;
    constexpr uint32_t kHintPollMs = 50;
    const NetworkTimeTransaction transaction;
    if (!transaction) return false;
    clearNetworkTimeHint();
    configTime(0, 0, Str::Ntp::POOL, Str::Ntp::FALLBACK);
    for (uint32_t waitedMs = 0; waitedMs < kHintWaitMs && !networkTimeHintMs();
         waitedMs += kHintPollMs) {
        vTaskDelay(pdMS_TO_TICKS(kHintPollMs));
    }
    sntp_stop();
    beginNtpClockCorrectionWindow();
    if (!beginTlsClockBootstrap(networkTimeHintMs())) return false;
    uint64_t verifiedTime = 0;
    const bool verified = getAuthenticatedServerTimeMs(&verifiedTime);
    if (finishTlsClockBootstrap(verified ? verifiedTime : 0)) {
        isTimeSynced = true;
        recordNtpClockCorrection("HTTPS_DATE");
        processPendingLocalTimerClockCorrections();
        return true;
    }
    ESP_LOGW(NTP_TASK_TAG, "Authenticated time unavailable; retained previous clock");
    return false;
}

#endif  // LOCKBOX_NTP_H
