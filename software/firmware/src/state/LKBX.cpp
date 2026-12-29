#include "utils/trustedClock.h"
#include "LKBX.h"

#include <Arduino.h>

#include "../constants/Images.h"
#include "Fonts/FreeSans9pt7b.h"
#include "Fonts/FreeSansBold12pt7b.h"
#include "constants/Colors.h"
#include "constants/fonts/Workbench_20pt7b.h"
#include "constants/strings.h"
#include "services/board.h"
#include "services/display.h"
#include "services/hardwareHealth.h"
#include "services/newVersion.h"
#include "services/ntp.h"
#include "services/rad_ble.h"
#include "structs/Version.h"
#include "ui/Animation.h"
#include "ui/countdownFrame.h"
#include "ui/lockoutTimeLine.h"
#include "ui/timeLine.h"
#include "utils/calibration.h"
#include "utils/clearDisplay.h"
#include "utils/clockCorrection.h"
#include "utils/openedPaddle.h"
#include "utils/printableText.h"
#include "utils/stringFormat.h"

namespace sml = boost::sml;
using namespace sml;

long delayTimeout = 0;

void LKBX::immediateTransition() { sm->process_event(Done{}); }

// Now we can define the OSSM constructor since OSSMStateMachine::operator() is
// fully defined
LKBX::LKBX(BufferedDisplay &display, AiEsp32RotaryEncoder &encoder,
           Motor &motor, esp_mqtt_client_handle_t &client)
    : display(display),
      encoder(encoder),
      motor(motor),
      client(client),
      sm(std::make_unique<
          sml::sm<InnerStateMachine, sml::thread_safe<ESP32RecursiveMutex>,
                  sml::logger<StateLogger>>>(logger, *this)) {}

// Boot-time clock sync. Always runs during preflight so isTimeSynced is set
// before the lock timer UI and MQTT timestamps rely on it. When online, sync
// from verified HTTPS. Offline, a clock that is already set is enough to show
// time remaining: it survived deep sleep or a restart, and only verified HTTPS
// time ever sets it (utils/trustedClock.h).
void LKBX::syncClockOnBootTask(void *pvParameters) {
    LKBX *plkbx = static_cast<LKBX *>(pvParameters);

    if (!isOffline()) {
        if (!isTimeSynced) {
            updateTime();  // authenticated time or preserve the previous clock
        }
    } else if (isWallClockSet()) {
        isTimeSynced = true;
    }

    TaskHandles::syncClock = nullptr;
    plkbx->sm->process_event(Done{});
    vTaskDelete(nullptr);
}

// Clock retry while a LOCKED report is held for an unverified clock. Unlike
// the boot sync it drives no state transition.
void LKBX::retryClockSyncTask(void *) {
    if (!isOffline() && !isTimeSynced) {
        updateTime();  // authenticated time or preserve the previous clock
    }
    TaskHandles::syncClock = nullptr;
    vTaskDelete(nullptr);
}

/**
 * This task displays the RD logo centered on screen
 * with version text below, then proceeds to the next state.
 * @param pvParameters
 */
void LKBX::runHello(LKBX *plkbx) {
    constexpr int logoWidth = 64;
    constexpr int logoHeight = 50;
    constexpr int textPadding = 16;

    // Build version string
    String versionText = Str::Screen::HELLO_VERSION_PREFIX;
    versionText += currentVersionString;

    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return;
    // Fill only below status bar to preserve header
    plkbx->display.fillRect(0, Display::StatusbarHeight, Display::WIDTH,
                            Display::HEIGHT - Display::StatusbarHeight,
                            Colors::black);

    // Draw logo centered in content area, offset up to make room for text
    int contentHeight = Display::HEIGHT - Display::StatusbarHeight;
    int logoX = (Display::WIDTH - logoWidth) / 2;
    int logoY =
        Display::StatusbarHeight + (contentHeight - logoHeight) / 2 - 30;

    plkbx->display.drawXBitmap(logoX, logoY, Images::RDLogo, logoWidth,
                               logoHeight, Colors::white);

    // Set up text rendering
    plkbx->display.setFont(&FreeSans9pt7b);
    plkbx->display.setTextColor(Colors::white);

    int16_t x1, y1;
    uint16_t w, h;

    // Draw "Chastity Lockbox" centered below logo
    String titleText = Str::Screen::HELLO_TITLE_TEXT;
    plkbx->display.getTextBounds(titleText, 0, 0, &x1, &y1, &w, &h);
    int titleX = (Display::WIDTH - w) / 2;
    int titleY = logoY + logoHeight + textPadding + h;
    plkbx->display.setCursor(titleX, titleY);
    plkbx->display.print(titleText);

    // Draw version string centered below title (smaller built-in font)
    plkbx->display.setFont(NULL);  // Use built-in 5x7 font
    plkbx->display.getTextBounds(versionText, 0, 0, &x1, &y1, &w, &h);
    int versionX = (Display::WIDTH - w) / 2;
    int versionY = titleY + textPadding + h;
    plkbx->display.setCursor(versionX, versionY);
    plkbx->display.print(versionText);
}

void LKBX::drawHelloTask(void *pvParameters) {
    LKBX *plkbx = (LKBX *)pvParameters;

    // The page's strings are freed when this returns (see runUnlockTimer).
    runHello(plkbx);

    vTaskDelay(2500 / portTICK_PERIOD_MS);

    plkbx->sm->process_event(Done{});
    TaskHandles::drawHello = nullptr;
    vTaskDelete(nullptr);
}

