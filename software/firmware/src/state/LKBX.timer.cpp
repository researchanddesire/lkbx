#include "LKBX.h"

#include "LockboxDuration.h"

#include "Fonts/FreeSans9pt7b.h"
#include "services/doze.h"
#include "utils/timerDialLabel.h"

namespace {

// The dial with its label, in the middle of the page.
constexpr int kDialSize = 128;
constexpr int kDialLeft = Display::WIDTH / 2 - kDialSize / 2;
constexpr int kDialTop =
    Display::HEIGHT / 2 - kDialSize / 2 + Display::StatusbarHeight;

// How often the dial is looked at. A turn is on the screen about this long
// after the hand made it, and what is on the screen is what a press locks for.
constexpr uint32_t kDialPollMs = 15;
// The pause after a picture (LKBX.menu.cpp).
constexpr uint32_t kAfterPictureMs = 5;

}  // namespace

static void drawArc(Adafruit_GFX &gfx, int rawSteps, int value, int min,
                    int max) {
    const int RADIUS = 64;
    const int INNER_RADIUS = 54;
    const int CENTER_X = 64;
    const int CENTER_Y = 64;

    float percent = map(value, min, max, 0, 100);

    // Set the max steps to 90 and min steps to 2
    int steps = constrain(rawSteps, 2, 45);

    int activeSteps = round(steps * (percent / 100.0));

    for (int i = 0; i < steps; i++) {
        // Start from PI (left side) and go to 0 (right side)
        float angle = PI - (i * (180.0 / (steps - 1)) * (PI / 180.0));
        int x1 = CENTER_X + cos(angle) * INNER_RADIUS;
        int y1 = CENTER_Y - sin(angle) * INNER_RADIUS;
        int x2 = CENTER_X + cos(angle) * RADIUS;
        int y2 = CENTER_Y - sin(angle) * RADIUS;

        uint16_t color = (i <= activeSteps) ? ST77XX_GREEN : Colors::bgGray900;
        gfx.drawLine(kDialLeft + x1, kDialTop + y1, kDialLeft + x2,
                     kDialTop + y2, color);
    }
}

const int offsetMinutes = 1;
const int offsetHours = 2;
const int offsetDays = 1;
const int offsetWeeks = 4;
const int offsetMonths = 2;
const int offsetYears = 1;

const int maxSeconds = 120;
const int maxMinutes = maxSeconds + 120 - offsetMinutes;
const int maxHours = maxMinutes + 24 - offsetHours;
const int maxDays = maxHours + 30 - offsetDays;
const int maxWeeks = maxDays + 8 - offsetWeeks;
const int maxMonths = maxWeeks + 12 - offsetMonths;
const int maxYears = maxMonths + 1000 - offsetYears;

