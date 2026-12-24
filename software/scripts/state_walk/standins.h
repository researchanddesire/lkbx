#pragma once

// What the Lockbox firmware meets on the box, played for the state walk: the
// chip and its libraries, the settings in flash, the motor's pins and the
// magnets, Wi-Fi, the broker and the dashboard. See README.md.
//
// walk.cpp includes this file first and the firmware's own sources after it.
// Every outside header the firmware asks for is an empty file in the test's
// temporary folder, because everything it would declare is already here. The
// project's own headers that would only drive a chip are left out by defining
// their include guards below.

#include <sys/time.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

// ── The walk goes back and forth between situations ─────────────────────────
//
// It copies the whole state machine object to remember a situation. A mutex,
// an atomic and a unique_ptr cannot be copied, so the firmware gets stand-ins
// for them that can. The walk runs on one thread.

namespace std {

class walk_mutex {
  public:
    void lock() {}
    void unlock() {}
    bool try_lock() { return true; }
};

template <class T>
class walk_atomic {
  public:
    walk_atomic() = default;
    walk_atomic(T value) : value_(value) {}
    T load(memory_order = memory_order_seq_cst) const { return value_; }
    void store(T value, memory_order = memory_order_seq_cst) { value_ = value; }
    T exchange(T value, memory_order = memory_order_seq_cst) {
        return std::exchange(value_, value);
    }
    bool compare_exchange_strong(T &expected, T desired,
                                 memory_order = memory_order_seq_cst,
                                 memory_order = memory_order_seq_cst) {
        if (value_ != expected) {
            expected = value_;
            return false;
        }
        value_ = desired;
        return true;
    }
    bool compare_exchange_weak(T &expected, T desired,
                               memory_order = memory_order_seq_cst,
                               memory_order = memory_order_seq_cst) {
        return compare_exchange_strong(expected, desired);
    }
    T fetch_add(T by, memory_order = memory_order_seq_cst) {
        const T before = value_;
        value_ += by;
        return before;
    }
    T operator=(T value) { return value_ = value; }
    operator T() const { return value_; }

  private:
    T value_{};
};

// Copies what it points to.
template <class T>
class walk_ptr {
  public:
    walk_ptr() = default;
    walk_ptr(nullptr_t) {}
    walk_ptr(unique_ptr<T> &&other) : held_(std::move(other)) {}
    walk_ptr(const walk_ptr &other)
        : held_(other.held_ ? make_unique<T>(*other.held_) : nullptr) {}
    walk_ptr &operator=(const walk_ptr &other) {
        held_ = other.held_ ? make_unique<T>(*other.held_) : nullptr;
        return *this;
    }
    T *operator->() const { return held_.get(); }
    T &operator*() const { return *held_; }
    T *get() const { return held_.get(); }
    explicit operator bool() const { return held_ != nullptr; }

  private:
    unique_ptr<T> held_;
};

}  // namespace std

// ── Arduino ─────────────────────────────────────────────────────────────────

class String {
  public:
    String() = default;
    String(const char *text) : text_(text == nullptr ? "" : text) {}
    explicit String(char character) : text_(1, character) {}
    explicit String(int value) : text_(std::to_string(value)) {}
    explicit String(unsigned value) : text_(std::to_string(value)) {}
    explicit String(long value) : text_(std::to_string(value)) {}
    explicit String(unsigned long value) : text_(std::to_string(value)) {}
    explicit String(double value, unsigned digits = 2) {
        char text[64];
        snprintf(text, sizeof(text), "%.*f", static_cast<int>(digits), value);
        text_ = text;
    }

    const char *c_str() const { return text_.c_str(); }
    size_t length() const { return text_.size(); }
    bool isEmpty() const { return text_.empty(); }
    char operator[](size_t index) const { return text_[index]; }
    bool reserve(size_t) { return true; }

    bool concat(const String &other) { return append(other.text_); }
    bool concat(const char *text) { return append(text); }
    bool concat(const char *text, size_t length) {
        text_.append(text, length);
        return true;
    }
    bool concat(char character) {
        text_ += character;
        return true;
    }
    String &operator+=(const String &other) {
        text_ += other.text_;
        return *this;
    }
    String &operator+=(const char *text) {
        text_ += text;
        return *this;
    }
    String &operator+=(char character) {
        text_ += character;
        return *this;
    }

