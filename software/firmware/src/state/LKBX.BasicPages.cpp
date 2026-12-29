#include "LKBX.h"

#include <Adafruit_GFX.h>
#include <NimBLEDevice.h>
#include <Arduino.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/Tiny3x3a2pt7b.h>
#include <pages/TextPages.h>

#include "BleControlPolicy.h"
#include "constants/menuPalette.h"
#include "qrcode.h"
#include "services/ownerSession.h"
#include "services/rad_ble.h"
#include "services/setupJoin.h"
#include "structs/Action.h"
#include "ui/Animation.h"
#include "ui/bigIcons.h"
#include "ui/breakEndText.h"
#include "ui/hintOutlines.h"
#include "ui/offerText.h"
#include "ui/ownerText.h"
#include "ui/setupHints.h"
#include "ui/loadingPage.h"
#include "ui/loadingSpinner.h"
#include "ui/wifiJoinText.h"
#include "utils/blePairingUi.h"
#include "utils/clearDisplay.h"
#include "utils/updateCheck.h"
#include "utils/psram.h"
#include "utils/getEfuseMac.h"
#include "utils/getPairingCode.h"
#include "utils/pairingDashboard.h"
#include "utils/supportId.h"

#include <esp_heap_caps.h>

#include <cstring>

namespace {

static_assert(loadingPage::kSpinnerWidth == loading_spinner_width &&
                  loadingPage::kSpinnerHeight == loading_spinner_height,
              "ui/loadingPage.h is laid out for a spinner of another size");

struct LoaderContext {
    LKBX* lkbx;
};

bool isLoadingScreenState(void* context) {
    auto* ctx = static_cast<LoaderContext*>(context);
    return ctx->lkbx->sm->is("update"_s) ||
           ctx->lkbx->sm->is("calibrate.motor"_s);
}

void loadingSpinnerTask(void* pvParameters) {
    auto* lkbx = static_cast<LKBX*>(pvParameters);
    LoaderContext ctx{.lkbx = lkbx};

    const TickType_t frameTicks =
        pdMS_TO_TICKS(loading_spinner_loop_period_ms) /
        loading_spinner_frame_count;
    TickType_t wakeTime = xTaskGetTickCount();

    const size_t scratchBytes =
        static_cast<size_t>(loading_spinner_pixels) * sizeof(uint16_t);
    uint16_t* scratch =
        static_cast<uint16_t*>(lockboxAllocPreferPsram(scratchBytes));
    if (scratch == nullptr) {
        TaskHandles::loader = nullptr;
        vTaskDelete(nullptr);
        return;
    }

    while (isLoadingScreenState(&ctx)) {
        for (int i = 0; isLoadingScreenState(&ctx) &&
                        i < loading_spinner_frame_count;
             i++) {
            const uint8_t* indices = static_cast<const uint8_t*>(
                pgm_read_ptr(&loading_spinner_frames[i]));
            ui::expandIndexedFrame(indices, loading_spinner_palette,
                                   loading_spinner_pixels, scratch);
            {
                DisplayFrame frame(frameDiag::Part::SPINNER);
                if (frame) {
                    lkbx->display.blit(loadingPage::kSpinnerX,
                                       loadingPage::kSpinnerY, scratch,
                                       loading_spinner_width,
                                       loading_spinner_height);
                }
            }
            vTaskDelayUntil(&wakeTime, frameTicks);
        }
    }

    heap_caps_free(scratch);
    TaskHandles::loader = nullptr;
    vTaskDelete(nullptr);
}

}  // namespace

// A glyph of the description font (FreeSans 9 pt) for the text-fitting
// helpers (ui/offerText.h, ui/breakEndText.h, ui/ownerText.h), or nullptr for
// a character the font lacks, which Adafruit_GFX neither draws nor advances
// over.
static const GFXglyph* freeSans9Glyph(char c) {
    const GFXfont& font = FreeSans9pt7b;
    const auto u = static_cast<uint8_t>(c);
    if (u < font.first || u > font.last) return nullptr;
    return &font.glyph[u - font.first];
}

static int drawHeading(Adafruit_GFX& gfx, const String& title) {
    int yOffset = Display::StatusbarHeight + Display::Padding::P4;

    gfx.setFont(&FreeSansBold9pt7b);
    gfx.setCursor(Display::Padding::P2, yOffset);
    gfx.setTextColor(ST77XX_WHITE);
    gfx.println(title);

    yOffset += Display::Padding::P2;

    // then an hline between title and description
    gfx.drawFastHLine(Display::Padding::P2, yOffset,
                      Display::WIDTH - Display::Padding::P4, Colors::bgGray900);

    yOffset += Display::Padding::P4;

    return yOffset;
}

