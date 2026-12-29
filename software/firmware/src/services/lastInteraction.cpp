#include "lastInteraction.h"

#include "doze.h"

unsigned long sleepDuration = 0;
volatile unsigned long lastInteraction = 0;
volatile unsigned long lastTouch = 0;
volatile IdleState idleState = IdleState::NOT_IDLE;

void IRAM_ATTR setNotIdleISR() {
    lastInteraction =
        static_cast<unsigned long>(esp_timer_get_time() / 1000ULL);
    lastTouch = lastInteraction;
    idleState = IdleState::NOT_IDLE;
}

void setNotIdle(const char* src) {
    doze::wake();
    lastInteraction = millis();

    if (idleState == IdleState::NOT_IDLE) {
        return;
    }
    idleState = IdleState::NOT_IDLE;
    ESP_LOGD(IDLE_TAG, "Setting idle state to NOT_IDLE, called from %s", src);
}

void setTouched(const char* src) {
    lastTouch = millis();
    setNotIdle(src);
}
