#include "rad_ble.h"

#include <WiFi.h>
#include <esp_heap_caps.h>

#include "BleControlPolicy.h"
#include "FirmwareProvenance.h"
#include "FirmwareProvenanceResponse.h"
#include "OwnerCommands.h"
#include "OwnerKey.h"
#include "utils/advertisingKeeper.h"
#include "utils/bleSessionPolicy.h"
#include "utils/bleUpdatePolicy.h"
#include "utils/breakTiming.h"
#include "utils/clockCorrection.h"
#include "utils/dozePolicy.h"
#include "utils/freezeState.h"
#include "utils/ownerSessionRequest.h"

#include "constants/PerferenceKeys.h"
#include "constants/Pins.h"
#include "services/bluetoothOnly.h"
#include "services/buttons.h"
#include "services/doze.h"
#include "services/encoder.h"
#include "services/eventLog.h"
#include "services/ina.h"
#include "services/lastInteraction.h"
#include "services/machine.h"
#include "services/magnetics.h"
#include "services/mqtt.h"
#include "services/owner.h"
#include "services/ownerSession.h"
#include "services/serverOnline.h"
#include "services/settings.h"
#include "state/Events.h"
#include "state/Guard.h"
#include "state/LKBX.h"
#include "structs/Version.h"

#ifndef FIRMWARE_BUILD_SHA
#define FIRMWARE_BUILD_SHA "unknown"
#endif

// rad-ble prints the pairing code on serial with this, for bench automation.
#if defined(RADBLE_LOG_PASSKEY) && !defined(VERSIONDEV)
#error "RADBLE_LOG_PASSKEY is for development builds (VERSIONDEV) only"
#endif

namespace {

bool blePaused = false;

constexpr bool kControl = lockbox::security::kBleControlEnabled;
constexpr uint16_t WRITE_FLAGS = radble::RESOURCE_WRITABLE |
                                 radble::RESOURCE_LEASE_REQUIRED |
                                 radble::RESOURCE_SAFETY_CRITICAL;

// A writable resource is listed as read-only on builds that take no Bluetooth
// control (BleControlPolicy.h), and a resource that can only be written (a
// target or an event) is listed as unavailable, so the catalog matches what
// handleCommand accepts.
constexpr uint16_t writable(uint16_t flags) {
    return kControl ? flags : static_cast<uint16_t>(flags & ~WRITE_FLAGS);
}
constexpr uint16_t action(uint16_t flags) { return kControl ? flags : 0; }

constexpr uint16_t R = radble::RESOURCE_READABLE |
                       radble::RESOURCE_AVAILABLE;
constexpr uint16_t RS = R | radble::RESOURCE_STREAMABLE;
constexpr uint16_t RP = R | radble::RESOURCE_PERSISTENT;
constexpr uint16_t RW = writable(R | radble::RESOURCE_WRITABLE |
                                 radble::RESOURCE_LEASE_REQUIRED);
constexpr uint16_t RWT = writable(RS | radble::RESOURCE_WRITABLE |
                                  radble::RESOURCE_LEASE_REQUIRED);
constexpr uint16_t RWP = writable(RP | radble::RESOURCE_WRITABLE |
                                  radble::RESOURCE_LEASE_REQUIRED);
// device.name is written by the rad-ble library itself, not by handleCommand.
constexpr uint16_t LIBRARY_RWP = RP | radble::RESOURCE_WRITABLE |
                                 radble::RESOURCE_LEASE_REQUIRED;
// Targets and events.
constexpr uint16_t ACT = action(R | radble::RESOURCE_WRITABLE |
                                radble::RESOURCE_LEASE_REQUIRED);
constexpr uint16_t ACTS = action(ACT | radble::RESOURCE_SAFETY_CRITICAL);
#if LKBX_OWNER
// What concerns the owner of the box (services/owner.h) does not depend on
// kControl: the box decides about it by itself.
constexpr uint16_t OWNER_W = radble::RESOURCE_AVAILABLE |
                             radble::RESOURCE_WRITABLE |
                             radble::RESOURCE_LEASE_REQUIRED;
constexpr uint16_t OWNER_RW = R | OWNER_W;
#endif

const radble::Resource RESOURCES[] = {
    {"essential", "essential.live", "essential", "object", "", RS,
     "{\"characteristic\":\"2010\",\"changeDriven\":true,\"maxRateHz\":4}"},
    {"device_name", "device.name", "setting", "string", "", LIBRARY_RWP,
     "{\"maxBytes\":24,\"emptyResets\":true}"},
    {"firmware_provenance", "device.firmwareProvenance", "setting", "object",
     "", R, ""},
    {"enter", "button.enter", "button", "bool", "", RS,
     "{\"events\":[\"click\",\"double\",\"long\"]}"},
    {"back", "button.back", "button", "bool", "", RS,
     "{\"events\":[\"click\",\"double\",\"long\"]}"},
    {"power", "button.power", "button", "bool", "", RS, ""},
    {"encoder", "encoder.main", "encoder", "int", "ticks", RWT,
     "{\"min\":0,\"max\":100}"},
    {"hall1", "magnetic.hall1", "magnetic", "bool", "", RS, ""},
    {"hall2", "magnetic.hall2", "magnetic", "bool", "", RS, ""},
    {"tmr1", "magnetic.tmr1", "magnetic", "bool", "", RS, ""},
    {"tmr2", "magnetic.tmr2", "magnetic", "bool", "", RS, ""},
    {"tmr3", "magnetic.tmr3", "magnetic", "bool", "", RS, ""},
    {"paddle", "magnetic.paddleLocked", "magnetic", "bool", "", RS, ""},
    {"paddle_raw", "magnetic.paddleLockedRaw", "magnetic", "bool", "", RS,
     ""},
    {"backplate", "magnetic.backplateClosed", "magnetic", "bool", "", RS,
     ""},
    {"ina_available", "power.inaAvailable", "power", "bool", "", R, ""},
    {"usb", "power.usb", "power", "bool", "", RS, ""},
    {"voltage", "power.voltage", "power", "float", "V", RS, ""},
    {"battery_percent", "power.batteryPercent", "power", "int", "percent", RS,
     "{\"min\":0,\"max\":100}"},
    {"current", "power.current", "power", "float", "mA", RS, ""},
    {"power_mw", "power.power", "power", "float", "mW", RS, ""},
    {"charging", "power.charging", "power", "bool", "", RS, ""},
    {"state_lock", "lockbox.stateLocked", "motion", "bool", "", RS, ""},
    {"calibrated", "lockbox.calibrated", "motion", "bool", "", RS, ""},
    {"motor_calibrated", "lockbox.motorCalibrated", "setting", "bool", "",
     RP, ""},
    {"motor_inverted", "lockbox.motorInverted", "setting", "bool", "", RP,
     ""},
    {"button_calibrated", "lockbox.buttonCalibrated", "setting", "bool", "",
     RP, ""},
    {"button_inverted", "lockbox.buttonInverted", "setting", "bool", "", RP,
     ""},
    {"emergency_blocked", "lockbox.emergencyBlocked", "setting", "bool", "",
     RP, ""},
    {"emergency_end", "lockbox.emergencyEnd", "setting", "int", "ms", RP,
     ""},
    {"lock_end", "session.lockEnd", "setting", "int", "ms", RP, ""},
    {"break_active", "session.breakActive", "setting", "bool", "", RP, ""},
    {"session_id", "session.id", "setting", "string", "", RP, ""},
    {"lock_start", "session.lockStart", "setting", "int", "ms", RP, ""},
    {"break_enabled", "session.breakEnabled", "setting", "bool", "", RP,
     ""},
    {"break_max", "session.breakMax", "setting", "int", "ms", RP, ""},
    {"break_reg", "session.breakRegularity", "setting", "int", "ms", RP,
     ""},
    {"break_last", "session.breakLast", "setting", "int", "ms", RP, ""},
    {"time_display", "session.timeDisplay", "setting", "bool", "", RP, ""},
    {"elapsed_display", "session.displayElapsedTime", "setting", "bool", "",
     RP, ""},
    {"frozen", "session.frozen", "setting", "bool", "", RP, ""},
    {"frozen_at", "session.frozenAt", "setting", "int", "ms", RP, ""},
    {"freeze_reason", "session.freezeReason", "setting", "string", "", RP,
     ""},
    {"session_apply", "session.definition", "setting", "object", "", RWP,
     "{\"operation\":\"session.apply\"}"},
    {"alpha", "device.alphaChannel", "setting", "bool", "", RWP, ""},
    {"onboarded", "device.onboarded", "setting", "bool", "", RP, ""},
    {"paired", "device.paired", "setting", "bool", "", RP, ""},
    {"last_updated", "device.lastUpdated", "setting", "int", "ms", RP, ""},
    {"idle", "device.idleState", "setting", "int", "enum", R, ""},
    // Read-only: sensor.read with optional args {"after": seq, "limit": 1..8}
    // (lib/LockboxEventLog/README.md). Each row is the listed fields.
    {"events", "lockbox.events", "log", "object", "", RP,
     "{\"capacity\":32,\"args\":[\"after\",\"limit\"],"
     "\"row\":[\"seq\",\"time\",\"type\",\"source\",\"clockSynced\"]}"},
    {"clock", "connectivity.clock", "connectivity", "object", "", RS, ""},
    {"mqtt", "connectivity.mqtt", "connectivity", "bool", "", RS, ""},
    {"server", "connectivity.server", "connectivity", "bool", "", RS, ""},
    {"lock", "target.lock", "target", "event", "", ACTS, ""},
    {"unlock", "target.unlock", "target", "event", "", ACTS, ""},
    {"lock_timer", "target.lockTimer", "target", "event", "ms", ACTS,
     "{\"args\":[\"lockEnd\"],\"min\":1000}"},
    {"break", "target.break", "target", "event", "", ACTS, ""},
    {"break_end", "target.breakEnd", "target", "event", "", ACTS, ""},
    {"home", "target.home", "target", "event", "", ACT, ""},
    {"settings", "target.settings", "target", "event", "", ACT, ""},
    {"sleep", "target.sleep", "target", "event", "", ACT, ""},
    {"pairing", "target.pairing", "target", "event", "", ACT, ""},
    {"wifi_setup", "target.wifi", "target", "event", "", ACT, ""},
    {"offered_accept", "target.offeredAccept", "target", "event", "", ACTS,
     ""},
    {"offered_decline", "target.offeredDecline", "target", "event", "", ACT,
     ""},
    {"emergency_unlock", "target.emergencyUnlock", "target", "event", "",
     ACTS, ""},
    {"recalibrate", "target.recalibrate", "target", "event", "", ACTS, ""},
    {"restart", "target.restart", "target", "event", "", ACT, ""},
    {"clear_session", "target.clearSession", "target", "event", "", ACTS,
     ""},
    {"update", "target.update", "target", "event", "", ACT, ""},
    {"sync_session", "event.syncSession", "event", "event", "", ACT, ""},
    {"done", "event.done", "event", "event", "", ACT, ""},
    {"error", "event.error", "event", "event", "", ACT,
     "{\"args\":[\"error\"],\"min\":0,\"max\":16}"},
    {"wifi_connected", "event.wifiConnected", "event", "event", "", ACT,
     ""},
    {"hue", "display.hueShift", "setting", "int", "degrees", RWP,
     "{\"min\":0,\"max\":255}"},
    {"backlight", "indicator.backlight", "indicator", "int", "percent", RW,
     "{\"min\":0,\"max\":100}"},
    {"wifi", "connectivity.wifi", "connectivity", "object", "", RS, ""},
#if LKBX_OWNER
    // protocol/lkbx-owner-v1.json in RadBLE.
    {"owner_claim", lockbox::owner::kClaimPath, "setting", "object", "",
     OWNER_RW, "{\"protocol\":\"lkbx-owner-v1\",\"args\":[\"name\"]}"},
    {"owner_confirm", lockbox::owner::kConfirmPath, "setting", "object", "",
     OWNER_W, "{\"protocol\":\"lkbx-owner-v1\",\"signed\":true}"},
    {"owner_release", lockbox::owner::kReleasePath, "setting", "object", "",
     OWNER_W, "{\"protocol\":\"lkbx-owner-v1\",\"signed\":true}"},
    {"owner_challenge", lockbox::owner::kChallengePath, "setting", "object",
     "", R, "{\"protocol\":\"lkbx-owner-v1\"}"},
    {"owner_status", lockbox::owner::kStatusPath, "setting", "object", "", R,
     "{\"protocol\":\"lkbx-owner-v1\",\"args\":[\"nonce\"]}"},
    {"owner_session", lockbox::owner::kSessionPath, "setting", "object", "",
     OWNER_W,
     "{\"protocol\":\"lkbx-owner-v1\",\"operation\":\"session.apply\","
     "\"signed\":true}"},
#endif
};

void requestNetworkOtaTask(void*) {
    vTaskDelay(pdMS_TO_TICKS(500));
    if (lkbx != nullptr && lkbx->sm != nullptr)
        lkbx->sm->process_event(ForceUpdate{});
    vTaskDelete(nullptr);
}

String stateName();

bool selectMenuItem(MenuItemE item) {
    if (lkbx == nullptr || lkbx->sm == nullptr || lkbx->activeMenu == nullptr)
        return false;
    for (int index = 0; index < lkbx->menuSize; ++index) {
        if (lkbx->activeMenu[index].id != item) continue;
        rotaryEncoder.setEncoderValue(index);
        lkbx->sm->process_event(EncoderValue{.value = index});
        return lkbx->sm->process_event(ButtonPress{});
    }
    return false;
}

bool reachHome() {
    String state = stateName();
    if (state == "home.idle") return true;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!lkbx->sm->process_event(BackPress{})) return false;
        state = stateName();
        if (state == "home.idle") return true;
    }
    return false;
}

