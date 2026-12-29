#include "utils/trustedClock.h"
#include "LKBX.h"

#include "Fonts/FreeSans9pt7b.h"
#include "services/doze.h"
#include "services/serverOnline.h"
#include "ui/Animation.h"
#include "ui/breakEndText.h"
#include "utils/breakTiming.h"
#include "utils/chasterAsk.h"
#include "utils/clearDisplay.h"

static constexpr int kBreakCanvasWidth = 170;  // Display::WIDTH - 150
static constexpr int kBreakCanvasHeight = 72;

// How often a break is stamped with the time it was last seen
// (session/breakLast). Every stamp is a write to flash, which stops both cores
// for a moment. It was made on every pass, four times a second. A box that
// loses power on a break now counts the wait for the next break from up to
// this long too early.
static constexpr uint32_t kBreakStampMs = 5000;

// The box has left the break page: the break ended now. Only for a lock that
// still stands, so a session that has been cleared stays empty.
static void stampBreakEnd() {
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) != pdTRUE)
        return;
    preferences.begin(Keys::base, true);
    const bool locked = preferences.getBool(Keys::Base::isLocked, false);
    preferences.end();
    if (locked) {
        struct timeval tv{};
        lockboxGetTimeOfDay(&tv, nullptr);
        preferences.begin(Keys::session, false);
        preferences.putULong64(
            Keys::Session::breakLast,
            uint64_t(tv.tv_sec) * 1000 + uint64_t(tv.tv_usec) / 1000);
        preferences.end();
    }
    xSemaphoreGive(preferencesMutex);
}

// When the break that opens the box now began (utils/breakTiming.h). The
// caller holds the preferences with the session namespace open.
static uint64_t newBreakStartLocked(uint64_t now) {
    // The dashboard knows nothing of the breaks of an owner's session, which
    // count from the box's own opening (services/ownerSession.h).
    const uint64_t reported = preferences.isKey(Keys::Session::ownerApp)
                                  ? 0
                                  : reportedBreakStart();
    const uint64_t start = breakOpenedAt(
        reported, preferences.getULong64(Keys::Session::breakLast, 0),
        preferences.getULong64(Keys::Session::breakMax, 0), now);
    if (start != now) {
        ESP_LOGI(BREAK_TIMER_TAG,
                 "This break began %llu s before the box opened; counting "
                 "from there",
                 (now - start) / 1000);
    }
    return start;
}

// A break begins. The session's namespace is open. What the box remembers of a
// break it lost its clock on is not this one's (utils/ownerSession.h).
static void storeBreakStart(uint64_t startMs) {
    if (lockbox::security::kOwnerControlEnabled) {
        for (const char *key :
             {Keys::Session::breakUsed, Keys::Session::breakFrom}) {
            if (preferences.isKey(key)) preferences.remove(key);
        }
    }
    preferences.putULong64(Keys::Session::breakStart, startMs);
    preferences.putBool(Keys::Session::isActiveBreak, true);
}

// When the wearer may take the next break, on a box that lost its clock since
// the last one (utils/ownerSession.h). 0 when the stored times say it. The
// session's namespace is open.
static uint64_t storedBreakFrom() {
    if (!lockbox::security::kOwnerControlEnabled) return 0;
    return preferences.getULong64(Keys::Session::breakFrom, 0);
}

