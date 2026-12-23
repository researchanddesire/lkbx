#include "buttons.h"

#include <Arduino.h>
#include <esp_log.h>

#include "constants/LogTags.h"
#include "constants/Pins.h"
#include "constants/strings.h"
#include "doze.h"
#include "eventLog.h"
#include "lastInteraction.h"
#include "machine.h"
#include "state/Events.h"
#include "tasks/TaskParams.h"
#include "utils/pressPair.h"

OneButton *buttonBack = nullptr;
OneButton *buttonEnter = nullptr;
OneButton *buttonPowerDet = nullptr;

static int hardResetRequestTimer = 0;

// Read and written on the button task only.
static PressPair enterPair;
static PressPair backPair;

void initButtons() {
    buttonBack = new OneButton(Pins::Buttons::buttonBack, true);
    buttonEnter = new OneButton(Pins::Buttons::buttonEnter, true);
    buttonPowerDet = new OneButton(Pins::Buttons::buttonPowerDet, true);

    buttonEnter->attachPress([]() { enterPair.down(millis()); });
    buttonEnter->attachClick([]() {
        // The second press of a quick pair (utils/pressPair.h). There is no
        // double click handler, because with one the library holds every
        // press back for 400 ms.
        if (!enterPair.counts(millis())) return;
        const bool wasAsleep = (idleState != IdleState::NOT_IDLE);
        setNotIdle(Str::Input::ENTER_CLICK);
        if (wasAsleep) {
            return;
        }
        lkbx->sm->process_event(ButtonPress{});
        doze::darkenIfAsked();
    });
    buttonEnter->attachLongPressStart([]() {
        const bool wasAsleep = (idleState != IdleState::NOT_IDLE);
        setNotIdle(Str::Input::ENTER_LONG);
        if (wasAsleep) {
            return;
        }
        lkbx->sm->process_event(LongPress{});
    });

    buttonBack->attachPress([]() { backPair.down(millis()); });
    buttonBack->attachClick([]() {
        // The second press of a quick pair (utils/pressPair.h). There is no
        // double click handler, because with one the library holds every
        // press back for 400 ms.
        if (!backPair.counts(millis())) return;
        const bool wasAsleep = (idleState != IdleState::NOT_IDLE);
        setNotIdle(Str::Input::BACK_CLICK);
        if (wasAsleep) {
            return;
        }
        lkbx->sm->process_event(BackPress{});
    });
    buttonBack->attachLongPressStart([]() {
        const bool wasAsleep = (idleState != IdleState::NOT_IDLE);
        setNotIdle(Str::Input::BACK_LONG);
        if (wasAsleep) {
            return;
        }
        lkbx->sm->process_event(BackLongPress{});
    });

    ESP_LOGD(TASKDEBUG_TAG, "Creating button task");
    const BaseType_t created = xTaskCreatePinnedToCore(
        [](void *pvParameters) {
            // Every event this task sends is a press on the box itself.
            eventLog::setTaskSource(eventLog::EventSource::button);
            while (true) {
                buttonEnter->tick();
                buttonPowerDet->tick();
                buttonBack->tick();

                if (digitalRead(Pins::Buttons::buttonEnter) == LOW) {
                    hardResetRequestTimer += 25;
                    if (hardResetRequestTimer >= 10000) {
                        ESP.restart();
                    }
                } else {
                    hardResetRequestTimer = 0;
                }

                doze::pause(25);
            }
        },
        Tasks::button.name, Tasks::button.stackSize, nullptr,
        Tasks::button.priority, &TaskHandles::button, Tasks::button.core);
    if (created != pdPASS) {
        // Without this task no button works: a locked box could not reach its
        // lock menu or Emergency Unlock. This runs in setup(), before TLS and
        // the page tasks take memory, so starting again is the way out.
        ESP_LOGE(TASKDEBUG_TAG, "Could not start the button task; restarting");
        delay(1000);
        ESP.restart();
    }
}
