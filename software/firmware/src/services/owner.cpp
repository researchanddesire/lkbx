#include "services/owner.h"

#if LKBX_OWNER

#include <Arduino.h>
#include <RadBle.h>
#include <esp_log.h>
#include <esp_random.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "OwnerCommands.h"
#include "constants/LogTags.h"
#include "constants/PerferenceKeys.h"
#include "constants/strings.h"
#include "services/lastInteraction.h"
#include "services/ownerSession.h"
#include "services/rad_ble.h"
#include "services/settings.h"
#include "ui/offerText.h"
#include "utils/ownerPolicy.h"

namespace boxOwner {
namespace {

namespace owner = lockbox::owner;
using owner::Challenges;
using owner::Claim;
using radble::Result;

static_assert(owner::kMaxMessageBytes == radble::MAX_MESSAGE_BYTES,
              "a signature must cover the longest RAD BLE message");

// Never held while flash is read or written: the NimBLE host task and the
// pages take it too, and must not wait for that.
std::mutex ownerMutex;
owner::Keys ownerKeys;
Claim claim;
Challenges challenges;
// Whether there is an owner is whether its key is stored, not whether it
// could be read and used: a box that cannot use it refuses its owner, and
// never passes for a box without one.
std::atomic<bool> owned{false};

constexpr char kNoOwner[] = "This Lockbox has no owner";

// With ownerMutex held.
void adopt(const std::uint8_t (&key)[owner::kKeyBytes]) {
    if (!ownerKeys.derive(key)) {
        ownerKeys.clear();
        ESP_LOGE(BLE_TAG, "Could not derive the owner's keys");
    }
    owned = true;
}

// The key goes in last. It is what makes an owner, so losing power in between
// leaves a box without one.
bool store(const std::uint8_t (&key)[owner::kKeyBytes], const char* app) {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }
    preferences.begin(Keys::owner, false);
    // What an earlier owner may have left behind says nothing about this one.
    preferences.clear();
    std::uint8_t stored[owner::kKeyBytes] = {};
    const bool saved =
        preferences.putString(Keys::Owner::name, app) > 0 &&
        preferences.putBytes(Keys::Owner::key, key, sizeof(key)) ==
            sizeof(key) &&
        preferences.getBytes(Keys::Owner::key, stored, sizeof(stored)) ==
            sizeof(stored) &&
        std::memcmp(stored, key, sizeof(key)) == 0;
    if (!saved && preferences.isKey(Keys::Owner::key)) {
        preferences.remove(Keys::Owner::key);
    }
    preferences.end();
    xSemaphoreGive(preferencesMutex);
    owner::wipe(stored, sizeof(stored));
    return saved;
}

// The owner's sessions go with the owner. While one of them holds the box
// nothing is erased: nobody else could open it any more.
bool erase() {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return false;
    }
    bool erased = ownerSession::dropLocked();
    if (erased) {
        preferences.begin(Keys::owner, false);
        erased = !preferences.isKey(Keys::Owner::key) ||
                 preferences.remove(Keys::Owner::key);
        if (erased) preferences.clear();
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
    return erased;
}

Result refusal(ownerPolicy::Verdict verdict) {
    return Result::failure(ownerPolicy::code(verdict),
                           ownerPolicy::message(verdict));
}

// A field this firmware does not know is refused: the app must not believe
// the box did something about it.
Result unknownField() {
    return Result::failure("invalid_value", "This request takes no args");
}

// With ownerMutex held.
Result ownedAnswer(const char* before) {
    char answer[64];
    std::snprintf(answer, sizeof(answer),
                  R"({%s"state":"owned","kid":"%s"})", before, ownerKeys.id);
    return Result::success(answer);
}

}  // namespace

void load() {
    std::uint8_t key[owner::kKeyBytes];
    xSemaphoreTake(preferencesMutex, portMAX_DELAY);
    preferences.begin(Keys::owner, false);
    const bool stored = preferences.isKey(Keys::Owner::key);
    const bool read =
        stored && preferences.getBytes(Keys::Owner::key, key, sizeof(key)) ==
                      sizeof(key);
    preferences.end();
    // Without the key, damaged or gone, nobody can open the box from afar any
    // more, so the wearer of an owner's lock has to be able to.
    if (!read) ownerSession::allowEmergencyUnlockLocked();
    xSemaphoreGive(preferencesMutex);

    std::lock_guard<std::mutex> lock(ownerMutex);
    if (read) {
        adopt(key);
        owner::wipe(key, sizeof(key));
        ESP_LOGI(BLE_TAG, "This box has an owner (key %s)", ownerKeys.id);
    } else if (stored) {
        owned = true;
        ESP_LOGE(BLE_TAG, "The owner key could not be read");
    }
}

