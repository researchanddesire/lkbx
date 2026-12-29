#include <ArduinoJson.h>
#include <OwnerClaim.h>
#include <OwnerCommands.h>
#include <OwnerKey.h>
#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

// The library's own parser: this environment has its sources, but does not
// build it (lib_ignore in platformio.ini).
#include "../../.pio/libdeps/test/RadBLE/src/RadBleRequest.h"

using namespace lockbox::owner;
using lockbox::security::base64UrlDecode;

namespace {

// The contract the app is written against. PlatformIO runs the tests from the
// project folder, and the pinned RadBLE brings the file. Without it nothing
// here can say whether the box still speaks the protocol, so that is a
// failure and never a skip.
constexpr char kProtocolPath[] =
    ".pio/libdeps/test/RadBLE/protocol/lkbx-owner-v1.json";

JsonDocument protocol;

constexpr std::uint16_t kPhone = 1;
constexpr std::uint16_t kOther = 2;

std::string hex(const std::uint8_t* data, std::size_t length) {
    std::string text;
    char part[3];
    for (std::size_t index = 0; index < length; ++index) {
        std::snprintf(part, sizeof(part), "%02x", data[index]);
        text += part;
    }
    return text;
}

void testKey(std::uint8_t (&key)[kKeyBytes]) {
    const std::string text = protocol["vectors"]["ownerKeyHex"];
    TEST_ASSERT_EQUAL(2 * kKeyBytes, text.size());
    for (std::size_t index = 0; index < kKeyBytes; ++index) {
        key[index] = static_cast<std::uint8_t>(
            std::stoi(text.substr(2 * index, 2), nullptr, 16));
    }
}

Keys testKeys() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Keys keys;
    TEST_ASSERT_TRUE(keys.derive(key));
    return keys;
}

// The challenge every command of the vectors is signed with.
void issueTestChallenge(Challenges& challenges, std::uint16_t connection,
                        std::uint32_t nowMs) {
    const std::string text = protocol["vectors"]["challenge"];
    std::uint8_t random[kNonceBytes];
    std::size_t written = 0;
    TEST_ASSERT_TRUE(base64UrlDecode(text.data(), text.size(), random,
                                     sizeof(random), written));
    TEST_ASSERT_EQUAL(kNonceBytes, written);
    TEST_ASSERT_EQUAL_STRING(text.c_str(),
                             challenges.issue(connection, random, nowMs));
}

std::string vectorCommand(const char* name) {
    for (JsonObjectConst command :
         protocol["vectors"]["commands"].as<JsonArrayConst>()) {
        if (std::strcmp(command["name"], name) == 0) return command["request"];
    }
    TEST_FAIL_MESSAGE(name);
    return "";
}

Command commandFrom(const std::string& message, std::uint32_t id,
                    std::uint16_t connection = kPhone, bool spelledOut = true) {
    return {connection, id, spelledOut,
            reinterpret_cast<const std::uint8_t*>(message.data()),
            message.size()};
}

CommandCheck checkMessage(Challenges& challenges, const Keys& keys,
                          const std::string& message, std::uint32_t nowMs = 0) {
    JsonDocument document;
    TEST_ASSERT_FALSE(deserializeJson(document, message));
    return challenges.check(keys, commandFrom(message, document["id"]), nowMs);
}

// A command signed here, under the challenge of the vectors.
std::string signedCommand(const Keys& keys, const std::string& head) {
    char signature[kSignatureChars + 1];
    TEST_ASSERT_TRUE(sign(keys.command, kCommandPrefix, keys.id,
                          protocol["vectors"]["challenge"], head.data(),
                          head.size(), signature));
    return head + kSignatureOpening + signature + kSignatureClosing;
}

std::string unlockCommand(const Keys& keys, std::uint32_t id) {
    return signedCommand(
        keys, "{\"v\":1,\"id\":" + std::to_string(id) +
                  ",\"op\":\"session.apply\",\"path\":\"owner.session\"");
}

}  // namespace

// --- The protocol file ------------------------------------------------------