bool reachSettings() {
    const String state = stateName();
    if (state == "home.settings") return true;
    return reachHome() && selectMenuItem(MenuItemE::SETTINGS) &&
           stateName() == "home.settings";
}

bool reachSettingsItem(MenuItemE item) {
    return reachSettings() && selectMenuItem(item);
}

void requestRestartTask(void*) {
    vTaskDelay(pdMS_TO_TICKS(500));
    reachSettingsItem(MenuItemE::RESTART);
    vTaskDelete(nullptr);
}

String stateName() {
    String state = "starting";
    if (lkbx != nullptr && lkbx->sm != nullptr)
        lkbx->sm->visit_current_states(
            [&state](auto current) { state = current.c_str(); });
    return state;
}

struct PowerTelemetry {
    bool valid = false;
    uint32_t updatedAt = 0;
    float voltage = 0.0f;
    float currentMa = 0.0f;
    float powerMw = 0.0f;
    int percent = 0;
};

PowerTelemetry powerTelemetry;

void refreshPowerTelemetry() {
    const uint32_t now = millis();
    if (powerTelemetry.valid && now - powerTelemetry.updatedAt < 500U) return;
    powerTelemetry.voltage = inaReady ? ina.getBusVoltage_V() : 0.0f;
    powerTelemetry.currentMa = inaReady ? ina.getCurrent_mA() : 0.0f;
    powerTelemetry.powerMw = inaReady ? ina.getPower_mW() : 0.0f;
    powerTelemetry.percent = constrain(
        static_cast<int>((powerTelemetry.voltage - 3.0f) * 83.333f), 0, 100);
    powerTelemetry.updatedAt = now;
    powerTelemetry.valid = true;
}

// One page of the event log (services/eventLog). Read-only, like every
// sensor.read: it takes no lease and changes nothing.
radble::Result readEvents(JsonObjectConst args) {
    std::uint32_t after = 0;
    if (!args["after"].isNull()) {
        if (!args["after"].is<std::uint32_t>())
            return radble::Result::failure(
                "invalid_value", "after must be an event sequence number");
        after = args["after"].as<std::uint32_t>();
    }
    std::size_t limit = lockbox::events::kPageMaxEvents;
    if (!args["limit"].isNull()) {
        if (!args["limit"].is<int>() || args["limit"].as<int>() < 1 ||
            args["limit"].as<int>() >
                static_cast<int>(lockbox::events::kPageMaxEvents))
            return radble::Result::failure("invalid_value",
                                           "limit must be 1..8");
        limit = static_cast<std::size_t>(args["limit"].as<int>());
    }
    char page[lockbox::events::kPageBytes];
    if (!eventLog::readPage(after, limit, page, sizeof(page)))
        return radble::Result::failure("busy", "The event log is busy");
    return radble::Result::success(page);
}

