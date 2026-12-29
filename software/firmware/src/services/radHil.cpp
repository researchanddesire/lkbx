#include "radHil.h"

#if defined(RAD_HIL_VARIANT) && defined(ARDUINO)
#include <Arduino.h>
#include <WiFi.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <esp_heap_caps.h>
#include <time.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_idf_version.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <hal/usb_serial_jtag_ll.h>
#include <mbedtls/sha256.h>
#if __has_include("mqtt.h")
#include "mqtt.h"
#define RAD_HIL_LOCKBOX_MQTT
#endif
#if __has_include("tlsTurn.h")
// The Lockbox sets up one secure connection at a time (utils/tlsGate.h).
#include "tlsTurn.h"
#define RAD_HIL_TLS_TURN
#endif
#if __has_include("CertificateDateClient.h")
#include "CertificateDateClient.h"
#include <HTTPClient.h>
#include <time.h>
#define RAD_HIL_CERTIFICATE_DATE_CLIENT
#ifndef RAD_HIL_ARDUINO_HTTP
#define RAD_HIL_ARDUINO_HTTP
#endif
#elif defined(RAD_HIL_ARDUINO_HTTP)
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#else
// Arduino 2 also ships a header with this name exposing only its wrapper.
// The IDF symbol is present in the pinned SDK's libmbedtls.a in both builds.
extern "C" esp_err_t esp_crt_bundle_attach(void *conf);
#endif
#if ESP_IDF_VERSION_MAJOR >= 5
#include <esp_mac.h>
#endif
#include "radHilReport.h"
#include "radPerf.h"
#include "radPerfTasks.h"
#include "utils/consoleDrain.h"

namespace {
// A health record has the USB console to itself until its last byte has reached
// the PC. The Arduino core's driver (HWCDC, 2.0.17) sends the queue in packets of
// 64 bytes from an interrupt on one core, and every write closes the packet that
// is being filled. A log written on the other core at that moment cuts the packet
// short: the driver throws the rest of its bytes away and answers that everything
// was written. In 161 counted restarts that cut pieces of 7 to 62 bytes out of 5
// boot records, each time as the Wi-Fi task logged its connection beside them
// (rad-app#2961). An ordinary log can still lose a piece this way.
//
// Recursive, because the driver itself logs when a write runs into its time
// limit.
StaticSemaphore_t consoleTurnBuffer;
SemaphoreHandle_t consoleTurn = nullptr;

class ConsoleTurn {
  public:
    ConsoleTurn() { xSemaphoreTakeRecursive(consoleTurn, portMAX_DELAY); }
    ~ConsoleTurn() { xSemaphoreGiveRecursive(consoleTurn); }
    ConsoleTurn(const ConsoleTurn&) = delete;
    ConsoleTurn& operator=(const ConsoleTurn&) = delete;
};

// The driver's interrupt found the PC gone for a moment, dropped its request and
// is not raised again. As HWCDC::write does it: an empty packet first, then the
// interrupt that follows once the PC has taken it. Masked meanwhile, because an
// interrupt that fills a packet at this moment would lose the rest of it.
void restartConsole() {
    usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY);
    usb_serial_jtag_ll_txfifo_flush();
    usb_serial_jtag_ll_ena_intr_mask(USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY);
}

// Caller holds the turn.
void waitUntilConsoleSent() {
    static ConsoleDrain drain;
    const bool empty = drain.wait(
        kRadHilConsoleBytes,
        []() { return static_cast<size_t>(Serial.availableForWrite()); },
        []() { vTaskDelay(1); }, restartConsole);
    // The last packet leaves the queue before the PC has taken it, and raises one
    // more interrupt when it does.
    if (empty) vTaskDelay(2);
}