void test_limits_and_labels_match_the_protocol() {
    JsonObjectConst limits = protocol["limits"];
    TEST_ASSERT_EQUAL(limits["keyBytes"].as<int>(), kKeyBytes);
    TEST_ASSERT_EQUAL(limits["keyIdBytes"].as<int>(), kKeyIdBytes);
    TEST_ASSERT_EQUAL(limits["challengeBytes"].as<int>(), kNonceBytes);
    TEST_ASSERT_EQUAL(limits["nonceBytes"].as<int>(), kNonceBytes);
    TEST_ASSERT_EQUAL(limits["signatureTailBytes"].as<int>(),
                      kSignatureTailBytes);
    TEST_ASSERT_EQUAL(limits["claimTimeoutMs"].as<int>(), Claim::kAnswerMs);
    TEST_ASSERT_EQUAL(limits["claimPauseMs"].as<int>(), Claim::kPauseMs);
    TEST_ASSERT_EQUAL(limits["challengeTtlMs"].as<int>(),
                      Challenges::kLifetimeMs);
    TEST_ASSERT_EQUAL(limits["challengeTtlMs"].as<int>(), Claim::kConfirmMs);
    TEST_ASSERT_EQUAL(limits["nameMaxBytes"].as<int>(), Claim::kNameBytes);

    JsonObjectConst ownerKey = protocol["ownerKey"];
    TEST_ASSERT_EQUAL_STRING(ownerKey["textPrefix"], kKeyTextPrefix);
    TEST_ASSERT_EQUAL_STRING(ownerKey["idLabel"], kKeyIdLabel);
    TEST_ASSERT_EQUAL_STRING(ownerKey["commandLabel"], kCommandLabel);
    TEST_ASSERT_EQUAL_STRING(ownerKey["statusLabel"], kStatusLabel);
    TEST_ASSERT_EQUAL_STRING(protocol["signing"]["commandPrefix"],
                             kCommandPrefix);
    TEST_ASSERT_EQUAL_STRING(protocol["signing"]["statusPrefix"],
                             kStatusPrefix);

    JsonObjectConst paths = protocol["paths"];
    TEST_ASSERT_EQUAL_STRING(paths["CLAIM"]["path"], kClaimPath);
    TEST_ASSERT_EQUAL_STRING(paths["CONFIRM"]["path"], kConfirmPath);
    TEST_ASSERT_EQUAL_STRING(paths["RELEASE"]["path"], kReleasePath);
    TEST_ASSERT_EQUAL_STRING(paths["CHALLENGE"]["path"], kChallengePath);
    TEST_ASSERT_EQUAL_STRING(paths["STATUS"]["path"], kStatusPath);
    TEST_ASSERT_EQUAL_STRING(paths["SESSION"]["path"], kSessionPath);
}

void test_every_answer_is_in_the_protocol() {
    for (const CommandCheck check :
         {CommandCheck::UNSIGNED, CommandCheck::INCOMPLETE,
          CommandCheck::NO_CHALLENGE, CommandCheck::BAD_SIGNATURE,
          CommandCheck::REPLAYED}) {
        TEST_ASSERT_TRUE_MESSAGE(
            protocol["errors"][errorCode(check)].is<const char*>(),
            errorCode(check));
        TEST_ASSERT_TRUE(std::strlen(errorMessage(check)) > 0);
    }
    for (const Claim::State state :
         {Claim::State::NONE, Claim::State::WAITING, Claim::State::READY,
          Claim::State::REFUSED, Claim::State::EXPIRED}) {
        TEST_ASSERT_TRUE_MESSAGE(
            protocol["claim"]["read"]["states"][stateName(state)]
                .is<const char*>(),
            stateName(state));
    }
}

// --- The key ----------------------------------------------------------------

void test_keys_match_the_vectors() {
    const Keys keys = testKeys();
    JsonObjectConst vectors = protocol["vectors"];
    TEST_ASSERT_FALSE(keys.empty());
    TEST_ASSERT_EQUAL_STRING(vectors["keyId"], keys.id);
    TEST_ASSERT_EQUAL_STRING(vectors["commandKeyHex"],
                             hex(keys.command, kKeyBytes).c_str());
    TEST_ASSERT_EQUAL_STRING(vectors["statusKeyHex"],
                             hex(keys.status, kKeyBytes).c_str());

    std::uint8_t key[kKeyBytes];
    testKey(key);
    char text[kKeyTextChars + 1];
    writeKeyText(keys, key, text);
    TEST_ASSERT_EQUAL_STRING(vectors["ownerKeyText"], text);
    TEST_ASSERT_EQUAL(kKeyTextChars, std::strlen(text));
}

void test_cleared_keys_hold_nothing() {
    Keys keys = testKeys();
    keys.clear();
    const Keys none;
    TEST_ASSERT_TRUE(keys.empty());
    TEST_ASSERT_EQUAL_MEMORY(none.command, keys.command, kKeyBytes);
    TEST_ASSERT_EQUAL_MEMORY(none.status, keys.status, kKeyBytes);
}

// --- Signed commands --------------------------------------------------------