radble::Result storedValue(const String& path) {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(250)) != pdTRUE)
        return radble::Result::failure("busy", "Settings storage is busy");
    JsonDocument document;
    document["path"] = path;
    if (path == "lockbox.motorCalibrated" ||
        path == "lockbox.motorInverted" ||
        path == "lockbox.buttonCalibrated" ||
        path == "lockbox.buttonInverted" ||
        path == "lockbox.emergencyBlocked" || path == "lockbox.emergencyEnd" ||
        path == "device.alphaChannel" || path == "device.onboarded" ||
        path == "device.paired" || path == "device.lastUpdated" ||
        path == "device.idleState") {
        preferences.begin(Keys::base);
        if (path == "lockbox.motorCalibrated")
            document["value"] =
                preferences.getBool(Keys::Base::isMotorCalibrated, false);
        else if (path == "lockbox.motorInverted")
            document["value"] =
                preferences.getBool(Keys::Base::isMotorInverted, false);
        else if (path == "lockbox.buttonCalibrated")
            document["value"] =
                preferences.getBool(Keys::Base::isButtonCalibrated, false);
        else if (path == "lockbox.buttonInverted")
            document["value"] =
                preferences.getBool(Keys::Base::isButtonInverted, false);
        else if (path == "lockbox.emergencyBlocked")
            document["value"] =
                preferences.getBool(Keys::Base::isEBlocked, false);
        else if (path == "lockbox.emergencyEnd")
            document["value"] =
                preferences.getULong64(Keys::Base::emergencyEnd, 0);
        else if (path == "device.alphaChannel")
            document["value"] = preferences.getBool(Keys::Base::isAlpha, false);
        else if (path == "device.onboarded")
            document["value"] =
                preferences.getBool(Keys::Base::hasBeenOnboarded, false);
        else if (path == "device.lastUpdated")
            document["value"] =
                preferences.getULong64(Keys::Base::lastUpdated, 0);
        else if (path == "device.idleState")
            document["value"] = static_cast<int>(idleState);
        else
            document["value"] = preferences.getBool(Keys::Base::isPaired, false);
        preferences.end();
    } else if (path.startsWith("session.")) {
        preferences.begin(Keys::session);
        // 0 while the session hides its timer (utils/bleSessionPolicy.h).
        if (path == "session.lockEnd")
            document["value"] = bleSession::visibleLockEnd(
                preferences.getULong64(Keys::Session::lockEnd, 0),
                preferences.getBool(Keys::Session::isTimeDisp, true));
        else if (path == "session.breakActive")
            document["value"] =
                preferences.getBool(Keys::Session::isActiveBreak, false);
        else if (path == "session.id")
            document["value"] = preferences.getString(Keys::Session::sessionId, "");
        else if (path == "session.lockStart")
            document["value"] = preferences.getULong64(Keys::Session::lockStart, 0);
        else if (path == "session.breakEnabled")
            document["value"] = preferences.getBool(Keys::Session::isBreak, false);
        else if (path == "session.breakMax")
            document["value"] = preferences.getULong64(Keys::Session::breakMax, 0);
        else if (path == "session.breakRegularity")
            document["value"] = preferences.getULong64(Keys::Session::breakReg, 0);
        else if (path == "session.breakLast")
            document["value"] = preferences.getULong64(Keys::Session::breakLast, 0);
        else if (path == "session.timeDisplay")
            document["value"] = preferences.getBool(Keys::Session::isTimeDisp, true);
        else if (path == "session.displayElapsedTime")
            document["value"] = preferences.getBool(
                Keys::Session::displayElapsedTime, false);
        else if (path == "session.frozen")
            document["value"] =
                preferences.getBool(Keys::Session::isFrozen, false);
        else if (path == "session.frozenAt")
            document["value"] =
                preferences.getULong64(Keys::Session::frozenAt, 0);
        else if (path == "session.freezeReason") {
            // The admin frame is size-limited: bound the reason on the wire even
            // though the persisted copy may be longer.
            char reason[kFreezeReasonWireBytes];
            boundedFreezeReason(
                preferences.getStoredString(Keys::Session::freezeReason)
                    .c_str(),
                reason, sizeof(reason), kFreezeReasonWireChars);
            document["value"] = reason;
        }
        else if (path == "session.definition") {
            document["sessionId"] =
                preferences.getString(Keys::Session::sessionId, "");
            document["lockState"] =
                preferences.getString(Keys::Session::lockState, "");
            document["lockStart"] =
                preferences.getULong64(Keys::Session::lockStart, 0);
            document["lockEnd"] = bleSession::visibleLockEnd(
                preferences.getULong64(Keys::Session::lockEnd, 0),
                preferences.getBool(Keys::Session::isTimeDisp, true));
            document["breakEnabled"] =
                preferences.getBool(Keys::Session::isBreak, false);
            document["breakKeyholderOnly"] =
                preferences.getBool(Keys::Session::breakKeyholderOnly, false);
            document["breakMax"] =
                preferences.getULong64(Keys::Session::breakMax, 0);
            document["breakRegularity"] =
                preferences.getULong64(Keys::Session::breakReg, 0);
            document["breakLast"] =
                preferences.getULong64(Keys::Session::breakLast, 0);
            document["emergencyUnlock"] =
                preferences.getBool(Keys::Session::isEUnlock, false);
            document["timeDisplay"] =
                preferences.getBool(Keys::Session::isTimeDisp, true);
            document["displayElapsedTime"] = preferences.getBool(
                Keys::Session::displayElapsedTime, false);
            // Chaster freeze state (observed by the validation harness)
            document["isFrozen"] =
                preferences.getBool(Keys::Session::isFrozen, false);
            document["frozenAt"] =
                preferences.getULong64(Keys::Session::frozenAt, 0);
            const String freezeReason =
                preferences.getStoredString(Keys::Session::freezeReason);
            char boundedReason[kFreezeReasonWireBytes];
            boundedFreezeReason(freezeReason.c_str(), boundedReason,
                                sizeof(boundedReason), kFreezeReasonWireChars);
            if (boundedReason[0] == '\0')
                document["freezeReason"] = nullptr;
            else
                document["freezeReason"] = boundedReason;
        } else {
            preferences.end();
            xSemaphoreGive(preferencesMutex);
            return radble::Result::failure("unknown_path", "Unknown session setting");
        }
        preferences.end();
    } else {
        xSemaphoreGive(preferencesMutex);
        return radble::Result::failure("unknown_path", "Unknown setting path");
    }
    xSemaphoreGive(preferencesMutex);
    String output;
    serializeJson(document, output);
    return radble::Result::success(output);
}

// The stored lock, the session and the paddle, for a Bluetooth firmware
// update on a development build (utils/bleUpdatePolicy.h), a Wi-Fi change
// over Bluetooth (utils/bleSessionPolicy.h) and a change of the box's owner
// (utils/ownerPolicy.h).
void readStoredLock(bleUpdate::BoxState& box) {
    if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
    String sessionId;
    String lockState;
    box.storedLocked = preferences.getLockedState();
    box.storageRead = preferences.getSessionIdentity(sessionId, lockState);
    // Also while the owner's offer waits for an answer.
    const bool ownersSession = ownerSession::holdsLocked();
    xSemaphoreGive(preferencesMutex);
    box.sessionHeld =
        ownersSession || bleUpdate::sessionKeepsBoxShut(lockState.c_str());
    box.paddleLocked = getStablePaddleLocked() || isPaddleLocked();
}

radble::Result refusedByOwnerRules(ownerSession::Verdict verdict) {
    return radble::Result::failure(ownerSession::code(verdict),
                                   ownerSession::message(verdict));
}

// owner.status: what the box holds and does, signed.
radble::Result readOwnerStatus(JsonObjectConst args) {
    using namespace lockbox;
    // The status and its signature, with everything rad-ble puts around it:
    // the longest id, and before and after the name of the page, of which
    // test_ble_control_wiring.py knows the longest.
    constexpr size_t kPageNameChars = 31;
    constexpr size_t kAnswerChars =
        sizeof(R"({"v":1,"id":4294967295,"stage":"completed","ok":true,)"
               R"("code":"ok","stateBefore":"","stateAfter":"","result":})") -
        1 + 2 * kPageNameChars +
        owner::signedStatusLength(ownerSession::kStatusTextChars);
    static_assert(kAnswerChars <= radble::MAX_MESSAGE_BYTES,
                  "a signed status must fit one RAD BLE message");

    const JsonString nonce = args["nonce"].as<JsonString>();
    if (args.size() != 1 || nonce.size() != owner::kNonceChars ||
        !owner::isNonce(nonce.c_str())) {
        return radble::Result::failure(
            "invalid_value", "args.nonce is 16 random bytes as base64url");
    }
    const ownerSession::Stored box = ownerSession::read();
    if (!box.read)
        return refusedByOwnerRules(ownerSession::Verdict::STORAGE_BUSY);
    char status[ownerSession::kStatusTextBytes];
    ownerSession::writeStatus(
        box, static_cast<uint64_t>(currentWallClockMs()),
        {getStablePaddleLocked(), isBackplateClosed()},
        eventLog::newestEvent(), status, sizeof(status));
    return boxOwner::signStatus(nonce.c_str(), status);
}