// Arduino 2's log_printf uses the ROM character writer, bypassing the serial
// driver's mutex. Route both Arduino and IDF task logs through the same buffered
// writer as health records. Keep every log (including faults) intact.
int serialLog(const char* format, va_list arguments) {
    char local[256];
    va_list copy;
    va_copy(copy, arguments);
    const int count = vsnprintf(local, sizeof(local), format, copy);
    va_end(copy);
    if (count < 0) return count;
    if (static_cast<size_t>(count) < sizeof(local)) {
        const ConsoleTurn turn;
        return Serial.write(reinterpret_cast<const uint8_t*>(local), count);
    }
    auto* expanded = static_cast<char*>(malloc(static_cast<size_t>(count) + 1));
    if (!expanded) {
        const ConsoleTurn turn;
        Serial.print("\nRAD_HEALTH log allocation failed\n");
        return -1;
    }
    vsnprintf(expanded, static_cast<size_t>(count) + 1, format, arguments);
    const ConsoleTurn turn;
    const int written = Serial.write(reinterpret_cast<const uint8_t*>(expanded), count);
    free(expanded);
    return written;
}

// One buffered serial write prevents concurrent task logs from splitting JSON.
// The initial newline separates a record from a partial ordinary log message.
void emitHealth(const char* format, ...) {
    char frame[768];
    frame[0] = '\n';
    va_list arguments;
    va_start(arguments, format);
    const int count = vsnprintf(frame + 1, sizeof(frame) - 1, format, arguments);
    va_end(arguments);
    if (count > 0 && static_cast<size_t>(count) < sizeof(frame) - 1) {
        const ConsoleTurn turn;
        waitUntilConsoleSent();
        if (Serial.write(reinterpret_cast<const uint8_t*>(frame), count + 1) !=
            static_cast<size_t>(count + 1)) {
            Serial.print("\nRAD_HEALTH incomplete serial write\n");
        }
        waitUntilConsoleSent();
    }
}
std::atomic<uint32_t> progressMs{0};
std::atomic<bool> ready{false};
std::atomic<uint32_t> disconnects{0};
uint32_t bootId = 0;
uint32_t lastNetworkMs = 0;
bool internet = false;

unsigned long long uptimeMs() {
    return static_cast<unsigned long long>(esp_timer_get_time() / 1000);
}

// The bench network is recognised by the SHA-256 of its name
// (radHilReport.h), so the name is not in the source.
bool onBenchNetwork() {
    const String ssid = WiFi.SSID();
    if (ssid.isEmpty()) return false;
    uint8_t digest[32] = {};
    if (mbedtls_sha256_ret(reinterpret_cast<const unsigned char*>(ssid.c_str()),
                           ssid.length(), digest, 0) != 0) {
        return false;
    }
    return rad_hil::isBenchSsidDigest(digest);
}

// The rig needs to know that the station holds a usable address, not which.
const char* reportedStationAddress() {
    const IPAddress address = WiFi.localIP();
    return rad_hil::reportedAddress(rad_hil::usableStationAddress(
        address[0], address[1], address[2], address[3]));
}

#if defined(RAD_HIL_TLS_TURN)
// The probe leaves the firmware's memory alone: it does not connect while
// internal RAM is short (utils/tlsGate.h). Said at most once a minute.
bool probeHasRoom() {
    const size_t freeBytes = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t largestBlock =
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (tlsProbeHasRoom(static_cast<uint32_t>(freeBytes),
                        static_cast<uint32_t>(largestBlock))) {
        return true;
    }
    static uint32_t saidMs = 0;
    static bool said = false;
    const uint32_t now = millis();
    if (!said || now - saidMs >= 60000) {
        said = true;
        saidMs = now;
        ESP_LOGW("radHil",
                 "Rig probe not connecting now: largest free internal block "
                 "%u bytes, %u bytes free",
                 static_cast<unsigned>(largestBlock),
                 static_cast<unsigned>(freeBytes));
    }
    return false;
}
#endif

