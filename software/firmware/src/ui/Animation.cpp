#include "ui/Animation.h"

#include <pgmspace.h>

#include "ui/hueShift.h"
#include "utils/psram.h"

namespace ui {

TextCanvas::TextCanvas(uint16_t width, uint16_t height)
    : GFXcanvas1(width, height, false) {
    // The base class has only a flag for "allocate it yourself"; the buffer
    // it would have allocated is put in its place, and freed here.
    buffer_owned = false;
    const size_t bytes = static_cast<size_t>((width + 7) / 8) * height;
    buffer = static_cast<uint8_t*>(lockboxAllocPreferPsram(bytes));
    if (buffer != nullptr) memset(buffer, 0, bytes);
}

TextCanvas::~TextCanvas() {
    heap_caps_free(buffer);
    buffer = nullptr;
}

TintedPicture::~TintedPicture() { heap_caps_free(buffer_); }

const uint16_t* TintedPicture::turned(const uint16_t* pixels, size_t count,
                                      int degrees) {
    if (degrees == 0) return pixels;
    if (count > count_) {
        heap_caps_free(buffer_);
        buffer_ = static_cast<uint16_t*>(
            lockboxAllocPreferPsram(count * sizeof(uint16_t)));
        count_ = buffer_ == nullptr ? 0 : count;
    }
    if (buffer_ == nullptr) return pixels;
    HueShift shift(degrees);
    for (size_t i = 0; i < count; i++) buffer_[i] = shift(pixels[i]);
    return buffer_;
}

void expandIndexedFrame(const uint8_t* indices, const uint16_t* palette,
                        int pixelCount, uint16_t* scratch) {
    for (int i = 0; i < pixelCount; i++) {
        const uint8_t index = pgm_read_byte(&indices[i]);
        scratch[i] = pgm_read_word(&palette[index]);
    }
}

}  // namespace ui