static void drawButtons(Adafruit_GFX& gfx, const Action right,
                        const Action left) {
    // get width of the left and right buttons
    int16_t x1, y1;
    uint16_t w1, h1, w2, h2;
    gfx.setFont(&FreeSans9pt7b);
    gfx.setTextColor(MenuPalette::hint);

    gfx.getTextBounds(left.name, 0, 0, &x1, &y1, &w1, &h1);
    gfx.getTextBounds(right.name, 0, 0, &x1, &y1, &w2, &h2);

    const int16_t iconWidth = hintOutlines::ICON;
    const int16_t leftWidth = hintOutlines::width(w1);
    const int16_t rightWidth = hintOutlines::width(w2);

    // One outline per hint shown, each with its own hint (rad-app#3402).
    const hintOutlines::Outlines outlines = hintOutlines::forHints(
        left.visible, w1, right.visible, w2, Display::WIDTH, Display::HEIGHT,
        Display::Padding::P2);
    for (uint8_t i = 0; i < outlines.count; i++) {
        const hintOutlines::Box& box = outlines.boxes[i];
        gfx.drawRoundRect(box.x, box.y, box.w, box.h, hintOutlines::RADIUS,
                          MenuPalette::hint);
    }

    if (left.visible) {
        gfx.drawBitmap(Display::Padding::P2,
                       Display::HEIGHT - 24 + (24 - iconWidth) / 2, bitmap_left,
                       iconWidth, iconWidth, MenuPalette::hint);

        gfx.setCursor(Display::Padding::P2 + iconWidth +
                          (leftWidth - iconWidth - w1) / 2,
                      Display::HEIGHT - 6);
        gfx.print(left.name);
    }

    if (right.visible) {
        gfx.drawBitmap(Display::WIDTH - Display::Padding::P2 - iconWidth,
                       Display::HEIGHT - 24 + (24 - iconWidth) / 2,
                       bitmap_right, iconWidth, iconWidth, MenuPalette::hint);

        gfx.setCursor(Display::WIDTH - Display::Padding::P2 - rightWidth +
                          (rightWidth - iconWidth - w2) / 2,
                      Display::HEIGHT - 6);
        gfx.print(right.name);
    }
}

// A heading and its text, on a cleared page.
static void layoutPage(Adafruit_GFX& gfx, const TextPage& page) {
    clearScreen(gfx);
    const int yOffset = drawHeading(gfx, page.header);
    gfx.setFont(&FreeSans9pt7b);
    gfx.setTextColor(ST77XX_WHITE);
    wrapText(gfx, page.content, Display::Padding::P2, yOffset);
}

void LKBX::drawPairingCode(bool onboarding) {
    const String code = getPairingCode();
    if (code.isEmpty()) {
        // Clear any old QR, preserving the supported Skip/back controls.
        const Action right = onboarding ? Action{Str::Action::SKIP} : continueAction;
        if (pairingCodeIsPaired()) {
            const std::string id = supportId(getMacAddresss().c_str());
            drawNotice(Str::Screen::ALREADY_PAIRED_TITLE,
                       String(Str::Screen::ALREADY_PAIRED_DESC_PREFIX) + id.c_str(),
                       right, backAction);
            return;
        }
        const TextPage page{.header = Str::Screen::INIT_PAIRING_TITLE,
                            .content = "Refreshing pairing code. Check Wi-Fi if this continues."};
        DisplayFrame frame(frameDiag::Part::PAGE);
        if (!frame) return;
        layoutPage(display, page);
        drawButtons(display, right, backAction);
        return;
    }
    drawQRCode(onboarding ? String(Str::Screen::INIT_PAIRING_TITLE) : String(Str::Screen::PAIRING_PREFIX) + code,
               onboarding ? String(Str::Screen::INIT_PAIRING_DESC_PREFIX) + code : String(Str::Screen::PAIRING_DESC),
               pairingDashboardUrl(code), onboarding ? String(Str::Label::PAIR) : String(Str::Label::SCAN),
               onboarding ? Action{Str::Action::SKIP} : continueAction);
}

void LKBX::drawQRCode(const String& title, const String& description,
                      const String& url, const String& label,
                      const Action& right, const Action& left,
                      bool descriptionOnly) {
    String stateName = "";
    sm->visit_current_states([&](auto state) { stateName = state.c_str(); });

    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return;
    if (descriptionOnly) {
        // Match the version-7 QR and heading layout below. Redraw only
        // the description so each countdown tick leaves the page steady.
        constexpr int qrSize = (17 + 4 * 7) * 2;
        const int width = Display::WIDTH - qrSize - Display::Padding::P4;
        const int top = Display::StatusbarHeight + Display::Padding::P4 +
                        Display::Padding::P2 + Display::Padding::P4;
        ui::TextCanvas canvas(width, Display::HEIGHT - 24 - top);
        if (canvas.ready()) {
            canvas.fillScreen(0);
            canvas.setFont(&FreeSans9pt7b);
            canvas.setTextColor(1);
            wrapText(canvas, description.c_str(), Display::Padding::P2, 14, width);
            display.drawBitmap(0, top, canvas.getBuffer(), canvas.width(),
                               canvas.height(), Colors::white, Colors::black);
        }
        return;
    }
    clearScreen(display);

    QRCode qrcode;
    const int scale = 2;

    // NOLINTBEGIN(modernize-avoid-c-arrays)
    uint8_t qrcodeData[qrcode_getBufferSize(7)];
    // NOLINTEND(modernize-avoid-c-arrays)

    qrcode_initText(&qrcode, qrcodeData, 7, 1, url.c_str());

    int yOffset = constrain((Display::HEIGHT - qrcode.size * scale) / 2, 0,
                            Display::HEIGHT) +
                  Display::Padding::P2;
    int xOffset = constrain((Display::WIDTH - qrcode.size * scale), 0,
                            Display::WIDTH) -
                  Display::Padding::P2;

    // Draw the QR code
    for (uint8_t y = 0; y < qrcode.size; y++) {
        for (uint8_t x = 0; x < qrcode.size; x++) {
            if (qrcode_getModule(&qrcode, x, y)) {
                display.fillRect(xOffset + x * scale, yOffset + y * scale,
                                 scale, scale, ST77XX_WHITE);
            }
        }
    }

    const int qrWidth = qrcode.size * scale;
    const int qrHeight = qrcode.size * scale;

    yOffset = drawHeading(display, title);
    // and finally the description in a smaller font

    // Draw "INFO" text in the middle of QR code
    display.setFont(&Tiny3x3a2pt7b);
    display.setTextColor(
        Colors::white);  // Light slate blue (R:22, G:45, B:46)
    display.setTextSize(2);

    // Calculate center position of QR code
    uint16_t textWidth, textHeight;
    int16_t x1, y1;
    display.getTextBounds(label.c_str(), 0, 0, &x1, &y1, &textWidth,
                          &textHeight);

    int textX = xOffset + (qrWidth - textWidth) / 2;
    int textY = yOffset + (qrHeight + textHeight) / 2;

    // Draw black pill background
    int pillPadding = 5;  // Reduced padding since default font is smaller
    display.fillRoundRect(
        textX - pillPadding + 1, textY - textHeight - pillPadding + 2,
        textWidth + (pillPadding * 2), textHeight + (pillPadding * 2),
        textHeight + pillPadding, Colors::bgGray600);

    display.setCursor(textX, textY);
    display.print(label.c_str());

    // reset text size after use.
    display.setTextSize(1);

    display.setFont(&FreeSans9pt7b);
    display.setTextColor(Colors::white);
    wrapText(display, description.c_str(), Display::Padding::P2, yOffset + 14,
             xOffset - Display::Padding::P2);

    drawButtons(display, right, left);
}

