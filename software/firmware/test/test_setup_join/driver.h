#ifndef TEST_SETUP_JOIN_DRIVER_H
#define TEST_SETUP_JOIN_DRIVER_H

// The Wi-Fi driver, the Arduino core and the setup page's web server as
// services/setupJoin.cpp sees them. WiFi.h, esp_wifi.h and esp_log.h in this
// folder lead here.
//
// The driver keeps to what the real one does (ESP-IDF 4.4.7): it holds one
// network in RAM and one in the flash, it takes no other network while a login
// ends, and it leaves out the flash when it is given exactly the network it
// already has in RAM.

#include <Arduino.h>
#include <string.h>

#include <map>
#include <string>

using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
constexpr esp_err_t ESP_ERR_WIFI_STATE = 0x3006;

enum wifi_interface_t { WIFI_IF_STA };
enum wifi_storage_t { WIFI_STORAGE_FLASH, WIFI_STORAGE_RAM };
enum wifi_err_reason_t {
    WIFI_REASON_UNSPECIFIED = 1,
    WIFI_REASON_ASSOC_LEAVE = 8,
    WIFI_REASON_MIC_FAILURE = 14,
    WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 15,
    WIFI_REASON_NO_AP_FOUND = 201,
    WIFI_REASON_AUTH_FAIL = 202,
    WIFI_REASON_HANDSHAKE_TIMEOUT = 204,
};
struct wifi_scan_threshold_t {
    int8_t rssi;
    int authmode;
};
struct wifi_sta_config_t {
    uint8_t ssid[32];
    uint8_t password[64];
    wifi_scan_threshold_t threshold;
};
union wifi_config_t {
    wifi_sta_config_t sta;
};

inline wifi_config_t network(const char *name, const char *password,
                             int8_t weakest = -127) {
    wifi_config_t config;
    memset(&config, 0, sizeof(config));
    memcpy(config.sta.ssid, name, strlen(name));
    memcpy(config.sta.password, password, strlen(password));
    config.sta.threshold.rssi = weakest;
    return config;
}

struct Driver {
    wifi_config_t ram = network("Home", "right-home");
    wifi_config_t flash = network("Home", "right-home");
    wifi_storage_t storage = WIFI_STORAGE_FLASH;
    bool station = true;
    bool connected = true;  // on a network, with an address
    bool takesLogins = true;
    int busy = 0;  // so many networks are refused: a login is ending
    int logins = 0;
    int leavings = 0;
    int waits = 0;
    bool reconnects = true;  // the core logs in again by itself

    std::string stored() const {
        return std::string(reinterpret_cast<const char *>(flash.sta.ssid)) +
               "/" + reinterpret_cast<const char *>(flash.sta.password);
    }
    std::string held() const {
        return std::string(reinterpret_cast<const char *>(ram.sta.ssid)) + "/" +
               reinterpret_cast<const char *>(ram.sta.password);
    }
};
extern Driver driver;

inline esp_err_t esp_wifi_get_config(wifi_interface_t, wifi_config_t *config) {
    *config = driver.ram;
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_storage(wifi_storage_t storage) {
    driver.storage = storage;
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_config(wifi_interface_t, wifi_config_t *config) {
    if (driver.busy > 0) {
        --driver.busy;
        return ESP_ERR_WIFI_STATE;
    }
    const bool same = memcmp(&driver.ram, config, sizeof(*config)) == 0;
    driver.ram = *config;
    if (!same && driver.storage == WIFI_STORAGE_FLASH) driver.flash = *config;
    return ESP_OK;
}
inline esp_err_t esp_wifi_connect() {
    ++driver.logins;
    return driver.takesLogins ? ESP_OK : ESP_ERR_WIFI_STATE;
}

enum wl_status_t { WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
struct FakeWiFi {
    bool enableSTA(bool on) { return driver.station = on; }
    void setAutoReconnect(bool on) { driver.reconnects = on; }
    wl_status_t status() const {
        return driver.connected ? WL_CONNECTED : WL_DISCONNECTED;
    }
    void disconnect() {
        ++driver.leavings;
        driver.connected = false;
    }
    void begin(const char *name, const char *password, int, const uint8_t *,
               bool login) {
        wifi_config_t config = network(name, password);
        esp_wifi_set_config(WIFI_IF_STA, &config);
        if (login) esp_wifi_connect();
    }
};
extern FakeWiFi WiFi;

enum HTTPMethod { HTTP_GET, HTTP_POST };
struct FakeServer {
    HTTPMethod asked = HTTP_GET;
    std::map<std::string, std::string> form;
    std::string page;
    HTTPMethod method() const { return asked; }
    String arg(const char *name) const {
        const auto found = form.find(name);
        return String(found == form.end() ? "" : found->second.c_str());
    }
    void sendHeader(const char *, const char *) {}
    void send(int, const char *, const String &content) {
        page = content.c_str();
    }
};
struct FakeManager {
    FakeServer *server;
};
extern FakeManager wm;

#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define pdMS_TO_TICKS(ms) (ms)
inline void vTaskDelay(int) { ++driver.waits; }

#endif  // TEST_SETUP_JOIN_DRIVER_H
