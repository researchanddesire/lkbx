#include "doze.h"

#if LKBX_BLUETOOTH_ONLY

#include <NimBLEDevice.h>
#include <driver/gpio.h>
#include <esp_bt.h>
#include <esp_log.h>
#include <esp_newlib.h>
#include <esp_pm.h>
#include <esp_private/system_internal.h>
#include <esp_sleep.h>
#include <freertos/event_groups.h>
#include <hal/wdt_hal.h>
#include <soc/rtc.h>

#include <atomic>

#include "bluetoothOnly.h"
#include "constants/LogTags.h"
#include "constants/Pins.h"
#include "display.h"
#include "ina.h"
#include "lastInteraction.h"
#include "motor/Motor.h"
#include "sleep.h"
#include "tasks/TaskParams.h"
#include "utils/dozePolicy.h"

#if !CONFIG_PM_ENABLE || !CONFIG_FREERTOS_USE_TICKLESS_IDLE || \
    !CONFIG_BT_CTRL_MODEM_SLEEP_MODE_1
#error "LKBX_BLUETOOTH_ONLY_MODE needs sdkconfig.bluetooth-only.defaults"
#endif

namespace doze {
namespace {

// Whether begin() got what a doze takes. Written once in setup().
bool ready = false;

std::atomic<bool> isDozing{false};
// Asked for by wake() and by a press, until the idle task has seen it.
std::atomic<bool> stirred{false};
std::atomic<bool> batteryIsLow{false};
std::atomic<bool> darkWanted{false};
// Whether a deep sleep has set up what may wake the box.
std::atomic<bool> deepSleepPrepared{false};

// Set while the box is awake. The tasks that wait in pause() wait for it, so
// the end of a doze ends all their waits.
constexpr EventBits_t kAwake = BIT0;
EventGroupHandle_t awake = nullptr;

// Held while the box is awake: the chip runs at its full clock and never
// sleeps, as in a build without the mode.
esp_pm_lock_handle_t awakeLock = nullptr;

// Runs during a doze, and also counts while the chip sleeps.
wdt_hal_context_t watchdog = {};

// When the idle task last looked around, for the other tasks.
std::atomic<uint32_t> lookedAtMs{0};

// The panel shows a picture this long after it was told to wake up.
constexpr uint32_t kPanelWakesMs = 120;
constexpr uint32_t kShownForMs = 10000;
// The sensor needs about a millisecond for a reading once it is switched on.
constexpr uint32_t kBatteryReadingMs = 3;

// The idle task's own.
uint32_t busyAtMs = 0;
uint32_t panelWokenAtMs = 0;
uint32_t batteryReadAtMs = 0;
// Whether an app is connected that was asked for fewer calls.
bool callsAreRare = false;

bool isPressed(int pin) { return digitalRead(pin) == LOW; }

// A button that wakes the box from light sleep has to interrupt for as long as
// it is down. Once is enough: end() takes the interrupt away again.
void IRAM_ATTR onPress(void* pin) {
    gpio_intr_disable(static_cast<gpio_num_t>(reinterpret_cast<intptr_t>(pin)));
    stirred = true;
    BaseType_t switchTask = pdFALSE;
    if (TaskHandles::idle != nullptr) {
        vTaskNotifyGiveFromISR(TaskHandles::idle, &switchTask);
    }
    portYIELD_FROM_ISR(switchTask);
}

void listenForPress(int pin) {
    const auto gpio = static_cast<gpio_num_t>(pin);
    gpio_wakeup_enable(gpio, GPIO_INTR_LOW_LEVEL);
    gpio_isr_handler_add(gpio, onPress,
                         reinterpret_cast<void*>(static_cast<intptr_t>(pin)));
}

// Leaves nothing of it behind: pinMode() keeps the kind of interrupt a pin
// has, and an interrupt for a held button without a handler never ends.
void forgetPress(int pin) {
    const auto gpio = static_cast<gpio_num_t>(pin);
    gpio_intr_disable(gpio);
    gpio_wakeup_disable(gpio);
    gpio_set_intr_type(gpio, GPIO_INTR_DISABLE);
}

void stopListening(int pin) {
    forgetPress(pin);
    gpio_isr_handler_remove(static_cast<gpio_num_t>(pin));
}

void feedWatchdog() {
    wdt_hal_write_protect_disable(&watchdog);
    wdt_hal_feed(&watchdog);
    wdt_hal_write_protect_enable(&watchdog);
}

uint32_t watchdogTicks(uint32_t ms) {
    return uint64_t{ms} * rtc_clk_slow_freq_get_hz() / 1000;
}

void startWatchdog(uint32_t firstMs) {
    wdt_hal_init(&watchdog, WDT_RWDT, 0, false);
    wdt_hal_write_protect_disable(&watchdog);
    wdt_hal_config_stage(&watchdog, WDT_STAGE0, watchdogTicks(firstMs),
                         WDT_STAGE_ACTION_RESET_SYSTEM);
    wdt_hal_config_stage(&watchdog, WDT_STAGE1,
                         watchdogTicks(dozePolicy::kWatchdogAgainAfterMs),
                         WDT_STAGE_ACTION_RESET_RTC);
    rwdt_ll_set_pause_in_sleep_en(watchdog.rwdt_dev, false);
    wdt_hal_enable(&watchdog);
    wdt_hal_write_protect_enable(&watchdog);
}

void stopWatchdog() {
    wdt_hal_write_protect_disable(&watchdog);
    wdt_hal_disable(&watchdog);
    wdt_hal_write_protect_enable(&watchdog);
}

// How a box in the mode restarts, whoever asks for it. The SDK's own restart
// resets the two processor cores and little else: both button pins would go on
// interrupting while they are held, as they do in a doze. This resets
// everything but the part that keeps the clock, and it does not matter which
// core asks, or whether both do.
void IRAM_ATTR resetChip() {
    esp_sync_counters_rtc_and_frc();
    startWatchdog(dozePolicy::kRestartsWithinMs);
    esp_restart_noos_dig();
}

// For the tasks that look around during a doze beside the idle task.
void restartIfItHangs() {
    // Read before the time is: a look in between would seem to lie ahead.
    const uint32_t lookedAt = lookedAtMs;
    if (!dozePolicy::hangs(lookedAt, millis())) return;
    ESP_LOGE(SLEEP_TAG, "The idle task hangs: restarting");
    esp_restart();
}

// Returns whether an app is connected. It may refuse, and is asked once.
bool askApps(const dozePolicy::Connection& wanted) {
    const NimBLEServer* server = NimBLEDevice::getServer();
    if (server == nullptr || server->getConnectedCount() == 0) return false;
    for (const uint16_t app : server->getPeerDevices()) {
        server->updateConnParams(app, wanted.shortestInterval,
                                 wanted.longestInterval, wanted.missedCalls,
                                 wanted.timeout);
    }
    return true;
}

// False when a page is being drawn: the next pass tries again.
bool enter() {
    if (!sleepPanel()) return false;
    if (deepSleepPrepared.exchange(false)) {
        // It was called off. Its button would take the pin away from
        // listenForPress().
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT1);
        esp_sleep_enable_gpio_wakeup();
    }
    batteryReadAtMs = millis() - dozePolicy::kBatteryEveryMs;
    xEventGroupClearBits(awake, kAwake);
    isDozing = true;
    listenForPress(Pins::Buttons::buttonEnter);
    listenForPress(Pins::Buttons::buttonBack);
    ESP_LOGD(SLEEP_TAG, "Dozing");
    callsAreRare = askApps(dozePolicy::kDozingConnection);
    startWatchdog(dozePolicy::kWatchdogAfterMs);
    esp_pm_lock_release(awakeLock);
    return true;
}

// The sensor is switched off with the screen.
void readBattery() {
    if (millis() - batteryReadAtMs < dozePolicy::kBatteryEveryMs) return;
    batteryReadAtMs = millis();
    ina.powerSave(false);
    vTaskDelay(pdMS_TO_TICKS(kBatteryReadingMs));
    const float volts = ina.getBusVoltage_V();
    ina.powerSave(true);
    if (!dozePolicy::batteryLow(volts)) return;
    batteryIsLow = true;
    ESP_LOGW(SLEEP_TAG, "Battery at %.2f V: deep sleep from now on", volts);
}

bool prepare() {
    // The SDK disconnects every pin during light sleep. These stay as they
    // are: the motor off, its driver and the sensors powered, the panel's bus
    // quiet, the light off, and the buttons and the cable readable.
    for (const int pin :
         {Pins::MOTOR::A, 38, Pins::MOTOR::B, 3, Pins::MOTOR::mode, 48,
          Pins::Display::TFT_DC, Pins::Display::TFT_CS,
          Pins::Display::TFT_RESET, Pins::Display::TFT_MOSI,
          Pins::Display::TFT_SCLK, Pins::Display::TFT_BL,
          Pins::Buttons::buttonEnter, Pins::Buttons::buttonBack,
          Pins::Buttons::buttonPowerDet, Pins::Encoder::encoderA,
          Pins::Encoder::encoderB, Pins::INA::data, Pins::INA::clock,
          Pins::Magnetics::hall1, Pins::Magnetics::hall2,
          Pins::Magnetics::tmr1, Pins::Magnetics::tmr2, Pins::Magnetics::tmr3,
          Pins::Power::usbDetect}) {
        gpio_sleep_sel_dis(static_cast<gpio_num_t>(pin));
    }

    if (esp_register_shutdown_handler(resetChip) != ESP_OK) return false;

    awake = xEventGroupCreate();
    if (awake == nullptr) return false;
    xEventGroupSetBits(awake, kAwake);

    // The lock comes first: from esp_pm_configure() on the chip sleeps
    // whenever nobody holds one.
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "awake", &awakeLock) !=
            ESP_OK ||
        esp_pm_lock_acquire(awakeLock) != ESP_OK ||
        esp_sleep_enable_gpio_wakeup() != ESP_OK) {
        return false;
    }
    esp_pm_config_esp32s3_t config = {};
    config.max_freq_mhz = CONFIG_ESP32S3_DEFAULT_CPU_FREQ_MHZ;
    config.min_freq_mhz = 80;
    config.light_sleep_enable = true;
    return esp_pm_configure(&config) == ESP_OK;
}

}  // namespace