    bool equals(const String &other) const { return text_ == other.text_; }
    bool equalsIgnoreCase(const String &other) const {
        return strcasecmp(c_str(), other.c_str()) == 0;
    }
    bool startsWith(const String &other) const {
        return text_.compare(0, other.text_.size(), other.text_) == 0;
    }
    bool endsWith(const String &other) const {
        return text_.size() >= other.text_.size() &&
               text_.compare(text_.size() - other.text_.size(),
                             std::string::npos, other.text_) == 0;
    }
    int indexOf(const char *text) const {
        const size_t at = text_.find(text);
        return at == std::string::npos ? -1 : static_cast<int>(at);
    }
    String substring(size_t from, size_t to = std::string::npos) const {
        if (from >= text_.size()) return String();
        return String(text_.substr(from, to == std::string::npos ? to
                                                                 : to - from)
                          .c_str());
    }

    friend String operator+(const String &left, const String &right) {
        String sum = left;
        sum += right;
        return sum;
    }
    friend bool operator==(const String &left, const String &right) {
        return left.text_ == right.text_;
    }
    friend bool operator!=(const String &left, const String &right) {
        return !(left == right);
    }

  private:
    bool append(const std::string &text) {
        text_ += text;
        return true;
    }
    std::string text_;
};

#define PROGMEM
#define IRAM_ATTR
#define HIGH 0x1
#define LOW 0x0
#define INPUT 0x01
#define OUTPUT 0x03

using std::max;
using std::min;

uint32_t millis();
inline void delay(uint32_t) {}
void digitalWrite(int pin, int level);
int digitalRead(int pin);
inline void pinMode(int, int) {}
inline void ledcWrite(int, int) {}
inline uint32_t esp_random() { return 0; }
void esp_restart();
inline int esp_efuse_mac_get_default(uint8_t *mac) {
    static const uint8_t address[6] = {0x02, 0x00, 0x5E, 0x00, 0x53, 0x01};
    memcpy(mac, address, sizeof(address));
    return 0;
}
inline int64_t esp_timer_get_time() {
    return static_cast<int64_t>(millis()) * 1000;
}
#if !defined(__GLIBC_PREREQ) || !__GLIBC_PREREQ(2, 38)
inline size_t strlcpy(char *to, const char *from, size_t size) {
    const size_t length = strlen(from);
    if (size != 0) {
        const size_t copied = length < size - 1 ? length : size - 1;
        memcpy(to, from, copied);
        to[copied] = '\0';
    }
    return length;
}
#endif

struct SerialStandin {
    template <class... T>
    void print(const T &...) {}
    template <class... T>
    void println(const T &...) {}
    template <class... T>
    void printf(const T &...) {}
};
inline SerialStandin Serial;

struct EspStandin {
    const char *getChipModel() { return "ESP32-S3"; }
    String getSketchMD5() { return "0"; }
};
inline EspStandin ESP;

// ── Logging ─────────────────────────────────────────────────────────────────

#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGV(...) ((void)0)

// ── FreeRTOS ────────────────────────────────────────────────────────────────
//
// A task the firmware starts becomes a job that the walk plays as a step of
// its own, in every order the box could play it.

using BaseType_t = int;
using UBaseType_t = unsigned;
using TickType_t = uint32_t;
using TaskHandle_t = void *;
using SemaphoreHandle_t = void *;
using TaskFunction_t = void (*)(void *);
using portMUX_TYPE = int;

#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0
#define portTICK_PERIOD_MS 1
#define portMAX_DELAY 0xFFFFFFFFu
#define pdMS_TO_TICKS(ms) (ms)
#define configMINIMAL_STACK_SIZE 768
#define tskIDLE_PRIORITY 0
#define configMAX_PRIORITIES 25
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(mux) ((void)(mux))
#define portEXIT_CRITICAL(mux) ((void)(mux))

void vTaskDelay(TickType_t ticks);
void vTaskDelete(TaskHandle_t task);
TaskHandle_t xTaskGetCurrentTaskHandle();
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t task, const char *name,
                                   uint32_t stack, void *argument,
                                   UBaseType_t priority, TaskHandle_t *handle,
                                   BaseType_t core);
BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore);

// ── Memory ──────────────────────────────────────────────────────────────────

#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_SPIRAM 4
inline void *heap_caps_malloc(size_t bytes, uint32_t) { return malloc(bytes); }
inline void heap_caps_free(void *memory) { free(memory); }
inline size_t heap_caps_get_free_size(uint32_t) { return 1 << 20; }
inline size_t heap_caps_get_total_size(uint32_t) { return 1 << 20; }
inline size_t heap_caps_get_largest_free_block(uint32_t) { return 1 << 20; }

// ── Screen and dial ─────────────────────────────────────────────────────────

#define ST77XX_SLPIN 0x10
#define ST77XX_BLACK 0x0000
#define ST77XX_WHITE 0xFFFF
#define ST77XX_RED 0xF800
#define ST77XX_GREEN 0x07E0
#define ST77XX_BLUE 0x001F
#define ST77XX_CYAN 0x07FF
#define ST77XX_MAGENTA 0xF81F
#define ST77XX_YELLOW 0xFFE0
#define ST77XX_ORANGE 0xFC00