void test_every_vector_is_accepted_once() {
    const Keys keys = testKeys();
    std::size_t count = 0;
    for (JsonObjectConst vector :
         protocol["vectors"]["commands"].as<JsonArrayConst>()) {
        Challenges challenges;
        issueTestChallenge(challenges, kPhone, 0);
        const std::string message = vector["request"];
        TEST_ASSERT_TRUE(message.size() <= kMaxMessageBytes);
        TEST_ASSERT_TRUE_MESSAGE(
            checkMessage(challenges, keys, message) == CommandCheck::ACCEPTED,
            vector["name"]);
        TEST_ASSERT_TRUE_MESSAGE(
            checkMessage(challenges, keys, message) == CommandCheck::REPLAYED,
            vector["name"]);
        ++count;
    }
    TEST_ASSERT_TRUE(count >= 6);
}

void test_a_changed_message_is_refused() {
    const Keys keys = testKeys();
    const std::string message = vectorCommand("unlock");
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 0);
    for (std::size_t bit = 0; bit < message.size() * 8; ++bit) {
        std::string changed = message;
        changed[bit / 8] = static_cast<char>(changed[bit / 8] ^ (1 << bit % 8));
        const CommandCheck check =
            challenges.check(keys, commandFrom(changed, 14), 0);
        TEST_ASSERT_TRUE(check == CommandCheck::BAD_SIGNATURE ||
                         check == CommandCheck::UNSIGNED);
    }
    // None of those used up the id.
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::ACCEPTED);
}

void test_only_a_signature_at_the_very_end_counts() {
    const Keys keys = testKeys();
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 0);
    const std::string message = vectorCommand("unlock");
    const std::string plain =
        R"({"v":1,"id":14,"op":"session.apply","path":"owner.session"})";
    const auto check = [&](const std::string& text) {
        return challenges.check(keys, commandFrom(text, 14), 0);
    };
    TEST_ASSERT_TRUE(check("") == CommandCheck::UNSIGNED);
    TEST_ASSERT_TRUE(check(plain) == CommandCheck::UNSIGNED);
    TEST_ASSERT_TRUE(check(message + " ") == CommandCheck::UNSIGNED);
    TEST_ASSERT_TRUE(check(message + "\n") == CommandCheck::UNSIGNED);
    // A field after the signature.
    TEST_ASSERT_TRUE(check(message.substr(0, message.size() - 1) +
                           R"(,"lease":1})") == CommandCheck::UNSIGNED);
    // The tail alone signs nothing.
    TEST_ASSERT_TRUE(check(message.substr(message.size() -
                                          kSignatureTailBytes)) ==
                     CommandCheck::UNSIGNED);
    // A shorter or longer signature.
    TEST_ASSERT_TRUE(check(plain.substr(0, plain.size() - 1) +
                           R"(,"sig":"AAAA"})") == CommandCheck::UNSIGNED);
    TEST_ASSERT_TRUE(check(message.substr(0, message.size() - 2) + "A\"}") ==
                     CommandCheck::UNSIGNED);
    // Another command in front of a signed one.
    TEST_ASSERT_TRUE(check(plain + message) == CommandCheck::BAD_SIGNATURE);
    TEST_ASSERT_TRUE(challenges.check(keys, {kPhone, 14, true, nullptr, 0}, 0) ==
                     CommandCheck::UNSIGNED);
}

// A signature stands for one request. A message with two of them runs neither,
// also when the signature covers both.
void test_a_signature_over_two_requests_runs_neither() {
    const Keys keys = testKeys();
    const std::string challenge = protocol["vectors"]["challenge"];
    const std::string first =
        R"({"v":1,"id":60,"op":"session.apply","path":"owner.session","lease":7,)"
        R"("args":{"action":"unlock",)"
        R"("sessionId":"5f0f1c1e-0000-4000-8000-000000000001"}})";
    const std::string second =
        R"({"v":1,"id":51,"op":"control.acquire","path":"","args":{"ttlMs":30000})";
    for (const char* between : {".", "", " "}) {
        const std::string message =
            signedCommand(keys, first + between + second);
        TEST_ASSERT_TRUE(message.size() <= kMaxMessageBytes);

        JsonDocument document;
        const radble::RequestCheck request = radble::parseRequestEnvelope(
            document, reinterpret_cast<const std::uint8_t*>(message.data()),
            message.size(), nullptr, false, false, 1, 1);
        Challenges challenges;
        issueTestChallenge(challenges, kPhone, 0);
        const bool runs =
            request.ok &&
            challenges.check(keys,
                             commandFrom(message, request.id, kPhone,
                                         request.spelledOut),
                             0) == CommandCheck::ACCEPTED;
        TEST_ASSERT_FALSE_MESSAGE(runs, document["op"] | "");
    }
}