// Tells the state machine what the owner's command, which is stored by now,
// has changed. False when the page on the screen does not take it: the app
// tries again.
bool carryOutOwnerCommand(ownerSession::Action action) {
    using ownerSession::Action;
    switch (action) {
        case Action::OFFER:
            // A page that does not take it now gets it again
            // (LKBX::checkOfferedLock).
            lkbx->sm->process_event(LockOffered{});
            return true;
        case Action::SET_TIME:
            // Without lighting the screen: a session can hide its timer, and
            // then a change must not tell that its end is near.
            bumpFreezeDisplayVersion();
            lkbx->sm->process_event(FreezeChange{});
            return true;
        case Action::BREAK: return lkbx->sm->process_event(Break{});
        // The break page looks for it, and asks the wearer.
        case Action::BREAK_END: return true;
        case Action::UNLOCK: return lkbx->sm->process_event(Unlock{});
    }
    return false;
}

// owner.session. The rules decide and the change goes into flash first
// (services/ownerSession.h), so the box carries out nothing that a loss of
// power could undo.
radble::Result applyOwnerCommand(JsonObjectConst args) {
    using ownerSession::Action;
    using ownerSession::Verdict;
    ownerSession::Request request;
    const char* problem = ownerSession::parse(args, request);
    if (problem != nullptr)
        return radble::Result::failure("invalid_value", problem);

    Verdict verdict = ownerSession::apply(request, getStablePaddleLocked());
    if (ownerSession::changes(verdict) && request.action != Action::SET_TIME)
        setNotIdle(Str::Input::OWNER_COMMAND);
    if (verdict == Verdict::WITHDRAWN) {
        // Not Unlock, which would open a lock the wearer started while the
        // offer was on its way.
        lkbx->sm->process_event(Decline{});
    } else if (verdict == Verdict::GO &&
               !carryOutOwnerCommand(request.action)) {
        verdict = Verdict::OCCUPIED;
    }
    if (!ownerSession::succeeded(verdict)) {
        ESP_LOGW(BLE_TAG, "The owner's command was refused: %s",
                 ownerSession::message(verdict));
        return refusedByOwnerRules(verdict);
    }
    char answer[80];
    snprintf(answer, sizeof(answer), R"({"sessionId":"%s","changed":%s})",
             request.id, ownerSession::changes(verdict) ? "true" : "false");
    return radble::Result::success(answer);
}

// The owner paths (services/owner.h). On a box with an owner a write only
// gets here signed (requestVerifyHandler); on any other box someone has to
// say yes at the box itself.
radble::Result handleOwnerCommand(const String& operation, const String& path,
                                  JsonObjectConst args) {
    using namespace lockbox;
    if (lkbx == nullptr || lkbx->sm == nullptr)
        return radble::Result::failure("not_ready", "LKBX is still starting");
    // What the owner makes the box do came in over Bluetooth
    // (services/eventLog).
    eventLog::SourceScope bluetoothSource(eventLog::EventSource::bluetooth);
    const bool reads = security::bleOperationOnlyReads(
        std::string_view(operation.c_str(), operation.length()));
    if (reads && path == owner::kClaimPath) return boxOwner::readClaim();
    if (reads && path == owner::kChallengePath)
        return boxOwner::readChallenge();
    if (reads && path == owner::kStatusPath) return readOwnerStatus(args);
    if (operation == "session.apply" && path == owner::kSessionPath)
        return applyOwnerCommand(args);
    if (operation != "setting.write")
        return radble::Result::failure("unsupported",
                                       "Operation is not supported");

    const String state = stateName();
    bleUpdate::BoxState box;
    box.state = state.c_str();
    readStoredLock(box);
    if (path == owner::kClaimPath) return boxOwner::ask(args, box);
    if (path == owner::kConfirmPath) return boxOwner::confirm(args, box);
    if (path == owner::kReleasePath) return boxOwner::release(args, box);
    return radble::Result::failure("unknown_path", "Unknown owner path");
}