// The timer page's work, until the page is left.
static void runTimerConfig(LKBX *lkbx) {
    // The title and hints at once, then the dial. The page this visit asked
    // for (TimerPage::REDRAW) is then up, and the loop below only adds the
    // dial to it. If the display was busy, the loop draws the whole page
    // instead.
    if (lkbx->drawTimerFrame()) {
        LKBX::TimerPage expected = LKBX::TimerPage::REDRAW;
        lkbx->timerPage.compare_exchange_strong(expected,
                                                LKBX::TimerPage::DIAL);
    }

    auto isInCorrectState = [](LKBX *lkbx) { return lkbx->sm->is("timer"_s); };

    bool isFirstRun = true;
    int lastEncoderValue = 0;

    // 10 minutes, written in ms.
    uint64_t duration = 600000;
    char durationString[24];
    strncpy(durationString, Str::Screen::TIMER_DEFAULT, sizeof(durationString));

    while (isInCorrectState(lkbx)) {
        // If we're sleeping, don't draw anything. The idle task watches the
        // dial then, and turns the screen on again.
        if (idleState != IdleState::NOT_IDLE) {
            doze::pause(kDialPollMs);
            continue;
        }

        int encoderValue =
            constrain(maxYears - lkbx->encoder.readEncoder(), 30, maxYears);

        // The page was entered again while this task was still running, or
        // a notice was drawn over the dial: paint the whole page again, its
        // title and hints included. A notice stays up until the dial is
        // turned.
        const LKBX::TimerPage shown = lkbx->timerPage.load();
        const bool turned = encoderValue != lastEncoderValue;
        if (shown == LKBX::TimerPage::REDRAW ||
            (shown == LKBX::TimerPage::NOTICE && turned)) {
            if (!lkbx->drawTimerFrame()) {
                // The display was busy: try again rather than leave the
                // page without its title and hints.
                vTaskDelay(pdMS_TO_TICKS(kDialPollMs));
                continue;
            }
            lkbx->timerPage.store(LKBX::TimerPage::DIAL);
            isFirstRun = true;
        }

        if (!isFirstRun && !turned) {
            vTaskDelay(pdMS_TO_TICKS(kDialPollMs));
            continue;
        }

        // the first 120 ticks are in units of seconds,
        // the next 120 ticks are in units of minutes,
        // then next 22 ticks are in units of hours,
        // the next 30 ticks are in units of days.
        // the next 52 ticks are in units of weeks.
        // the next 12 ticks are in units of months.
        // all the remaining ticks are in units of years.
        using lockbox::security::DurationUnit;
        using lockbox::security::durationMilliseconds;
        int count = 0;
        DurationUnit unit = DurationUnit::Seconds;
        // The first and last tick of the unit the dial is in.
        int first = 0;
        int last = maxSeconds;
        // The arc starts at 30 seconds, the shortest lock.
        int arcFrom = 30;
        if (encoderValue < maxSeconds) {
            count = encoderValue;
        } else if (encoderValue < maxMinutes) {
            count = encoderValue - maxSeconds + offsetMinutes;
            unit = DurationUnit::Minutes;
            arcFrom = first = maxSeconds;
            last = maxMinutes;
        } else if (encoderValue < maxHours) {
            count = encoderValue - maxMinutes + offsetHours;
            unit = DurationUnit::Hours;
            arcFrom = first = maxMinutes;
            last = maxHours;
        } else if (encoderValue < maxDays) {
            count = encoderValue - maxHours + offsetDays;
            unit = DurationUnit::Days;
            arcFrom = first = maxHours;
            last = maxDays;
        } else if (encoderValue < maxWeeks) {
            count = encoderValue - maxDays + offsetWeeks;
            unit = DurationUnit::Weeks;
            arcFrom = first = maxDays;
            last = maxWeeks;
        } else if (encoderValue < maxMonths) {
            count = encoderValue - maxWeeks + offsetMonths;
            unit = DurationUnit::Months;
            arcFrom = first = maxWeeks;
            last = maxMonths;
        } else {
            count = encoderValue - maxMonths + offsetYears;
            unit = DurationUnit::Years;
            arcFrom = first = maxMonths;
            last = maxYears;
        }
        const bool validDuration = durationMilliseconds(count, unit, duration);
        timerDial::formatLabel(durationString, sizeof(durationString), count, unit);

        if (!validDuration) {
            ESP_LOGW(TIMER_TAG, "Rejected invalid timer duration");
            vTaskDelay(100 / portTICK_PERIOD_MS);
            continue;
        }

        {
            DisplayFrame frame(frameDiag::Part::DIAL);
            if (!frame) {
                // The display was busy. The page still holds the duration it
                // shows; the turn is drawn, and counts, on the next pass.
                vTaskDelay(pdMS_TO_TICKS(kDialPollMs));
                continue;
            }
            // Looked at again with the display held: a dial must not land on
            // the page that has replaced this one meanwhile.
            if (!isInCorrectState(lkbx)) break;

            Adafruit_GFX &gfx = lkbx->display;
            gfx.fillRect(kDialLeft, kDialTop, kDialSize, kDialSize,
                         ST77XX_BLACK);
            drawArc(gfx, last - first, encoderValue, arcFrom, last);

            int16_t x1, y1;
            uint16_t w, h;
            gfx.setFont(&FreeSans9pt7b);
            gfx.setTextColor(ST77XX_WHITE);
            gfx.getTextBounds(durationString, 0, 0, &x1, &y1, &w, &h);
            gfx.setCursor(kDialLeft + (kDialSize - w) / 2, kDialTop + 110);
            gfx.print(durationString);
        }

        lkbx->duration = duration;

        lastEncoderValue = encoderValue;
        isFirstRun = false;

        vTaskDelay(pdMS_TO_TICKS(kAfterPictureMs));
    }
}

static void drawTimerConfigTask(void *pvParameters) {
    runTimerConfig(static_cast<LKBX *>(pvParameters));

    TaskHandles::timerConfig = nullptr;
    vTaskDelete(nullptr);
}

// The timer page could not be drawn, or the timer's end could not be saved.
// Nothing is locked: whatever duration the page held no longer counts, so a
// second press cannot lock for a duration that is not on the screen.
void LKBX::drawTimerUnavailable() {
    duration = 0;
    timerPage.store(TimerPage::NOTICE);
    drawNotice(Str::Screen::TIMER_UNAVAILABLE_TITLE,
               Str::Screen::TIMER_UNAVAILABLE_DESC, Action{.visible = false},
               backAction);
}

void LKBX::drawTimerConfig() {
    // Only a duration this visit to the page has put on the screen may be
    // locked for. The dial task sets it when it draws.
    duration = 0;
    timerPage.store(TimerPage::REDRAW);

    encoder.setAcceleration(100);
    encoder.setBoundaries(30, maxYears, false);
    encoder.setEncoderValue(maxYears - 120);

    if (TaskHandles::timerConfig != nullptr) {
        // The task of the previous visit has not ended yet: it repaints the
        // page for this one (TimerPage::REDRAW).
        ESP_LOGW(TIMER_TAG, "Timer config task already running, reusing it");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating timer config task");
    if (!startTaskWithRetry(drawTimerConfigTask, Tasks::timerConfig, this,
                            &TaskHandles::timerConfig)) {
        // Without the task the page would stay blank and hold no duration.
        ESP_LOGE(TIMER_TAG, "Could not start the timer page");
        drawTimerUnavailable();
    }
}
