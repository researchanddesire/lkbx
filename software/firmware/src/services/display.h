#ifndef LOCKBOX_DISPLAY_H
#define LOCKBOX_DISPLAY_H

#include <Adafruit_GFX.h>
#include <SPI.h>

#include "constants/Colors.h"
#include "constants/Pins.h"
#include "constants/Sizes.h"
#include "bufferedDisplay.h"
#include "frameDiag.h"
#include "radPerf.h"
#include "utils/RecusiveMutex.h"

/**
 * Welcome to our display service.
 *
 * Here are some documents that might help you to start drawing with this
 * library:
 *
 * https://github.com/olikraus/u8g2/wiki/u8g2reference
 *
 * And here's a list of all U8G2 fonts:
 *
 * https://github.com/olikraus/u8g2/wiki/fntlistallplain
 */

extern long timeout;

extern BufferedDisplay display;

// semaphore for multithreading with display
extern SemaphoreHandle_t displayMutex;

// One picture for the screen. It holds the display from construction to the
// end of the scope; everything drawn on `display` meanwhile reaches the panel
// together there, and only where it differs from what the panel shows
// (services/bufferedDisplay.h):
//
//     DisplayFrame frame(frameDiag::Part::PAGE);
//     if (!frame) return;      // another task held the display for 100 ms
//     clearScreen(display);
//     display.print("...");
//
// Take the display only this way, and never wait for anything inside a frame.
class DisplayFrame {
  public:
    explicit DisplayFrame(frameDiag::Part part);
    ~DisplayFrame();
    DisplayFrame(const DisplayFrame &) = delete;
    DisplayFrame &operator=(const DisplayFrame &) = delete;

    explicit operator bool() const { return held_; }

  private:
    const bool held_;
    // Test Rig builds count and time the pictures that reach the panel.
    RadPerfDraw counted_;
    frameDiag::Picture picture_;
};

void initDisplay();

#if LKBX_BLUETOOTH_ONLY
// For a box that dozes (services/doze.h). A panel that sleeps shows nothing
// and takes far less current. False when another task draws. Once it is woken
// up, it needs 120 ms before it can be lit.
bool sleepPanel();
void wakePanel();
#endif

#ifdef VERSIONDEV
void startScreenCaptureConsole();
#endif

#endif  // LOCKBOX_DISPLAY_H