radble::Result handleCommand(JsonObjectConst request, void*) {
    const String operation = request["op"] | "";
    const String path = request["path"] | "";
    const JsonObjectConst args = request["args"].as<JsonObjectConst>();
    if (lockbox::security::kOwnerControlEnabled && path.startsWith("owner."))
        return handleOwnerCommand(operation, path, args);
    // Outside development builds nothing but a read reaches the box
    // (BleControlPolicy.h).
    if (!lockbox::security::bleOperationAllowed(
            std::string_view(operation.c_str(), operation.length())))
        return radble::Result::failure(
            "unsupported", "This firmware takes no Bluetooth control");
    if (lkbx == nullptr || lkbx->sm == nullptr)
        return radble::Result::failure("not_ready", "LKBX is still starting");
    // What a request makes the box do is recorded as Bluetooth's
    // (services/eventLog).
    eventLog::SourceScope bluetoothSource(eventLog::EventSource::bluetooth);

    if (operation == "ota.start" && String(args["transport"] | "") == "wifi") {
        if (WiFi.status() != WL_CONNECTED)
            return radble::Result::failure("network_failed", "Wi-Fi is disconnected");
        const String state = stateName();
        if (state.startsWith("locking") || state.startsWith("unlocking") ||
            state.startsWith("emergency.unlock") ||
            state.startsWith("update"))
            return radble::Result::failure(
                "invalid_state", "LKBX motor or updater is active");
        if (xTaskCreate(requestNetworkOtaTask, "rad-net-ota", 2048, nullptr, 1,
                        nullptr) != pdPASS)
            return radble::Result::failure("busy", "Could not schedule network OTA");
        return radble::Result::success(R"({"transport":"wifi","requested":true})");
    }

    if (operation == "sensor.read" || operation == "setting.read") {
        if (path == "device.firmwareProvenance") {
            const auto snapshot = firmware::provenance::runningSnapshot(
                FIRMWARE_TRACK, "lkbx", VERSION, FIRMWARE_BUILD_SHA);
            const auto response = firmware::provenance::response(snapshot, args);
            return response.ok
                ? radble::Result::success(response.json.c_str())
                : radble::Result::failure(response.code, response.message);
        }
        if (path == "lockbox.events") return readEvents(args);
        if (path.startsWith("lockbox.motor") ||
            path.startsWith("lockbox.button") ||
            path.startsWith("lockbox.emergency") ||
            path.startsWith("session.") || path.startsWith("device."))
            return storedValue(path);
        JsonDocument document;
        document["path"] = path;
        if (path == "lockbox.stateLocked")
            document["value"] = Motor::isStateLocked();
        else if (path == "lockbox.calibrated")
            document["value"] = lkbx->motor.isCalibrated;
        else if (path == "button.enter")
            document["value"] =
                digitalRead(Pins::Buttons::buttonEnter) == LOW;
        else if (path == "button.back")
            document["value"] =
                digitalRead(Pins::Buttons::buttonBack) == LOW;
        else if (path == "button.power")
            document["value"] =
                digitalRead(Pins::Buttons::buttonPowerDet) == LOW;
        else if (path == "encoder.main")
            document["value"] = rotaryEncoder.readEncoder();
        else if (path == "magnetic.hall1")
            document["value"] = digitalRead(Pins::Magnetics::hall1) == LOW;
        else if (path == "magnetic.hall2")
            document["value"] = digitalRead(Pins::Magnetics::hall2) == LOW;
        else if (path == "magnetic.tmr1")
            document["value"] = digitalRead(Pins::Magnetics::tmr1) == LOW;
        else if (path == "magnetic.tmr2")
            document["value"] = digitalRead(Pins::Magnetics::tmr2) == LOW;
        else if (path == "magnetic.tmr3")
            document["value"] = digitalRead(Pins::Magnetics::tmr3) == LOW;
        else if (path == "magnetic.paddleLocked")
            document["value"] = getStablePaddleLocked();
        else if (path == "magnetic.paddleLockedRaw")
            document["value"] = isPaddleLocked();
        else if (path == "magnetic.backplateClosed")
            document["value"] = isBackplateClosed();
        else if (path == "power.inaAvailable")
            document["value"] = inaReady;
        else if (path == "power.usb")
            document["value"] = digitalRead(Pins::Power::usbDetect) == HIGH;
        else if (path == "power.charging")
            document["value"] = digitalRead(Pins::Power::usbDetect) == HIGH;
        else if (path == "power.voltage" ||
                 path == "power.batteryPercent" ||
                 path == "power.current" || path == "power.power") {
            refreshPowerTelemetry();
            if (path == "power.voltage")
                document["value"] = powerTelemetry.voltage;
            else if (path == "power.batteryPercent")
                document["value"] = powerTelemetry.percent;
            else if (path == "power.current")
                document["value"] = powerTelemetry.currentMa;
            else
                document["value"] = powerTelemetry.powerMw;
        } else if (path == "connectivity.clock") {
            document["synced"] = isTimeSynced.load(std::memory_order_acquire);
            document["wallMs"] = currentWallClockMs();
            document["monotonicMs"] = currentMonotonicMs();
        } else if (path == "connectivity.mqtt")
            document["value"] = mqttConnected;
        else if (path == "connectivity.server")
            document["value"] = isServerOnline(WiFi.status() == WL_CONNECTED);
        else if (path == "connectivity.wifi") {
            const bool connected = WiFi.status() == WL_CONNECTED;
            document["connected"] = connected;
            if (connected) {
                document["rssi"] = WiFi.RSSI();
                document["ip"] = WiFi.localIP().toString();
            }
        }
        else if (path == "display.hueShift") {
            if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(250)) != pdTRUE)
                return radble::Result::failure("busy",
                                               "Settings storage is busy");
            preferences.begin(Keys::base);
            const int value = preferences.getInt(Keys::Base::hueShift, 0);
            preferences.end();
            xSemaphoreGive(preferencesMutex);
            document["value"] = value;
        } else
            return radble::Result::failure("unknown_path", "Unknown resource path");
        String output;
        serializeJson(document, output);
        return radble::Result::success(output);
    }

    if (operation == "input.emit" || operation == "event.emit") {
        const String event = args["event"] | "click";
        bool handled = false;
        if (path == "button.enter") {
            if (event == "long")
                handled = lkbx->sm->process_event(LongPress{});
            else if (event == "click" || event == "double")
                handled = lkbx->sm->process_event(ButtonPress{});
            else
                return radble::Result::failure("invalid_value",
                                               "Unknown button event");
        } else if (path == "button.back") {
            if (event == "long")
                handled = lkbx->sm->process_event(BackLongPress{});
            else if (event == "click" || event == "double")
                handled = lkbx->sm->process_event(BackPress{});
            else
                return radble::Result::failure("invalid_value",
                                               "Unknown button event");
        } else if (operation == "event.emit" && path == "event.syncSession")
            handled = lkbx->sm->process_event(SyncSession{});
        else if (operation == "event.emit" && path == "event.done")
            handled = lkbx->sm->process_event(Done{});
        else if (operation == "event.emit" && path == "event.wifiConnected")
            handled = lkbx->sm->process_event(WifiConnected{});
        else if (operation == "event.emit" && path == "event.error") {
            if (!args["error"].is<int>() || args["error"].as<int>() < 0 ||
                args["error"].as<int>() >
                    static_cast<int>(ErrorT::OTA_FAILED))
                return radble::Result::failure("invalid_value", "Error code is out of range");
            handled = lkbx->sm->process_event(
                Error{.error = static_cast<ErrorT>(args["error"].as<int>())});
        }
        else
            return radble::Result::failure("unknown_path", "Unknown input path");
        if (!handled)
            return radble::Result::failure(
                "guard_rejected", "The current state rejected this event");
        ESP_LOGD(NIMBLE_TAG, "Bluetooth input %s %s", path.c_str(), event.c_str());
        return radble::Result::success();
    }

    if (operation == "encoder.set" || operation == "encoder.delta") {
        if (path != "encoder.main")
            return radble::Result::failure("unknown_path", "Unknown encoder path");
        if ((operation == "encoder.delta" && !args["delta"].is<int>()) ||
            (operation == "encoder.set" && !args["value"].is<int>()))
            return radble::Result::failure("invalid_value",
                                           "An integer encoder value is required");
        const int value = operation == "encoder.delta"
                              ? rotaryEncoder.readEncoder() +
                                    (args["delta"] | 0)
                              : (args["value"] | 0);
        if (value < 0 || value > 100)
            return radble::Result::failure(
                "invalid_value", "Encoder value must be 0..100");
        rotaryEncoder.setEncoderValue(value);
        lkbx->sm->process_event(EncoderValue{.value = value});
        ESP_LOGD(NIMBLE_TAG, "Bluetooth encoder=%d", value);
        return radble::Result::success("{\"value\":" + String(value) + "}");
    }

    if (operation == "target.set") {
        bool handled = false;
        if (path == "target.lock")
            handled = lkbx->sm->process_event(Lock{});
        else if (path == "target.unlock")
            handled = lkbx->sm->process_event(Unlock{});
        else if (path == "target.lockTimer") {
            if (!args["lockEnd"].is<uint64_t>())
                return radble::Result::failure(
                    "invalid_value", "lockEnd must be a positive uint64");
            const uint64_t lockEnd = args["lockEnd"].as<uint64_t>();
            if (lockEnd == 0)
                return radble::Result::failure("invalid_value", "lockEnd is required");
            handled = lkbx->sm->process_event(LockTimer{.lockEnd = lockEnd});
        } else if (path == "target.break") {
            const String state = stateName();
            if (state == "locked" || state == "locked.timer")
                handled = lkbx->sm->process_event(ButtonPress{});
            else if (state == "lockMenu")
                handled = true;
            if (handled && stateName() == "lockMenu")
                handled = selectMenuItem(MenuItemE::BREAK);
            if (handled && stateName() == "locked.breaking")
                handled = lkbx->sm->process_event(ButtonPress{});
        } else if (path == "target.breakEnd") {
            handled = lkbx->sm->process_event(Done{});
        } else if (path == "target.home") {
            handled = reachHome();
        } else if (path == "target.settings") {
            handled = reachSettings();
        } else if (path == "target.sleep") {
            const String state = stateName();
            handled = state == "lockMenu"
                          ? selectMenuItem(MenuItemE::SLEEP)
                          : reachHome() && selectMenuItem(MenuItemE::SLEEP);
        } else if (path == "target.pairing") {
            handled = reachSettingsItem(MenuItemE::PAIRING);
        } else if (path == "target.wifi") {
            const String state = stateName();
            handled = state == "lockMenu"
                          ? selectMenuItem(MenuItemE::WIFI_SETTINGS)
                          : reachSettingsItem(MenuItemE::WIFI_SETTINGS);
        } else if (path == "target.offeredAccept") {
            handled = stateName() == "acceptLock" &&
                      lkbx->sm->process_event(ButtonPress{});
        } else if (path == "target.offeredDecline") {
            handled = stateName() == "acceptLock" &&
                      lkbx->sm->process_event(BackPress{});
        } else if (path == "target.emergencyUnlock") {
            const String state = stateName();
            if (state == "locked" || state == "locked.timer")
                handled = lkbx->sm->process_event(ButtonPress{});
            else if (state == "lockMenu")
                handled = true;
            if (handled && stateName() == "lockMenu")
                handled = selectMenuItem(MenuItemE::EMERGENCY);
        } else if (path == "target.recalibrate") {
            handled = lkbx->sm->process_event(Recalibrate{});
        } else if (path == "target.restart") {
            if (stateName() == "home.idle" || stateName() == "home.settings")
                handled = xTaskCreate(requestRestartTask, "rad-restart", 2048,
                                      nullptr, 1, nullptr) == pdPASS;
        } else if (path == "target.clearSession") {
            const String state = stateName();
            handled = state == "home.idle" ||
                      lkbx->sm->process_event(Unlock{});
            if (handled && clearState() == SyncResult::FAILED)
                return radble::Result::failure(
                    "storage_failed", "Could not clear the lock session");
        } else if (path == "target.update") {
            const String state = stateName();
            handled = (state == "home.idle" || state == "home.settings" ||
                       state == "pairing" || state == "update.none" ||
                       state == "update.checkFailed") &&
                      lkbx->sm->process_event(ForceUpdate{});
        } else return radble::Result::failure("unknown_path", "Unknown target path");
        if (!handled)
            return radble::Result::failure(
                "guard_rejected", "The current state rejected this target");
        ESP_LOGD(NIMBLE_TAG, "Bluetooth target %s", path.c_str());
        return radble::Result::success();
    }

    if (operation == "setting.write" && path == "display.hueShift") {
        if (!args["value"].is<int>())
            return radble::Result::failure("invalid_value",
                                           "An integer hue is required");
        const int value = args["value"].as<int>();
        if (value < 0 || value > 255)
            return radble::Result::failure("invalid_value",
                                           "Hue must be 0..255");
        if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(250)) != pdTRUE)
            return radble::Result::failure("busy", "Settings storage is busy");
        preferences.begin(Keys::base, false);
        const bool stored = preferences.putInt(Keys::Base::hueShift, value) > 0;
        preferences.end();
        xSemaphoreGive(preferencesMutex);
        if (!stored)
            return radble::Result::failure("storage_failed",
                                           "Could not store display hue");
        ESP_LOGD(NIMBLE_TAG, "Bluetooth hueShift=%d", value);
        return radble::Result::success("{\"value\":" + String(value) + "}");
    }

    if (operation == "setting.write" && path == "device.alphaChannel") {
        if (!args["value"].is<bool>())
            return radble::Result::failure("invalid_value",
                                           "A boolean update channel is required");
        const bool value = args["value"] | false;
        if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(250)) != pdTRUE)
            return radble::Result::failure("busy", "Settings storage is busy");
        preferences.begin(Keys::base, false);
        const bool stored =
            preferences.putBool(Keys::Base::isAlpha, value) > 0;
        preferences.end();
        xSemaphoreGive(preferencesMutex);
        if (!stored)
            return radble::Result::failure("storage_failed",
                                           "Could not store update channel");
        return radble::Result::success(value ? "{\"value\":true}"
                                                : "{\"value\":false}");
    }

    if (operation == "session.apply" && path == "session.definition") {
        const JsonObjectConst sessionArgs =
            args["session"].as<JsonObjectConst>();
        if (sessionArgs.isNull() ||
            !sessionArgs["lockState"].is<const char *>() ||
            !sessionArgs["sessionId"].is<const char *>())
            return radble::Result::failure(
                "invalid_value", "A complete lock session is required");
        const String currentState = stateName();
        if (currentState.startsWith("locking") ||
            currentState.startsWith("emergency") ||
            currentState.startsWith("calibrate") ||
            currentState.startsWith("update"))
            return radble::Result::failure(
                "invalid_state", "Wait for the current lockbox operation to finish");
        const String lockState = sessionArgs["lockState"].as<String>();
        const String sessionId = sessionArgs["sessionId"].as<String>();
        if (sessionId.length() > 80 ||
            (lockState != Str::Protocol::LOCKED &&
             lockState != Str::Protocol::BREAK &&
             lockState != Str::Protocol::UNLOCKED))
            return radble::Result::failure(
                "invalid_value", "Session identity or lock state is invalid");
        const uint64_t lockEnd = sessionArgs["lockEnd"] | 0ULL;
        const uint64_t lockStart = sessionArgs["lockStart"] | 0ULL;
        const uint64_t breakMax = sessionArgs["breakMax"] | 0ULL;
        const uint64_t breakReg = sessionArgs["breakRegularity"] | 0ULL;
        const uint64_t breakLast = sessionArgs["breakLast"] | 0ULL;
        const bool timed = lockState != Str::Protocol::UNLOCKED && lockEnd != 0;
        const bool canApplyUnlocked =
            currentState == "home.idle" || currentState == "home.settings" ||
            currentState == "locked.ready" || currentState == "locked.ready.addTime" ||
            currentState == "locked" || currentState == "locked.timer" ||
            currentState == "locked.frozen" ||
            currentState == "lockMenu" || currentState == "lockMenu.sleep" ||
            currentState == "lockMenu.vote" || currentState == "locked.break";
        const bool canApplyBreak =
            currentState == "locked" || currentState == "locked.timer" ||
            currentState == "locked.frozen" ||
            currentState == "lockMenu" || currentState == "lockMenu.sleep" ||
            currentState == "lockMenu.vote";
        const bool canApplyLock =
            currentState == "home.idle" || currentState == "home.settings" ||
            currentState == "locked.ready" || currentState == "locked.ready.addTime" ||
            currentState == "timer" || currentState == "locked" ||
            currentState == "locked.timer" || currentState == "locked.frozen" ||
            currentState == "lockMenu" ||
            currentState == "lockMenu.sleep" || currentState == "lockMenu.vote";
        if ((lockState == Str::Protocol::UNLOCKED && !canApplyUnlocked) ||
            (lockState == Str::Protocol::BREAK && !canApplyBreak) ||
            (lockState == Str::Protocol::LOCKED && !canApplyLock))
            return radble::Result::failure(
                "invalid_state", "The current page cannot apply this session");
        if (timed && isTimeSynced &&
            lockEnd <= static_cast<uint64_t>(currentWallClockMs()))
            return radble::Result::failure(
                "invalid_value", "Timed lock end must be in the future");

        SyncResult saved = SyncResult::FAILED;
        SyncOutcome outcome;
        if (lockState == Str::Protocol::UNLOCKED) {
            saved = clearState();
        } else {
            SyncMessage definition = {
                .isBreak = sessionArgs["breakEnabled"] | false,
                .lockEnd = lockEnd,
                .breakMax = breakMax,
                .breakReg = breakReg,
                .breakLast = breakLast,
                .duration = sessionArgs["duration"] | 0ULL,
                .isEUnlock = sessionArgs["emergencyUnlock"] | false,
                .lockStart = lockStart,
                .lockState = lockState,
                .sessionId = sessionId,
                .lockName = sessionArgs[Str::Json::LOCK_NAME] | "",
                .requestedBy = sessionArgs[Str::Json::REQUESTED_BY] | "",
                .isTestLock = sessionArgs["testLock"] | false,
                .isTimeDisp = sessionArgs["timeDisplay"] | true,
                .displayElapsedTime =
                    sessionArgs["displayElapsedTime"] | false,
                .breakKeyholderOnly =
                    sessionArgs["breakKeyholderOnly"] | false,
            };
            // The app may pass the session's voting link; without it the
            // stored link is kept.
            applyVoteUrlSync(sessionArgs, definition);
            saved = saveState(definition, &outcome);
            if (!timed && saved == SyncResult::LOCKED &&
                xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(250)) == pdTRUE) {
                preferences.begin(Keys::base, false);
                preferences.putBool(Keys::Base::isLockTimer, false);
                preferences.end();
                xSemaphoreGive(preferencesMutex);
            }
        }
        bool handled = false;
        if (saved == SyncResult::UNLOCKED)
            handled = currentState == "home.idle" ||
                      lkbx->sm->process_event(Unlock{});
        else if (saved == SyncResult::BREAK)
            handled = lkbx->sm->process_event(Break{});
        else if (saved != SyncResult::FAILED &&
                 (outcome.effect == SyncEffect::TIMER_META ||
                  outcome.effect == SyncEffect::NONE)) {
            if (outcome.freezeChanged) bumpFreezeDisplayVersion();
            // BLE may also change timed/permanent mode independently of the
            // session fields. Reconcile without re-entering the same screen.
            lkbx->sm->process_event(FreezeChange{});
            handled = true;
        }
        else if (saved == SyncResult::LOCKED && timed)
            handled = lkbx->sm->process_event(LockTimer{.lockEnd = lockEnd});
        else if (saved == SyncResult::LOCKED)
            handled = currentState == "locked" ||
                      lkbx->sm->process_event(Lock{});
        if (saved == SyncResult::FAILED)
            return radble::Result::failure("storage_failed", "Could not store the lock session");
        if (!handled)
            return radble::Result::failure(
                "guard_rejected", "The lockbox rejected the stored session");
        return radble::Result::success(
            "{\"lockState\":\"" + lockState + "\",\"lockEnd\":" +
            String(lockEnd) + ",\"eventAccepted\":true}");
    }

    if (operation == "indicator.set" && path == "indicator.backlight") {
        if (!args["value"].is<int>())
            return radble::Result::failure("invalid_value",
                                           "An integer brightness is required");
        const int value = args["value"].as<int>();
        if (value < 0 || value > 100)
            return radble::Result::failure("invalid_value",
                                           "Brightness must be 0..100");
        ledcWrite(0, map(value, 0, 100, 0, 255));
        ESP_LOGD(NIMBLE_TAG, "Bluetooth backlight=%d", value);
        return radble::Result::success("{\"value\":" + String(value) + "}");
    }

    return radble::Result::failure("unsupported", "Operation is not supported");
}

