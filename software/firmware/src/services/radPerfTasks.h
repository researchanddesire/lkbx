#pragma once

// The Lockbox's tasks for the Test Rig's task report (radPerf.h): the name
// each task is created with and the stack bytes asked for. Included by
// radHil.cpp only, so it is compiled into rig builds alone.
//
// A task that is not running when the report is made is left out of it, so
// page tasks and one-off tasks are listed too. FreeRTOS keeps the first 15
// characters of a name, and xTaskGetHandle asserts on a longer one: list the
// name as stored. The rig reads the console for crash words, so a name must
// never contain one (watchdog, panic, abort, Rebooting, ...).
//
// Not listed: the two idle tasks, which share the name "IDLE".

#include <stddef.h>
#include <stdint.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_task.h>
#include <sdkconfig.h>

#if __has_include(<nimconfig.h>)
// NimBLE-Arduino sets its host task's stack here, not in sdkconfig
// (CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE).
#include <nimconfig.h>
#endif

#include "radPerf.h"
#include "tasks/TaskParams.h"

namespace radPerfStack {

// 0: the size is not known when this file is compiled.
#ifdef CONFIG_ARDUINO_LOOP_STACK_SIZE
inline constexpr uint32_t loopTask = CONFIG_ARDUINO_LOOP_STACK_SIZE;
#else
inline constexpr uint32_t loopTask = 0;
#endif

#ifdef CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE
inline constexpr uint32_t nimbleHost = CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE;
#else
inline constexpr uint32_t nimbleHost = 0;
#endif

// mqtt_cfg.task_stack in LKBX::runMqttConnection (state/LKBX.wifi.cpp).
inline constexpr uint32_t mqttClient = 10 * 1024;

// startSerialIdentity (services/serialIdentity.cpp).
#ifdef VERSIONDEV
inline constexpr uint32_t serialIdentity = 6144;
#else
inline constexpr uint32_t serialIdentity = 3072;
#endif

// radHilStart (services/radHil.cpp).
inline constexpr uint32_t radHil = 6144;

// requestNetworkOtaTask and requestRestartTask (services/rad_ble.cpp).
inline constexpr uint32_t bleRequest = 2048;

// The Arduino core's Wi-Fi event task (WiFiGeneric.cpp, core 2.0.17).
inline constexpr uint32_t arduinoEvents = 4096;

}  // namespace radPerfStack

inline constexpr RadPerfTask radPerfTasks[] = {
    // Created in setup(), running for as long as the box is up.
    {Tasks::delayDispatch.name, Tasks::delayDispatch.stackSize},
    {Tasks::button.name, Tasks::button.stackSize},
    {Tasks::idle.name, Tasks::idle.stackSize},
    {Tasks::activityLog.name, Tasks::activityLog.stackSize},
    {Tasks::nimble.name, Tasks::nimble.stackSize},
    {Tasks::httpWorker.name, Tasks::httpWorker.stackSize},
    {Tasks::headerBar.name, Tasks::headerBar.stackSize},
    {Tasks::hourlyWeb.name, Tasks::hourlyWeb.stackSize},
    {"serialIdentity", radPerfStack::serialIdentity},
    {"radHil", radPerfStack::radHil},
    {"mqtt_task", radPerfStack::mqttClient},

    // Page tasks: each lives while its page is shown.
    {Tasks::drawMenu.name, Tasks::drawMenu.stackSize},
    {Tasks::unlockTimer.name, Tasks::unlockTimer.stackSize},
    {Tasks::breakTimer.name, Tasks::breakTimer.stackSize},
    {Tasks::timerConfig.name, Tasks::timerConfig.stackSize},
    {Tasks::drawLockAnim.name, Tasks::drawLockAnim.stackSize},
    {Tasks::loadingAnim.name, Tasks::loadingAnim.stackSize},
    {Tasks::loader.name, Tasks::loader.stackSize},
    {Tasks::drawHello.name, Tasks::drawHello.stackSize},
    {Tasks::preflightScreen.name, Tasks::preflightScreen.stackSize},
    {Tasks::wifi.name, Tasks::wifi.stackSize},

    // One-off work: boot steps, sign-in, the motor's current watch, updates.
    {Tasks::currentWatch.name, Tasks::currentWatch.stackSize},
    {Tasks::calibrate.name, Tasks::calibrate.stackSize},
    {Tasks::checkWifi.name, Tasks::checkWifi.stackSize},
    {Tasks::wifiConnect.name, Tasks::wifiConnect.stackSize},
    {Tasks::checkUpdates.name, Tasks::checkUpdates.stackSize},
    {Tasks::syncClock.name, Tasks::syncClock.stackSize},
    {Tasks::mqttConnect.name, Tasks::mqttConnect.stackSize},
    {Tasks::mqttHello.name, Tasks::mqttHello.stackSize},
    {Tasks::pairingCheck.name, Tasks::pairingCheck.stackSize},
    {Tasks::pairingPoll.name, Tasks::pairingPoll.stackSize},
    {Tasks::syncLockState.name, Tasks::syncLockState.stackSize},
    {Tasks::update.name, Tasks::update.stackSize},
    {Tasks::taskMonitor.name, Tasks::taskMonitor.stackSize},  // MEMORY_LOGGING
    {"rad-net-ota", radPerfStack::bleRequest},
    {"rad-restart", radPerfStack::bleRequest},

    // The SDK's and the Arduino core's own tasks.
    {"loopTask", radPerfStack::loopTask},  // ends when setup() returns
    {"arduino_events", radPerfStack::arduinoEvents},
    {"nimble_host", radPerfStack::nimbleHost},
    {"btController", ESP_TASK_BT_CONTROLLER_STACK},
    {"wifi", 0},  // set inside the Wi-Fi library
    {"sys_evt", ESP_TASKD_EVENT_STACK},
    {"tiT", ESP_TASK_TCPIP_STACK},
    {"esp_timer", ESP_TASK_TIMER_STACK},
    {"Tmr Svc", configTIMER_TASK_STACK_DEPTH},
    {"ipc0", CONFIG_ESP_IPC_TASK_STACK_SIZE},
    {"ipc1", CONFIG_ESP_IPC_TASK_STACK_SIZE},
};

namespace radPerfStack {

// A name the report can look up and print: 1 to 15 characters, letters,
// digits, space and . _ : - only.
constexpr bool nameIsUsable(const char* name) {
    size_t length = 0;
    for (; name[length] != '\0'; ++length) {
        const char c = name[length];
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9') || c == ' ' || c == '.' ||
                           c == '_' || c == ':' || c == '-';
        if (!plain) return false;
    }
    return length > 0 && length < static_cast<size_t>(configMAX_TASK_NAME_LEN);
}

constexpr bool everyNameIsUsable() {
    for (const RadPerfTask& task : radPerfTasks) {
        if (!nameIsUsable(task.name)) return false;
    }
    return true;
}

}  // namespace radPerfStack

static_assert(radPerfStack::everyNameIsUsable(),
              "a task name in radPerfTasks is empty, longer than FreeRTOS "
              "stores, or has a character the rig report cannot carry");