// The update check got no answer, refused the offer or could not start the
// update (utils/updateCheck.h), so the box cannot say it is up to date. The
// text says which; Retry checks again and Back returns home (rad-app#3398).
void LKBX::drawUpdateCheckFailed() {
    const char* description = Str::Screen::UPDATE_NO_ANSWER_DESC;
    switch (updateCheck::last()) {
        case updateCheck::Outcome::NOT_VERIFIED:
            description = Str::Screen::UPDATE_NOT_VERIFIED_DESC;
            break;
        case updateCheck::Outcome::NOT_STARTED:
            description = Str::Screen::UPDATE_NOT_STARTED_DESC;
            break;
        default:
            break;
    }
    drawQRCode(Str::Screen::UPDATE_CHECK_FAILED_TITLE, description,
               Str::Url::DOCS_UPDATES, Str::Label::HELP, {Str::Action::RETRY},
               backAction);
}

// The break page once the dashboard asks the wearer to end the break. Accept
// is the only answer (there is no refused state), so the text says what it
// does; breakEndText shortens a long requester name until the text fits the
// three lines above the countdown (rad-app#3419).
void LKBX::drawBreakEndRequest(const String& requestedBy) {
    const std::string description =
        breakEndText::describe(freeSans9Glyph, requestedBy.c_str());
    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return;
    clearScreen(display);
    const int top = drawHeading(display, Str::Screen::BREAK_END_REQUEST_TITLE);
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(Colors::white);
    wrapText(display, description.c_str(), breakEndText::LEFT, top + 14,
             breakEndText::RIGHT);
    drawButtons(display, {Str::Action::ACCEPT}, Action{.visible = false});
}

// The New Lock Session page: the dashboard offered a session and the box
// waits for Accept or Decline. The keyholder's username and the session's
// name come from the offer; offerText shortens them until the text fits the
// five lines above the hints (rad-app#3413).
void LKBX::drawAcceptLock() {
    String name;
    String requestedBy;
    String app;
    bool byOwner = false;
    uint64_t duration = 0;
    bool timeShown = true;
    bool emergencyUnlock = true;
    // However long it takes: the wearer decides on what this page says.
    if (xSemaphoreTake(preferencesMutex, portMAX_DELAY) == pdTRUE) {
        preferences.begin(Keys::session);
        name = preferences.getStoredString(Keys::Session::lockName);
        requestedBy = preferences.getStoredString(Keys::Session::requestedBy);
        if (lockbox::security::kOwnerControlEnabled &&
            preferences.isKey(Keys::Session::ownerApp)) {
            byOwner = true;
            app = preferences.getStoredString(Keys::Session::ownerApp);
            duration = preferences.getULong64(Keys::Session::duration, 0);
            timeShown = preferences.getBool(Keys::Session::isTimeDisp, true);
            emergencyUnlock = preferences.getBool(Keys::Session::isEUnlock,
                                                  true);
        }
        preferences.end();
        xSemaphoreGive(preferencesMutex);
    }
    if (byOwner) {
        // From the box's owner (services/ownerSession.h). It can switch
        // emergency unlock off, so nobody accepts it before this page is on
        // the screen (checkOfferedLock tries again).
        const bool shown = drawNotice(
            Str::Screen::ACCEPT_LOCK_TITLE,
            ownerText::offering(freeSans9Glyph, app.c_str(),
                                requestedBy.c_str(), name.c_str(), duration,
                                timeShown, emergencyUnlock)
                .c_str(),
            {Str::Action::ACCEPT}, {Str::Action::DECLINE});
        offerShownMs = offerShownAt(shown, millis());
        return;
    }
    const std::string description =
        offerText::describe(freeSans9Glyph, requestedBy.c_str(), name.c_str());
    drawQRCode(Str::Screen::ACCEPT_LOCK_TITLE, description.c_str(),
               Str::Url::DOCS_QUICK_START, Str::Label::INFO,
               {Str::Action::ACCEPT}, {Str::Action::DECLINE});
    offerShownMs = offerShownAt(true, millis());
}