void forgetPresses() {
    forgetPress(Pins::Buttons::buttonEnter);
    forgetPress(Pins::Buttons::buttonBack);
}

void begin() {
    if (!bluetoothOnly::on()) {
        esp_bt_sleep_disable();
        return;
    }
    ready = prepare();
    if (!ready) {
        ESP_LOGE(SLEEP_TAG, "This box cannot doze: deep sleep on battery");
    }
}

bool replacesDeepSleep() { return ready && !batteryIsLow; }

void prepareDeepSleep() {
    if (!ready) return;
    // The panel takes the command to sleep only once it is fully awake.
    waitForPanel();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    deepSleepPrepared = true;
}

bool dozing() { return isDozing; }

void rest(uint32_t awakeMs) {
    if (ready) {
        lookedAtMs = millis();
        dozePolicy::Box box;
        box.dark = idleState == IdleState::PSEUDO_SLEEP;
        box.usbPowered = sleepPowerConnected();
        box.buttonHeld = isPressed(Pins::Buttons::buttonEnter) ||
                         isPressed(Pins::Buttons::buttonBack);
        box.motorRuns = Motor::isDriven();
        box.stirred = stirred.exchange(false);
        if (box.usbPowered) batteryIsLow = false;
        if (dozePolicy::busy(box)) {
            end();
        } else if (isDozing ||
                   (dozePolicy::dozes(busyAtMs, millis()) && enter())) {
            feedWatchdog();
            readBattery();
            ulTaskNotifyTake(pdTRUE,
                             pdMS_TO_TICKS(dozePolicy::waitMs(millis())));
            return;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(awakeMs));
}

void end() {
    busyAtMs = millis();
    if (!isDozing) return;
    esp_pm_lock_acquire(awakeLock);
    stopWatchdog();
    isDozing = false;
    xEventGroupSetBits(awake, kAwake);
    stopListening(Pins::Buttons::buttonEnter);
    stopListening(Pins::Buttons::buttonBack);
    wakePanel();
    panelWokenAtMs = millis();
    if (callsAreRare) askApps(dozePolicy::kAwakeConnection);
    callsAreRare = false;
    ESP_LOGD(SLEEP_TAG, "Awake");
}

void waitForPanel() {
    const uint32_t sinceMs = millis() - panelWokenAtMs;
    if (sinceMs < kPanelWakesMs) {
        vTaskDelay(pdMS_TO_TICKS(kPanelWakesMs - sinceMs));
    }
}

void pause(uint32_t ms) {
    if (!isDozing) {
        vTaskDelay(pdMS_TO_TICKS(ms));
        return;
    }
    restartIfItHangs();
    xEventGroupWaitBits(awake, kAwake, pdFALSE, pdFALSE,
                        pdMS_TO_TICKS(dozePolicy::waitMs(millis())));
}

void wake() {
    if (!ready) return;
    stirred = true;
    if (TaskHandles::idle != nullptr) xTaskNotifyGive(TaskHandles::idle);
}

void showForAWhile() {
    if (!ready || idleState != IdleState::PSEUDO_SLEEP) return;
    lastInteraction = millis() - PSEUDO_SLEEP_TIMEOUT + kShownForMs;
    idleState = IdleState::IDLE;
    wake();
}

void askForDark() { darkWanted = true; }

void darkenIfAsked() {
    if (!darkWanted.exchange(false)) return;
    lastInteraction = millis() - PSEUDO_SLEEP_TIMEOUT;
    idleState = IdleState::PSEUDO_SLEEP;
}

}  // namespace doze

#endif  // LKBX_BLUETOOTH_ONLY
