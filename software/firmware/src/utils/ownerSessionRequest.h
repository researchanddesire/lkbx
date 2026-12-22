#ifndef LOCKBOX_OWNER_SESSION_REQUEST_H
#define LOCKBOX_OWNER_SESSION_REQUEST_H

#include <ArduinoJson.h>

#include <cstdint>
#include <cstring>

#include "ownerSession.h"

// Reads the args of a session.apply on owner.session
// (protocol/lkbx-owner-v1.json in RadBLE, "session"). Every field is checked:
// one that is missing, not listed for the action, of another type or out of
// range refuses the whole command with invalid_value, so an app never finds a
// session on the box that differs from the one it asked for.
//
// Unit-tested on the host (test_owner_session).
namespace ownerSession {

namespace detail {

inline bool isId(const char *text, std::size_t length) {
    if (length == 0 || length > kIdChars) return false;
    for (std::size_t i = 0; i < length; ++i) {
        const char c = text[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-'))
            return false;
    }
    return true;
}

inline bool readId(JsonVariantConst value, char (&id)[kIdChars + 1]) {
    if (!value.is<JsonString>()) return false;
    const JsonString text = value.as<JsonString>();
    if (!isId(text.c_str(), text.size())) return false;
    std::memcpy(id, text.c_str(), text.size());
    id[text.size()] = '\0';
    return true;
}

inline bool readName(JsonVariantConst value, char (&name)[kNameBytes + 1]) {
    if (!value.is<JsonString>()) return false;
    const JsonString text = value.as<JsonString>();
    if (text.size() > kNameBytes ||
        std::strlen(text.c_str()) != text.size())
        return false;
    std::memcpy(name, text.c_str(), text.size() + 1);
    return true;
}

inline bool readMs(JsonVariantConst value, std::uint64_t least,
                   std::uint64_t most, std::uint64_t &ms) {
    if (!value.is<std::uint64_t>()) return false;
    ms = value.as<std::uint64_t>();
    return ms >= least && ms <= most;
}

inline bool readBool(JsonVariantConst value, bool &on) {
    if (!value.is<bool>()) return false;
    on = value.as<bool>();
    return true;
}

}  // namespace detail

// Null when `request` holds the command, else what is wrong with it.
inline const char *parse(JsonObjectConst args, Request &request) {
    using namespace detail;
    request = Request{};
    const JsonString action = args["action"].as<JsonString>();
    if (action == "offer") request.action = Action::OFFER;
    else if (action == "setTime") request.action = Action::SET_TIME;
    else if (action == "break") request.action = Action::BREAK;
    else if (action == "breakEnd") request.action = Action::BREAK_END;
    else if (action == "unlock") request.action = Action::UNLOCK;
    else return "action is missing or unknown";

    const bool offer = request.action == Action::OFFER;
    const bool timed = offer || request.action == Action::SET_TIME;
    bool duration = false;
    bool emergencyUnlock = false;
    bool breakMax = false;
    for (JsonPairConst field : args) {
        const JsonString key = field.key();
        const JsonVariantConst value = field.value();
        if (key == "action") continue;
        if (key == "sessionId") {
            if (!readId(value, request.id))
                return "sessionId has 1 to 36 letters, digits or dashes";
        } else if (timed && key == "duration") {
            duration = readMs(value, kDurationMinMs, kDurationMaxMs,
                              request.duration);
            if (!duration)
                return "duration is between 60000 and 31536000000 ms";
        } else if (timed && key == "emergencyUnlock") {
            emergencyUnlock = readBool(value, request.emergencyUnlock);
            if (!emergencyUnlock) return "emergencyUnlock is true or false";
        } else if (offer && key == "breakEnabled") {
            if (!readBool(value, request.breakEnabled))
                return "breakEnabled is true or false";
        } else if (offer && key == "breakMax") {
            breakMax =
                readMs(value, kBreakMinMs, kBreakMaxMs, request.breakMax);
            if (!breakMax) return "breakMax is between 60000 and 86400000 ms";
        } else if (offer && key == "breakRegularity") {
            if (!readMs(value, 0, kBreakRegularityMaxMs,
                        request.breakRegularity))
                return "breakRegularity is between 0 and 31536000000 ms";
        } else if (offer && key == "breakKeyholderOnly") {
            if (!readBool(value, request.breakKeyholderOnly))
                return "breakKeyholderOnly is true or false";
        } else if (offer && key == "timeDisplay") {
            if (!readBool(value, request.timeDisplay))
                return "timeDisplay is true or false";
        } else if (offer && key == "displayElapsedTime") {
            if (!readBool(value, request.displayElapsedTime))
                return "displayElapsedTime is true or false";
        } else if (offer && key == "lockName") {
            if (!readName(value, request.lockName))
                return "lockName has at most 32 bytes";
        } else if (offer && key == "requestedBy") {
            if (!readName(value, request.requestedBy))
                return "requestedBy has at most 32 bytes";
        } else {
            return "A field is not known for this action";
        }
    }

    if (request.id[0] == '\0') return "sessionId is missing";
    if (timed && !duration) return "duration is missing";
    if (offer && !emergencyUnlock) return "emergencyUnlock is missing";
    if (request.breakEnabled && !breakMax)
        return "breakMax is missing for a session with breaks";
    if (offer && !request.emergencyUnlock && request.duration > kLockedInMaxMs)
        return "At most 7 days while emergency unlock is off";
    // It is switched on during a session, never off.
    if (request.action == Action::SET_TIME && emergencyUnlock &&
        !request.emergencyUnlock)
        return "Emergency unlock cannot be switched off during a session";
    return nullptr;
}

}  // namespace ownerSession

#endif  // LOCKBOX_OWNER_SESSION_REQUEST_H