void LKBX::drawVoteQR() {
    const String url = readVoteUrl();
    if (url.isEmpty()) {
        // The link went away after the menu was drawn.
        const TextPage page{.header = Str::Screen::VOTE_TITLE,
                            .content = "This lock has no voting link right now. Press Back to return."};
        DisplayFrame frame(frameDiag::Part::PAGE);
        if (!frame) return;
        layoutPage(display, page);
        drawButtons(display, Action{.visible = false}, backAction);
        return;
    }
    drawQRCode(Str::Screen::VOTE_TITLE, Str::Screen::VOTE_DESC, url,
               Str::Label::VOTE, Action{.visible = false}, backAction);
}

bool LKBX::drawLockedActions() { return paintLockedPage(false); }

bool LKBX::repaintLockedPage() { return paintLockedPage(true); }

// The locked page of the current state: the padlock, or in "locked.frozen" the
// held page. An entry action draws it (repaint false); the countdown task
// draws it again when the screen does not show it (repaint true,
// ui/lockedPage.h). Returns whether it drew.
bool LKBX::paintLockedPage(bool repaint) {
    using lockedPage::Page;
    // A page being entered replaces whatever is on the screen. Until it has
    // been drawn, the countdown task sees that it is missing.
    if (!repaint) lockedPageOnScreen.store(Page::NONE);

    // The locking animation tints every frame with the user's hue shift, so the
    // static locked page must apply the same tint or the lock snaps back to the
    // stock red the moment the animation hands over. Read it before taking the
    // display mutex, in the same order as drawLockAnimationTask.
    int hueShiftAmount = 0;
    // A session Chaster would refuse to unlock is held through the freeze
    // fields. It is waiting for Chaster, not frozen, and says so.
    bool waitingForChaster = false;
    bool settingsRead = false;
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::base);
        hueShiftAmount = preferences.getInt(Keys::Base::hueShift, 0);
        preferences.end();
        preferences.begin(Keys::session);
        waitingForChaster = isUnlockHoldReason(
            preferences.getStoredString(Keys::Session::freezeReason).c_str());
        preferences.end();
        xSemaphoreGive(preferencesMutex);
        settingsRead = true;
    }
    // A repaint without the hold's reason could draw the other heading; the
    // countdown task tries again on its next pass.
    if (repaint && !settingsRead) return false;

    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return false;
    // The state is read with the display held: a task that moves the box to
    // another page draws that page after this one, never under it.
    const bool inFrozenState = sm->is("locked.frozen"_s);
    const lockedPage::Paint paint = lockedPage::paint(
        repaint, sm->is("locked.timer"_s), inFrozenState, waitingForChaster,
        lockedPageOnScreen.load());
    if (!paint.draw) return false;
    // Recorded before the display is given back, so the countdown task never
    // sees the page drawn and still missing.
    auto finish = [&]() {
        lockedPageOnScreen.store(paint.page);
        // A new page clears the timer band even when its value is
        // unchanged: the countdown draws it again.
        bumpFreezeDisplayVersion();
        return true;
    };
    clearScreen(display);
    if (inFrozenState) {
        constexpr uint16_t ice = 0x5EFF;
        constexpr uint16_t amber = 0xFD20;
        auto centered = [&](const char* text, const GFXfont* font,
                            int baseline, uint16_t color) {
            int16_t x, y;
            uint16_t w, h;
            display.setFont(font);
            display.setTextColor(color);
            display.getTextBounds(text, 0, 0, &x, &y, &w, &h);
            display.setCursor((Display::WIDTH - w) / 2 - x, baseline);
            display.print(text);
        };
        constexpr int cx = Display::WIDTH / 2;
        constexpr int cy = 178;
        if (waitingForChaster) {
            centered(Str::Screen::HELD_WAITING, &FreeSansBold18pt7b, 62,
                     amber);
            centered(Str::Screen::HELD_WAITING_FOR, &FreeSans9pt7b, 84,
                     Colors::white);
            // An hourglass: the timer is done and Chaster is not.
            for (int inset = 0; inset < 2; inset++) {
                display.drawTriangle(cx - 18 + inset, cy - 24, cx + 18 - inset,
                                     cy - 24, cx, cy - inset, amber);
                display.drawTriangle(cx - 18 + inset, cy + 24, cx + 18 - inset,
                                     cy + 24, cx, cy + inset, amber);
            }
            display.fillRect(cx - 22, cy - 28, 44, 3, amber);
            display.fillRect(cx - 22, cy + 25, 44, 3, amber);
            drawButtons(display, {Str::Menu::MENU}, Action{.visible = false});
            return finish();
        }
        centered(Str::Screen::HELD_FROZEN, &FreeSansBold18pt7b, 62, ice);
        centered(Str::Screen::HELD_FROZEN_BY, &FreeSans9pt7b, 84,
                 Colors::white);

        // A snowflake identifies the held session at a glance. The status
        // bar still shows the physical lock; avoid the ordinary red icon.
        const int rays[][2] = {{0, -26}, {23, -13}, {23, 13},
                              {0, 26}, {-23, 13}, {-23, -13}};
        auto stroke = [&](int x1, int y1, int x2, int y2) {
            display.drawLine(x1, y1, x2, y2, ice);
            display.drawLine(x1 + 1, y1, x2 + 1, y2, ice);
        };
        for (const auto& ray : rays) {
            const int dx = ray[0], dy = ray[1];
            const int jx = cx + dx * 2 / 3;
            const int jy = cy + dy * 2 / 3;
            stroke(cx, cy, cx + dx, cy + dy);
            stroke(jx, jy, jx + dx / 4 - dy / 4,
                   jy + dy / 4 + dx / 4);
            stroke(jx, jy, jx + dx / 4 + dy / 4,
                   jy + dy / 4 - dx / 4);
        }
        drawButtons(display, {Str::Menu::MENU}, Action{.visible = false});
        return finish();
    }
    constexpr int lockIconSize = 120;
    const int lockX = Display::WIDTH / 2 - lockIconSize / 2;
    const int lockY =
        Display::HEIGHT / 2 - lockIconSize / 2 + Display::StatusbarHeight;
    const uint16_t* lockFrame = lock_icons[lock_icons_length - 1];
    ui::TintedPicture tint;
    display.blit(lockX, lockY,
                 tint.turned(lockFrame, lockIconSize * lockIconSize,
                             hueShiftAmount),
                 lockIconSize, lockIconSize);
    drawButtons(display, {Str::Menu::MENU}, Action{.visible = false});
    return finish();
}