// `skipped`: the probe did not look this time, and says nothing about the
// network. The caller keeps its last answer and asks again on its next pass.
bool checkInternet(bool& skipped) {
    skipped = false;
    // TLS certificate dates require a synchronized clock. Some products do
    // not initialize SNTP during ordinary idle startup, so the staging-only
    // observer requests it once and waits without weakening verification.
    static bool clockRequested = false;
    if (time(nullptr) < 1704067200) {
        if (!clockRequested) {
            configTime(0, 0, "time.cloudflare.com", "pool.ntp.org");
            clockRequested = true;
        }
        return false;
    }
#if defined(RAD_HIL_TLS_TURN)
    // The probe opens a secure connection of its own, which production builds
    // never do, so it must never be what runs the firmware out of memory
    // (2026-11-17 rig run on R8: it connected beside an open HTTPS request
    // and the MQTT session during an unlock, and the MQTT client could not
    // encrypt its next message). It connects only with a turn of its own:
    // while the firmware is setting up a connection or has a request open it
    // waits, and when that takes too long, or internal RAM is short, it does
    // not connect at all and looks again on the next pass.
    if (!probeHasRoom()) {
        skipped = true;
        return false;
    }
    const TlsTurn turn(TlsUser::PROBE, tlsGate::kProbeWaitMs, false);
    // The wait can be seconds long: the memory is looked at again.
    if (!turn.held() || !probeHasRoom()) {
        skipped = true;
        return false;
    }
#endif
    // A read-only request with full certificate/hostname validation. Never
    // follow a redirect to a different environment or send device credentials.
#if defined(RAD_HIL_ARDUINO_HTTP)
    // Reuse the Trainer's existing HTTP stack to retain its small OTA slot.
    extern const uint8_t bundleStart[] asm("_binary_x509_crt_bundle_start");
#if defined(RAD_HIL_CERTIFICATE_DATE_CLIENT)
    // Preserve the public Trainer's SDK certificate-date hardening.
    firmware::CertificateDateClient client;
#else
    WiFiClientSecure client;
#endif
    client.setCACertBundle(bundleStart);
    client.setHandshakeTimeout(5);
    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(5000);
    http.setReuse(false);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    if (!http.begin(client, "https://staging.researchanddesire.com/")) return false;
    const int status = http.sendRequest("HEAD");
    http.end();
    return status >= 200 && status < 400;
#else
    esp_http_client_config_t config = {};
    config.url = "https://staging.researchanddesire.com/";
    config.method = HTTP_METHOD_HEAD;
    config.transport_type = HTTP_TRANSPORT_OVER_SSL;
    config.timeout_ms = 5000;
    config.disable_auto_redirect = true;
    config.buffer_size = 512;
#if defined(FIRMWARE_USE_IDF_CRT_BUNDLE)
    config.crt_bundle_attach = esp_crt_bundle_attach;
#else
    config.crt_bundle_attach = arduino_esp_crt_bundle_attach;
#endif
    auto client = esp_http_client_init(&config);
    if (!client) return false;
    const auto result = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    return result == ESP_OK && status >= 200 && status < 400;
#endif
}