void test_the_client_writes_id_operation_and_path() {
    const Keys keys = testKeys();
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 0);
    const std::string message = vectorCommand("unlock");
    TEST_ASSERT_TRUE(
        challenges.check(keys, commandFrom(message, 14, kPhone, false), 0) ==
        CommandCheck::INCOMPLETE);
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::ACCEPTED);
}

void test_another_key_is_refused() {
    std::uint8_t other[kKeyBytes] = {1};
    Keys keys;
    TEST_ASSERT_TRUE(keys.derive(other));
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 0);
    const std::string message = vectorCommand("unlock");
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::BAD_SIGNATURE);
    // A box without a key accepts nothing, whatever the signature.
    TEST_ASSERT_TRUE(challenges.check(Keys{}, commandFrom(message, 14), 0) ==
                     CommandCheck::BAD_SIGNATURE);
}

void test_a_status_never_passes_as_a_command() {
    const Keys keys = testKeys();
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 0);
    const std::string head =
        R"({"v":1,"id":20,"op":"session.apply","path":"owner.session")";
    char signature[kSignatureChars + 1];
    TEST_ASSERT_TRUE(sign(keys.status, kStatusPrefix, keys.id,
                          protocol["vectors"]["challenge"], head.data(),
                          head.size(), signature));
    TEST_ASSERT_TRUE(
        challenges.check(
            keys,
            commandFrom(head + kSignatureOpening + signature + kSignatureClosing,
                        20),
            0) == CommandCheck::BAD_SIGNATURE);
}

void test_ids_only_rise_under_one_challenge() {
    const Keys keys = testKeys();
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 0);
    const auto check = [&](std::uint32_t id) {
        return challenges.check(keys, commandFrom(unlockCommand(keys, id), id),
                                0);
    };
    // The first id may be any, zero included.
    TEST_ASSERT_TRUE(check(0) == CommandCheck::ACCEPTED);
    TEST_ASSERT_TRUE(check(0) == CommandCheck::REPLAYED);
    TEST_ASSERT_TRUE(check(7) == CommandCheck::ACCEPTED);
    TEST_ASSERT_TRUE(check(6) == CommandCheck::REPLAYED);
    TEST_ASSERT_TRUE(check(7) == CommandCheck::REPLAYED);
    TEST_ASSERT_TRUE(check(4294967295u) == CommandCheck::ACCEPTED);
    TEST_ASSERT_TRUE(check(8) == CommandCheck::REPLAYED);
    // A new challenge starts again, also when its text were the same.
    issueTestChallenge(challenges, kPhone, 0);
    TEST_ASSERT_TRUE(check(1) == CommandCheck::ACCEPTED);
}

void test_a_challenge_belongs_to_its_connection_and_ends() {
    const Keys keys = testKeys();
    const std::string message = vectorCommand("unlock");
    Challenges challenges;
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::NO_CHALLENGE);

    // The clock of the box wraps after 49 days; an age never does.
    const std::uint32_t start = 0xFFFFFF00u;
    issueTestChallenge(challenges, kPhone, start);
    TEST_ASSERT_TRUE(
        challenges.check(keys, commandFrom(message, 14, kOther), start) ==
        CommandCheck::NO_CHALLENGE);
    TEST_ASSERT_TRUE(
        challenges.check(keys, commandFrom(unlockCommand(keys, 1), 1),
                         start + Challenges::kLifetimeMs - 1) ==
        CommandCheck::ACCEPTED);
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14),
                                      start + Challenges::kLifetimeMs) ==
                     CommandCheck::NO_CHALLENGE);

    // The next one replaces it: the old text signs nothing any more.
    issueTestChallenge(challenges, kPhone, 0);
    const std::uint8_t random[kNonceBytes] = {9};
    challenges.issue(kPhone, random, 0);
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::BAD_SIGNATURE);

    // So does the end of the connection, and of the owner.
    issueTestChallenge(challenges, kPhone, 0);
    challenges.drop(kOther);
    TEST_ASSERT_TRUE(
        challenges.check(keys, commandFrom(unlockCommand(keys, 1), 1), 0) ==
        CommandCheck::ACCEPTED);
    challenges.drop(kPhone);
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::NO_CHALLENGE);
    issueTestChallenge(challenges, kPhone, 0);
    challenges.clear();
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14), 0) ==
                     CommandCheck::NO_CHALLENGE);
}