void LKBX::drawHello() {
    if (TaskHandles::drawHello != nullptr) {
        ESP_LOGW(TASKDEBUG_TAG, "drawHello task already running, skipping");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating draw hello task");
    if (!startTaskChecked(drawHelloTask, Tasks::drawHello, this,
                          &TaskHandles::drawHello)) {
        // Boot carries on without the logo: the delay task sends the Done
        // this task would have sent.
        delayTimeout = 2500;
    }
}

// A boot step's task is started here, on the delay task, a moment after its
// page asked for it: the step before has ended by then and its stack is free
// again (utils/bootStep.h). A page the box has left since does not get its
// task: the step's Done would arrive on another page.
void LKBX::serviceBootSteps() {
    const bootStep::Step step = bootHandover.take(millis());
    if (step == bootStep::Step::NONE) return;
    if (!wantsBootStep(step)) {
        ESP_LOGW(BOOT_TAG, "Boot step %d not started: its page was left",
                 static_cast<int>(step));
        return;
    }
    startBootStep(step);
}

bool LKBX::wantsBootStep(bootStep::Step step) const {
    using bootStep::Step;
    switch (step) {
        case Step::WIFI_CHECK:
            return sm->is("init.preflight.wifiCheck"_s);
        case Step::WIFI_CONNECT:
            return sm->is("init.preflight.wifiConnecting"_s);
        case Step::UPDATE_CHECK:
            return sm->is("init.preflight.updateCheck"_s);
        case Step::CLOCK_SYNC:
            return sm->is("init.preflight.datetimeSync"_s);
        case Step::MQTT_CONNECT:
            return sm->is("init.preflight.mqttConnecting"_s);
        case Step::PAIRING_CHECK:
            return sm->is("init.preflight.pairingCheck"_s);
        case Step::SESSION_SYNC:
            return sm->is("init.preflight.syncLockState"_s);
        case Step::UPDATE_INSTALL:
            return sm->is("update"_s);
        case Step::NONE:
            break;
    }
    return false;
}

// A step whose task cannot be created must not hold the box on the loading
// page: a locked box that restarts has to reach its locked page. Such a step
// is reported as done through the delay task (delayTimeout), which is how
// each of these steps ends when the box is offline; the Wi-Fi and sign-in
// steps report the error their pages know.
void LKBX::startBootStep(bootStep::Step step) {
    using bootStep::Step;
    switch (step) {
        case Step::WIFI_CHECK:
            ESP_LOGD(TASKDEBUG_TAG, "Creating check wifi task");
            if (!startTaskWithRetry(checkWifiTask, Tasks::checkWifi, this,
                                    &TaskHandles::checkWifi)) {
                delayTimeout = 100;
            }
            break;
        case Step::WIFI_CONNECT:
            startWifiConnection();
            break;
        case Step::UPDATE_CHECK:
            ESP_LOGD(TASKDEBUG_TAG, "Creating check for updates task");
            if (!startTaskWithRetry(checkForUpdatesTask, Tasks::checkUpdates,
                                    this, &TaskHandles::checkUpdates)) {
                delayTimeout = 100;
            }
            break;
        case Step::CLOCK_SYNC:
            ESP_LOGD(TASKDEBUG_TAG, "Creating sync clock on boot task");
            if (!startTaskWithRetry(syncClockOnBootTask, Tasks::syncClock,
                                    this, &TaskHandles::syncClock)) {
                // Offline, a clock kept through sleep or a restart still
                // counts, as it does in the task. Online the clock stays
                // unverified; a held LOCKED report retries the sync
                // (startClockRetry).
                if (isOffline() && isWallClockSet()) isTimeSynced = true;
                delayTimeout = 100;
            }
            break;
        case Step::MQTT_CONNECT:
            startMqttConnection();
            break;
        case Step::PAIRING_CHECK:
            ESP_LOGD(TASKDEBUG_TAG, "Creating pairing check task");
            if (!startTaskWithRetry(startPairingCheckTask, Tasks::pairingCheck,
                                    this, &TaskHandles::pairingCheck)) {
                delayTimeout = 100;
            }
            break;
        case Step::SESSION_SYNC:
            ESP_LOGD(TASKDEBUG_TAG, "Creating sync lock state on boot task");
            if (!startTaskWithRetry(syncLockStateOnBootTask,
                                    Tasks::syncLockState, this,
                                    &TaskHandles::syncLockState)) {
                // No memory for the task: carry on as after a failed pull,
                // through the delay task, instead of waiting here forever.
                openWithoutLock();
                bootHttpDone = true;
                delayTimeout = 1000;
            }
            break;
        case Step::UPDATE_INSTALL:
            // Leaves through the "could not start" page when there is no
            // memory for the task; a start goes on (LKBX.wifi.cpp).
            startUpdateInstall();
            break;
        case Step::NONE:
            break;
    }
}

void LKBX::delayTask(void *pvParameters) {
    LKBX *plkbx = (LKBX *)pvParameters;
    long waitingSince = millis();
    while (true) {
        long elapsed = millis() - waitingSince;
        hardwareHealthHeartbeat(plkbx->sm->is("home.idle"_s));

        if (delayTimeout > 0) {
            delayTimeout -= elapsed;
            if (delayTimeout <= 0) {
                delayTimeout = 0;
                plkbx->sm->process_event(Done{});
            }
        }

        // The task of the boot step a page asked for.
        plkbx->serviceBootSteps();

        // What a message from the dashboard makes the box do.
        plkbx->serviceSyncHandover();
        // A Chaster session's question runs here, one step per pass, so
        // asking never depends on memory for a task of its own. So does the
        // state read from the dashboard.
        plkbx->serviceChasterAsk();
        plkbx->serviceStateRead();
        // And the deadline of a locked page whose countdown task could not
        // be created.
        plkbx->serviceCountdownWatch();
        // The Bluetooth pairing pages draw what rad-ble reported.
        plkbx->serviceBlePairing();
#if LKBX_OWNER
        // And the question of an app that asks to control the box.
        plkbx->serviceOwner();
#endif
        // The Wi-Fi network a phone sent during first setup.
        serviceLegacyBle();
        // A box that stopped advertising without a client starts again.
        serviceBleAdvertising();

        // Only this wait counts for a timed step. The work above can have
        // moved the paddle for two seconds, and the step that follows it (the
        // look at the paddle, two seconds later) would be due at once.
        waitingSince = millis();
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }
}

void LKBX::initDelayTask() {
    if (startTaskChecked(delayTask, Tasks::delayDispatch, this,
                         &TaskHandles::delayDispatch)) {
        return;
    }
    // Every timed step (the lock animation, preflight, the boot fallbacks)
    // and the Chaster question run on this task: without it a locked box
    // would stop on its first page. This runs in setup(), before TLS and the
    // page tasks take memory, so starting again is the way out.
    ESP_LOGE(TASKDEBUG_TAG, "Could not start the delay task; restarting");
    newVersion::startFailed();
    delay(1000);
    esp_restart();
}

void LKBX::drawPreflightTask(void *pvParameters) {
    LKBX *plkbx = (LKBX *)pvParameters;

    // The loading animation owns the screen now — just give it a brief moment
    // on screen before branching to the first preflight step.
    vTaskDelay(500 / portTICK_PERIOD_MS);

    plkbx->sm->process_event(Done{});
    TaskHandles::preflightScreen = nullptr;
    vTaskDelete(nullptr);
}

void LKBX::startPreflightScreen() {
    if (TaskHandles::preflightScreen != nullptr) {
        ESP_LOGW(TASKDEBUG_TAG, "preflightScreen task already running, skipping");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating preflight screen task");
    if (!startTaskChecked(drawPreflightTask, Tasks::preflightScreen, this,
                          &TaskHandles::preflightScreen)) {
        // The delay task sends the Done this task would have sent.
        delayTimeout = 500;
    }
}

void LKBX::startPreflight() const {
    // The motor has just moved beside the display's cable: the next page gives
    // the panel its whole picture, not only what changed.
    display.sendWhole();

    bool paddleLocked = isPaddleLocked();
#ifdef BYPASS_BACKPLATE_CHECK
    bool backplateClosed = true;
#else
    bool backplateClosed = isBackplateClosed();
#endif
    bool locked = isLocked();

    // The unlock at the end of a session's timer stores nothing until this
    // check has seen the paddle open (utils/naturalUnlock.h). Any motor
    // movement since that unlock, whatever asked for it, has replaced it.
    const naturalUnlock::Opening opening =
        naturalUnlock::tracker.take(motor.lockId);

    // After an unlock, a backplate that is pulled off at once passes the
    // paddle's sensors. What the paddle did during the movement counts then
    // (utils/openedPaddle.h). The check of a lock goes by the sensors alone.
    if ((opening.underWay || !locked) &&
        openedPaddle::isBackplatePassing(
            paddleLocked, backplateClosed,
            openedPaddle::watch.sawOpen(motor.lockId))) {
        ESP_LOGI(PREFLIGHT_TAG,
                 "The paddle opened and the backplate is off already: the "
                 "magnets at the paddle's sensors are the backplate's");
        paddleLocked = false;
    }

    switch (naturalUnlock::checkPaddle(opening.underWay, locked,
                                       paddleLocked)) {
        case naturalUnlock::Check::OPENED:
            // The session is finished now, and not before. The box goes home
            // as an unlocked one and reports UNLOCKED on the way.
            finishNaturalUnlock();
            locked = false;
            ESP_LOGI(PREFLIGHT_TAG,
                     "The paddle opened at the end of the session: the "
                     "session is finished");
            break;
        case naturalUnlock::Check::STILL_CLOSED:
            // The paddle did not open. The session runs on: it is still
            // stored as locked, the dashboard's messages for it apply, and a
            // restart restores the lock. The error page's transition presses
            // the paddle home again.
            keepLockAfterFailedUnlock(opening.wasHeld);
            ESP_LOGW(PREFLIGHT_TAG,
                     "The paddle did not open at the end of the session "
                     "(backplate %d, lock was held %d); the session stays "
                     "locked",
                     backplateClosed, opening.wasHeld);
            sm->process_event(Error{.error = ErrorT::CANNOT_UNLOCK});
            return;
        case naturalUnlock::Check::NOT_UNDER_WAY:
            break;
    }

    // Only read where it decides: a locked box whose sensors disagree.
    const bool lockHeld =
        locked && !(paddleLocked && backplateClosed) && isLockHeld();

    ESP_LOGI(PREFLIGHT_TAG,
             "isLocked: %d, isPaddleLocked: %d, isBackplateClosed: %d, "
             "isLockHeld: %d",
             locked, paddleLocked, backplateClosed, lockHeld);

    // The event log records what this check confirms (services/eventLog): a
    // lock or an unlock when it is a change, nothing when the box is only
    // checked again in the state it was already in.
    switch (decidePreflight(locked, paddleLocked, backplateClosed, lockHeld)) {
        case Preflight::LOCK_CONFIRMED:
            markLockHeld();
            eventLog::observeLocked(isLockedTimer());
            sm->process_event(Done{});
            break;
        case Preflight::KEEP_CLOSED:
            // A lock the box had confirmed is being checked again (a
            // restart, a wake, or the dashboard's answer sent it through
            // the locking pages) and the sensors disagree. It stays closed
            // (utils/heldLock.h): the paddle is pressed home again and the
            // box carries on to its locked page.
            ESP_LOGW(PREFLIGHT_TAG,
                     "The check of a held lock failed (paddle %d, backplate "
                     "%d); keeping the paddle closed",
                     paddleLocked, backplateClosed);
            motor.lock(false);
            eventLog::observeLocked(isLockedTimer());
            sm->process_event(Done{});
            break;
        case Preflight::CANNOT_LOCK:
            sm->process_event(Error{.error = ErrorT::CANNOT_LOCK});
            break;
        case Preflight::NO_BACKPLATE:
            sm->process_event(Error{.error = ErrorT::NO_BACKPLATE});
            break;
        case Preflight::PADDLE_OPEN:
            ownerSession::paddleOpened();
            eventLog::observeOpen();
            sm->process_event(Done{});
            break;
        case Preflight::CANNOT_UNLOCK:
            sm->process_event(Error{.error = ErrorT::CANNOT_UNLOCK});
            break;
    }
}

// The picture the countdown band is written in before it goes on the page.
static constexpr int kCountdownCanvasHeight = 48;
static_assert(lockoutTimeLine::HEIGHT <= kCountdownCanvasHeight,
              "the lockout page's band is drawn from the time canvas");

// The row of the page the band starts at.
static int countdownBandTop(const countdownFrame::Band &band) {
    // The lockout page is a QR page with a "Wi-Fi >" hint. Its line gets the
    // band between the QR code and the hint row, and only that band is drawn
    // (ui/lockoutTimeLine.h, rad-app#3407).
    if (band.lockout()) return lockoutTimeLine::TOP;
    // The held page keeps the paused value and the reason below its own
    // heading and above the snowflake.
    if (band.held()) return 96;
    return Display::StatusbarHeight + 24;
}

static void writeCountdownBand(GFXcanvas1 &canvas,
                               const countdownFrame::Band &band) {
    using countdownFrame::Layout;
    canvas.fillScreen(0);
    canvas.setTextColor(1);

    int16_t x, y;
    uint16_t w, h;
    auto measure = [&](const char *text, const GFXfont *font) {
        canvas.setFont(font);
        canvas.getTextBounds(text, 0, 0, &x, &y, &w, &h);
    };

    if (band.twoLines()) {
        auto writeCentered = [&](const char *text, int baseline) {
            canvas.setCursor((Display::WIDTH - w) / 2 - x, baseline);
            canvas.println(text);
        };
        measure(band.line, &FreeSans9pt7b);
        if (band.layout != Layout::HELD_TEXT) {
            // A plain, legible face, bold where it fits. The scan font's
            // 32-pixel digits previously overlapped the 17-pixel freeze label.
            measure(band.line, &FreeSansBold12pt7b);
            if (w > Display::WIDTH - 2 * Display::Padding::P2) {
                measure(band.line, &FreeSans9pt7b);
            }
        }
        writeCentered(band.line, 21);
        if (band.reason[0] != '\0') {
            measure(band.reason, &FreeSans9pt7b);
            writeCentered(band.reason, 44);
        }
        return;
    }

    switch (band.layout) {
        case Layout::NOTICE:
        case Layout::LOCKOUT_NOTICE:
            measure(band.line, &FreeSans9pt7b);
            break;
        case Layout::LONG_TIME:
            measure(band.line, &Workbench_Regular_VariableFont_BLED_SCAN16pt7b);
            break;
        case Layout::LOCKOUT_TIME:
            measure(band.line, &Workbench_Regular_VariableFont_BLED_SCAN16pt7b);
            // Every lockout countdown fits beside the QR code; a longer time
            // (the ended session's elapsed time, in days) takes the text face
            // so that it does too.
            if (!lockoutTimeLine::fitsColumn(x, w)) {
                measure(band.line, &FreeSans9pt7b);
            }
            break;
        default:
            measure(band.line, &Workbench_Regular_VariableFont_BLED_SCAN20pt7b);
            break;
    }
    if (band.lockout()) {
        canvas.setCursor(lockoutTimeLine::LEFT, lockoutTimeLine::baseline(y, h));
    } else {
        canvas.setCursor((Display::WIDTH - w) / 2, 14 + 20);
    }
    canvas.println(band.line);
}

// The countdown task's work. A function of its own, because the task ends with
// vTaskDelete, which never returns: nothing declared in the task function
// itself is ever destroyed. The time canvas below owns a 1,920-byte buffer
// (then in internal RAM, now in PSRAM), and while it was declared in the task
// function that buffer stayed allocated every time the task ended, which is
// every time the box left its locked pages (2026-11-17 rig run on R8: about
// 6 KB less free internal RAM after every visit to the Wi-Fi page and unlock,
// until TLS could not encrypt and tasks could not be created). Here it is
// freed on return.
void LKBX::runUnlockTimer(LKBX *plkbx) {
    auto isInCorrectState = [](LKBX *ossm) {
        return ossm->sm->is("locked.timer"_s) || ossm->onLockMenuPage() ||
               ossm->sm->is("locked.ready"_s) ||
               ossm->sm->is("locked.ready.addTime"_s) ||
               ossm->sm->is("emergency.blocked"_s) ||
               ossm->sm->is("locked.frozen"_s);
    };

    auto shouldDrawCountdown = [](LKBX *ossm) {
        return ossm->sm->is("locked.timer"_s) ||
               ossm->sm->is("locked.frozen"_s) ||
               ossm->sm->is("emergency.blocked"_s);
    };

    uint64_t currentDatetimeMs;
    uint64_t lockEndDatetimeMs = 0;
    uint64_t lockStartDatetimeMs = 0;
    bool isEmergencyBlocked = false;
    bool isTimeDisp = true;
    // Whether the dashboard decides when the session ends (a Chaster session
    // or any other session the dashboard gave the box), read again with the
    // session every second.
    bool asksDashboard = asksDashboardBeforeUnlock();
    // A session of the box's owner and a local timer have their end from the
    // box's own clock, so their time shows on a box that has never been online
    // too.
    bool endFromOwnClock = ownerSession::holds() || isLocalPlay();
    // They also go on when the box loses its clock, with the time the box had
    // written down, and the page says so.
    bool clockLost = false;
    bool displayElapsedTime = false;
    // Chaster freeze: "Frozen by Chaster" holds the countdown at frozenAt. The
    // anchor is a server epoch, so the paused value is identical after a reboot;
    // without one the banner is shown on its own rather than a time that would
    // silently change.
    bool isFrozen = false;
    uint64_t frozenAtMs = 0;
    char freezeReason[kFreezeReasonDisplayBytes] = "";
    // The dashboard also holds a session Chaster would refuse to unlock, with
    // a reason that says so. That page reads "waiting", and its reason line
    // shows only the detail.
    bool isUnlockHold = false;
    auto readHeldReason = [&]() {
        // Read once a second; most sessions have no reason stored.
        const String stored =
            preferences.getStoredString(Keys::Session::freezeReason);
        isUnlockHold = isUnlockHoldReason(stored.c_str());
        boundedFreezeReason(heldReasonLine(stored.c_str()), freezeReason,
                            sizeof(freezeReason));
        // The font draws only printable ASCII ("…" becomes "...").
        printableText::copy(freezeReason, sizeof(freezeReason), freezeReason);
    };
    uint32_t seenCorrectionVersion = UINT32_MAX;
    uint32_t seenFreezeVersion = freezeDisplayVersion();
    uint32_t refreshedAt = 0;
    // The band the screen shows. It is worked out on every pass and written
    // again only when it reads differently, or when the page around it has
    // been drawn since (ui/countdownFrame.h): a held countdown is static, and
    // a running one changes once a second, while a pass comes every 100 ms.
    countdownFrame::Band shownBand;
    bool bandShown = false;
    uint32_t shownClears = 0;
    uint32_t shownVersion = 0;

    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::base);
        isEmergencyBlocked = preferences.getBool(Keys::Base::isEBlocked, false);
        if (isEmergencyBlocked) {
            lockEndDatetimeMs =
                preferences.getULong64(Keys::Base::emergencyEnd);
        }
        preferences.end();

        preferences.begin(Keys::session);
        lockStartDatetimeMs = preferences.getULong64(Keys::Session::lockStart, 0);
        if (!isEmergencyBlocked || lockEndDatetimeMs == 0) {
            lockEndDatetimeMs =
                preferences.getULong64(Keys::Session::lockEnd, lockEndDatetimeMs);
        }
        isTimeDisp = preferences.getBool(Keys::Session::isTimeDisp, true);
        displayElapsedTime =
            preferences.getBool(Keys::Session::displayElapsedTime, false);
        isFrozen = preferences.getBool(Keys::Session::isFrozen, false);
        frozenAtMs = preferences.getULong64(Keys::Session::frozenAt, 0);
        readHeldReason();
        preferences.end();

        xSemaphoreGive(preferencesMutex);
    }

    ESP_LOGD(UNLOCK_TIMER_TAG, "lockEndDatetimeMs: %llu", lockEndDatetimeMs);

    ui::TextCanvas timeRemainingCanvas(Display::WIDTH, kCountdownCanvasHeight);
    // Without its buffer the canvas draws nothing and has nothing to show.
    // The loop still runs: it is what acts at the deadline.
    if (!timeRemainingCanvas.ready()) {
        ESP_LOGE(UNLOCK_TIMER_TAG,
                 "No memory for the countdown canvas; the time is not drawn");
    }

    while (isInCorrectState(plkbx)) {
        processPendingLocalTimerClockCorrections();
        const uint32_t correctionVersion = localTimerCorrectionVersion();
        if (isEmergencyBlocked) {
            // The lockout's end moves with nothing but the clock.
            const auto nowMs = static_cast<uint64_t>(currentWallClockMs());
            if ((correctionVersion != seenCorrectionVersion ||
                 !lostClock::sameClock(lockEndDatetimeMs, nowMs)) &&
                xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) ==
                    pdTRUE) {
                preferences.begin(Keys::base);
                const uint64_t endMs =
                    preferences.getULong64(Keys::Base::emergencyEnd, 0);
                preferences.end();
                xSemaphoreGive(preferencesMutex);
                if (endMs != 0) lockEndDatetimeMs = endMs;
                seenCorrectionVersion = correctionVersion;
            }
        } else {
            const uint32_t freezeVersion = freezeDisplayVersion();
            if (correctionVersion != seenCorrectionVersion ||
                freezeVersion != seenFreezeVersion ||
                uint32_t(millis() - refreshedAt) >= 1000) {
                if (xSemaphoreTake(preferencesMutex,
                                   portTICK_PERIOD_MS * 1000) == pdTRUE) {
                    preferences.begin(Keys::session);
                    lockEndDatetimeMs = preferences.getULong64(
                        Keys::Session::lockEnd, lockEndDatetimeMs);
                    lockStartDatetimeMs = preferences.getULong64(
                        Keys::Session::lockStart, lockStartDatetimeMs);
                    isFrozen =
                        preferences.getBool(Keys::Session::isFrozen, false);
                    frozenAtMs =
                        preferences.getULong64(Keys::Session::frozenAt, 0);
                    // Re-read the visibility settings too: a freeze sync can
                    // arrive with a hidden-timer or elapsed-time change, and the
                    // banner must honour whichever one is now current.
                    isTimeDisp =
                        preferences.getBool(Keys::Session::isTimeDisp, true);
                    displayElapsedTime = preferences.getBool(
                        Keys::Session::displayElapsedTime, false);
                    readHeldReason();
                    preferences.end();
                    clockLost = ownerSession::missesClockLocked() ||
                                localEnds::missesClockLocked();
                    xSemaphoreGive(preferencesMutex);
                    asksDashboard = asksDashboardBeforeUnlock();
                    endFromOwnClock = ownerSession::holds() || isLocalPlay();
                    seenCorrectionVersion = correctionVersion;
                    seenFreezeVersion = freezeVersion;
                    refreshedAt = millis();

                    ESP_LOGD(UNLOCK_TIMER_TAG,
                             "Reloaded lockEndDatetimeMs: %llu, frozen: %d",
                             lockEndDatetimeMs, isFrozen);
                }
            }
        }

        struct timeval tv{};
        lockboxGetTimeOfDay(&tv, nullptr);
        currentDatetimeMs =
            ((uint64_t)tv.tv_sec) * 1000 + ((uint64_t)tv.tv_usec) / 1000;

        // The clock was set since the look above: the end follows it first.
        if (!lostClock::sameClock(lockEndDatetimeMs, currentDatetimeMs) &&
            processPendingLocalTimerClockCorrections())
            continue;

        // A Chaster freeze holds the countdown. The session stays locked, the
        // remaining time is anchored at frozenAt, and the timer never expires.
        // Emergency-blocked timing keeps its own unfrozen path so emergency
        // unlock is unaffected.
        const bool freezeHolds =
            freezeHoldsCountdown(isFrozen) && !isEmergencyBlocked;
        // Whether the hold has its own page. With a hidden timer an unlock
        // hold stays off the screen: shown, it would say where the end is. It
        // holds all the same.
        const bool freezeShown =
            freezeHolds &&
            holdShownOnScreen(true, isUnlockHold, isTimeDisp,
                              lockEndDatetimeMs);
        // A hidden timer the dashboard decides keeps its end from the wearer:
        // past its deadline the page goes on as before it, and nothing is
        // sent. The wearer asks with Unlock in the lock menu
        // (utils/chasterAsk.h). The emergency lockout's end is always shown.
        const bool endKept =
            !isEmergencyBlocked && endKeptFromWearer(isTimeDisp, asksDashboard);

        // Only the main timer pages reconcile automatically. Menus, break
        // acceptance and emergency screens keep their focus until user input.
        if (!isEmergencyBlocked &&
            ((freezeShown && (plkbx->sm->is("locked.timer"_s) ||
                              plkbx->sm->is("locked.ready"_s) ||
                              plkbx->sm->is("locked.ready.addTime"_s))) ||
             (!freezeShown && plkbx->sm->is("locked.frozen"_s)))) {
            plkbx->sm->process_event(FreezeChange{});
        }
        // Draw the page again when the screen does not show the one this
        // state wants: an entry from another task that found the display
        // busy with the band below drew nothing, and a freeze can turn into
        // an unlock hold, or back, without leaving the page
        // (ui/lockedPage.h, rad-app#3417). The repaint also redraws the band.
        if (!isEmergencyBlocked &&
            lockedPage::needsRepaint(
                lockedPage::wanted(plkbx->sm->is("locked.timer"_s),
                                   freezeShown &&
                                       plkbx->sm->is("locked.frozen"_s),
                                   isUnlockHold),
                plkbx->lockedPageOnScreen.load())) {
            plkbx->repaintLockedPage();
        }
        if (!shouldDrawCountdown(plkbx)) bandShown = false;

        // Only a visible timer with a server-supplied anchor may show a paused
        // value: the anchor is the same before and after a reboot, and a hidden
        // timer is never revealed.
        const bool freezeShowsTime =
            freezeShown && freezeShowsPausedTime(isTimeDisp, frozenAtMs);

        // ms remaining, held while a freeze is shown
        const uint64_t remainingTimeMs =
            freezeShown ? frozenRemainingAtAnchor(frozenAtMs, lockEndDatetimeMs)
                        : (lockEndDatetimeMs > currentDatetimeMs
                               ? lockEndDatetimeMs - currentDatetimeMs
                               : 0);

        // Light the screen for the last 30 seconds of a visible countdown. A
        // hidden timer stays dark: waking by itself would say the end is near.
        if (wakesScreenNearExpiry(isTimeDisp, freezeHolds, remainingTimeMs)) {
            setNotIdle(Str::Input::UNLOCK_TIMER);
        }

        if (!freezeHolds && !endKept &&
            lostClock::countedDown(lockEndDatetimeMs, currentDatetimeMs)) {
            if (isEmergencyBlocked) {
                // The page's guard reads the clock again; a step backwards
                // between the two reads refuses the unlock. Offer it again
                // every second rather than leaving the box on the page.
                if (plkbx->sm->process_event(Unlock{})) break;
                vTaskDelay(1000 / portTICK_PERIOD_MS);
                continue;
            }
            // Also reconcile a local timer restored to Ready after reboot.
            // Managed Ready pages reject this event and keep waiting for input.
            plkbx->sm->process_event(TimerExpired{});
            // Stay active to pick up an extension without restarting a task.
            sleepDuration = 0;
            vTaskDelay(100 / portTICK_PERIOD_MS);
            continue;
        }
        if (plkbx->sm->is("locked.ready"_s) ||
            plkbx->sm->is("locked.ready.addTime"_s)) {
            plkbx->sm->process_event(LockTimer{});
        }

        const countdownFrame::Band band = [&]() {
            using countdownFrame::Layout;
            countdownFrame::Band next;
            if (freezeShown) {
                // The wearer keeps watching the timer they normally watch --
                // the countdown, or the elapsed time when that is selected --
                // stopped at frozenAt. A hidden timer stays hidden: the banner
                // alone reveals nothing.
                const uint64_t pausedDisplayMs =
                    freezeShowsTime
                        ? frozenPausedDisplayMs(frozenAtMs, lockEndDatetimeMs,
                                                lockStartDatetimeMs,
                                                displayElapsedTime)
                        : 0;
                // Under a second there is nothing worth showing (the formatter
                // would render "Now"), so the banner stands on its own.
                if (pausedDisplayMs >= 1000) {
                    next.write(
                        Layout::HELD_TIME, formatTimeString(pausedDisplayMs),
                        freezeReason[0] != '\0' ? freezeReason : "Time paused");
                } else {
                    next.write(
                        Layout::HELD_TEXT,
                        isTimeDisp ? "Time paused" : Str::Screen::TIME_HIDDEN,
                        freezeReason);
                }
                return next;
            }

            const uint64_t elapsedTimeMs =
                currentDatetimeMs > lockStartDatetimeMs
                    ? currentDatetimeMs - lockStartDatetimeMs
                    : 0;

            // A hidden timer reads "Time Hidden" whatever the clock; an
            // unverified clock asks for Wi-Fi only while Wi-Fi is down
            // (ui/timeLine.h, rad-app#3414).
            const bool wifiUp = WiFiClass::status() == WL_CONNECTED;
            // The box knows how much is left of an end it made itself, as long
            // as that and the clock go together.
            const bool leftIsKnown =
                (endFromOwnClock || isEmergencyBlocked) &&
                lostClock::sameClock(lockEndDatetimeMs, currentDatetimeMs);
            const timeLine::Shows shows = timeLine::choose(
                isTimeDisp, isTimeSynced || leftIsKnown, wifiUp);
            const char *timeStr = timeLine::fixedText(shows);
            if (timeStr == nullptr) {
                timeStr = formatTimeString(displayElapsedTime ? elapsedTimeMs
                                                              : remainingTimeMs);
            }

            // The smaller face is for a long visible countdown only: a hidden
            // timer's page must look the same however much time is left. The
            // lockout page always uses it: its line sits under the
            // description, in a band the larger face's digits would fill.
            const bool isNotice = timeLine::isNotice(shows);
            if (clockLost && !isEmergencyBlocked) {
                next.write(Layout::NOTED_TIME, timeStr,
                           timeLine::clockLostText(wifiUp));
                return next;
            }
            Layout layout = Layout::TIME;
            if (isEmergencyBlocked) {
                layout =
                    isNotice ? Layout::LOCKOUT_NOTICE : Layout::LOCKOUT_TIME;
            } else if (isNotice) {
                layout = Layout::NOTICE;
            } else if (isTimeDisp &&
                       remainingTimeMs > 365 * 24 * 60 * 60 * 1000ULL) {
                layout = Layout::LONG_TIME;
            }
            next.write(layout, timeStr);
            return next;
        }();

        // A duplicate freeze sync, the once-a-second poll and the nine passes
        // between two seconds must not write the same band again.
        const uint32_t clears = screenClears.load(std::memory_order_relaxed);
        const uint32_t version = freezeDisplayVersion();
        if (shouldDrawCountdown(plkbx) && timeRemainingCanvas.ready() &&
            (!bandShown || band != shownBand || clears != shownClears ||
             version != shownVersion)) {
            writeCountdownBand(timeRemainingCanvas, band);

            DisplayFrame frame(frameDiag::Part::COUNTDOWN);
            // Checked again with the display held: another task may have
            // moved the box to another page since this band was worked out,
            // and a band for the old page must not land on the new one
            // (ui/lockedPage.h bandFits, rad-app#3417). The next pass reads
            // the settings again and draws the band that fits.
            if (frame && shouldDrawCountdown(plkbx) &&
                (isEmergencyBlocked ||
                 lockedPage::bandFits(freezeShown,
                                      plkbx->lockedPageOnScreen.load()))) {
                // The canvas's top rows: a bitmap of the canvas's width has
                // the canvas's row stride.
                plkbx->display.drawBitmap(
                    0, countdownBandTop(band), timeRemainingCanvas.getBuffer(),
                    Display::WIDTH,
                    band.lockout() ? lockoutTimeLine::HEIGHT
                                   : kCountdownCanvasHeight,
                    Colors::white, Colors::black);
                shownBand = band;
                bandShown = true;
                shownClears = clears;
                shownVersion = version;
            }
        }

        ESP_LOGV(UNLOCK_TIMER_TAG, "Staying locked for %llu ms",
                 remainingTimeMs);

        // Wake before expiry; unsigned subtraction must not wrap for short locks.
        sleepDuration = remainingTimeMs > PSEUDO_SLEEP_TIMEOUT
                            ? remainingTimeMs - PSEUDO_SLEEP_TIMEOUT
                            : 1;
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }

    sleepDuration = 0;
}