String snapshot(radble::Surface surface, void*) {
    JsonDocument document;
    switch (surface) {
        case radble::Surface::State:
            document["state"] = stateName();
            document["locked"] = Motor::isStateLocked();
            document["paddleLocked"] = getStablePaddleLocked();
            document["calibrated"] = lkbx != nullptr && lkbx->motor.isCalibrated;
            document["idleState"] = static_cast<int>(idleState);
            document["mqtt"] = mqttConnected;
            break;
        case radble::Surface::Essential: {
            refreshPowerTelemetry();
            const bool locked = Motor::isStateLocked();
            document["state"] = stateName();
            document["powered"] = true;
            document["batteryPercent"] = powerTelemetry.percent;
            document["charging"] =
                digitalRead(Pins::Power::usbDetect) == HIGH;
            document["locked"] = locked;
            document["paddleLocked"] = getStablePaddleLocked();

            SessionTiming timing;
            bool timingAvailable = false;
            // The dashboard's times count once the clock is verified. The
            // owner's session runs by the clock of the box.
            bool clockCounts = isTimeSynced;
            if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                timingAvailable = preferences.getSessionTiming(timing);
                clockCounts = clockCounts || ownerSession::holdsLocked();
                xSemaphoreGive(preferencesMutex);
            }
            const bool frozen = timing.frozen;
            const uint64_t frozenAt = timing.frozenAt;
            const String& freezeReason = timing.freezeReason;
            const bool breakActive = timing.breakActive;
            // No time left while the session hides its timer: the end reads
            // 0 and the remaining time below stays null.
            const uint64_t lockEnd =
                bleSession::visibleLockEnd(timing.lockEnd, timing.timeDisplayed);
            const uint64_t breakStart = timing.breakStart;
            const uint64_t breakMax = timing.breakMax;
            document["breakActive"] = breakActive;
            document["isFrozen"] = frozen;
            document["frozenAt"] = frozen ? frozenAt : 0;
            char boundedReason[kFreezeReasonWireBytes];
            boundedFreezeReason(freezeReason.c_str(), boundedReason,
                                sizeof(boundedReason), kFreezeReasonWireChars);
            if (boundedReason[0] == '\0')
                document["freezeReason"] = nullptr;
            else
                document["freezeReason"] = boundedReason;
            const int64_t wallMs = currentWallClockMs();
            if (timingAvailable && locked && clockCounts && wallMs > 0 &&
                lockEnd > 0) {
                if (frozen) {
                    // A frozen countdown is paused: report the time anchored at
                    // frozenAt instead of a live countdown. An anchor at or past
                    // the deadline is a valid expired anchor and reports 0; only
                    // an unknown anchor (null) leaves the remaining time unknown.
                    if (freezeAnchorKnown(frozenAt))
                        document["lockTimeRemainingMs"] =
                            frozenRemainingAtAnchor(frozenAt, lockEnd);
                    else
                        document["lockTimeRemainingMs"] = nullptr;
                } else {
                    const uint64_t now = static_cast<uint64_t>(wallMs);
                    document["lockTimeRemainingMs"] =
                        lockEnd > now ? lockEnd - now : 0;
                }
            } else {
                document["lockTimeRemainingMs"] = nullptr;
            }

            if (timingAvailable && breakActive && clockCounts && wallMs > 0 &&
                breakStart > 0) {
                const int64_t remaining = breakTimeRemaining(
                    breakStart, breakMax, static_cast<uint64_t>(wallMs));
                document["breakTimeRemainingMs"] = remaining > 0 ? remaining : 0;
            } else {
                document["breakTimeRemainingMs"] = nullptr;
            }
            break;
        }
        case radble::Surface::Button:
            document.add(JsonObject());
            document[0]["id"] = "enter";
            document[0]["pressed"] = digitalRead(Pins::Buttons::buttonEnter) == LOW;
            document.add(JsonObject());
            document[1]["id"] = "back";
            document[1]["pressed"] = digitalRead(Pins::Buttons::buttonBack) == LOW;
            document.add(JsonObject());
            document[2]["id"] = "power";
            document[2]["pressed"] = digitalRead(Pins::Buttons::buttonPowerDet) == LOW;
            break;
        case radble::Surface::Encoder:
            document["id"] = "encoder";
            document["value"] = rotaryEncoder.readEncoder();
            break;
        case radble::Surface::Magnetic:
            document["hall1"] = digitalRead(Pins::Magnetics::hall1) == LOW;
            document["hall2"] = digitalRead(Pins::Magnetics::hall2) == LOW;
            document["tmr1"] = digitalRead(Pins::Magnetics::tmr1) == LOW;
            document["tmr2"] = digitalRead(Pins::Magnetics::tmr2) == LOW;
            document["tmr3"] = digitalRead(Pins::Magnetics::tmr3) == LOW;
            document["paddleLockedRaw"] = isPaddleLocked();
            document["paddleLocked"] = getStablePaddleLocked();
            document["backplateClosed"] = isBackplateClosed();
            break;
        case radble::Surface::Power:
            document["usb"] = digitalRead(Pins::Power::usbDetect) == HIGH;
            document["charging"] = digitalRead(Pins::Power::usbDetect) == HIGH;
            document["available"] = inaReady;
            refreshPowerTelemetry();
            document["voltage"] = powerTelemetry.voltage;
            document["percent"] = powerTelemetry.percent;
            document["currentMa"] = powerTelemetry.currentMa;
            document["powerMw"] = powerTelemetry.powerMw;
            break;
        case radble::Surface::Motion:
            document["stateLocked"] = Motor::isStateLocked();
            document["paddleLocked"] = getStablePaddleLocked();
            document["calibrated"] = lkbx != nullptr && lkbx->motor.isCalibrated;
            if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                SessionTiming timing;
                if (preferences.getSessionTiming(timing)) {
                    document["lockStart"] = timing.lockStart;
                    document["lockEnd"] = bleSession::visibleLockEnd(
                        timing.lockEnd, timing.timeDisplayed);
                    document["breakActive"] = timing.breakActive;
                }
                xSemaphoreGive(preferencesMutex);
            }
            break;
        case radble::Surface::Connectivity: {
            const bool wifiConnected = WiFi.status() == WL_CONNECTED;
            document["wifi"] = wifiConnected;
            document["rssi"] = wifiConnected ? WiFi.RSSI() : 0;
            document["ip"] = WiFi.localIP().toString();
            document["mqtt"] = mqttConnected;
            document["server"] = isServerOnline(wifiConnected);
            document["clockSynced"] = isTimeSynced.load(std::memory_order_acquire);
            document["wallMs"] = currentWallClockMs();
            break;
        }
        case radble::Surface::Indicator:
            document["id"] = "backlight";
            document["available"] = true;
            break;
        default:
            return "{}";
    }
    String output;
    serializeJson(document, output);
    return output;
}

