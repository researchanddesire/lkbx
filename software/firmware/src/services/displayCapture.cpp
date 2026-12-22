#ifdef VERSIONDEV
// Development-only USB screen capture: a copy of the picture the panel shows
// (services/bufferedDisplay.h). It covers every way of drawing, because
// everything that reaches the panel goes through that picture.
#include <esp_heap_caps.h>

#include <cstring>

#include "display.h"
#include "screenCaptureProtocol.h"

namespace {
constexpr int kWidth = Display::WIDTH;
constexpr int kHeight = Display::HEIGHT;
constexpr size_t kBytes = kWidth * kHeight * sizeof(uint16_t);

void* copyScreen(const char*& error) {
    // The console sends slowly, so it works on a copy it frees itself.
    auto* copy = heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (copy == nullptr) {
        error = "no_memory";
        return nullptr;
    }
    if (!displayMutex ||
        xSemaphoreTake(displayMutex, pdMS_TO_TICKS(1000)) != pdTRUE) {
        heap_caps_free(copy);
        error = "busy";
        return nullptr;
    }
    const uint16_t* shown = display.shown();
    if (shown != nullptr) memcpy(copy, shown, kBytes);
    xSemaphoreGive(displayMutex);
    if (shown == nullptr) {
        heap_caps_free(copy);
        error = "no_memory";
        return nullptr;
    }
    return copy;
}

uint16_t pixel(const void* copy, int x, int y) {
    return static_cast<const uint16_t*>(copy)[y * kWidth + x];
}

const screenCapture::Source source{"LKBX", kWidth, kHeight, copyScreen, pixel};
}  // namespace

void startScreenCaptureConsole() { screenCapture::start(source); }
#endif