void LKBX::startUnlockTimerTask(void *pvParameters) {
    // Everything the countdown allocates lives in runUnlockTimer and is
    // released when it returns. Keep this function free of objects that own
    // memory: vTaskDelete does not return, so they would never be destroyed.
    {
        // What the countdown sends is the timer's (services/eventLog). The
        // scope ends before the task does.
        eventLog::SourceScope timerSource(eventLog::EventSource::timer);
        runUnlockTimer(static_cast<LKBX *>(pvParameters));
    }

    // set the handle to null
    TaskHandles::unlockTimer = nullptr;

    // delete the task
    vTaskDelete(nullptr);
}

void LKBX::startUnlockTimer() {
    // A page being entered and restoreUnlockTimer can both get here.
    std::lock_guard<std::mutex> lock(unlockTimerStart);
    if (TaskHandles::unlockTimer != nullptr) {
        ESP_LOGW(UNLOCK_TIMER_TAG, "UnlockTimer already running");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating unlock timer task");
    startTaskWithRetry(startUnlockTimerTask, Tasks::unlockTimer, this,
                       &TaskHandles::unlockTimer);
}

// A locked timer needs its countdown task: it draws the time left, and at the
// end it releases a local timer, moves a session to Ready to unlock or lifts
// the emergency block. If the task could not be created when its page was
// entered (no free block of internal RAM for its stack), or ended just as the
// page was entered again, the box would stay on that page with nothing
// counting. So the task is started again here for as long as it is missing.
// Called from the activity log task.
void LKBX::restoreUnlockTimer() {
    const uint32_t now = millis();
    if (static_cast<uint32_t>(now - unlockTimerCheckedMs) < 2000) return;
    unlockTimerCheckedMs = now;

    const bool onCountdownPage =
        sm->is("locked.timer"_s) || sm->is("locked.ready"_s) ||
        sm->is("locked.ready.addTime"_s) || sm->is("locked.frozen"_s) ||
        sm->is("emergency.blocked"_s);
    // Lock menu pages keep the countdown when the session has a deadline.
    const bool missing =
        TaskHandles::unlockTimer == nullptr &&
        (onCountdownPage || (onLockMenuPage() && lockMenuNeedsCountdown()));
    // Two looks in a row, so a page that is just being entered starts its own
    // task first.
    if (!missing) {
        unlockTimerMissing = false;
        countdownNeedsWatch.store(false);
        return;
    }
    if (!unlockTimerMissing) {
        unlockTimerMissing = true;
        return;
    }

    ESP_LOGW(UNLOCK_TIMER_TAG, "The countdown task is not running; starting it");
    startUnlockTimer();
    // Still no room for it. The page stays without its time for now, but the
    // deadline must not: the delay task watches it until the task exists.
    if (TaskHandles::unlockTimer == nullptr &&
        !countdownNeedsWatch.exchange(true)) {
        ESP_LOGW(UNLOCK_TIMER_TAG,
                 "The countdown task still does not fit; the delay task "
                 "watches the deadline until it does");
    }
}

// The countdown task's work at the deadline, for as long as that task cannot
// be created (utils/countdownWatch.h): release a local timer, show Ready to
// unlock, end the emergency lockout. One look a second, from the delay task,
// which sends the event on its own stack as it does every Done.
void LKBX::serviceCountdownWatch() {
    if (!countdownNeedsWatch.load()) return;
    const uint32_t passMs = millis();
    if (static_cast<uint32_t>(passMs - countdownWatchedMs) < 1000) return;
    countdownWatchedMs = passMs;
    // The task exists after all: it does this itself.
    if (TaskHandles::unlockTimer != nullptr) return;

    CountdownView view;
    view.readyPage =
        sm->is("locked.ready"_s) || sm->is("locked.ready.addTime"_s);
    const bool countdownPage =
        view.readyPage || sm->is("locked.timer"_s) ||
        sm->is("locked.frozen"_s) || sm->is("emergency.blocked"_s) ||
        (onLockMenuPage() && lockMenuNeedsCountdown());
    if (!countdownPage) return;

    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) != pdTRUE) {
        return;
    }
    preferences.begin(Keys::base);
    view.lockout = preferences.getBool(Keys::Base::isEBlocked, false);
    if (view.lockout) {
        view.endMs = preferences.getULong64(Keys::Base::emergencyEnd, 0);
    }
    preferences.end();
    preferences.begin(Keys::session);
    // A lockout without an end of its own runs to the session's end, as on
    // the countdown task.
    if (!view.lockout || view.endMs == 0) {
        view.endMs = preferences.getULong64(Keys::Session::lockEnd, view.endMs);
    }
    view.frozen = freezeHoldsCountdown(
        preferences.getBool(Keys::Session::isFrozen, false));
    preferences.end();
    xSemaphoreGive(preferencesMutex);

    // The end of a local timer or a lockout moves with corrections of the
    // clock.
    if (processPendingLocalTimerClockCorrections()) return;

    struct timeval tv{};
    lockboxGetTimeOfDay(&tv, nullptr);
    view.nowMs = ((uint64_t)tv.tv_sec) * 1000 + ((uint64_t)tv.tv_usec) / 1000;

    // The countdown's own work, done here in its place (services/eventLog).
    eventLog::SourceScope timerSource(eventLog::EventSource::timer);
    switch (countdownDue(view)) {
        case CountdownDue::TIMER_EXPIRED:
            sm->process_event(TimerExpired{});
            break;
        case CountdownDue::LOCKOUT_OVER:
            sm->process_event(Unlock{});
            break;
        case CountdownDue::BACK_TO_COUNTDOWN:
            sm->process_event(LockTimer{});
            break;
        case CountdownDue::NOTHING:
        default:
            break;
    }
}