// rad-ble asks before a direct OTA write ("application", "filesystem") and
// before a Bluetooth restart ("restart"). Staging and production builds have
// no direct OTA channel; see utils/bleUpdatePolicy.h.
radble::Result prepareOta(bool starting, const char* component, void*) {
    if (!starting) return radble::Result::success();
    const String state = stateName();
    bleUpdate::BoxState box;
    box.state = state.c_str();
    box.usbPowered = digitalRead(Pins::Power::usbDetect) == HIGH;
    box.batteryKnown = inaReady;
    if (!box.usbPowered && inaReady) box.batteryVolts = ina.getBusVoltage_V();
    const bool restart = bleUpdate::isRestart(component);
    if (!restart && bleUpdate::kDirectOtaBuilt) readStoredLock(box);

    const bleUpdate::Verdict verdict = bleUpdate::verdict(component, box);
    if (verdict != bleUpdate::Verdict::allowed) {
        Serial.printf("[RAD BLE][LKBX] %s refused in %s: %s\n",
                      restart ? "restart" : "direct OTA", state.c_str(),
                      bleUpdate::code(verdict));
        return radble::Result::failure(bleUpdate::code(verdict),
                                       bleUpdate::message(verdict));
    }
    Serial.printf("[RAD BLE][LKBX] %s safety state confirmed\n",
                  restart ? "restart" : "direct OTA");
    return radble::Result::success();
}