bool hasStoredKey() { return owned; }

String storedName() {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return "";
    }
    preferences.begin(Keys::owner, false);
    const String name = preferences.getStoredString(Keys::Owner::name);
    preferences.end();
    xSemaphoreGive(preferencesMutex);
    return name;
}

Result verifyRequest(const radble::RequestMessage& request, void*) {
    const owner::Command command{request.connection, request.id,
                                 request.spelledOut, request.data,
                                 request.length};
    std::lock_guard<std::mutex> lock(ownerMutex);
    const owner::Keys* keys = &ownerKeys;
    if (owned) {
        if (std::strcmp(request.path, owner::kClaimPath) == 0) {
            return Result::failure("owner_exists",
                                   "This Lockbox already has an owner");
        }
    } else {
        if (std::strcmp(request.path, owner::kConfirmPath) != 0) {
            return Result::success();
        }
        keys = claim.awaitingConfirm(request.connection);
        if (keys == nullptr) {
            return Result::failure("invalid_state",
                                   "No key waits to be confirmed");
        }
    }
    const owner::CommandCheck check =
        challenges.check(*keys, command, millis());
    if (check == owner::CommandCheck::ACCEPTED) return Result::success();
    return Result::failure(owner::errorCode(check),
                           owner::errorMessage(check));
}

Result readClaim() {
    const std::uint16_t connection = radBleServer.currentRequestConnection();
    std::lock_guard<std::mutex> lock(ownerMutex);
    if (owned) return ownedAnswer(R"("v":1,)");
    claim.expire(millis());

    char key[owner::kKeyTextChars + 1];
    char answer[128];
    if (!claim.takeKeyText(connection, key)) {
        std::snprintf(answer, sizeof(answer), R"({"v":1,"state":"%s"})",
                      owner::stateName(claim.state()));
        return Result::success(answer);
    }
    std::snprintf(answer, sizeof(answer), R"({"v":1,"state":"%s","key":"%s"})",
                  owner::stateName(claim.state()), key);
    Result result = Result::success(answer);
    result.confidential = true;
    owner::wipe(key, sizeof(key));
    owner::wipe(answer, sizeof(answer));
    return result;
}

Result readChallenge() {
    const std::uint16_t connection = radBleServer.currentRequestConnection();
    std::uint8_t random[owner::kNonceBytes];
    esp_fill_random(random, sizeof(random));

    std::lock_guard<std::mutex> lock(ownerMutex);
    const owner::Keys* keys =
        owned ? &ownerKeys : claim.awaitingConfirm(connection);
    if (keys == nullptr) return Result::failure("invalid_state", kNoOwner);
    char answer[128];
    std::snprintf(
        answer, sizeof(answer),
        R"({"v":1,"kid":"%s","challenge":"%s","ttlMs":%lu})", keys->id,
        challenges.issue(connection, random, millis()),
        static_cast<unsigned long>(Challenges::kLifetimeMs));
    return Result::success(answer);
}

Result signStatus(const char* nonce, const char* status) {
    char answer[owner::kMaxMessageBytes];
    std::lock_guard<std::mutex> lock(ownerMutex);
    if (!owned) return Result::failure("invalid_state", kNoOwner);
    if (owner::writeSignedStatus(ownerKeys, nonce, status, answer,
                                 sizeof(answer)) == 0) {
        return Result::failure("storage_failed",
                               "The owner's key could not be read");
    }
    return Result::success(answer);
}