bool LKBX::onLockMenuPage() const {
    return sm->is("lockMenu"_s) || sm->is("lockMenu.sleep"_s) ||
#if LKBX_OWNER
           sm->is("lockMenu.pairing"_s) ||
#endif
           sm->is("lockMenu.vote"_s);
}

// Whether the lock menu must run the session's countdown. See
// utils/lockMenuCountdown.h.
bool LKBX::lockMenuNeedsCountdown() const {
    if (!isLockedTimer()) return false;
    return lockMenuCountsDown(true, isLocalPlay(), isReadyToUnlock());
}

void LKBX::calibrate() {
    if (TaskHandles::calibrate != nullptr) {
        ESP_LOGW(CALIBRATE_TAG, "Calibration task already running");
        return;
    }

    if (xTaskCreatePinnedToCore(
            calibrateTask, Tasks::calibrate.name, Tasks::calibrate.stackSize,
            this, Tasks::calibrate.priority, &TaskHandles::calibrate,
            Tasks::calibrate.core) != pdPASS) {
        ESP_LOGE(CALIBRATE_TAG, "Could not start calibration task");
    }
}

void LKBX::calibrateTask(void *pvParameters) {
    auto *plkbx = static_cast<LKBX *>(pvParameters);
    // Pin detection and motor travel must not hold the state-machine mutex:
    // BLE inputs need to finish even while calibration waits for the operator.
    plkbx->calibrateButton();
    if (plkbx->sm->process_event(ButtonCalibrated{})) {
        plkbx->motor.calibrate();
    }
    TaskHandles::calibrate = nullptr;
    vTaskDelete(nullptr);
}

