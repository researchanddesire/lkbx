#ifndef LOCKBOX_BUFFERED_DISPLAY_H
#define LOCKBOX_BUFFERED_DISPLAY_H

#include <Adafruit_ST7789.h>
#include <FrameBuffer.h>

#include <atomic>
#include <cstdint>

#include "BleControlPolicy.h"

// The display every page draws on. A page still clears its area and draws
// itself again from the top, but between open() and send() it does so in a
// picture in PSRAM (lib/FrameBuffer), and send() gives the panel only the
// parts that differ from what it shows. So a page appears at once instead of
// going black and filling in, a dial or a countdown costs its changed digits,
// and the display is held for a few milliseconds instead of a few hundred.
//
// Pages do not call open() and send(): they draw inside a DisplayFrame
// (services/display.h), which also takes and gives displayMutex. Drawing
// outside a frame, as setup() does, reaches the panel at once.
//
// A box whose PSRAM failed has no picture: everything is then drawn straight
// to the panel, as it was before.
class BufferedDisplay : public Adafruit_ST7789 {
  public:
    using Adafruit_ST7789::Adafruit_ST7789;

    // After init() and setRotation(): takes the picture's memory from PSRAM.
    void beginBuffer();
    bool buffered() const { return frame_.ready(); }

    // What the panel shows, a row after another, or null without a picture.
    // The caller holds displayMutex.
    const uint16_t *shown() const;

    // Asks that the next frame gives the panel the whole picture, not only
    // what has changed, in case the panel no longer shows what it was sent:
    // after a motor movement beside it, or a long time dark. Any task.
    void sendWhole() { whole_.store(true); }

    // The caller holds displayMutex from open() to send(). send() returns
    // whether anything reached the panel.
    void open();
    bool send();

#if LKBX_BLUETOOTH_ONLY
    // A panel that sleeps is sent nothing: what a frame changes waits in the
    // picture. The caller holds displayMutex, and leaves the panel alone for
    // 5 ms afterwards.
    void setPanelAsleep(bool asleep);
#endif

    // A whole RGB565 picture: one transfer when it goes to the panel.
    void blit(int x, int y, const uint16_t *pixels, int width, int height);

    using Adafruit_ST7789::drawRGBBitmap;
    void drawRGBBitmap(int16_t x, int16_t y, uint16_t *pixels, int16_t w,
                       int16_t h) {
        blit(x, y, pixels, w, h);
    }

    void startWrite() override;
    void endWrite() override;
    void drawPixel(int16_t x, int16_t y, uint16_t color) override;
    void writePixel(int16_t x, int16_t y, uint16_t color) override;
    void fillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                  uint16_t color) override;
    void writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h,
                       uint16_t color) override;
    void drawFastHLine(int16_t x, int16_t y, int16_t w,
                       uint16_t color) override;
    void writeFastHLine(int16_t x, int16_t y, int16_t w,
                        uint16_t color) override;
    void drawFastVLine(int16_t x, int16_t y, int16_t h,
                       uint16_t color) override;
    void writeFastVLine(int16_t x, int16_t y, int16_t h,
                        uint16_t color) override;

  private:
    // Puts the area in the picture. True when that is all there is to do;
    // false when the caller has to draw it on the panel as well.
    bool keep(int x, int y, int w, int h, uint16_t color);
    void sendBlock(int x, int y, int w, int h, const uint16_t *pixels,
                   int stride);

    FrameBuffer frame_;
    bool open_ = false;
    bool sentDirectly_ = false;
#if LKBX_BLUETOOTH_ONLY
    bool panelAsleep_ = false;
#endif
    std::atomic<bool> whole_{false};
};

#endif  // LOCKBOX_BUFFERED_DISPLAY_H