void test_the_oldest_challenge_makes_room() {
    const Keys keys = testKeys();
    Challenges challenges;
    // One more connection than there is room for.
    for (std::uint16_t connection = 0; connection <= Challenges::kConnections;
         ++connection) {
        issueTestChallenge(challenges, connection, 1000 + connection);
    }
    const std::string message = vectorCommand("unlock");
    TEST_ASSERT_TRUE(challenges.check(keys, commandFrom(message, 14, 0), 2000) ==
                     CommandCheck::NO_CHALLENGE);
    for (std::uint16_t connection = 1; connection <= Challenges::kConnections;
         ++connection) {
        TEST_ASSERT_TRUE(
            challenges.check(keys, commandFrom(message, 14, connection), 2000) ==
            CommandCheck::ACCEPTED);
    }
}

// --- Signed status ----------------------------------------------------------

void test_every_status_vector_is_written_the_same() {
    const Keys keys = testKeys();
    std::size_t count = 0;
    for (JsonObjectConst vector :
         protocol["vectors"]["statuses"].as<JsonArrayConst>()) {
        const std::string expected = vector["result"];
        TEST_ASSERT_TRUE(isNonce(vector["nonce"]));
        char answer[kMaxMessageBytes];
        const std::size_t length = writeSignedStatus(
            keys, vector["nonce"], vector["status"], answer, sizeof(answer));
        TEST_ASSERT_EQUAL_STRING(expected.c_str(), answer);
        TEST_ASSERT_EQUAL(expected.size(), length);
        // Exactly enough room is enough; one byte less is not.
        TEST_ASSERT_EQUAL(expected.size(),
                          writeSignedStatus(keys, vector["nonce"],
                                            vector["status"], answer,
                                            expected.size() + 1));
        TEST_ASSERT_EQUAL(0, writeSignedStatus(keys, vector["nonce"],
                                               vector["status"], answer,
                                               expected.size()));
        ++count;
    }
    TEST_ASSERT_TRUE(count >= 3);
    char answer[kMaxMessageBytes];
    TEST_ASSERT_EQUAL(0, writeSignedStatus(Keys{}, "wMHCw8TFxsfIycrLzM3Ozw",
                                           "{}", answer, sizeof(answer)));
}

void test_only_sixteen_bytes_are_a_nonce() {
    TEST_ASSERT_TRUE(isNonce("wMHCw8TFxsfIycrLzM3Ozw"));
    TEST_ASSERT_FALSE(isNonce(nullptr));
    TEST_ASSERT_FALSE(isNonce(""));
    TEST_ASSERT_FALSE(isNonce("wMHCw8TFxsfIycrLzM3Oz"));    // 21 characters
    TEST_ASSERT_FALSE(isNonce("wMHCw8TFxsfIycrLzM3OzwA"));  // 23
    TEST_ASSERT_FALSE(isNonce("wMHCw8TFxsfIycrLzM3Oz\""));
    TEST_ASSERT_FALSE(isNonce("wMHCw8TFxsfIycrLzM3Ozx"));   // stray bits
}

// --- Becoming the owner -----------------------------------------------------

// Puts the question on the screen, and returns the first moment it takes a
// yes.
std::uint32_t show(Claim& claim, std::uint32_t nowMs) {
    claim.show(claim.revision(), nowMs);
    return nowMs + Claim::kReadMs;
}

void test_the_way_to_a_confirmed_key() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Claim claim;
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);
    std::uint32_t revision = claim.revision();
    const auto changed = [&claim, &revision] {
        const bool isNew = claim.revision() != revision;
        revision = claim.revision();
        return isNew;
    };

    TEST_ASSERT_TRUE(claim.ask(kPhone, "Test app", 1000));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::WAITING);
    TEST_ASSERT_EQUAL_STRING("Test app", claim.name());
    TEST_ASSERT_TRUE(changed());
    char text[kKeyTextChars + 1] = "";
    TEST_ASSERT_FALSE(claim.takeKeyText(kPhone, text));
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));

    TEST_ASSERT_TRUE(claim.allow(key, show(claim, 1000)));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::READY);
    TEST_ASSERT_TRUE(changed());
    // Nobody can confirm a key that was not handed over yet.
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));
    TEST_ASSERT_FALSE(claim.takeKeyText(kOther, text));
    TEST_ASSERT_TRUE(claim.takeKeyText(kPhone, text));
    TEST_ASSERT_EQUAL_STRING(protocol["vectors"]["ownerKeyText"], text);
    TEST_ASSERT_FALSE(claim.takeKeyText(kPhone, text));

    TEST_ASSERT_NULL(claim.awaitingConfirm(kOther));
    const Keys* keys = claim.awaitingConfirm(kPhone);
    TEST_ASSERT_NOT_NULL(keys);
    Challenges challenges;
    issueTestChallenge(challenges, kPhone, 3000);
    TEST_ASSERT_TRUE(checkMessage(challenges, *keys, vectorCommand("confirm"),
                                  3000) == CommandCheck::ACCEPTED);
    TEST_ASSERT_FALSE(claim.confirm(kOther));
    TEST_ASSERT_TRUE(claim.confirm(kPhone));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::STORING);
    TEST_ASSERT_EQUAL_MEMORY(key, claim.key(), kKeyBytes);

    claim.clear();
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);
    TEST_ASSERT_TRUE(changed());
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));
    const std::uint8_t nothing[kKeyBytes] = {};
    TEST_ASSERT_EQUAL_MEMORY(nothing, claim.key(), kKeyBytes);
}