void LKBX::calibrateButton() {
    bool pressed = false;
    // The press showed on the motor's pin, not on the button's.
    bool pressedOnMotorPin = false;

    // make Motor::A and Buttons::buttonEnter inputs
    pinMode(Pins::MOTOR::A, INPUT);
    pinMode(Pins::Buttons::buttonEnter, INPUT);

    int buttonInitialState = digitalRead(Pins::Buttons::buttonEnter);
    int motorInitialState = digitalRead(Pins::MOTOR::A);

    int buttonState;
    int motorState;
    // counting presses avoids false positives.
    int presses = 0;

    while (!pressed && presses < 10) {
        buttonState = digitalRead(Pins::Buttons::buttonEnter);
        motorState = digitalRead(Pins::MOTOR::A);

        if (buttonState != buttonInitialState) {
            // when asked to press the button, the button pin changed!
            // therefore, do not change.
            pressed = true;
            presses++;
            pressedOnMotorPin = false;
            ESP_LOGD(CALIBRATE_TAG, "Button Pin pressed, not switching pins");
        } else if (motorState != motorInitialState) {
            // When asked to press the button, the motor pin changed!
            // therefore, change the pins.
            pressed = true;
            presses++;
            pressedOnMotorPin = true;
            ESP_LOGD(CALIBRATE_TAG, "Motor Pin pressed, switching pins");
        }

        ESP_LOGD(CALIBRATE_TAG, "buttonState: %d, motorState: %d", buttonState,
                 motorState);

        vTaskDelay(250 / portTICK_PERIOD_MS);
    }

    // The two pins are where an earlier calibration put them (initPinConfig),
    // so the press says whether to keep them or to change them over.
    const bool swapped =
        calibration::judgeButton(Pins::isButtonSwapped(), pressedOnMotorPin);

    // get preferences and save this
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) == pdTRUE) {
        preferences.begin(Keys::base, false);
        preferences.putBool(Keys::Base::isButtonInverted, swapped);
        preferences.putBool(Keys::Base::isButtonCalibrated, true);
        preferences.end();
        xSemaphoreGive(preferencesMutex);
    }

    Pins::setButtonSwapped(swapped);

    pinMode(Pins::MOTOR::A, OUTPUT);
    pinMode(Pins::Buttons::buttonEnter, INPUT);
}
