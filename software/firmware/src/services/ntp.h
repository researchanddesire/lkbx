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
static void updateTime() {
    const NetworkTimeTransaction transaction;
    if (!transaction) return;
    clearNetworkTimeHint();
    configTime(0, 0, Str::Ntp::POOL, Str::Ntp::FALLBACK);
    for (int attempt = 0; attempt < 10 && !networkTimeHintMs(); ++attempt) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    sntp_stop();
    beginNtpClockCorrectionWindow();
    if (!beginTlsClockBootstrap(networkTimeHintMs())) return;
    uint64_t verifiedTime = 0;
    const bool verified = getAuthenticatedServerTimeMs(&verifiedTime);
    if (finishTlsClockBootstrap(verified ? verifiedTime : 0)) {
        isTimeSynced = true;
        recordNtpClockCorrection("HTTPS_DATE");
        processPendingLocalTimerClockCorrections();
    } else {
        ESP_LOGW(NTP_TASK_TAG, "Authenticated time unavailable; retained previous clock");
    }
}

#endif  // LOCKBOX_NTP_H
