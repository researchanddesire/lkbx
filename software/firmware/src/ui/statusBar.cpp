#include "ui/statusBar.h"

#include <Arduino.h>
#include <Fonts/FreeSans9pt7b.h>
#include <NimBLEDevice.h>
#include <WiFi.h>

#include "constants/Colors.h"
#include "constants/PerferenceKeys.h"
#include "constants/Pins.h"
#include "constants/Sizes.h"
#include "constants/strings.h"
#include "services/bluetoothOnly.h"
#include "services/display.h"
#include "services/ina.h"
#include "services/mqtt.h"
#include "services/settings.h"
#include "state/Guard.h"
#include "ui/iconsSmall.h"

namespace {

enum class Dot : uint8_t { NONE, OFF, YELLOW_RING, YELLOW, GREEN };

struct Icon {
    const uint8_t *bitmap = nullptr;
    uint16_t color = Colors::white;
    Dot dot = Dot::NONE;

    bool operator!=(const Icon &other) const {
        return bitmap != other.bitmap || color != other.color ||
               dot != other.dot;
    }
};

constexpr int kSize = Display::Icons::Small;
constexpr int kTop = 3;
// Between two looks at the battery, and the half period of the ring that
// blinks while the box is on Wi-Fi without its broker.
constexpr unsigned long kSlowMs = 1000;

void drawDot(int iconX, Dot dot) {
    constexpr int radius = 2;
    const int x = iconX + 2;
    const int y = kTop + kSize - 5;
    if (dot != Dot::OFF) {
        // Sets the dot apart from the icon behind it.
        display.drawCircle(x, y, radius + 1, Colors::bgGray900);
        display.drawCircle(x, y, radius + 2, Colors::bgGray900);
    }
    switch (dot) {
        case Dot::NONE:
            break;
        case Dot::OFF:
            display.fillCircle(x, y, radius, Colors::bgGray600);
            break;
        case Dot::YELLOW_RING:
            display.drawCircle(x, y, radius, Colors::yellow);
            break;
        case Dot::YELLOW:
            display.fillCircle(x, y, radius, Colors::yellow);
            break;
        case Dot::GREEN:
            display.fillCircle(x, y, radius, Colors::green);
            break;
    }
}

void drawIcon(int x, const Icon &icon) {
    display.fillRect(x, kTop, kSize, kSize, Colors::bgGray900);
    display.drawBitmap(x, kTop, icon.bitmap, kSize, kSize, icon.color);
    if (icon.dot != Dot::NONE) drawDot(x, icon.dot);
}

Icon batteryIcon() {
    if (digitalRead(Pins::Power::usbDetect) == HIGH) {
        return {bitmap_battery_charging, Colors::green};
    }
#ifdef NO_INA219_INSTALLED
    return {bitmap_battery_empty, Colors::red};
#endif
    if (!inaReady) return {bitmap_battery_full};
    const float volts = ina.getBusVoltage_V();
    if (volts > 3.9) return {bitmap_battery_full};
    if (volts > 3.65) return {bitmap_battery_mid};
    if (volts > 3.4) return {bitmap_battery_low};
    return {bitmap_battery_empty, Colors::red};
}

// In the place of the Wi-Fi icon on a box with Bluetooth only: whether a phone
// or computer is connected.
Icon bluetoothIcon() {
    const NimBLEServer *server = NimBLEDevice::getServer();
    const bool connected = server != nullptr && server->getConnectedCount() > 0;
    return {connected ? bitmap_ble_connect : bitmap_ble_on, Colors::white,
            connected ? Dot::GREEN : Dot::NONE};
}

Icon radioIcon(bool blink) {
    if (bluetoothOnly::on()) return bluetoothIcon();
    if (WiFiClass::status() != WL_CONNECTED) {
        return {bitmap_wifi_off, Colors::white, Dot::OFF};
    }
    if (mqttConnected) return {bitmap_wifi, Colors::white, Dot::GREEN};
    return {bitmap_wifi, Colors::white,
            blink ? Dot::YELLOW_RING : Dot::YELLOW};
}

Icon lockIcon() {
    return {isPaddleLocked() ? bitmap_locked : bitmap_unlocked, Colors::white,
            isBackplateClosed() ? Dot::GREEN : Dot::YELLOW_RING};
}

bool readAlpha() {
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) != pdTRUE)
        return false;
    preferences.begin(Keys::base);
    const bool alpha = preferences.getBool(Keys::Base::isAlpha, false);
    preferences.end();
    xSemaphoreGive(preferencesMutex);
    return alpha;
}

void drawAlphaBadge() {
    display.fillRect(Display::WIDTH / 2 - 24, 0, 48, Display::StatusbarHeight,
                     Colors::bgGray900);
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(Colors::white);
    display.setCursor(Display::WIDTH / 2 - 24, 12 + Display::Padding::P1);
    display.print(Str::Debug::ALPHA_BADGE);
}

}  // namespace

namespace statusBar {

void update() {
    static bool started = false;
    static bool badgeDue = false;
    static unsigned long slowMs = 0;
    static bool blink = false;
    static Icon battery;
    static Icon shown[3];

    const unsigned long now = millis();
    if (!started) badgeDue = readAlpha();
    if (!started || now - slowMs >= kSlowMs) {
        slowMs = now;
        blink = !blink;
        battery = batteryIcon();
    }
    started = true;

    const Icon icons[3] = {battery, radioIcon(blink), lockIcon()};
    bool changed = badgeDue;
    for (int i = 0; i < 3; i++) changed |= icons[i] != shown[i];
    if (!changed) return;

    DisplayFrame frame(frameDiag::Part::STATUS_BAR);
    if (!frame) return;
    if (badgeDue) drawAlphaBadge();
    badgeDue = false;
    for (int i = 0; i < 3; i++) {
        if (icons[i] != shown[i]) drawIcon(getIconX(i), icons[i]);
        shown[i] = icons[i];
    }
}

}  // namespace statusBar