// The break page's work. Its strings are freed when it returns; declared in
// the task function they never would be, because vTaskDelete does not return
// (see LKBX::runUnlockTimer).
static void runBreakTimer(LKBX *plkbx) {
    auto isInCorrectState = [](LKBX *lkbx) {
        // Add any states that you want to support here.
        return lkbx->sm->is("locked.break"_s);
    };

    // On Entry set the breakLast to now.

    uint64_t currentDatetimeMs;
    struct timeval tv{};
    lockboxGetTimeOfDay(&tv, nullptr);
    currentDatetimeMs =
        ((uint64_t)tv.tv_sec) * 1000 + ((uint64_t)tv.tv_usec) / 1000;
    uint64_t breakStart = 0;
    uint64_t breakMax = 0;
    uint64_t lockEnd = 0;
    int64_t timeRemaining = 0;
    // On a Chaster session the box's own deadline ends nothing: Chaster, the
    // keyholder or the wearer ends the break.
    bool chasterControlled = false;
    // The end of a session of the box's owner was made on the box's own clock
    // and holds without the dashboard's time (services/ownerSession.h).
    bool ownersSession = false;

    // Whether the break page is still up. Read before the preferences are
    // taken, so this task never waits on the state machine while holding
    // them.
    const bool onBreakPage = isInCorrectState(plkbx);

    // Check if we're resuming from a previous break (after wake-up from sleep)
    // or starting a new break.
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::session, false);
        bool wasActiveBreak =
            preferences.getBool(Keys::Session::isActiveBreak, false);
        uint64_t savedBreakStart =
            preferences.getULong64(Keys::Session::breakStart, 0);
        breakMax = preferences.getBreakLength();
        lockEnd = preferences.getULong64(Keys::Session::lockEnd, 0);
        chasterControlled =
            preferences.getBool(Keys::Session::chasterControlled, false);

        // Resume a previously-started break regardless of whether its window has
        // already elapsed. If it's late, timeRemaining goes negative below and the
        // "you are over your break" screen renders. (Previously this also required
        // `now < breakStart + breakMax`, which reset a slept-through break to the
        // full time -- the same stale check removed from isOnActiveBreak in
        // 3649fb9.)
        if (shouldResumeBreak(wasActiveBreak, savedBreakStart)) {
            breakStart = savedBreakStart;
            ESP_LOGD(BREAK_TIMER_TAG, "Resuming break from %llu", breakStart);
        } else if (onBreakPage) {
            // Start new break - persist the start time and set active flag
            breakStart = newBreakStartLocked(currentDatetimeMs);
            storeBreakStart(breakStart);
            ESP_LOGD(BREAK_TIMER_TAG, "Starting new break at %llu", breakStart);
        } else {
            // The break page was left before this task ran, and leaving it
            // removed the break's record. Writing one now would leave a
            // record with no break, which the next restart would resume.
            breakStart = currentDatetimeMs;
        }
        preferences.end();
        ownersSession = ownerSession::holdsLocked();
        xSemaphoreGive(preferencesMutex);
    }

    if (breakStart == 0 && onBreakPage) {
        breakStart = currentDatetimeMs;
        ESP_LOGW(BREAK_TIMER_TAG, "breakStart was 0 after init, using %llu",
                 breakStart);
        if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) ==
            pdTRUE) {
            preferences.begin(Keys::session, false);
            storeBreakStart(breakStart);
            preferences.end();
            xSemaphoreGive(preferencesMutex);
        }
    }

    // Expiry ends a normal break by re-locking into Ready to unlock. A pending
    // dashboard break-end request still waits for the wearer's acceptance.
    if (breakEndsAtLockWindow(chasterControlled, isTimeSynced || ownersSession,
                              lockEnd, currentDatetimeMs) &&
        plkbx->sm->process_event(TimerExpired{})) {
        ESP_LOGW(BREAK_TIMER_TAG,
                 "Lock window ended (lockEnd=%llu) -- ready to unlock",
                 lockEnd);
        return;
    }

    ui::TextCanvas breakCanvas(kBreakCanvasWidth, kBreakCanvasHeight);
    // What is on the screen: the line, its colour, which of the two pages it
    // is on, and how often a page had been cleared by then.
    char shownText[64] = "";
    uint16_t shownColor = 0;
    bool shownOnRequest = false;
    uint32_t shownClears = 0;
    bool stamped = false;
    uint32_t stampedAt = 0;
    bool breakMissed = false;
    bool breakEnded = false;
    bool pageDrawn = false;
    bool endRequested = false;
    String displayedRequester;

    while (isInCorrectState(plkbx)) {
        // The times of an owner's session follow the clock when it is set.
        if (ownersSession) processPendingLocalTimerClockCorrections();

        // update the current time.
        lockboxGetTimeOfDay(&tv, nullptr);
        currentDatetimeMs =
            ((uint64_t)tv.tv_sec) * 1000 + ((uint64_t)tv.tv_usec) / 1000;

        // Each cycle, pull the break max (this could change!), and every few
        // seconds stamp the break.
        if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) ==
            pdTRUE) {
            preferences.begin(Keys::session, false);
            if (!stamped || uint32_t(millis() - stampedAt) >= kBreakStampMs) {
                preferences.putULong64(Keys::Session::breakLast,
                                       currentDatetimeMs);
                stamped = true;
                stampedAt = millis();
            }
            breakMax = preferences.getBreakLength();
            //            breakMax = 1000 * 30;  // 30 seconds.
            if (ownersSession) {
                // Gone for a moment before the page is, when the break ends.
                const uint64_t stored =
                    preferences.getULong64(Keys::Session::breakStart, 0);
                if (stored != 0) breakStart = stored;
            }
            lockEnd = preferences.getULong64(Keys::Session::lockEnd, 0);
            chasterControlled =
                preferences.getBool(Keys::Session::chasterControlled, false);
            const bool requested = preferences.getString(Keys::Session::lockState, "") == Str::Protocol::BREAK_ENDING;
            String requestedBy = preferences.getString(Keys::Session::requestedBy, "");
            if (requestedBy.isEmpty()) requestedBy = "Your dashboard";
            preferences.end();
            ownersSession = ownerSession::holdsLocked();
            xSemaphoreGive(preferencesMutex);
            if (!pageDrawn || requested != endRequested ||
                (requested && requestedBy != displayedRequester)) {
                if (requested) {
                    plkbx->drawBreakEndRequest(requestedBy);
                } else {
                    plkbx->drawQRCode(Str::Screen::ON_BREAK_TITLE, Str::Screen::EMPTY,
                                      Str::Url::DOCS_TAKE_A_BREAK, Str::Label::INFO,
                                      {Str::Action::END_BREAK, true}, Action{.visible = false});
                }
                pageDrawn = true;
                displayedRequester = requestedBy;
            }
            endRequested = requested;
        }

        // The clock was set a moment ago, and the times have not followed yet.
        if (ownersSession &&
            !ownerSession::sameClock(breakStart, currentDatetimeMs)) {
            vTaskDelay(250 / portTICK_PERIOD_MS);
            continue;
        }

        if (breakEndsAtLockWindow(chasterControlled,
                                  isTimeSynced || ownersSession, lockEnd,
                                  currentDatetimeMs) &&
            plkbx->sm->process_event(TimerExpired{})) {
            ESP_LOGW(BREAK_TIMER_TAG,
                     "Lock window ended mid-break (lockEnd=%llu) -- ready to unlock",
                     lockEnd);
            break;
        }

        timeRemaining =
            breakTimeRemaining(breakStart, breakMax, currentDatetimeMs);

        // Break window ended — notify server, show late UI briefly, then
        // re-lock.
        const BreakExpiry expiry =
            breakExpiryStep(timeRemaining, breakMissed, endRequested);
        char breakMsg[64];
        uint16_t breakColor = Colors::white;
        if (timeRemaining <= 0) {
            if (expiry.reportMissed) {
                plkbx->sendMessage(Str::Protocol::BREAK_MISSED);
                breakMissed = true;
            }
            uint64_t lateMs = 0;
            if (timeRemaining < 0) {
                lateMs = (uint64_t)(-timeRemaining);
                // Corrupt/missing breakStart produced absurd values — clamp for
                // display.
                if (lateMs > currentDatetimeMs) {
                    lateMs = currentDatetimeMs;
                }
            }

            breakColor = Colors::red;
            snprintf(breakMsg, sizeof(breakMsg), "%s%s",
                     Str::Screen::BREAK_LATE_PREFIX, formatTimeString(lateMs));

            if (!breakEnded && expiry.endBreak) {
                ESP_LOGI(BREAK_TIMER_TAG,
                         "Break expired (late by %llu ms), ending break",
                         lateMs);
                breakEnded = plkbx->sm->process_event(
                    Error{.error = ErrorT::BREAK_OVER});
            }
        } else {
            snprintf(breakMsg, sizeof(breakMsg), "%s%s",
                     Str::Screen::BREAK_ENDS_PREFIX,
                     formatTimeString((uint64_t)timeRemaining));
        }

        // The line changes once a second. It is written again when it reads
        // differently, or when a page drawn since has wiped it.
        const bool lineChanged =
            strcmp(breakMsg, shownText) != 0 || breakColor != shownColor ||
            endRequested != shownOnRequest ||
            screenClears.load(std::memory_order_relaxed) != shownClears;
        if (lineChanged && breakCanvas.ready()) {
            breakCanvas.fillScreen(0);
            breakCanvas.setTextColor(1);
            breakCanvas.setFont(&FreeSans9pt7b);
            wrapText(breakCanvas, breakMsg);

            DisplayFrame frame(frameDiag::Part::BREAK_TIME);
            if (frame && isInCorrectState(plkbx)) {
                plkbx->display.drawBitmap(
                    Display::Padding::P2,
                    endRequested ? breakEndText::COUNTDOWN_ROW : 92,
                    breakCanvas.getBuffer(), kBreakCanvasWidth,
                    endRequested ? breakEndText::COUNTDOWN_HEIGHT
                                 : kBreakCanvasHeight,
                    breakColor, Colors::black);
                strlcpy(shownText, breakMsg, sizeof(shownText));
                shownColor = breakColor;
                shownOnRequest = endRequested;
                shownClears = screenClears.load(std::memory_order_relaxed);
            }
        }

        if (!breakEnded) {
            ESP_LOGD(BREAK_TIMER_TAG, "Time remaining: %lld ms", timeRemaining);
        }

        if (breakEnded) {
            break;
        }

        doze::pause(250);
    }

    if (stamped) stampBreakEnd();
}

