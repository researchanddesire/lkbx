#pragma once

#include <cstddef>
#include <string_view>

namespace lockbox::security {

// The legacy characteristic takes one write: the Wi-Fi network for first
// setup (operation 9, accepted on the welcome page only). It used to take
// lock, unlock and timed-lock operations with a clock value as well; no app
// sends those, and the box no longer accepts them on any build. Bluetooth
// control on development builds goes through the RAD BLE service instead
// (BleControlPolicy.h).
constexpr size_t MAX_LEGACY_BLE_BYTES = 127;

struct WiFiCredentials {
    std::string_view ssid;
    std::string_view password;
};

inline bool validLegacyBytes(std::string_view value) {
    if (value.empty() || value.size() > MAX_LEGACY_BLE_BYTES) return false;
    for (const unsigned char byte : value) {
        if (byte < 0x20 || byte == 0x7f) return false;
    }
    return true;
}

// The first two separators delimit the operation and SSID. The remaining
// bytes are the password, including spaces and any additional semicolons.
inline bool parseWifiCredentials(std::string_view value, WiFiCredentials& result) {
    if (!validLegacyBytes(value) || value.size() < 4 || value.substr(0, 2) != "9;") {
        return false;
    }
    const size_t delimiter = value.find(';', 2);
    if (delimiter == std::string_view::npos) return false;
    const auto ssid = value.substr(2, delimiter - 2);
    const auto password = value.substr(delimiter + 1);
    if (ssid.empty() || ssid.size() > 32) return false;
    if (!password.empty() && (password.size() < 8 || password.size() > 64)) {
        return false;
    }
    if (password.size() == 64) {
        for (const char byte : password) {
            if (!((byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'f') ||
                  (byte >= 'A' && byte <= 'F'))) return false;
        }
    }
    result = {ssid, password};
    return true;
}

// Only a well-formed Wi-Fi setup write is a legacy message. Anything else,
// including the retired lock, unlock and timed-lock operations, is refused.
inline bool validLegacyMessage(std::string_view value) {
    WiFiCredentials credentials;
    return parseWifiCredentials(value, credentials);
}

inline bool legacyQueuePayload(const char* bytes, size_t capacity, size_t length,
                                std::string_view& result) {
    if (bytes == nullptr || length >= capacity || length > MAX_LEGACY_BLE_BYTES ||
        bytes[length] != '\0') return false;
    const std::string_view value(bytes, length);
    if (!validLegacyMessage(value)) return false;
    result = value;
    return true;
}

}  // namespace lockbox::security