void test_one_question_at_a_time() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Claim claim;
    TEST_ASSERT_TRUE(claim.ask(kPhone, "First", 0));
    TEST_ASSERT_FALSE(claim.ask(kOther, "Second", 1));
    TEST_ASSERT_EQUAL_STRING("First", claim.name());
    TEST_ASSERT_TRUE(claim.allow(key, show(claim, 2)));
    TEST_ASSERT_FALSE(claim.ask(kOther, "Second", 3));

    // The phone that asked lost the answer and starts again: the key it was
    // given is worth nothing any more.
    char text[kKeyTextChars + 1];
    TEST_ASSERT_TRUE(claim.takeKeyText(kPhone, text));
    TEST_ASSERT_TRUE(claim.ask(kPhone, "First", 4));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::WAITING);
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));
    const std::uint32_t readMs = show(claim, 5);
    TEST_ASSERT_TRUE(claim.refuse(readMs));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::REFUSED);
    TEST_ASSERT_FALSE(claim.allow(key, readMs));
    TEST_ASSERT_FALSE(claim.refuse(readMs));

    // Once the pause after the no is over, anyone may ask.
    TEST_ASSERT_TRUE(claim.ask(kOther, "Second", readMs + Claim::kPauseMs));
    TEST_ASSERT_EQUAL_STRING("Second", claim.name());
}

// Someone who says no is left alone for a while, whatever the app does.
void test_after_a_no_the_box_does_not_ask_for_a_minute() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    // Across the rollover of the clock too.
    for (const std::uint32_t start : {std::uint32_t(0), 0xFFFFFF00u}) {
        // A yes that is taken back is a no as well.
        for (const bool saidYes : {false, true}) {
            Claim claim;
            TEST_ASSERT_FALSE(claim.pausing(start));
            TEST_ASSERT_TRUE(claim.ask(kPhone, "App", start));
            const std::uint32_t readMs = show(claim, start);
            if (saidYes) TEST_ASSERT_TRUE(claim.allow(key, readMs));
            TEST_ASSERT_FALSE(claim.pausing(readMs));
            TEST_ASSERT_TRUE(claim.refuse(readMs));

            const std::uint32_t last = readMs + Claim::kPauseMs - 1;
            for (const std::uint32_t nowMs : {readMs, last}) {
                TEST_ASSERT_TRUE(claim.pausing(nowMs));
                TEST_ASSERT_FALSE(claim.ask(kPhone, "App", nowMs));
                TEST_ASSERT_FALSE(claim.ask(kOther, "Other", nowMs));
                TEST_ASSERT_TRUE(claim.state() == Claim::State::REFUSED);
            }
            // The phone leaves and comes back under a new number.
            claim.drop(kPhone);
            claim.clear();
            claim.ownerChanged();
            claim.expire(last);
            TEST_ASSERT_TRUE(claim.pausing(last));
            TEST_ASSERT_FALSE(claim.ask(kOther, "App", last));

            TEST_ASSERT_FALSE(claim.pausing(last + 1));
            TEST_ASSERT_TRUE(claim.ask(kOther, "App", last + 1));
            TEST_ASSERT_TRUE(claim.state() == Claim::State::WAITING);
            // A new question starts afresh: nobody has said no to it.
            TEST_ASSERT_FALSE(claim.pausing(last + 1));
        }
    }
}

// Nobody saw the question, or the phone left: that is no answer.
void test_only_a_no_makes_the_next_question_wait() {
    Claim claim;
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", 0));
    claim.expire(Claim::kAnswerMs);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::EXPIRED);
    TEST_ASSERT_FALSE(claim.refuse(Claim::kAnswerMs));
    TEST_ASSERT_TRUE(claim.ask(kOther, "Other", Claim::kAnswerMs));
    claim.drop(kOther);
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", Claim::kAnswerMs));
}

