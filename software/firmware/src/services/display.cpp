#include "display.h"

#include "constants/LogTags.h"

long timeout = 0;

BufferedDisplay display(&SPI, Pins::Display::TFT_CS, Pins::Display::TFT_DC,
                        Pins::Display::TFT_RESET);

SemaphoreHandle_t displayMutex = nullptr;

namespace {
// The library asks for 32 MHz, which the ESP32-S3 can only round down to
// 26.7 MHz (80 MHz / 3). 40 MHz is the next clock it can make; the ST7789
// takes writes at up to 62.5 MHz.
constexpr uint32_t kPanelClockHz = 40000000;
}  // namespace

DisplayFrame::DisplayFrame(frameDiag::Part part)
    : held_(xSemaphoreTake(displayMutex, 100) == pdTRUE), picture_(part) {
    // The status bar changes beside the pages: it is no frame of theirs.
    if (!held_ || part == frameDiag::Part::STATUS_BAR) counted_.cancel();
    if (held_) {
        display.open();
    } else {
        picture_.missed();
    }
}

DisplayFrame::~DisplayFrame() {
    if (!held_) return;
    picture_.composed();
    if (!display.send()) {
        picture_.none();
        counted_.cancel();
    }
    xSemaphoreGive(displayMutex);
}

#if LKBX_BLUETOOTH_ONLY
// The panel takes no other command for 5 ms after either of these.
constexpr uint32_t kPanelSettlesMs = 6;

bool sleepPanel() {
    if (xSemaphoreTake(displayMutex, 100) != pdTRUE) return false;
    display.setPanelAsleep(true);
    vTaskDelay(pdMS_TO_TICKS(kPanelSettlesMs));
    xSemaphoreGive(displayMutex);
    return true;
}

void wakePanel() {
    xSemaphoreTake(displayMutex, portMAX_DELAY);
    display.setPanelAsleep(false);
    vTaskDelay(pdMS_TO_TICKS(kPanelSettlesMs));
    xSemaphoreGive(displayMutex);
}
#endif

void initDisplay() {
    displayMutex = xSemaphoreCreateMutex();
    if (displayMutex == nullptr) {
        ESP_LOGE(DISPLAY_TAG, "Failed to create display mutex");
    }

    SPI.begin(Pins::Display::TFT_SCLK, -1, Pins::Display::TFT_MOSI, -1);
    display.init(240, 320, SPI_MODE3);
    display.setSPISpeed(kPanelClockHz);
    display.setRotation(3);
    display.beginBuffer();
    display.fillScreen(ST77XX_BLACK);

    // set up backlight
    pinMode(Pins::Display::TFT_BL, OUTPUT);
    // set the backlight to 100%
    ledcSetup(0, 5000, 8);
    ledcAttachPin(Pins::Display::TFT_BL, 0);
    ledcWrite(0, 255);

    // draw a gray rectangle at the top of the screen for status bar
    display.fillRect(0, 0, Display::WIDTH, Display::StatusbarHeight,
                     Colors::bgGray900);

#ifdef VERSIONDEV
    startScreenCaptureConsole();
#endif
}