// A plain page: a heading, a few lines and its buttons. The Chaster questions
// and the timer page's notice use it. It has no QR code, so the whole width is
// left for the text, and it is drawn here and now, without a task.
bool LKBX::drawNotice(const char* title, const String& body,
                      const Action& right, const Action& left) {
    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return false;
    clearScreen(display);
    const int top = drawHeading(display, title);
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(Colors::white);
    wrapText(display, body.c_str(), Display::Padding::P2, top + 14,
             Display::WIDTH - Display::Padding::P4);
    drawButtons(display, right, left);
    return true;
}

// The Lock Timer page (home > Lock) around its dial: the title, and the hints
// every other page has, because a press here locks the box at once for the
// time shown and Back leaves without locking (rad-app#3399). The dial and its
// duration are drawn by the dial task (LKBX.timer.cpp) in a 128 x 128 canvas
// that sits below the title's rule and above the hints, whatever the
// duration's length.
bool LKBX::drawTimerFrame() {
    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return false;
    clearScreen(display);
    drawHeading(display, Str::Screen::TIMER_TITLE);
    drawButtons(display, {Str::Action::LOCK}, backAction);
    return true;
}

// The six-digit code a phone or computer types to pair over Bluetooth,
// large and centred under its heading (the pairing pages below).
void LKBX::drawBlePairingCode(uint32_t code, const Action& right,
                              const Action& left) {
    char text[blePairing::kCodeTextBytes];
    blePairing::formatCode(code, text);
    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return;
    clearScreen(display);
    const int top = drawHeading(display, Str::Screen::BLE_PAIRING_TITLE);
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(Colors::white);
    wrapText(display, Str::Screen::BLE_PAIRING_CODE_DESC, Display::Padding::P2,
             top + 14, Display::WIDTH - Display::Padding::P4);
    int16_t x, y;
    uint16_t w, h;
    display.setFont(&FreeSansBold18pt7b);
    display.getTextBounds(text, 0, 0, &x, &y, &w, &h);
    display.setCursor((Display::WIDTH - w) / 2 - x,
                      (Display::HEIGHT - 24 + top + 30) / 2 + h / 2);
    display.print(text);
    drawButtons(display, right, left);
}

// The buttons of the Wi-Fi setup page on the screen, for the three drawings
// below. The activity log task draws them over the page, so it asks which
// setup page is up: first setup's has no Back (ui/setupHints.h, rad-app#3408).
setupHints::Hints LKBX::wifiSetupHints() {
    if (sm->is("init.preflight.wifiSetup"_s)) {
        return setupHints::forPage(setupHints::Page::WIFI_SETUP);
    }
    return {continueAction, backAction};
}

// The Wi-Fi setup page without its setup network: the portal could not be
// opened. The buttons leave the page as they did.
void LKBX::drawWifiSetupUnavailable() {
    const setupHints::Hints hints = wifiSetupHints();
    drawNotice(Str::Screen::WIFI_SETUP_UNAVAILABLE_TITLE,
               Str::Screen::WIFI_SETUP_UNAVAILABLE_DESC, hints.right,
               hints.left);
}

// The same page after its setup network has closed by itself
// (utils/setupNetwork.h).
void LKBX::drawWifiSetupClosed() {
    const setupHints::Hints hints = wifiSetupHints();
    drawNotice(Str::Screen::WIFI_SETUP_CLOSED_TITLE,
               Str::Screen::WIFI_SETUP_CLOSED_DESC, hints.right, hints.left);
}

// The page as its entry action draws it, when that network opens again.
void LKBX::drawWifiSetup() {
    const setupHints::Hints hints = wifiSetupHints();
    drawQRCode(Str::Screen::WIFI_SETUP_TITLE, Str::Screen::WIFI_SETUP_DESC,
               Str::Screen::WIFI_SETUP_QR, Str::Label::WIFI, hints.right,
               hints.left);
}