// rad-ble asks before every operation that needs the control lease, its own
// Wi-Fi, device name, restart and OTA operations included. Only the Wi-Fi
// rule is decided here (utils/bleSessionPolicy.h): rad-ble runs
// wifi.configure, wifi.connect and wifi.forget itself, so handleCommand never
// sees them. The Lockbox's own operations are refused by handleCommand on
// staging and production (BleControlPolicy.h), restart and OTA by prepareOta.
radble::Result authorizeRequest(const radble::AccessRequest& request, void*) {
    bleSession::Verdict verdict = bleSession::Verdict::allowed;
    if (bluetoothOnly::on() && bleSession::needsWifi(request.operation)) {
        verdict = bleSession::Verdict::wifiOff;
    } else if (bleSession::changesWifiNetwork(request.operation)) {
        bleUpdate::BoxState box;
        readStoredLock(box);
        verdict = bleSession::wifiChangeVerdict(request.operation, box);
    }
    if (verdict == bleSession::Verdict::allowed)
        return radble::Result::success();
    ESP_LOGW(NIMBLE_TAG, "Bluetooth %s refused: %s", request.operation,
             bleSession::code(verdict));
    return radble::Result::failure(bleSession::code(verdict),
                                   bleSession::message(verdict));
}

// rad-ble may call this twice for one release (from the NimBLE host task and
// from its own task); setting the backlight again changes nothing.
void releaseDiagnosticOutputs(void*) { ledcWrite(0, 255); }

// The board this firmware was built for, as release provenance names it.
#if CONFIG_SPIRAM_MODE_QUAD
constexpr const char* kHardwareVariant = "r2";
#elif CONFIG_SPIRAM_MODE_OCT
constexpr const char* kHardwareVariant = "r8";
#else
constexpr const char* kHardwareVariant = nullptr;
#endif

// Pairing callbacks run on the NimBLE host task. They only record what the
// pairing pages show; the delay task draws it (LKBX::serviceBlePairing).
void showPairingCode(uint32_t code, void*) {
    blePairingUi.onCode(code);
    // Wake the screen so the code can be read.
    setNotIdle(Str::Input::BLE_PAIRING_CODE);
}

void pairingFinished(bool paired, void*) {
    blePairingUi.onFinished(paired);
    // The pairing's P-256 work ran on this task: what its stack has left is
    // the margin pairing leaves.
    ESP_LOGI(BLE_TAG,
             "Bluetooth pairing %s; host task stack left %u B, internal RAM "
             "free %u B, largest block %u B",
             paired ? "done" : "failed",
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

void pairingWindowChanged(bool open, void*) { blePairingUi.onWindow(open); }

}  // namespace

radble::Server radBleServer;
blePairing::Ui blePairingUi;

bool initRadBle(NimBLEServer* server) {
    radble::Config config = {
        .identity = {
            .deviceType = "LKBX",
            .deviceName = "LKBX",
            .serviceUuid = radble::LKBX_SERVICE_UUID,
            .firmwareVersion = currentVersionString,
            .build = FIRMWARE_BUILD_SHA,
            .partitionLayout = nullptr,
        },
        .capabilities = radble::CAP_BUTTON | radble::CAP_ENCODER |
                        radble::CAP_POWER | radble::CAP_MAGNETIC |
                        radble::CAP_MOTION | radble::CAP_CONNECTIVITY |
                        radble::CAP_INDICATOR | radble::CAP_SENSOR_STREAM,
        .channels = radble::CHANNEL_SENSOR_STREAM | radble::CHANNEL_BUTTON |
                    radble::CHANNEL_ENCODER | radble::CHANNEL_POWER |
                    radble::CHANNEL_MAGNETIC | radble::CHANNEL_MOTION |
                    radble::CHANNEL_CONNECTIVITY | radble::CHANNEL_INDICATOR |
                    radble::CHANNEL_BATTERY |
                    // Development builds only (utils/bleUpdatePolicy.h).
                    (bleUpdate::kDirectOtaBuilt
                         ? radble::CHANNEL_APPLICATION_OTA
                         : radble::CHANNEL_NONE),
        .resources = RESOURCES,
        .resourceCount = sizeof(RESOURCES) / sizeof(RESOURCES[0]),
        .callbacks = {
            .commandHandler = handleCommand,
            .snapshotHandler = snapshot,
            .otaDataHandler = nullptr,
            .otaSafetyHandler = prepareOta,
            .leaseReleaseHandler = releaseDiagnosticOutputs,
            .streamSafetyHandler = nullptr,
            .readSnapshotHandler = nullptr,
            .otaVerifyHandler = nullptr,
            .authorizeHandler = authorizeRequest,
            // Every request but a read, before rad-ble runs any part of it.
            .requestVerifyHandler =
                lockbox::security::kOwnerControlEnabled
                    ? boxOwner::verifyRequest
                    : nullptr,
        },
        .context = nullptr,
    };
    // Development builds only (the direct OTA channel above): install only
    // signed releases for this board. Either track's key is accepted so the
    // bench can install staging and production releases.
    config.otaVerification.hardwareVariant = kHardwareVariant;
    // Staging and production: a phone or computer pairs by typing the code
    // the box shows (Settings > Bluetooth Pairing, or the welcome page during
    // first setup) before it can use the service.
    config.security = kBleSecurity;
    config.pairing = {
        .showPasskey = showPairingCode,
        .pairingFinished = pairingFinished,
        .windowChanged = pairingWindowChanged,
    };
    // queueDepth stays at its default (16): the request queue is one 8 KB
    // block, which comes from PSRAM; a depth under 8 would bring it back into
    // internal RAM. The queue of refused requests holds 12-byte entries, under
    // 200 bytes of internal RAM.
    return radBleServer.begin(server, config);
}

bool stopBle() {
    if (!NimBLEDevice::isInitialized() || blePaused) return true;

    blePaused = true;
    bool stopped = true;

    NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
    if (advertising != nullptr && advertising->isAdvertising())
        stopped = advertising->stop();

    NimBLEServer* server = NimBLEDevice::getServer();
    if (server != nullptr) {
        for (const uint16_t connection : server->getPeerDevices())
            stopped = server->disconnect(connection) && stopped;
    }

    if (stopped)
        ESP_LOGI(NIMBLE_TAG, "BLE service paused");
    else
        ESP_LOGE(NIMBLE_TAG, "Could not completely pause BLE service");
    return stopped;
}

bool startBle() {
    if (!blePaused) return true;
    if (!NimBLEDevice::isInitialized()) {
        ESP_LOGE(NIMBLE_TAG, "Could not resume uninitialized BLE service");
        return false;
    }

    NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
    if (advertising == nullptr) {
        ESP_LOGE(NIMBLE_TAG, "Could not find BLE advertiser to resume");
        return false;
    }

    blePaused = false;
    if (!advertising->isAdvertising() && !advertising->start()) {
        blePaused = true;
        ESP_LOGE(NIMBLE_TAG, "Could not resume BLE advertising");
        return false;
    }

    ESP_LOGI(NIMBLE_TAG, "BLE service resumed");
    return true;
}

bool isBlePaused() { return blePaused; }

#if LKBX_BLUETOOTH_ONLY
// Every advertisement wakes the chip, so a box that dozes sends one a second.
// Awake it keeps NimBLE's own pace, about twenty a second. Returns whether the
// pace has changed: it counts from the next start.
static bool changeAdvertisingPace(NimBLEAdvertising* advertising) {
    static bool slow = false;
    if (doze::dozing() == slow) return false;
    slow = !slow;
    const uint16_t units = slow ? dozePolicy::kAdvertisingUnits : 0;
    advertising->setMinInterval(units);
    advertising->setMaxInterval(units);
    return true;
}
#endif

void serviceBleAdvertising() {
    static AdvertisingKeeper keeper;

    NimBLEServer* server = NimBLEDevice::getServer();
    NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
    if (server == nullptr || advertising == nullptr) return;

    const bool wanted = !blePaused && server->getConnectedCount() == 0;
#if LKBX_BLUETOOTH_ONLY
    if (changeAdvertisingPace(advertising) && wanted) {
        advertising->stop();
        advertising->start();
    }
#endif
    if (!keeper.due(wanted, advertising->isAdvertising(), millis())) return;

    const bool started = advertising->start();
    // An update pauses Bluetooth on a task of its own, perhaps just now.
    if (blePaused) advertising->stop();
    ESP_LOGW(NIMBLE_TAG, "Bluetooth was not advertising without a client; %s",
             started ? "started again" : "could not start it");
}