// The question can come up under a finger that is already on its way down.
void test_a_question_is_read_before_it_is_answered() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Claim claim;
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", 0));
    // Not on the screen yet, however long it takes to get there.
    TEST_ASSERT_FALSE(claim.allow(key, 10 * Claim::kReadMs));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::WAITING);

    const std::uint32_t shownMs = 10 * Claim::kReadMs;
    claim.show(claim.revision(), shownMs);
    TEST_ASSERT_FALSE(claim.allow(key, shownMs + Claim::kReadMs - 1));
    // Drawn once more, it is read once more.
    claim.show(claim.revision(), shownMs + 500);
    TEST_ASSERT_FALSE(claim.allow(key, shownMs + Claim::kReadMs));
    TEST_ASSERT_TRUE(claim.allow(key, shownMs + 500 + Claim::kReadMs));

    // What is on the screen is an older question: it does not count for the
    // new one.
    const std::uint32_t oldRevision = claim.revision();
    TEST_ASSERT_TRUE(claim.ask(kPhone, "Other name", 0));
    claim.show(oldRevision, 0);
    TEST_ASSERT_FALSE(claim.allow(key, Claim::kReadMs));

    // A no never has to wait.
    claim.show(claim.revision(), Claim::kReadMs);
    TEST_ASSERT_TRUE(claim.refuse(Claim::kReadMs));
}

// Back on the page that waits for the app: the key it was given is worth
// nothing, also if its confirm is already on the way.
void test_a_yes_can_be_taken_back_until_the_app_confirms() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Claim claim;
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", 0));
    TEST_ASSERT_TRUE(claim.allow(key, show(claim, 0)));
    char text[kKeyTextChars + 1];
    TEST_ASSERT_TRUE(claim.takeKeyText(kPhone, text));
    TEST_ASSERT_NOT_NULL(claim.awaitingConfirm(kPhone));
    TEST_ASSERT_TRUE(claim.refuse(2000));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::REFUSED);
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));
    TEST_ASSERT_FALSE(claim.confirm(kPhone));
    const std::uint8_t nothing[kKeyBytes] = {};
    TEST_ASSERT_EQUAL_MEMORY(nothing, claim.key(), kKeyBytes);
}

// While the key is written to flash, nothing that happens beside it changes
// what the app is told afterwards.
void test_nothing_comes_between_the_confirm_and_the_flash() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Claim claim;
    TEST_ASSERT_FALSE(claim.confirm(kPhone));
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", 0));
    TEST_ASSERT_FALSE(claim.confirm(kPhone));
    TEST_ASSERT_TRUE(claim.allow(key, show(claim, 0)));
    // Not before the app was given the key.
    TEST_ASSERT_FALSE(claim.confirm(kPhone));
    char text[kKeyTextChars + 1];
    TEST_ASSERT_TRUE(claim.takeKeyText(kPhone, text));
    TEST_ASSERT_TRUE(claim.confirm(kPhone));
    TEST_ASSERT_FALSE(claim.confirm(kPhone));

    TEST_ASSERT_FALSE(claim.refuse(2000));
    claim.drop(kPhone);
    claim.expire(10 * Claim::kConfirmMs);
    TEST_ASSERT_FALSE(claim.ask(kPhone, "App", 2000));
    TEST_ASSERT_FALSE(claim.ask(kOther, "Other", 2000));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::STORING);
    TEST_ASSERT_EQUAL_STRING("ready", stateName(claim.state()));
    TEST_ASSERT_EQUAL_MEMORY(key, claim.key(), kKeyBytes);

    // Stored or not, the claim is over, and another may follow.
    claim.clear();
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);
    TEST_ASSERT_TRUE(claim.ask(kOther, "Other", 2000));
}

void test_a_page_hears_of_a_new_owner() {
    Claim claim;
    const std::uint32_t revision = claim.revision();
    claim.ownerChanged();
    TEST_ASSERT_TRUE(claim.revision() != revision);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);
}

