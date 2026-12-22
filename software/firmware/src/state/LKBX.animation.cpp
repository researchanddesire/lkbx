#include "LKBX.h"

#include <Arduino.h>

#include "Fonts/FreeSans9pt7b.h"
#include "constants/menuPalette.h"
#include "ui/Animation.h"
#include "ui/bigIcons.h"
#include "ui/loadingSpinner.h"
#include "utils/clearDisplay.h"
#include "utils/psram.h"

#include <esp_heap_caps.h>

namespace {

    constexpr int kLockIconSize = Display::Icons::Big;
    constexpr int kLockX = Display::WIDTH / 2 - kLockIconSize / 2;
    constexpr int kLockY =
        Display::HEIGHT / 2 - kLockIconSize / 2 + Display::StatusbarHeight;
    // The first picture stands a little longer than the ones after it.
    constexpr uint32_t kLockFirstFrameMs = 150;
    constexpr uint32_t kLockFrameMs = 33;
    constexpr uint32_t kLockHoldPollMs = 100;

    void drawLocalPlayCaption(BufferedDisplay& display) {
        const char* word = Str::Overlay::LOCAL_PLAY;
        display.setFont(&FreeSans9pt7b);
        int16_t x1 = 0;
        int16_t y1 = 0;
        uint16_t w = 0;
        uint16_t h = 0;
        display.getTextBounds(word, 0, 0, &x1, &y1, &w, &h);
        display.setTextColor(MenuPalette::hint);
        display.setCursor((Display::WIDTH - w) / 2, Display::HEIGHT - 12);
        display.print(word);
    }

    void playLockAnimation(LKBX* lkbx) {
        int hueShiftAmount = 0;
        bool isLocalPlay = false;

        if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) ==
            pdTRUE) {
            preferences.begin(Keys::base);
            isLocalPlay = preferences.getBool(Keys::Base::isLocalPlay, false);
            hueShiftAmount = preferences.getInt(Keys::Base::hueShift, 0);
            preferences.end();
            xSemaphoreGive(preferencesMutex);
        }

        ESP_LOGD(LKBX_TAG, "hueShiftAmount: %d", hueShiftAmount);

        // The unlock at the end of a session's timer leaves the lock and the
        // local flag stored until its paddle is seen open
        // (utils/naturalUnlock.h). It is drawn as the unlock it is, as it was
        // while both were cleared before the motor moved.
        const bool endingSession =
            naturalUnlock::tracker.isOpening(lkbx->motor.lockId);
        if (endingSession) isLocalPlay = false;

        // Lock animation plays the frames forwards; unlock plays them in
        // reverse. Either way the last one drawn stays up.
        const bool animateAsLock = isLocked() && !endingSession;

        ui::TintedPicture tint;
        bool pageDrawn = false;
        auto show = [&](int index) {
            const uint16_t* padlock = tint.turned(
                lock_icons[index], kLockIconSize * kLockIconSize,
                hueShiftAmount);
            DisplayFrame frame(frameDiag::Part::LOCK_ANIMATION);
            if (!frame) return;
            if (!pageDrawn) clearScreen(lkbx->display);
            pageDrawn = true;
            lkbx->display.blit(kLockX, kLockY, padlock, kLockIconSize,
                               kLockIconSize);
            if (isLocalPlay) drawLocalPlayCaption(lkbx->display);
        };
        auto frameAt = [&](int step) {
            return animateAsLock ? step : lock_icons_length - 1 - step;
        };

        TickType_t wakeTime = xTaskGetTickCount();
        for (int step = 0;
             step < lock_icons_length && lkbx->sm->is("locking"_s); step++) {
            show(frameAt(step));
            vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(step == 0
                                                         ? kLockFirstFrameMs
                                                         : kLockFrameMs));
        }

        auto holds = [lkbx]() {
            return lkbx->sm->is("locking"_s) ||
                   lkbx->sm->is("locking.preflight"_s);
        };
        // Whatever cut the animation short, its end is what stays up.
        if (holds()) show(frameAt(lock_icons_length - 1));
        while (holds()) vTaskDelay(pdMS_TO_TICKS(kLockHoldPollMs));
    }

}  // namespace

void drawLockAnimationTask(void* pvParameters) {
    playLockAnimation(static_cast<LKBX*>(pvParameters));
    TaskHandles::drawLockAnim = nullptr;
    vTaskDelete(nullptr);
}

