#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "OwnerKey.h"

// Whether a Bluetooth message is a command of the owner, sent now and for the
// first time. The box keeps the challenges in RAM only, so refusing a repeated
// command needs neither its clock nor a write to flash.
namespace lockbox::owner {

// The RAD BLE paths of the owner protocol.
constexpr char kClaimPath[] = "owner.claim";
constexpr char kConfirmPath[] = "owner.confirm";
constexpr char kReleasePath[] = "owner.release";
constexpr char kChallengePath[] = "owner.challenge";
constexpr char kStatusPath[] = "owner.status";
constexpr char kSessionPath[] = "owner.session";

enum class CommandCheck : std::uint8_t {
    ACCEPTED,
    UNSIGNED,       // does not end in a signature
    INCOMPLETE,     // leaves out its id, operation or path
    NO_CHALLENGE,   // none was read on this connection, or it is too old
    BAD_SIGNATURE,  // another key, another challenge, or a changed message
    REPLAYED,       // its id is not higher than the last one accepted
};

// The code the client gets (protocol/lkbx-owner-v1.json, "errors").
constexpr const char* errorCode(CommandCheck check) {
    switch (check) {
        case CommandCheck::ACCEPTED: return "";
        case CommandCheck::UNSIGNED: return "signature_required";
        case CommandCheck::INCOMPLETE: return "invalid_request";
        case CommandCheck::NO_CHALLENGE: return "challenge_expired";
        case CommandCheck::BAD_SIGNATURE: return "signature_invalid";
        case CommandCheck::REPLAYED: return "request_replayed";
    }
    return "";
}

constexpr const char* errorMessage(CommandCheck check) {
    switch (check) {
        case CommandCheck::ACCEPTED: return "";
        case CommandCheck::UNSIGNED:
            return "This Lockbox takes signed commands only";
        case CommandCheck::INCOMPLETE:
            return "A signed command writes its id, op and path";
        case CommandCheck::NO_CHALLENGE:
            return "Read owner.challenge and sign the command again";
        case CommandCheck::BAD_SIGNATURE:
            return "The signature does not match this command";
        case CommandCheck::REPLAYED:
            return "A signed command needs a higher id than the last one";
    }
    return "";
}

// A signed command is the request with one more field at its very end:
//   <request without its closing brace>,"sig":"<43 characters>"}
// The signature covers the bytes before that, as they arrived, so the box and
// the app never have to agree on how JSON is written.
constexpr char kSignatureOpening[] = ",\"sig\":\"";
constexpr char kSignatureClosing[] = "\"}";
constexpr std::size_t kSignatureOpeningBytes = sizeof(kSignatureOpening) - 1;
constexpr std::size_t kSignatureClosingBytes = sizeof(kSignatureClosing) - 1;
constexpr std::size_t kSignatureTailBytes =
    kSignatureOpeningBytes + kSignatureChars + kSignatureClosingBytes;

// How many bytes the signature covers. 0 when the message is not signed.
inline std::size_t signedLength(const std::uint8_t* message,
                                std::size_t length) {
    if (message == nullptr || length <= kSignatureTailBytes) return 0;
    const std::size_t head = length - kSignatureTailBytes;
    const bool isSigned =
        std::memcmp(message + head, kSignatureOpening,
                    kSignatureOpeningBytes) == 0 &&
        std::memcmp(message + length - kSignatureClosingBytes,
                    kSignatureClosing, kSignatureClosingBytes) == 0;
    return isSigned ? head : 0;
}

struct Command {
    std::uint16_t connection;
    std::uint32_t id;
    // The client wrote id, operation and path itself. Without that the bytes
    // it signed do not say what will run.
    bool spelledOut;
    const std::uint8_t* message;
    std::size_t length;
};

// The challenge of each connection. A command is signed over it, so it works
// on that connection only and for two minutes at most, and under one challenge
// every command has a higher id than the last one that was accepted.
class Challenges {
 public:
    // As many as NimBLE keeps connections (CONFIG_BT_NIMBLE_MAX_CONNECTIONS).
    static constexpr std::size_t kConnections = 3;
    static constexpr std::uint32_t kLifetimeMs = 120000;

    // A new challenge for the connection; the one before ends. The text is
    // valid until the next call.
    const char* issue(std::uint16_t connection,
                      const std::uint8_t (&random)[kNonceBytes],
                      std::uint32_t nowMs) {
        Slot& slot = slotFor(connection, nowMs);
        slot = Slot{};
        security::base64UrlEncode(random, kNonceBytes, slot.text, kNonceChars);
        slot.connection = connection;
        slot.issuedMs = nowMs;
        slot.used = true;
        return slot.text;
    }

    // Accepting a command uses up its id, whatever the box then does with it.
    CommandCheck check(const Keys& keys, const Command& command,
                       std::uint32_t nowMs) {
        const std::size_t length = signedLength(command.message, command.length);
        if (length == 0) return CommandCheck::UNSIGNED;
        if (!command.spelledOut) return CommandCheck::INCOMPLETE;
        Slot* slot = find(command.connection, nowMs);
        if (slot == nullptr) return CommandCheck::NO_CHALLENGE;

        char expected[kSignatureChars + 1];
        const std::uint8_t* signature =
            command.message + length + kSignatureOpeningBytes;
        if (keys.empty() ||
            !sign(keys.command, kCommandPrefix, keys.id, slot->text,
                  command.message, length, expected) ||
            !security::constantTimeEqual(
                reinterpret_cast<const std::uint8_t*>(expected), signature,
                kSignatureChars)) {
            return CommandCheck::BAD_SIGNATURE;
        }
        if (slot->accepted && command.id <= slot->lastId) {
            return CommandCheck::REPLAYED;
        }
        slot->accepted = true;
        slot->lastId = command.id;
        return CommandCheck::ACCEPTED;
    }

    // The connection ended, and its challenge with it.
    void drop(std::uint16_t connection) {
        for (Slot& slot : slots_) {
            if (slot.used && slot.connection == connection) slot = Slot{};
        }
    }

    // The owner is gone: every challenge ends.
    void clear() {
        for (Slot& slot : slots_) slot = Slot{};
    }

 private:
    struct Slot {
        char text[kNonceChars + 1] = "";
        std::uint32_t issuedMs = 0;
        std::uint32_t lastId = 0;
        std::uint16_t connection = 0;
        bool used = false;
        bool accepted = false;  // lastId holds an id
    };

    static std::uint32_t age(const Slot& slot, std::uint32_t nowMs) {
        return nowMs - slot.issuedMs;
    }

    Slot* find(std::uint16_t connection, std::uint32_t nowMs) {
        for (Slot& slot : slots_) {
            if (slot.used && slot.connection == connection) {
                return age(slot, nowMs) < kLifetimeMs ? &slot : nullptr;
            }
        }
        return nullptr;
    }

    // The connection's own slot, else a free one, else the oldest.
    Slot& slotFor(std::uint16_t connection, std::uint32_t nowMs) {
        Slot* best = nullptr;
        for (Slot& slot : slots_) {
            if (slot.used && slot.connection == connection) return slot;
            if (best == nullptr || (best->used && !slot.used) ||
                (best->used && slot.used &&
                 age(slot, nowMs) > age(*best, nowMs))) {
                best = &slot;
            }
        }
        return *best;
    }

    Slot slots_[kConnections];
};

}  // namespace lockbox::owner
