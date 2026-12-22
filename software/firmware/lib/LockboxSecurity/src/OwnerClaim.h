#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "OwnerKey.h"

// How an app becomes the owner of a Lockbox:
//   1. it asks, and the box shows the question with the app's name;
//   2. someone answers with the buttons of the box;
//   3. the box hands the new key to that connection, once;
//   4. the app proves with a signed owner.confirm that it has the key.
// Only then is the key stored. If any step fails, or the phone leaves, the box
// still has no owner and the app starts again.
//
// Pure rules without a lock of their own (services/owner.cpp holds one).
namespace lockbox::owner {

class Claim {
 public:
    enum class State : std::uint8_t {
        NONE,     // nobody asks
        WAITING,  // the question is on the screen
        READY,    // allowed; the key waits for owner.confirm
        REFUSED,  // someone said no
        EXPIRED,  // nobody answered, or owner.confirm did not come in time
    };

    // The app as the box shows it.
    static constexpr std::size_t kNameBytes = 32;
    static constexpr std::uint32_t kAnswerMs = 60000;
    static constexpr std::uint32_t kConfirmMs = 120000;

    State state() const { return state_; }
    const char* name() const { return name_; }
    // Grows with every change, for whoever draws the question.
    std::uint32_t revision() const { return revision_; }

    // An app asks. False while another phone's question is open; the phone
    // that asked may start again at any time, for it may have lost an answer.
    bool ask(std::uint16_t connection, const char* name, std::uint32_t nowMs) {
        if (isOpen() && connection != connection_) return false;
        forgetKey();
        std::strncpy(name_, name, kNameBytes);
        name_[kNameBytes] = '\0';
        connection_ = connection;
        enter(State::WAITING, nowMs);
        return true;
    }

    // Someone pressed the button: `key` becomes the owner key, if the app
    // confirms it. False when no question is open any more.
    bool allow(const std::uint8_t (&key)[kKeyBytes], std::uint32_t nowMs) {
        expire(nowMs);
        if (state_ != State::WAITING || !keys_.derive(key)) return false;
        std::memcpy(key_, key, sizeof(key_));
        handedOver_ = false;
        enter(State::READY, nowMs);
        return true;
    }

    // Someone said no. False when no question is open any more.
    bool refuse(std::uint32_t nowMs) {
        expire(nowMs);
        if (state_ != State::WAITING) return false;
        enter(State::REFUSED, nowMs);
        return true;
    }

    // Ends a question nobody answered, and a key that was never confirmed.
    void expire(std::uint32_t nowMs) {
        if (!isOpen()) return;
        const std::uint32_t limit =
            state_ == State::WAITING ? kAnswerMs : kConfirmMs;
        if (nowMs - sinceMs_ < limit) return;
        forgetKey();
        enter(State::EXPIRED, nowMs);
    }

    // The phone left. Its question goes with it, and so does its key.
    void drop(std::uint16_t connection) {
        if (state_ == State::NONE || connection != connection_) return;
        clear();
    }

    // Back to the start: the app confirmed, or the question is moot.
    void clear() {
        if (state_ == State::NONE) return;
        forgetKey();
        enter(State::NONE, 0);
    }

    // The text the app keeps. Only the connection that asked gets it, and
    // only once.
    bool takeKeyText(std::uint16_t connection,
                     char (&text)[kKeyTextChars + 1]) {
        if (state_ != State::READY || handedOver_ ||
            connection != connection_) {
            return false;
        }
        writeKeyText(keys_, key_, text);
        handedOver_ = true;
        return true;
    }

    // The keys a confirm on this connection is signed with, or nullptr. The
    // app cannot confirm a key it has not been given.
    const Keys* awaitingConfirm(std::uint16_t connection) const {
        return state_ == State::READY && handedOver_ &&
                       connection == connection_
                   ? &keys_
                   : nullptr;
    }

    // The key itself, for storing it once the confirm was accepted.
    const std::uint8_t (&key() const)[kKeyBytes] { return key_; }

 private:
    bool isOpen() const {
        return state_ == State::WAITING || state_ == State::READY;
    }

    void enter(State state, std::uint32_t nowMs) {
        state_ = state;
        sinceMs_ = nowMs;
        ++revision_;
    }

    void forgetKey() {
        wipe(key_, sizeof(key_));
        keys_.clear();
        handedOver_ = false;
    }

    std::uint8_t key_[kKeyBytes] = {};
    Keys keys_;
    char name_[kNameBytes + 1] = "";
    std::uint32_t sinceMs_ = 0;
    std::uint32_t revision_ = 0;
    std::uint16_t connection_ = 0;
    State state_ = State::NONE;
    bool handedOver_ = false;
};

// What a read of owner.claim calls it (protocol/lkbx-owner-v1.json,
// "claim.read.states"). A box with an owner answers "owned" instead.
constexpr const char* stateName(Claim::State state) {
    switch (state) {
        case Claim::State::NONE: return "open";
        case Claim::State::WAITING: return "waiting";
        case Claim::State::READY: return "ready";
        case Claim::State::REFUSED: return "refused";
        case Claim::State::EXPIRED: return "expired";
    }
    return "open";
}

}  // namespace lockbox::owner