void startBreakTimerTask(void *pvParameters) {
    {
        // The end of a break this task sends is the break timer's
        // (services/eventLog). The scope ends before the task does.
        eventLog::SourceScope timerSource(eventLog::EventSource::timer);
        runBreakTimer(static_cast<LKBX *>(pvParameters));
    }
    TaskHandles::breakTimer = nullptr;
    vTaskDelete(nullptr);
}

void LKBX::startBreakTimer() {
    if (TaskHandles::breakTimer != nullptr) {
        ESP_LOGW(TASKDEBUG_TAG, "Break timer task already running, skipping");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating break timer task");

    // Write break flag synchronously BEFORE spawning task to avoid race
    // condition. If device sleeps/crashes before task runs, flag must already
    // be persisted.
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::session, false);
        bool wasActiveBreak =
            preferences.getBool(Keys::Session::isActiveBreak, false);
        if (!wasActiveBreak) {
            preferences.putBool(Keys::Session::breakEndAccepted, false);
            uint64_t now = 0;
            struct timeval tv{};
            lockboxGetTimeOfDay(&tv, nullptr);
            now = ((uint64_t)tv.tv_sec) * 1000 + ((uint64_t)tv.tv_usec) / 1000;

            storeBreakStart(newBreakStartLocked(now));
            ESP_LOGD(TASKDEBUG_TAG, "Break flag set synchronously at %llu",
                     now);
        }
        preferences.end();
        xSemaphoreGive(preferencesMutex);
    }

    // Without the task the break page never draws and the break never ends
    // by itself. The box is open meanwhile; End Break still re-locks it.
    startTaskWithRetry(startBreakTimerTask, Tasks::breakTimer, this,
                       &TaskHandles::breakTimer);
}