Result ask(JsonObjectConst args, const bleUpdate::BoxState& box) {
    const JsonString asked = args["name"].as<JsonString>();
    std::string app;
    if (args.size() == 1 && !asked.isNull() &&
        asked.size() <= Claim::kNameBytes) {
        app = offerText::clean(std::string(asked.c_str(), asked.size()));
    }
    if (app.empty()) {
        return Result::failure("invalid_value",
                               "args.name is the app's name, 1 to 32 bytes");
    }

    const ownerPolicy::Verdict verdict = ownerPolicy::claimVerdict(box);
    {
        std::lock_guard<std::mutex> lock(ownerMutex);
        if (verdict != ownerPolicy::Verdict::allowed) return refusal(verdict);
        const std::uint32_t nowMs = millis();
        if (claim.pausing(nowMs)) {
            return Result::failure(
                "busy", "Someone has just said no; ask again in a minute");
        }
        if (!claim.ask(radBleServer.currentRequestConnection(), app.c_str(),
                       nowMs)) {
            return Result::failure("busy", "Another app is asking");
        }
    }
    // Someone has to see the question.
    setNotIdle(Str::Input::OWNER_QUESTION);
    char answer[64];
    std::snprintf(answer, sizeof(answer),
                  R"({"state":"%s","expiresInMs":%lu})",
                  owner::stateName(Claim::State::WAITING),
                  static_cast<unsigned long>(Claim::kAnswerMs));
    return Result::success(answer);
}

Result confirm(JsonObjectConst args, const bleUpdate::BoxState& box) {
    if (args.size() != 0) return unknownField();
    std::uint8_t key[owner::kKeyBytes];
    char app[Claim::kNameBytes + 1];
    {
        std::lock_guard<std::mutex> lock(ownerMutex);
        // The app did not hear the first answer and asks again, signed with
        // the key that is stored by now.
        if (owned) return ownedAnswer("");
        // A lock can have started since someone said yes.
        const ownerPolicy::Verdict verdict = ownerPolicy::releaseVerdict(box);
        if (verdict != ownerPolicy::Verdict::allowed) return refusal(verdict);
        // Back can have been pressed since the signature was checked.
        if (!claim.confirm(radBleServer.currentRequestConnection())) {
            return Result::failure("invalid_state",
                                   "No key waits to be confirmed");
        }
        std::memcpy(key, claim.key(), sizeof(key));
        std::memcpy(app, claim.name(), sizeof(app));
    }

    const bool stored = store(key, app);
    std::lock_guard<std::mutex> lock(ownerMutex);
    if (stored) adopt(key);
    owner::wipe(key, sizeof(key));
    // Either way the page has something new to say.
    claim.clear();
    if (!stored) {
        ESP_LOGE(BLE_TAG, "Could not store the owner key");
        return Result::failure("storage_failed",
                               "Could not store the key; ask again");
    }
    ESP_LOGI(BLE_TAG, "This box has a new owner (key %s)", ownerKeys.id);
    return ownedAnswer("");
}

Result release(JsonObjectConst args, const bleUpdate::BoxState& box) {
    if (args.size() != 0) return unknownField();
    if (!owned) return Result::failure("invalid_state", kNoOwner);
    const ownerPolicy::Verdict verdict = ownerPolicy::releaseVerdict(box);
    if (verdict != ownerPolicy::Verdict::allowed) return refusal(verdict);
    if (!remove()) {
        return Result::failure("storage_failed",
                               "Could not remove the owner; try again");
    }
    return Result::success(R"({"state":"open"})");
}

void forgetConnection(std::uint16_t connection) {
    std::lock_guard<std::mutex> lock(ownerMutex);
    claim.drop(connection);
    challenges.drop(connection);
}

Question question() {
    std::lock_guard<std::mutex> lock(ownerMutex);
    claim.expire(millis());
    Question now{claim.state(), claim.revision(), {}};
    std::memcpy(now.app, claim.name(), sizeof(now.app));
    return now;
}

void questionShown(std::uint32_t revision) {
    std::lock_guard<std::mutex> lock(ownerMutex);
    claim.show(revision, millis());
}

bool allow() {
    // True random numbers: the radio is on, or there would be no question.
    std::uint8_t key[owner::kKeyBytes];
    esp_fill_random(key, sizeof(key));
    std::lock_guard<std::mutex> lock(ownerMutex);
    const bool allowed = claim.allow(key, millis());
    owner::wipe(key, sizeof(key));
    return allowed;
}

void refuse() {
    std::lock_guard<std::mutex> lock(ownerMutex);
    claim.refuse(millis());
}

bool remove() {
    if (!erase()) {
        ESP_LOGE(BLE_TAG, "Could not remove the owner key");
        return false;
    }
    std::lock_guard<std::mutex> lock(ownerMutex);
    owned = false;
    ownerKeys.clear();
    challenges.clear();
    claim.clear();
    claim.ownerChanged();
    ESP_LOGI(BLE_TAG, "The owner was removed");
    return true;
}

}  // namespace boxOwner

#endif  // LKBX_OWNER
