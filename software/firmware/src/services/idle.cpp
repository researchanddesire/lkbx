#include "idle.h"

#include <Arduino.h>
#include <atomic>
#include <esp_log.h>

#include "constants/LogTags.h"
#include "display.h"
#include "ina.h"
#include "lastInteraction.h"
#include "motor/Motor.h"
#include "sleep.h"
#include "tasks/TaskStart.h"
#include "ui/statusBar.h"
#include "utils/idleTarget.h"
#include "utils/savedTimerSleep.h"

namespace {

std::atomic<bool> stopWanted{false};

// Between two looks for a wake while the screen is dimmed or dark.
constexpr uint32_t kWakePollMs = 30;

void runIdle() {
    IdleState lastIdleState = IdleState::NOT_IDLE;

    bool isCharging = true;
    bool wasPowered = sleepPowerConnected();
    while (!stopWanted.load()) {
        const bool powered = sleepPowerConnected();
        if (powered && !wasPowered) setNotIdle("USB connected");
        wasPowered = powered;
        auto delta = millis() - lastInteraction;
        isCharging = sleepPowerConnected();
        IdleState targetState = idleTargetFromDelta(delta, isCharging);

        // setNotIdle() may run on another task between the delta read
        // above and idleState assignment. Re-read lastInteraction before
        // clobbering idleState so a wake is not overwritten with a stale
        // PSEUDO_SLEEP / IDLE target.
        if (idleState != targetState) {
            delta = millis() - lastInteraction;
            isCharging = sleepPowerConnected();
            targetState = idleTargetFromDelta(delta, isCharging);

            if (idleState != targetState) {
                idleState = targetState;
                switch (targetState) {
                    case IdleState::NOT_IDLE:
                        ESP_LOGD(IDLE_TAG, "Setting idle state to NOT_IDLE");
                        break;
                    case IdleState::IDLE:
                        ESP_LOGD(IDLE_TAG, "Setting idle state to IDLE");
                        break;
                    case IdleState::PSEUDO_SLEEP:
                        ESP_LOGD(IDLE_TAG,
                                 "Setting idle state to PSEUDO_SLEEP");
                        break;
                    case IdleState::SLEEP:
                        break;
                }
                vTaskDelay(100 / portTICK_PERIOD_MS);
                continue;
            }
        }

        if (lastIdleState == idleState &&
            idleState == IdleState::NOT_IDLE) {
            statusBar::update();
            vTaskDelay(statusBar::kLookMs / portTICK_PERIOD_MS);
            continue;
        } else if (lastIdleState == idleState &&
                   idleState != IdleState::NOT_IDLE) {
            // Short: it is how long the screen stays dark after a press.
            vTaskDelay(kWakePollMs / portTICK_PERIOD_MS);
            continue;
        }

        const uint64_t wakeDelayMs =
            idleState == IdleState::SLEEP ? savedTimerSleepDelayMs() : 0;
        if (idleState == IdleState::SLEEP) {
            enterSleep(wakeDelayMs);
            // A power/serial wake can cancel sleep. Let the next pass
            // apply the resulting awake or pseudo-sleep peripherals.
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        } else if (idleState == IdleState::PSEUDO_SLEEP) {
            ledcWrite(0, 0);
            Motor::clear();
            ina.powerSave(true);
        } else if (idleState == IdleState::IDLE) {
            ledcWrite(0, 24);
            Motor::clear();
        } else {
            // The panel gets the whole picture again before it is lit: what
            // it shows may have suffered while nobody looked, and later only
            // changes are sent.
            display.sendWhole();
            { DisplayFrame frame(frameDiag::Part::STATUS_BAR); }
            ledcWrite(0, 255);
            ina.powerSave(false);
        }

        lastIdleState = idleState;
        vTaskDelay(kWakePollMs / portTICK_PERIOD_MS);
    }
}

}  // namespace

void initIdleTask() {
    ESP_LOGD(TASKDEBUG_TAG, "Creating idle task");
    startTaskChecked(
        [](void *) {
            runIdle();
            TaskHandles::idle = nullptr;
            vTaskDelete(nullptr);
        },
        Tasks::idle, nullptr, &TaskHandles::idle);
}

bool stopIdleTask() {
    stopWanted.store(true);
    // A pass waits for a lock for a second at most.
    for (int i = 0; i < 40 && TaskHandles::idle != nullptr; i++) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return TaskHandles::idle == nullptr;
}