struct GFXglyph {
    uint16_t bitmapOffset;
    uint8_t width, height, xAdvance;
    int8_t xOffset, yOffset;
};
struct GFXfont {
    uint8_t *bitmap;
    GFXglyph *glyph;
    uint16_t first, last;
    uint8_t yAdvance;
};
inline const GFXfont FreeSans9pt7b{};
inline const GFXfont FreeSansBold12pt7b{};

struct Adafruit_GFX {
    int16_t width() const { return 320; }
    int16_t getCursorX() const { return 0; }
    int16_t getCursorY() const { return 0; }
    template <class T>
    void getTextBounds(const T &, int, int, int16_t *x, int16_t *y, uint16_t *w,
                       uint16_t *h) {
        *x = *y = 0;
        *w = *h = 0;
    }
    template <class... T>
    void fillRect(const T &...) {}
    template <class... T>
    void fillScreen(const T &...) {}
    template <class... T>
    void drawBitmap(const T &...) {}
    template <class... T>
    void drawXBitmap(const T &...) {}
    template <class... T>
    void setFont(const T &...) {}
    template <class... T>
    void setTextColor(const T &...) {}
    template <class... T>
    void setCursor(const T &...) {}
    template <class... T>
    void print(const T &...) {}
    template <class... T>
    void println(const T &...) {}
};
struct GFXcanvas1 : Adafruit_GFX {
    GFXcanvas1(uint16_t, uint16_t) {}
    uint8_t *getBuffer() const { return buffer; }
    uint8_t *buffer = nullptr;
};

struct AiEsp32RotaryEncoder {
    void setAcceleration(unsigned long) {}
    void setBoundaries(long, long, bool) {}
    void setEncoderValue(long value) { this->value = value; }
    long readEncoder() const { return value; }
    long value = 0;
};

// ── Wi-Fi and Bluetooth ─────────────────────────────────────────────────────

enum wl_status_t {
    WL_IDLE_STATUS = 0,
    WL_NO_SSID_AVAIL = 1,
    WL_CONNECTED = 3,
    WL_CONNECT_FAILED = 4,
    WL_DISCONNECTED = 6,
};
struct IPAddress {
    IPAddress(uint32_t address) : address(address) {}
    bool operator==(const IPAddress &other) const {
        return address == other.address;
    }
    uint32_t address;
};
constexpr uint32_t INADDR_NONE = 0xFFFFFFFF;
struct WiFiClass {
    static wl_status_t status();
    void begin(const char * = nullptr, const char * = nullptr) {}
    IPAddress localIP() const { return 1; }
};
inline WiFiClass WiFi;

struct WiFiManager {
    bool getWiFiIsSaved();
};

struct NimBLEServer {};
struct NimBLEDevice {
    static bool isInitialized() { return false; }
    static void deinit(bool) {}
};
namespace radble {
enum class Security { Open, Paired };
struct Server {
    void end() {}
};
}  // namespace radble

// ── Broker ──────────────────────────────────────────────────────────────────

struct esp_mqtt_client;
using esp_mqtt_client_handle_t = esp_mqtt_client *;
using esp_event_base_t = const char *;
using esp_err_t = int;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_EVENT_ANY_ID -1
enum esp_mqtt_event_id_t {
    MQTT_EVENT_ANY = -1,
    MQTT_EVENT_ERROR = 0,
    MQTT_EVENT_CONNECTED,
    MQTT_EVENT_DISCONNECTED,
    MQTT_EVENT_SUBSCRIBED,
    MQTT_EVENT_UNSUBSCRIBED,
    MQTT_EVENT_PUBLISHED,
    MQTT_EVENT_DATA,
    MQTT_EVENT_BEFORE_CONNECT,
};
struct esp_mqtt_event_t {
    esp_mqtt_event_id_t event_id;
    esp_mqtt_client_handle_t client;
    char *data;
    int data_len;
    int total_data_len;
    int current_data_offset;
    char *topic;
    int topic_len;
    int msg_id;
    bool retain;
};
using esp_mqtt_event_handle_t = esp_mqtt_event_t *;
struct esp_mqtt_client_config_t {
    const char *uri;
    uint32_t port;
    const char *client_id;
    const char *username;
    const char *password;
    int lwt_qos;
    int lwt_retain;
    int keepalive;
    int buffer_size;
    const char *cert_pem;
    int task_stack;
};
int esp_mqtt_client_enqueue(esp_mqtt_client_handle_t client, const char *topic,
                            const char *data, int length, int qos, int retain,
                            bool store);