// The dashboard says the session is locked while the box stands open on a
// break (serverMissedBreak in utils/lockReportReconcile.h). Report the break
// again. The dashboard then records it, or asks the wearer to end it when
// Chaster has closed the opening by now. Asked wherever the dashboard's word
// arrives while the box is running; a box that starts reports the break it
// resumes from the break page itself.
void LKBX::repeatUnheardBreak(const SyncOutcome &outcome) {
    if (!outcome.serverMissedBreak || !isOnActiveBreak()) return;
    ESP_LOGW(MQTT_TAG,
             "Server has no record of the break this box is on, re-reporting");
    sendMessage(Str::Protocol::BREAK);
}

void LKBX::checkBreakCooldown() {
    if (sm->is("locked.breakCooldown"_s) &&
        uint32_t(millis() - breakCooldownUpdatedMs) >= 1000) {
        // Dispatch through the state machine so an exited page cannot redraw
        // over the next screen while another task handles a button or offer.
        sm->process_event(Error{.error = ErrorT::TOO_SOON_FOR_BREAK});
    }
}

void LKBX::drawBreakCooldown(bool initial) {
    breakCooldownUpdatedMs = millis();
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) != pdTRUE) return;
    preferences.begin(Keys::session);
    const uint64_t breakReg = preferences.getULong64(Keys::Session::breakReg, 0);
    const uint64_t breakLast = preferences.getULong64(Keys::Session::breakLast, 0);
    const uint64_t lockStart = preferences.getULong64(Keys::Session::lockStart, 0);
    const uint64_t breakFrom = storedBreakFrom();
    preferences.end();
    xSemaphoreGive(preferencesMutex);

    struct timeval tv{};
    lockboxGetTimeOfDay(&tv, nullptr);
    const uint64_t now = uint64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
    const uint64_t remaining = breakCooldownRemaining(breakLast, lockStart, breakReg, now, breakFrom);
    if (remaining == 0) {
        sm->process_event(Done{});
        return;
    }

    // Round up so the countdown never says zero before a break is available.
    const String timeToWait = formatTimeString(((remaining + 999) / 1000) * 1000);
    drawQRCode(Str::Screen::BREAK_TOO_SOON_TITLE,
               String(Str::Screen::BREAK_TOO_SOON_DESC_PRE) + timeToWait +
                   Str::Screen::BREAK_TOO_SOON_DESC_POST,
               Str::Url::DOCS_TAKE_A_BREAK, Str::Label::INFO,
               continueAction, backAction, !initial);
}

