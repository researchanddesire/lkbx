// Bluetooth pairing pages (staging and production; BleControlPolicy.h).
//
// A phone or computer pairs by typing the six-digit code the box shows. The
// window for it opens from Settings > Bluetooth Pairing, for a press of the
// box's own buttons only, and from the welcome page during first setup, where
// the Wi-Fi setup write needs a paired link. Each window lasts two minutes
// and closes after one pairing. Forget Bluetooth removes every pairing.
//
// rad-ble reports the code, the result and the window on the NimBLE host
// task, and its callbacks (services/rad_ble.cpp) only record them in
// blePairingUi. The delay task takes each change and sends the page a
// BlePairingChanged, so the drawing runs there (BlePairingTransitions.inc).
#include <NimBLEDevice.h>

#include "BleControlPolicy.h"
#include "LKBX.h"
#include "services/rad_ble.h"
#include "utils/blePairingUi.h"

using lockbox::security::kBlePairingRequired;

namespace {

// Only a press of the box's own buttons opens the Settings window. In a
// development build a Bluetooth client can send the same button events
// (input.emit); those run on the rad-ble task, not the button task.
bool pressedOnTheBox() {
    return TaskHandles::button != nullptr &&
           xTaskGetCurrentTaskHandle() == TaskHandles::button;
}

// The page draws itself on entry, so the change its own opening made needs
// no second drawing.
void dropPendingChange() {
    blePairing::Phase phase;
    uint32_t code;
    blePairingUi.take(phase, code);
}

}  // namespace

void LKBX::serviceBlePairing() {
    if (!kBlePairingRequired) return;
    blePairing::Phase phase;
    uint32_t code;
    if (blePairingUi.take(phase, code)) {
        sm->process_event(BlePairingChanged{});
        return;
    }
    if (blePairing::welcomeReopensWindow(radBleServer.pairingWindowOpen(),
                                         blePairingUi.phase()) &&
        sm->is("init.preflight.welcome"_s))
        sm->process_event(BlePairingReopen{});
}

void LKBX::openBlePairingPage() {
    blePairingUi.reset();
    const bool opened = kBlePairingRequired && pressedOnTheBox() &&
                        radBleServer.openPairingWindow();
    if (!opened) {
        ESP_LOGW(BLE_TAG, "Bluetooth pairing not opened (%s)",
                 kBlePairingRequired ? "not a press on the box"
                                     : "this build does not pair");
        blePairingUi.onWindow(false);
    }
    dropPendingChange();
    drawBlePairingPage();
}

void LKBX::openWelcomeBlePairing() {
    if (!kBlePairingRequired) return;
    blePairingUi.reset();
    if (!radBleServer.openPairingWindow()) blePairingUi.onWindow(false);
    // The welcome page is on screen already.
    dropPendingChange();
}

void LKBX::closeBlePairing() { radBleServer.closePairingWindow(); }

bool LKBX::blePairingCanRetry() const {
    return !radBleServer.pairingWindowOpen() &&
           blePairingUi.phase() != blePairing::Phase::paired;
}

void LKBX::forgetBlePairings() {
    bleForgetOk = radBleServer.forgetAllPairings();
    // A phone or computer still connected keeps its encrypted link until it
    // disconnects: end it, so nothing stays paired after this page.
    NimBLEServer *server = NimBLEDevice::getServer();
    if (server != nullptr) {
        for (const uint16_t handle : server->getPeerDevices())
            server->disconnect(handle);
    }
}

void LKBX::drawBlePairingPage() {
    switch (blePairingUi.phase()) {
        case blePairing::Phase::waiting:
            drawNotice(Str::Screen::BLE_PAIRING_TITLE,
                       Str::Screen::BLE_PAIRING_WAITING_DESC,
                       {Str::Action::DONE}, backAction);
            return;
        case blePairing::Phase::code:
            drawBlePairingCode(blePairingUi.code(), {Str::Action::DONE},
                               {Str::Action::CANCEL});
            return;
        case blePairing::Phase::paired:
            drawNotice(Str::Screen::BLE_PAIRING_PAIRED_TITLE,
                       Str::Screen::BLE_PAIRING_PAIRED_DESC,
                       {Str::Action::DONE}, backAction);
            return;
        case blePairing::Phase::failed:
            drawNotice(Str::Screen::BLE_PAIRING_TITLE,
                       Str::Screen::BLE_PAIRING_FAILED_DESC,
                       {Str::Action::DONE}, backAction);
            return;
        case blePairing::Phase::closed:
            drawNotice(Str::Screen::BLE_PAIRING_TITLE,
                       Str::Screen::BLE_PAIRING_CLOSED_DESC,
                       {Str::Action::RETRY}, backAction);
            return;
    }
}

// The welcome page keeps its own buttons (Next, Don't show again) under the
// code and the result: they still lead where they did.
void LKBX::drawWelcomeBlePairing() {
    switch (blePairingUi.phase()) {
        case blePairing::Phase::code:
            welcomePageShown = false;
            drawBlePairingCode(blePairingUi.code(), {Str::Action::NEXT},
                               {Str::Action::DONT_SHOW_AGAIN});
            return;
        case blePairing::Phase::paired:
            welcomePageShown = false;
            drawNotice(Str::Screen::BLE_PAIRING_PAIRED_TITLE,
                       Str::Screen::BLE_PAIRING_WELCOME_PAIRED_DESC,
                       {Str::Action::NEXT}, {Str::Action::DONT_SHOW_AGAIN});
            return;
        default:
            if (!welcomePageShown) drawWelcomePage();
            return;
    }
}

void LKBX::drawWelcomePage() {
    welcomePageShown = true;
    drawQRCode(Str::Screen::WELCOME_TITLE, Str::Screen::WELCOME_DESC,
               Str::Url::DOCS_QUICK_START, Str::Label::DOCS,
               {Str::Action::NEXT}, {Str::Action::DONT_SHOW_AGAIN});
}

void LKBX::drawBleForgetConfirm() {
    drawNotice(Str::Screen::BLE_FORGET_TITLE, Str::Screen::BLE_FORGET_DESC,
               {Str::Action::FORGET}, backAction);
}

void LKBX::drawBleForgotten() {
    if (bleForgetOk) {
        drawNotice(Str::Screen::BLE_FORGOTTEN_TITLE,
                   Str::Screen::BLE_FORGOTTEN_DESC, {Str::Action::DONE},
                   backAction);
        return;
    }
    drawNotice(Str::Screen::BLE_FORGET_FAILED_TITLE,
               Str::Screen::BLE_FORGET_FAILED_DESC, {Str::Action::DONE},
               backAction);
}