void test_a_question_and_a_key_do_not_wait_forever() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    const std::uint32_t start = 0xFFFFFFF0u;
    Claim claim;
    claim.expire(start);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);

    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", start));
    claim.expire(start + Claim::kAnswerMs - 1);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::WAITING);
    claim.expire(start + Claim::kAnswerMs);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::EXPIRED);

    // A press just after the time was up does not count, also when nobody
    // looked at the clock in between.
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", start));
    show(claim, start);
    TEST_ASSERT_FALSE(claim.allow(key, start + Claim::kAnswerMs));
    TEST_ASSERT_TRUE(claim.state() == Claim::State::EXPIRED);
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", start));
    TEST_ASSERT_FALSE(claim.refuse(start + Claim::kAnswerMs));

    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", start));
    const std::uint32_t allowedMs = show(claim, start);
    TEST_ASSERT_TRUE(claim.allow(key, allowedMs));
    char text[kKeyTextChars + 1];
    TEST_ASSERT_TRUE(claim.takeKeyText(kPhone, text));
    claim.expire(allowedMs + Claim::kConfirmMs - 1);
    TEST_ASSERT_NOT_NULL(claim.awaitingConfirm(kPhone));
    claim.expire(allowedMs + Claim::kConfirmMs);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::EXPIRED);
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));
}

void test_the_question_leaves_with_the_phone() {
    std::uint8_t key[kKeyBytes];
    testKey(key);
    Claim claim;
    claim.drop(0);  // nothing asked: nothing changes
    TEST_ASSERT_EQUAL(0, claim.revision());
    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", 0));
    claim.drop(kOther);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::WAITING);
    const std::uint32_t readMs = show(claim, 0);
    claim.drop(kPhone);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);
    TEST_ASSERT_FALSE(claim.allow(key, readMs));

    TEST_ASSERT_TRUE(claim.ask(kPhone, "App", 0));
    TEST_ASSERT_TRUE(claim.allow(key, show(claim, 0)));
    char text[kKeyTextChars + 1];
    TEST_ASSERT_TRUE(claim.takeKeyText(kPhone, text));
    claim.drop(kPhone);
    TEST_ASSERT_TRUE(claim.state() == Claim::State::NONE);
    TEST_ASSERT_NULL(claim.awaitingConfirm(kPhone));
}

void test_a_long_name_is_cut_at_its_limit() {
    Claim claim;
    const std::string name(Claim::kNameBytes + 5, 'x');
    TEST_ASSERT_TRUE(claim.ask(kPhone, name.c_str(), 0));
    TEST_ASSERT_EQUAL(Claim::kNameBytes, std::strlen(claim.name()));
}

void setUp() {}
void tearDown() {}

int main() {
    std::ifstream file(kProtocolPath);
    std::stringstream text;
    text << file.rdbuf();
    const bool loaded = file && !deserializeJson(protocol, text.str());

    UNITY_BEGIN();
    if (!loaded) {
        std::fprintf(stderr, "%s is missing or damaged\n", kProtocolPath);
        return 1;
    }
    RUN_TEST(test_limits_and_labels_match_the_protocol);
    RUN_TEST(test_every_answer_is_in_the_protocol);
    RUN_TEST(test_keys_match_the_vectors);
    RUN_TEST(test_cleared_keys_hold_nothing);
    RUN_TEST(test_every_vector_is_accepted_once);
    RUN_TEST(test_a_changed_message_is_refused);
    RUN_TEST(test_only_a_signature_at_the_very_end_counts);
    RUN_TEST(test_a_signature_over_two_requests_runs_neither);
    RUN_TEST(test_the_client_writes_id_operation_and_path);
    RUN_TEST(test_another_key_is_refused);
    RUN_TEST(test_a_status_never_passes_as_a_command);
    RUN_TEST(test_ids_only_rise_under_one_challenge);
    RUN_TEST(test_a_challenge_belongs_to_its_connection_and_ends);
    RUN_TEST(test_the_oldest_challenge_makes_room);
    RUN_TEST(test_every_status_vector_is_written_the_same);
    RUN_TEST(test_only_sixteen_bytes_are_a_nonce);
    RUN_TEST(test_the_way_to_a_confirmed_key);
    RUN_TEST(test_one_question_at_a_time);
    RUN_TEST(test_after_a_no_the_box_does_not_ask_for_a_minute);
    RUN_TEST(test_only_a_no_makes_the_next_question_wait);
    RUN_TEST(test_a_question_is_read_before_it_is_answered);
    RUN_TEST(test_a_yes_can_be_taken_back_until_the_app_confirms);
    RUN_TEST(test_nothing_comes_between_the_confirm_and_the_flash);
    RUN_TEST(test_a_page_hears_of_a_new_owner);
    RUN_TEST(test_a_question_and_a_key_do_not_wait_forever);
    RUN_TEST(test_the_question_leaves_with_the_phone);
    RUN_TEST(test_a_long_name_is_cut_at_its_limit);
    return UNITY_END();
}