// The code stays beside the words: the setup network is still on, and a phone
// that has left it needs the code to try again.
void LKBX::drawWifiJoin() {
    const setupHints::Hints hints = wifiSetupHints();
    const wifiJoinText::Words words =
        wifiJoinText::onTheBox(setupJoin::outcome());
    drawQRCode(words.title, words.description, Str::Screen::WIFI_SETUP_QR,
               Str::Label::WIFI, hints.right, hints.left);
}

// The answer to a Chaster question that did not open the box: Chaster's
// refusal with its reason, that Chaster could not be reached, that the box is
// checking its session with the dashboard, or that nobody could be asked
// (utils/chasterAsk.h askAnswerPage). Either button opens the lock menu.
void LKBX::drawAskAnswer() {
    const bool forBreak = askAction == AskAction::BREAK;
    const char* title = Str::Screen::CHASTER_NO_ANSWER_TITLE;
    String body = forBreak ? Str::Screen::BREAK_NO_ANSWER_DESC
                           : Str::Screen::UNLOCK_NO_ANSWER_DESC;
    switch (askAnswerPage(askOutcome, askChasterUnavailable, askAction,
                          isChasterSession())) {
        case AskAnswerPage::STILL_LOCKED:
            title = Str::Screen::STILL_LOCKED_TITLE;
            body = askReason[0] != '\0' ? askReason
                                        : Str::Screen::STILL_LOCKED_DEFAULT;
            body += Str::Screen::STILL_LOCKED_SUFFIX;
            break;
        case AskAnswerPage::REFUSED:
            title = forBreak ? Str::Screen::BREAK_REFUSED_TITLE
                             : Str::Screen::UNLOCK_REFUSED_TITLE;
            if (askReason[0] != '\0') {
                body = askReason;
            } else {
                body = forBreak ? Str::Screen::BREAK_REFUSED_DEFAULT
                                : Str::Screen::UNLOCK_REFUSED_DEFAULT;
            }
            body += forBreak ? Str::Screen::BREAK_REFUSED_SUFFIX
                             : Str::Screen::UNLOCK_REFUSED_SUFFIX;
            break;
        case AskAnswerPage::CHASTER_UNAVAILABLE:
            // The box reached the dashboard: nothing to fix on its Wi-Fi.
            body = forBreak ? Str::Screen::BREAK_CHASTER_UNAVAILABLE_DESC
                            : Str::Screen::UNLOCK_CHASTER_UNAVAILABLE_DESC;
            break;
        case AskAnswerPage::CHECKING:
            // The state read answers in place of this page once it can.
            title = Str::Screen::CHECKING_LOCK_TITLE;
            body = Str::Screen::CHECKING_LOCK_DESC;
            break;
        case AskAnswerPage::NO_ANSWER:
        default:
            break;
    }
    drawNotice(title, body, {Str::Menu::MENU}, Action{.visible = false});
}

void LKBX::drawReadyToUnlock() {
    DisplayFrame frame(frameDiag::Part::PAGE);
    if (!frame) return;
    clearScreen(display);
    const int top = drawHeading(display, "Ready to unlock");
    display.setFont(&FreeSans9pt7b);
    display.setTextColor(Colors::white);
    wrapText(display, "Your time is complete. The box stays locked until you unlock now or add more time.",
             Display::Padding::P2, top + 14, Display::WIDTH - Display::Padding::P4);
    drawButtons(display, {"Unlock now"}, {"Add time"});
}

const uint16_t grayScaleColors[8] = {
    0xFFFF,  // White          (R: 31, G: 63, B: 31)
    0xDEFB,  // Light gray 1   (R: 27, G: 55, B: 27)
    0xBDF7,  // Light gray 2   (R: 23, G: 47, B: 23)
    0x9CF3,  // Medium gray 1  (R: 19, G: 39, B: 19)
    0x7BEF,  // Medium gray 2  (R: 15, G: 31, B: 15)
    0x5AEB,  // Dark gray 1    (R: 11, G: 23, B: 11)
    0x39E7,  // Dark gray 2    (R: 7,  G: 15, B: 7)
    0x18E3   // Very dark gray (R: 3,  G: 7,  B: 3)
};

void LKBX::drawPage(const TextPage* page) {
    DisplayFrame frame(frameDiag::Part::PAGE);
    if (frame) layoutPage(display, *page);
}

// dark Loading Screen
void LKBX::drawLoadingScreen(const String& title, const String& description) {
    {
        DisplayFrame frame(frameDiag::Part::PAGE);
        if (frame) {
            clearScreen(display);
            const int top = drawHeading(display, title);
            display.setFont(&FreeSans9pt7b);
            display.setTextColor(Colors::white);
            wrapText(display, description.c_str(), loadingPage::kTextX,
                     top + 14, loadingPage::kTextRight);
        }
    }

    if (TaskHandles::loader != nullptr) {
        ESP_LOGW(TASKDEBUG_TAG, "loader task already running, skipping");
        return;
    }

    ESP_LOGD(TASKDEBUG_TAG, "Creating loader task");
    // Only the spinner: the heading and text above are already on the screen.
    startTaskChecked(loadingSpinnerTask, Tasks::loader, this,
                     &TaskHandles::loader);
}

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
//
// They live in this file rather than a file of their own: every file that
// includes LKBX.h carries its own copy of utils/update.h's statics (about
// 1 KB of internal RAM each).