void LKBX::startBreakPreflight() const {
    // Are breaks enabled? May the wearer start one? When did the last one end?

    bool isBreak = false;
    bool keyholderOnly = false;
    uint64_t breakLast = 0;
    uint64_t lockStart = 0;
    uint64_t breakReg = 0;
    uint64_t breakFrom = 0;
    uint64_t currentDatetimeMs;
    struct timeval tv{};
    lockboxGetTimeOfDay(&tv, nullptr);
    currentDatetimeMs =
        ((uint64_t)tv.tv_sec) * 1000 + ((uint64_t)tv.tv_usec) / 1000;

    // get prefs
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::session);
        isBreak = preferences.getBool(Keys::Session::isBreak,
                                      kBreakAllowedWhenUnset);
        keyholderOnly =
            preferences.getBool(Keys::Session::breakKeyholderOnly, false);
        breakLast = preferences.getULong64(Keys::Session::breakLast, 0);
        lockStart = preferences.getULong64(Keys::Session::lockStart, 0);
        breakReg = preferences.getULong64(Keys::Session::breakReg, 0);
        breakFrom = storedBreakFrom();
        preferences.end();
        xSemaphoreGive(preferencesMutex);
    }

    switch (evaluateBreakPreflight(isBreak, keyholderOnly, breakLast, lockStart,
                                   breakReg, currentDatetimeMs, breakFrom)) {
        case BreakPreflight::NOT_ENABLED:
            sm->process_event(Error{.error = ErrorT::BREAK_NOT_ENABLED});
            return;
        case BreakPreflight::KEYHOLDER_ONLY:
            sm->process_event(Error{.error = ErrorT::BREAK_KEYHOLDER_ONLY});
            return;
        case BreakPreflight::TOO_SOON:
            sm->process_event(Error{.error = ErrorT::TOO_SOON_FOR_BREAK});
            return;
        case BreakPreflight::ALLOWED:
            break;
    }

    // Chaster decides a break on a session it controls. The box's own rules
    // passed, so ask the dashboard; it opens only on a granted answer.
    if (isChasterSession()) {
        sm->process_event(Error{.error = ErrorT::ASK_CHASTER});
        return;
    }

    sm->process_event(Break{});
}
