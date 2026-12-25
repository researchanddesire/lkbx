#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "Base64Url.h"
#include "CommandCrypto.h"

// The owner of a Lockbox is the app that holds a key the box made after
// someone pressed its button. This file is what that key signs: the commands
// an owned box takes over Bluetooth, and the status it answers with.
//
// The wire contract and its test vectors are protocol/lkbx-owner-v1.json in
// RadBLE; test_owner_key holds this file to both.
namespace lockbox::owner {

constexpr std::size_t kKeyBytes = 32;
constexpr std::size_t kKeyIdBytes = 8;
constexpr std::size_t kKeyIdChars = 2 * kKeyIdBytes;
// The challenge a command is signed with and the nonce of a status are both 16
// random bytes, sent and signed as text.
constexpr std::size_t kNonceBytes = 16;
constexpr std::size_t kNonceChars =
    security::base64UrlEncodedLength(kNonceBytes);
constexpr std::size_t kSignatureChars =
    security::base64UrlEncodedLength(security::HMAC_SHA256_BYTES);

// The owner key as the app stores it: LKBX1.<key id>.<key>
constexpr char kKeyTextPrefix[] = "LKBX1";
constexpr std::size_t kKeyTextChars =
    sizeof(kKeyTextPrefix) - 1 + 1 + kKeyIdChars + 1 +
    security::base64UrlEncodedLength(kKeyBytes);

constexpr char kKeyIdLabel[] = "lkbx-owner-id-v1";
constexpr char kCommandLabel[] = "lkbx-owner-cmd-v1";
constexpr char kStatusLabel[] = "lkbx-owner-rpt-v1";
constexpr char kCommandPrefix[] = "o1.cmd";
constexpr char kStatusPrefix[] = "o1.rpt";

// The longest RAD BLE message. Nothing longer is ever signed.
constexpr std::size_t kMaxMessageBytes = 509;
// "<prefix>.<key id>.<nonce>.<body>"
constexpr std::size_t kMaxSignedBytes = sizeof(kCommandPrefix) + kKeyIdChars +
                                        1 + kNonceChars + 1 + kMaxMessageBytes;

// Key material is not left behind in memory that is used again.
inline void wipe(void* data, std::size_t length) {
    volatile std::uint8_t* bytes = static_cast<std::uint8_t*>(data);
    while (length-- > 0) *bytes++ = 0;
}

// What the box works with: the name of the owner key and the two keys made
// from it, so that a command never passes as a status or the other way round.
struct Keys {
    char id[kKeyIdChars + 1] = "";
    std::uint8_t command[kKeyBytes] = {};
    std::uint8_t status[kKeyBytes] = {};

    bool empty() const { return id[0] == '\0'; }

    void clear() { wipe(this, sizeof(*this)); }

    // False, with nothing kept, when the key could not be worked with.
    bool derive(const std::uint8_t (&key)[kKeyBytes]) {
        static const char digits[] = "0123456789abcdef";
        std::uint8_t digest[security::HMAC_SHA256_BYTES];
        const bool derived = hmac(key, kKeyIdLabel, digest) &&
                             hmac(key, kCommandLabel, command) &&
                             hmac(key, kStatusLabel, status);
        if (!derived) {
            clear();
            return false;
        }
        for (std::size_t index = 0; index < kKeyIdBytes; ++index) {
            id[2 * index] = digits[digest[index] >> 4];
            id[2 * index + 1] = digits[digest[index] & 0x0F];
        }
        id[kKeyIdChars] = '\0';
        return true;
    }