using lockbox::security::kBlePairingRequired;
using lockbox::security::kBluetoothOnlyEnabled;
using lockbox::security::kOwnerControlEnabled;

namespace {

// A text that names the app that controls the box, or asks to, with the name
// cut to fit the page.
String namingApp(const char* before, const char* app, const char* after) {
    return ownerText::naming(freeSans9Glyph, before, app, after).c_str();
}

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

// More time comes from whoever started the lock: the dashboard, or the app
// that controls the box, which the dashboard knows nothing of.
void LKBX::drawAddTime() {
    if (kOwnerControlEnabled) {
        String app;
        if (xSemaphoreTake(preferencesMutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
            app = ownerSession::reportLocked().inUseBy;
            xSemaphoreGive(preferencesMutex);
        }
        if (!app.isEmpty()) {
            drawNotice(Str::Screen::ADD_TIME_TITLE,
                       namingApp(Str::Screen::OWNER_ADD_TIME_BEFORE,
                                 app.c_str(),
                                 Str::Screen::OWNER_ADD_TIME_AFTER),
                       Action{.visible = false}, backAction);
            return;
        }
    }
    drawQRCode(Str::Screen::ADD_TIME_TITLE, Str::Screen::ADD_TIME_DESC,
               String(RAD_SERVER) + "/app", "Dashboard",
               Action{.visible = false}, backAction);
}

void LKBX::serviceBlePairing() {
    if (!kBlePairingRequired) return;
    // The window first, then the page: a page opens its window after the
    // machine has entered it, so an open window seen on a pairing page is
    // that page's.
    const bool windowOpen = radBleServer.pairingWindowOpen();
    const bool onWelcomePage = sm->is("init.preflight.welcome"_s);
    if (blePairing::closesStrayWindow(windowOpen,
                                      onWelcomePage ||
#if LKBX_OWNER
                                          sm->is("lockMenu.pairing"_s) ||
#endif
                                          sm->is("blePairing"_s))) {
        radBleServer.closePairingWindow();
        dropPendingChange();
        return;
    }
    blePairing::Phase phase;
    uint32_t code;
    if (blePairingUi.take(phase, code)) {
        sm->process_event(BlePairingChanged{});
        return;
    }
    if (onWelcomePage &&
        blePairing::welcomeReopensWindow(windowOpen, blePairingUi.phase()))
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

bool LKBX::blePairingCanRetry() const {
    return !radBleServer.pairingWindowOpen() &&
           blePairingUi.phase() != blePairing::Phase::paired;
}

void LKBX::forgetBlePairings() {
    if (kBluetoothOnlyEnabled &&
        chosenToForget == MenuItemE::BLUETOOTH_ONLY) {
        bleForgetOk = bluetoothOnly::store(!bluetoothOnly::on());
        return;
    }
    if (kOwnerControlEnabled && chosenToForget == MenuItemE::REMOVE_OWNER) {
        bleForgetOk = boxOwner::remove();
        return;
    }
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

// Forget Bluetooth, Remove Owner and Bluetooth Only have the two pages below
// in common: each asks first, then says what came of it.
#if LKBX_OWNER
bool LKBX::choseForget() {
    const int chosen = normalizeOption(encoder.readEncoder(), menuSize);
    chosenToForget = activeMenu[chosen].id;
    return chosenToForget == MenuItemE::FORGET_BLUETOOTH ||
           chosenToForget == MenuItemE::REMOVE_OWNER ||
           (kBluetoothOnlyEnabled &&
            chosenToForget == MenuItemE::BLUETOOTH_ONLY);
}
#endif

void LKBX::drawBleForgetConfirm() {
    if (kBluetoothOnlyEnabled &&
        chosenToForget == MenuItemE::BLUETOOTH_ONLY) {
        const String app = boxOwner::storedName();
        const bool on = bluetoothOnly::on();
        drawNotice(
            Str::Screen::BLE_ONLY_TITLE,
            on ? namingApp(Str::Screen::BLE_ONLY_TURN_OFF_BEFORE, app.c_str(),
                           Str::Screen::BLE_ONLY_TURN_OFF_AFTER)
               : namingApp("", app.c_str(),
                           Str::Screen::BLE_ONLY_TURN_ON_AFTER),
            {on ? Str::Action::TURN_OFF : Str::Action::TURN_ON}, backAction);
        return;
    }
    if (kOwnerControlEnabled && chosenToForget == MenuItemE::REMOVE_OWNER) {
        drawNotice(Str::Screen::OWNER_REMOVE_TITLE,
                   namingApp("", boxOwner::storedName().c_str(),
                             Str::Screen::OWNER_REMOVE_AFTER),
                   {Str::Action::REMOVE}, backAction);
        return;
    }
    drawNotice(Str::Screen::BLE_FORGET_TITLE, Str::Screen::BLE_FORGET_DESC,
               {Str::Action::FORGET}, backAction);
}

void LKBX::drawBleForgotten() {
    // serviceBluetoothOnly() restarts the box from this page.
    if (kBluetoothOnlyEnabled && bleForgetOk && bluetoothOnly::restartDue()) {
        const bool changed = chosenToForget == MenuItemE::BLUETOOTH_ONLY;
        drawNotice(!changed              ? Str::Screen::OWNER_REMOVED_TITLE
                   : bluetoothOnly::on() ? Str::Screen::BLE_ONLY_OFF_TITLE
                                         : Str::Screen::BLE_ONLY_ON_TITLE,
                   changed ? Str::Screen::BLE_ONLY_RESTARTS_DESC
                           : Str::Screen::BLE_ONLY_OWNER_REMOVED_DESC,
                   Action{.visible = false}, Action{.visible = false});
        return;
    }
    if (kBluetoothOnlyEnabled &&
        chosenToForget == MenuItemE::BLUETOOTH_ONLY) {
        drawNotice(Str::Screen::BLE_ONLY_FAILED_TITLE,
                   Str::Screen::BLE_ONLY_FAILED_DESC, {Str::Action::DONE},
                   backAction);
        return;
    }
    if (kOwnerControlEnabled && chosenToForget == MenuItemE::REMOVE_OWNER) {
        drawNotice(bleForgetOk ? Str::Screen::OWNER_REMOVED_TITLE
                               : Str::Screen::OWNER_REMOVE_FAILED_TITLE,
                   bleForgetOk ? Str::Screen::OWNER_REMOVED_DESC
                               : Str::Screen::OWNER_REMOVE_FAILED_DESC,
                   {Str::Action::DONE}, backAction);
        return;
    }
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

#if LKBX_OWNER

// The page of an app that asks to control the box (services/owner.h; not in
// staging and production builds yet, BleControlPolicy.h).
//
// The question comes up over the home menu, Settings or Bluetooth Pairing,
// and only a press of the box's own button says yes. The page then waits for
// the app to confirm its key, and says how that ended (utils/ownerPage.h).
// Requests and phones that leave change the question on other tasks; the
// delay task takes each change and sends the page a BlePairingChanged, so the
// drawing runs there (OwnerTransitions.inc).

void LKBX::serviceOwner() {
    const bool changed =
        sm->is("ownerClaim"_s)
            ? ownerScreen.isOutOfDate(boxOwner::question().revision)
            : boxOwner::asks() &&
                  (sm->is("home.idle"_s) || sm->is("home.settings"_s) ||
                   sm->is("blePairing"_s));
    if (changed) sm->process_event(BlePairingChanged{});
}

ownerPage::Page LKBX::nextOwnerPage(const boxOwner::Question& question) const {
    return ownerPage::next(ownerScreen.page(), question.state,
                           boxOwner::exists());
}

void LKBX::openOwnerPage() {
    ownerScreen.open();
    drawOwnerPage();
}

void LKBX::drawOwnerPage() {
    const boxOwner::Question question = boxOwner::question();
    const ownerPage::Page page = nextOwnerPage(question);
    bool drawn = false;
    switch (page) {
        case ownerPage::Page::CLOSED:
            return;  // the delay task's next pass leaves the page
        case ownerPage::Page::ASKING:
            drawn = drawNotice(Str::Screen::OWNER_ASK_TITLE,
                               namingApp(Str::Screen::OWNER_ASK_BEFORE,
                                         question.app,
                                         Str::Screen::OWNER_ASK_AFTER),
                               {Str::Action::ALLOW}, {Str::Action::REFUSE});
            break;
        case ownerPage::Page::WAITING:
            drawn = drawNotice(Str::Screen::OWNER_WAITING_TITLE,
                               namingApp(Str::Screen::OWNER_WAITING_BEFORE,
                                         question.app,
                                         Str::Screen::OWNER_WAITING_AFTER),
                               Action{.visible = false},
                               {Str::Action::CANCEL});
            break;
        case ownerPage::Page::DONE:
            drawn = drawNotice(
                Str::Screen::OWNER_DONE_TITLE,
                namingApp("", question.app, Str::Screen::OWNER_DONE_AFTER),
                {Str::Action::DONE}, backAction);
            break;
        case ownerPage::Page::FAILED:
            drawn = drawNotice(
                Str::Screen::OWNER_FAILED_TITLE,
                namingApp("", question.app, Str::Screen::OWNER_FAILED_AFTER),
                {Str::Action::DONE}, backAction);
            break;
    }
    // A busy display: the delay task's next pass tries again.
    if (!drawn) return;
    ownerScreen.drew(page, question.revision);
    if (page == ownerPage::Page::ASKING)
        boxOwner::questionShown(question.revision);
}

void LKBX::allowOwner() {
    if (pressedOnTheBox() && boxOwner::allow()) drawOwnerPage();
}

#endif  // LKBX_OWNER

#if LKBX_BLUETOOTH_ONLY

// The box runs the way it was last told to from its next start, and that is
// now: the wearer has chosen it, or the owner that it was for has gone. The
// page that says so stays up for a moment, and the app that gave the box up
// gets its answer.
void LKBX::serviceBluetoothOnly() {
    constexpr uint32_t kBeforeRestartMs = 2000;
    const bool due = bluetoothOnly::restartDue() &&
                     (sm->is("bleForget.done"_s) || sm->is("home.idle"_s) ||
                      sm->is("home.settings"_s));
    if (!due) {
        bluetoothOnlyChangedMs = 0;
        return;
    }
    if (bluetoothOnlyChangedMs == 0) bluetoothOnlyChangedMs = millis();
    if (millis() - bluetoothOnlyChangedMs < kBeforeRestartMs) return;
    ESP_LOGI(BLE_TAG, "Restarting %s Bluetooth only",
             bluetoothOnly::on() ? "without" : "with");
    ledcWrite(0, 0);
    Motor::clear();
    esp_restart();
}

#endif  // LKBX_BLUETOOTH_ONLY