void observeTask(void*) {
    // Boot and an immediately scheduled reporter can share one millisecond.
    // Start at the normal cadence so the first heartbeat proves advancing time.
    vTaskDelay(pdMS_TO_TICKS(5000));
    uint32_t previousProbe = 0;
    for (;;) {
        const uint32_t now = millis();
        const bool wifi = WiFi.status() == WL_CONNECTED;
        if (!wifi) internet = false;
        if (wifi && (previousProbe == 0 || now - previousProbe >= 30000)) {
            bool skipped = false;
            const bool reached = checkInternet(skipped);
            // A probe that did not look is due again on the next pass, five
            // seconds from now, and leaves the last answer standing.
            if (!skipped) {
                previousProbe = now;
                internet = reached;
                if (internet) lastNetworkMs = millis();
            }
        }
        const auto lastProgress = progressMs.load(std::memory_order_relaxed);
        // Read progress first: another core can advance it while we sample.
        // Taking the clock first could report a wrapped, enormous task age.
        const uint32_t sampled = millis();
        bool applicationReady = ready.load(std::memory_order_relaxed) && lastProgress != 0;
#if defined(RAD_HIL_LOCKBOX_MQTT)
        // Retain the original Lockbox gate's staging MQTT requirement.
        applicationReady = applicationReady && mqttConnected && mqtt_server != nullptr &&
            std::strcmp(mqtt_server, "mqtts://x15ff600.ala.us-east-1.emqxsl.com") == 0;
#endif
        emitHealth(
            "RAD_HEALTH {\"event\":\"heartbeat\",\"boot_id\":%lu,\"uptime_ms\":%llu,"
            "\"ready\":%s,\"app_age_ms\":%lu,\"wifi\":%s,\"bench_wifi\":%s,"
            "\"ip\":\"%s\",\"internet\":%s,\"network_age_ms\":%lu,\"disconnects\":%lu}\n",
            static_cast<unsigned long>(bootId), uptimeMs(),
            applicationReady ? "true" : "false",
            static_cast<unsigned long>(sampled-lastProgress),
            WiFi.status() == WL_CONNECTED ? "true" : "false",
            onBenchNetwork() ? "true" : "false", reportedStationAddress(),
            internet ? "true" : "false", static_cast<unsigned long>(sampled-lastNetworkMs),
            static_cast<unsigned long>(disconnects.load(std::memory_order_relaxed)));
        // Memory, frame rates and task stacks, after the heartbeat has gone
        // out: its line buffer and this report's are never on the stack together.
        radPerfReport(bootId, radPerfTasks, sizeof(radPerfTasks) / sizeof(radPerfTasks[0]));
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
}  // namespace

extern "C" int log_printfv(const char* format, va_list arguments);
extern "C" int __wrap_log_printf(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    const int written = bootId == 0 ? log_printfv(format, arguments)
                                    : serialLog(format, arguments);
    va_end(arguments);
    return written;
}

void radHilStart() {
    if (bootId != 0) return;
    consoleTurn = xSemaphoreCreateRecursiveMutexStatic(&consoleTurnBuffer);
    esp_log_set_vprintf(serialLog);
    bootId = esp_random();
    if (bootId == 0) bootId = 1;
    uint8_t mac[6] = {};
    esp_efuse_mac_get_default(mac);
    char deviceId[13];
    snprintf(deviceId, sizeof(deviceId), "%02X%02X%02X%02X%02X%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    uint8_t hash[32] = {};
    const auto partition = esp_ota_get_running_partition();
    if (!partition || esp_partition_get_sha256(partition, hash) != ESP_OK) {
        emitHealth( "RAD_HEALTH invalid running image\n");
        return;
    }
    char imageHash[65];
    for (size_t i = 0; i < sizeof(hash); ++i) snprintf(imageHash+i*2, 3, "%02x", hash[i]);
    emitHealth(
        "RAD_HEALTH {\"event\":\"boot\",\"schema\":1,\"boot_id\":%lu,\"uptime_ms\":%llu,"
        "\"product\":\"%s\",\"variant\":\"%s\",\"device_id\":\"%s\",\"flash_bytes\":%lu,"
        "\"build_sha\":\"%s\",\"image_sha256\":\"%s\",\"track\":\"%s\"}\n",
        static_cast<unsigned long>(bootId), uptimeMs(), RAD_HIL_PRODUCT, RAD_HIL_VARIANT,
        deviceId, static_cast<unsigned long>(ESP.getFlashChipSize()), FIRMWARE_BUILD_SHA, imageHash, FIRMWARE_TRACK);
    WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) {
        disconnects.fetch_add(1, std::memory_order_relaxed);
    }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    // Peak use, HTTPS probe included, is about 3.5 KB on hardware. The observer
    // must not take the internal RAM the firmware under test needs at boot.
    if (xTaskCreate(observeTask, "radHil", 6144, nullptr, 1, nullptr) != pdPASS) {
        emitHealth( "RAD_HEALTH observer task creation failed\n");
    }
}

void radHilProgress(bool idleAndReady) {
    ready.store(idleAndReady, std::memory_order_relaxed);
    progressMs.store(millis(), std::memory_order_relaxed);
}
#else
void radHilStart() {}
void radHilProgress(bool) {}
#endif
