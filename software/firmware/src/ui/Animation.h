#ifndef LOCKBOX_UI_ANIMATION_H
#define LOCKBOX_UI_ANIMATION_H

#include <Adafruit_GFX.h>

#include <cstddef>
#include <cstdint>

// Memory for drawings that are prepared before they go on the screen. All of
// it comes from PSRAM: Adafruit_GFX's own canvases take theirs from malloc,
// which keeps anything up to 4 KB in internal RAM.
namespace ui {

// A 1-bit canvas for text, put on the screen with drawBitmap.
class TextCanvas : public GFXcanvas1 {
  public:
    TextCanvas(uint16_t width, uint16_t height);
    ~TextCanvas();
    TextCanvas(const TextCanvas&) = delete;
    TextCanvas& operator=(const TextCanvas&) = delete;

    // Without memory it draws nothing and has nothing to show.
    bool ready() const { return buffer != nullptr; }
};

// Pictures from flash with their hue turned.
class TintedPicture {
  public:
    TintedPicture() = default;
    ~TintedPicture();
    TintedPicture(const TintedPicture&) = delete;
    TintedPicture& operator=(const TintedPicture&) = delete;

    // `pixels` turned by `degrees`: valid until the next call. The picture
    // itself when there is nothing to turn, or no memory to do it in.
    const uint16_t* turned(const uint16_t* pixels, size_t count, int degrees);

  private:
    uint16_t* buffer_ = nullptr;
    size_t count_ = 0;
};

// Expand an 8-bit indexed PROGMEM frame through a palette into scratch.
void expandIndexedFrame(const uint8_t* indices, const uint16_t* palette,
                        int pixelCount, uint16_t* scratch);

}  // namespace ui

#endif  // LOCKBOX_UI_ANIMATION_H