void LKBX::drawLockAnimation() {
    if (TaskHandles::drawLockAnim != nullptr) {
        ESP_LOGW(TASKDEBUG_TAG, "drawLockAnim task already running, skipping");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating draw lock animation task");
    // Only the animation: the delay task moves the box on to preflight.
    startTaskChecked(drawLockAnimationTask, Tasks::drawLockAnim, this,
                     &TaskHandles::drawLockAnim);
}

// ── Preflight loading animation ─────────────────────────────────────────────
// A single looping spinner with a dynamic caption underneath, shared across all
// init.preflight.* states. The spinner frames blit every tick; the caption is
// only redrawn when the text changes. QR screens call pauseLoadingAnimation()
// (which blocks until the task has parked) so they aren't overwritten.

namespace {

    constexpr int kLoadingFrameDelayMs = 67;
    constexpr int kLoadingSpinnerX =
        (Display::WIDTH - loading_spinner_width) / 2;
    constexpr int kLoadingSpinnerY = Display::StatusbarHeight + 8;
    constexpr int kLoadingCaptionY =
        kLoadingSpinnerY + loading_spinner_height + 6;
    constexpr int kLoadingCaptionH = Display::HEIGHT - kLoadingCaptionY;

    // Lifecycle/state flags driven by the LKBX helper methods below. volatile
    // because they are written from the state-machine task and read by the
    // loader.
    volatile bool sLoadingActive = false;
    volatile bool sLoadingPaused = false;
    volatile bool sLoadingPausedAck = false;
    volatile bool sLoadingTextDirty = false;
    const char* sLoadingText = "";

    // Call it inside a DisplayFrame.
    void drawLoadingCaption(BufferedDisplay& display, const char* text) {
        display.fillRect(0, kLoadingCaptionY, Display::WIDTH, kLoadingCaptionH,
                         Colors::black);
        if (text == nullptr || text[0] == '\0') {
            return;
        }
        display.setFont(&FreeSans9pt7b);
        display.setTextColor(Colors::white);

        int16_t x1 = 0;
        int16_t y1 = 0;
        uint16_t w = 0;
        uint16_t h = 0;
        display.getTextBounds(text, 0, 0, &x1, &y1, &w, &h);

        display.setCursor((Display::WIDTH - w) / 2,
                          kLoadingCaptionY + (kLoadingCaptionH + h) / 2);
        display.print(text);
    }

    void loadingAnimationTask(void* pvParameters) {
        auto* lkbx = static_cast<LKBX*>(pvParameters);

        const size_t scratchBytes =
            static_cast<size_t>(loading_spinner_pixels) * sizeof(uint16_t);
        uint16_t* scratch = static_cast<uint16_t*>(
            lockboxAllocPreferPsram(scratchBytes));
        if (scratch == nullptr) {
            ESP_LOGE(LKBX_TAG, "loading anim: scratch alloc failed");
            TaskHandles::loadingAnim = nullptr;
            vTaskDelete(nullptr);
            return;
        }

        int frameIndex = 0;
        bool needFullRedraw = true;
        TickType_t wakeTime = xTaskGetTickCount();

        while (sLoadingActive) {
            if (sLoadingPaused) {
                // Park: acknowledge so pauseLoadingAnimation() can return, and
                // arrange a full redraw whenever we resume.
                sLoadingPausedAck = true;
                needFullRedraw = true;
                vTaskDelay(50 / portTICK_PERIOD_MS);
                wakeTime = xTaskGetTickCount();
                continue;
            }

            const uint8_t* indices = static_cast<const uint8_t*>(
                pgm_read_ptr(&loading_spinner_frames[frameIndex]));
            ui::expandIndexedFrame(indices, loading_spinner_palette,
                                   loading_spinner_pixels, scratch);
            {
                // The page, the spinner and its caption are one picture.
                DisplayFrame frame(frameDiag::Part::SPINNER);
                if (frame) {
                    if (needFullRedraw) {
                        clearScreen(lkbx->display);
                        needFullRedraw = false;
                        sLoadingTextDirty = true;
                    }
                    lkbx->display.blit(kLoadingSpinnerX, kLoadingSpinnerY,
                                       scratch, loading_spinner_width,
                                       loading_spinner_height);
                    if (sLoadingTextDirty) {
                        sLoadingTextDirty = false;
                        drawLoadingCaption(lkbx->display, sLoadingText);
                    }
                }
            }

            frameIndex = (frameIndex + 1) % loading_spinner_frame_count;
            vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(kLoadingFrameDelayMs));
        }

        heap_caps_free(scratch);
        TaskHandles::loadingAnim = nullptr;
        vTaskDelete(nullptr);
    }

}  // namespace

void LKBX::drawLoadingAnimation() {
    if (TaskHandles::loadingAnim != nullptr) {
        ESP_LOGW(TASKDEBUG_TAG, "loadingAnim task already running, skipping");
        return;
    }

    sLoadingActive = true;
    sLoadingPaused = false;
    sLoadingPausedAck = false;
    sLoadingTextDirty = true;

    ESP_LOGD(TASKDEBUG_TAG, "Creating loading animation task");
    // Only the spinner: the preflight steps do not wait for it.
    startTaskChecked(loadingAnimationTask, Tasks::loadingAnim, this,
                     &TaskHandles::loadingAnim);
}

void LKBX::pauseLoadingAnimation() {
    if (TaskHandles::loadingAnim == nullptr) {
        return;
    }

    sLoadingPausedAck = false;
    sLoadingPaused = true;

    // Block until the loader has parked so the caller's draw isn't overwritten.
    for (int i = 0; i < 60 && !sLoadingPausedAck; i++) {
        vTaskDelay(5 / portTICK_PERIOD_MS);
    }
}

void LKBX::playLoadingAnimation() {
    sLoadingPausedAck = false;
    sLoadingTextDirty = true;
    sLoadingPaused = false;
}

void LKBX::setLoadingText(const char* text) {
    sLoadingText = text;
    sLoadingTextDirty = true;
    playLoadingAnimation();
}

void LKBX::stopLoadingAnimation() {
    if (TaskHandles::loadingAnim == nullptr) {
        return;
    }

    sLoadingActive = false;

    // Join: wait for the task to self-delete and clear its handle before the
    // next screen (lock animation, OTA loader, etc.) takes over the display.
    for (int i = 0; i < 100 && TaskHandles::loadingAnim != nullptr; i++) {
        vTaskDelay(5 / portTICK_PERIOD_MS);
    }
}
