#include "bufferedDisplay.h"

#include <esp_heap_caps.h>
#include <esp_log.h>

#include "constants/LogTags.h"
#include "utils/psram.h"

void BufferedDisplay::beginBuffer() {
    if (frame_.ready() || !lockboxPsramAvailable()) return;
    const size_t bytes = FrameBuffer::memoryBytes(width(), height());
    void *memory =
        heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!frame_.begin(memory, width(), height())) {
        heap_caps_free(memory);
        ESP_LOGE(DISPLAY_TAG,
                 "No %u bytes of PSRAM for the screen's picture; drawing "
                 "straight to the panel",
                 static_cast<unsigned>(bytes));
    }
}

const uint16_t *BufferedDisplay::shown() const {
    return frame_.ready() ? frame_.sentPicture() : nullptr;
}

void BufferedDisplay::open() {
    open_ = true;
    sentDirectly_ = false;
    if (whole_.exchange(false)) frame_.invalidate();
}

#if LKBX_BLUETOOTH_ONLY
void BufferedDisplay::setPanelAsleep(bool asleep) {
    enableSleep(asleep);
    panelAsleep_ = asleep;
}
#endif

bool BufferedDisplay::send() {
    open_ = false;
    bool any = sentDirectly_;
    if (!frame_.ready()) return any;
#if LKBX_BLUETOOTH_ONLY
    if (panelAsleep_) return any;
#endif
    FrameBuffer::Slice slice;
    for (auto next = frame_.nextSlice(slice); next != FrameBuffer::Next::Done;
         next = frame_.nextSlice(slice)) {
        if (next != FrameBuffer::Next::Send) continue;
        sendBlock(slice.x, slice.y, slice.w, slice.h, slice.pixels,
                  slice.stride);
        any = true;
    }
    return any;
}

void BufferedDisplay::sendBlock(int x, int y, int w, int h,
                                const uint16_t *pixels, int stride) {
    // One address window for the block. Adafruit_GFX::drawRGBBitmap opens one
    // for every pixel: ~189 ms for a 120 x 120 picture instead of ~7 ms.
    Adafruit_ST7789::startWrite();
    setAddrWindow(x, y, w, h);
    // writePixels does not change what it sends; it only lacks the const.
    auto *source = const_cast<uint16_t *>(pixels);
    if (stride == w) {
        writePixels(source, static_cast<uint32_t>(w) * h);
    } else {
        for (int row = 0; row < h; ++row) writePixels(source + row * stride, w);
    }
    Adafruit_ST7789::endWrite();
}

bool BufferedDisplay::keep(int x, int y, int w, int h, uint16_t color) {
    if (!frame_.ready()) {
        sentDirectly_ = true;
        return false;
    }
    frame_.fill(x, y, w, h, color);
    if (open_) return true;
    // Outside a frame the caller draws the same on the panel now.
    frame_.assumeShown(w < 0 ? x + w + 1 : x, h < 0 ? y + h + 1 : y, abs(w),
                       abs(h));
    return false;
}

void BufferedDisplay::blit(int x, int y, const uint16_t *pixels, int w,
                           int h) {
    if (pixels == nullptr || w <= 0 || h <= 0) return;
    if (frame_.ready()) {
        frame_.blit(x, y, pixels, w, h);
        if (open_) return;
        frame_.assumeShown(x, y, w, h);
    }
    sentDirectly_ = true;
    sendBlock(x, y, w, h, pixels, w);
}

// Text and lines are drawn between startWrite() and endWrite(), which claim
// the panel's bus. In a frame nothing goes there.
void BufferedDisplay::startWrite() {
    if (!open_ || !frame_.ready()) Adafruit_ST7789::startWrite();
}

void BufferedDisplay::endWrite() {
    if (!open_ || !frame_.ready()) Adafruit_ST7789::endWrite();
}

void BufferedDisplay::drawPixel(int16_t x, int16_t y, uint16_t color) {
    if (!keep(x, y, 1, 1, color)) Adafruit_ST7789::drawPixel(x, y, color);
}

void BufferedDisplay::writePixel(int16_t x, int16_t y, uint16_t color) {
    if (open_ && frame_.ready()) {
        frame_.pixel(x, y, color);
        return;
    }
    if (!keep(x, y, 1, 1, color)) Adafruit_ST7789::writePixel(x, y, color);
}

void BufferedDisplay::fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                               uint16_t color) {
    if (!keep(x, y, w, h, color)) Adafruit_ST7789::fillRect(x, y, w, h, color);
}

void BufferedDisplay::writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                                    uint16_t color) {
    if (!keep(x, y, w, h, color))
        Adafruit_ST7789::writeFillRect(x, y, w, h, color);
}

void BufferedDisplay::drawFastHLine(int16_t x, int16_t y, int16_t w,
                                    uint16_t color) {
    if (!keep(x, y, w, 1, color))
        Adafruit_ST7789::drawFastHLine(x, y, w, color);
}

void BufferedDisplay::writeFastHLine(int16_t x, int16_t y, int16_t w,
                                     uint16_t color) {
    if (!keep(x, y, w, 1, color))
        Adafruit_ST7789::writeFastHLine(x, y, w, color);
}

void BufferedDisplay::drawFastVLine(int16_t x, int16_t y, int16_t h,
                                    uint16_t color) {
    if (!keep(x, y, 1, h, color))
        Adafruit_ST7789::drawFastVLine(x, y, h, color);
}

void BufferedDisplay::writeFastVLine(int16_t x, int16_t y, int16_t h,
                                     uint16_t color) {
    if (!keep(x, y, 1, h, color))
        Adafruit_ST7789::writeFastVLine(x, y, h, color);
}