 private:
    static bool hmac(const std::uint8_t (&key)[kKeyBytes], const char* label,
                     std::uint8_t (&digest)[security::HMAC_SHA256_BYTES]) {
        return security::hmacSha256(
            key, kKeyBytes, reinterpret_cast<const std::uint8_t*>(label),
            std::strlen(label), digest);
    }
};

// The text the box hands to the app once, and the app keeps.
inline void writeKeyText(const Keys& keys, const std::uint8_t (&key)[kKeyBytes],
                         char (&text)[kKeyTextChars + 1]) {
    char* out = text;
    std::memcpy(out, kKeyTextPrefix, sizeof(kKeyTextPrefix) - 1);
    out += sizeof(kKeyTextPrefix) - 1;
    *out++ = '.';
    std::memcpy(out, keys.id, kKeyIdChars);
    out += kKeyIdChars;
    *out++ = '.';
    security::base64UrlEncode(key, kKeyBytes, out,
                              security::base64UrlEncodedLength(kKeyBytes));
    text[kKeyTextChars] = '\0';
}

// base64url(HMAC(key, "<prefix>.<key id>.<nonce>.<body>")).
inline bool sign(const std::uint8_t (&key)[kKeyBytes], const char* prefix,
                 const char* id, const char* nonce, const void* body,
                 std::size_t length, char (&signature)[kSignatureChars + 1]) {
    std::uint8_t text[kMaxSignedBytes];
    std::size_t used = 0;
    const auto add = [&text, &used](const void* part, std::size_t count) {
        if (count > sizeof(text) - used) return false;
        std::memcpy(text + used, part, count);
        used += count;
        return true;
    };
    std::uint8_t digest[security::HMAC_SHA256_BYTES];
    signature[0] = '\0';
    if (!add(prefix, std::strlen(prefix)) || !add(".", 1) ||
        !add(id, std::strlen(id)) || !add(".", 1) ||
        !add(nonce, std::strlen(nonce)) || !add(".", 1) || !add(body, length) ||
        !security::hmacSha256(key, kKeyBytes, text, used, digest)) {
        return false;
    }
    security::base64UrlEncode(digest, sizeof(digest), signature,
                              kSignatureChars);
    signature[kSignatureChars] = '\0';
    return true;
}

// A nonce as the protocol writes it: exactly 16 bytes of base64url.
inline bool isNonce(const char* text) {
    return text != nullptr &&
           security::isBase64UrlOfLength(text, std::strlen(text), kNonceBytes);
}

// How long the answer to a read of owner.status is for a status of this length
// (writeSignedStatus).
constexpr std::size_t signedStatusLength(std::size_t statusLength) {
    return sizeof("{\"kid\":\"\",\"s\":\"\",\"sig\":\"\"}") - 1 + kKeyIdChars +
           security::base64UrlEncodedLength(statusLength) + kSignatureChars;
}

// The answer to a read of owner.status: the status as base64url, signed
// together with the nonce of whoever asked, so that an answer someone kept
// cannot be shown again. Returns its length, without the terminator, or 0 when
// it does not fit or could not be signed.
inline std::size_t writeSignedStatus(const Keys& keys, const char* nonce,
                                     const char* status, char* output,
                                     std::size_t capacity) {
    static constexpr char kOpening[] = "{\"kid\":\"";
    static constexpr char kPayload[] = "\",\"s\":\"";
    static constexpr char kSignature[] = "\",\"sig\":\"";
    static constexpr char kClosing[] = "\"}";
    const std::size_t statusLength = std::strlen(status);
    const std::size_t payloadLength =
        security::base64UrlEncodedLength(statusLength);
    const std::size_t total = signedStatusLength(statusLength);
    if (keys.empty() || total + 1 > capacity) return 0;

    char* out = output;
    const auto add = [&out](const char* part, std::size_t count) {
        std::memcpy(out, part, count);
        out += count;
    };
    add(kOpening, sizeof(kOpening) - 1);
    add(keys.id, kKeyIdChars);
    add(kPayload, sizeof(kPayload) - 1);
    const char* payload = out;
    security::base64UrlEncode(reinterpret_cast<const std::uint8_t*>(status),
                              statusLength, out, payloadLength);
    out += payloadLength;
    char signature[kSignatureChars + 1];
    if (!sign(keys.status, kStatusPrefix, keys.id, nonce, payload,
              payloadLength, signature)) {
        return 0;
    }
    add(kSignature, sizeof(kSignature) - 1);
    add(signature, kSignatureChars);
    add(kClosing, sizeof(kClosing) - 1);
    *out = '\0';
    return total;
}

}  // namespace lockbox::owner