inline int esp_mqtt_client_publish(esp_mqtt_client_handle_t, const char *,
                                   const char *, int, int, int) {
    return 1;
}
inline int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t, const char *,
                                     int) {
    return 1;
}
inline int esp_mqtt_client_get_outbox_size(esp_mqtt_client_handle_t) {
    return 0;
}
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *);
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t client);
template <class Handler>
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t,
                                         esp_mqtt_event_id_t, Handler, void *) {
    return ESP_OK;
}

// The firmware's libraries that work as they are.
#include <ArduinoJson.h>
#define f_str c_str  // the same text, from flash on the box

// From here on the firmware's own headers and sources get the stand-ins that
// can be copied, and the walk may look at what they keep to themselves.
#define mutex walk_mutex
#define atomic walk_atomic
#define unique_ptr walk_ptr
#define private public

#include <boost/sml.hpp>

// ── Project headers that only drive a chip ──────────────────────────────────

// utils/RecusiveMutex.h
#define SOFTWARE_RECUSIVEMUTEX_H
struct ESP32RecursiveMutex {
    void lock() {}
    void unlock() {}
};

// services/settings.h: the settings in flash.
#define LOCKBOX_SETTINGS_H
extern SemaphoreHandle_t preferencesMutex;

namespace walk {

// The two namespaces the state machine works with, as one plain block that is
// cheap to copy and to compare. Keys get their place on first use.
struct Settings {
    static constexpr int kPlaces = 64;
    enum Kind : uint8_t { NOTHING, FLAG, NUMBER, TEXT };
    uint64_t values[kPlaces] = {};
    Kind kinds[kPlaces] = {};
};
extern Settings settings;

int settingPlace(bool session, const char *key);
uint64_t textNumber(const char *text);
const std::string &textOf(uint64_t number);

}  // namespace walk

struct SessionTiming {
    uint64_t lockStart = 0;
    uint64_t lockEnd = 0;
    uint64_t breakStart = 0;
    uint64_t breakMax = 0;
    bool breakActive = false;
    bool frozen = false;
    uint64_t frozenAt = 0;
    String freezeReason;
    bool timeDisplayed = true;
};

class LockboxPreferences {
  public:
    bool begin(const char *name, bool readOnly = false);
    void end();
    bool isKey(const char *key);
    bool getBool(const char *key, bool otherwise = false);
    uint64_t getULong64(const char *key, uint64_t otherwise = 0);
    String getString(const char *key, const char *otherwise = "");
    size_t putBool(const char *key, bool value);
    size_t putInt(const char *key, int value);
    size_t putULong64(const char *key, uint64_t value);
    size_t putString(const char *key, const char *value);
    size_t putString(const char *key, const String &value);
    bool clear();
    bool remove(const char *key);

    bool getSessionIdentity(String &id, String &state);
    bool getLockedState();
    String getStoredString(const char *key);

  private:
    enum class Open : uint8_t { NO, READ, WRITE };
    bool put(const char *key, walk::Settings::Kind kind, uint64_t value);
    Open open_ = Open::NO;
    bool session_ = false;
};
extern LockboxPreferences preferences;

// services/bufferedDisplay.h and services/display.h: nothing is drawn.
#define LOCKBOX_BUFFERED_DISPLAY_H
#define LOCKBOX_DISPLAY_H
struct BufferedDisplay : Adafruit_GFX {
    void sendWhole() {}
    bool buffered() const { return false; }
    void writeCommand(uint8_t) {}
};
#include "services/frameDiag.h"
struct DisplayFrame {
    explicit DisplayFrame(frameDiag::Part) {}
    explicit operator bool() const { return false; }
};

// services/ina.h
#define LOCKBOX_INA_H
struct PowerSensor {
    void powerSave(bool) {}
    float getBusVoltage_V() { return 4.0f; }
    float getCurrent_mA() { return 0.0f; }
};
extern PowerSensor ina;

// services/wm.h
#define LOCKBOX_WM_H
#include "services/http_worker.h"
extern WiFiManager wm;
void requestWifiPortal();

// services/ntp.h
#define LOCKBOX_NTP_H
bool updateTime();

// utils/update.h
#define SOFTWARE_UPDATE_H
#include "constants/Version.h"
#include "utils/updateCheck.h"
bool checkDatabaseForUpdate();
bool shouldForceUpdate();
bool firmwareUpdateIsStaged();
bool prepareSoftwareUpdate();
bool updateSoftware();
void finalizeHealthyFirmwareBoot();

// lib/FirmwareUpdateProtocol: FirmwareProvenance.h
namespace firmware::provenance {
inline String currentToken() { return "token"; }
inline String currentTokenId() { return "token-id"; }
inline String runningImageSha256() { return "0"; }
}  // namespace firmware::provenance
