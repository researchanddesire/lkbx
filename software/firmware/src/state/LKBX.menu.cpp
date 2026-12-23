#include "LKBX.h"

#include "services/doze.h"
#include "services/hardwareHealth.h"
#include "services/radHil.h"
#include "services/tasks.h"
#include "structs/MenuItem.h"
#include "ui/menuUI.h"
#include "utils/clearDisplay.h"

namespace sml = boost::sml;
using namespace sml;

namespace {
// How often the menu task looks at the dial. A turn is then on the screen
// within one refresh of the panel or two, and a look costs next to nothing.
constexpr uint32_t kDialPollMs = 15;
// The pause after a picture. Short, so that a fast turn gets as many pictures
// as the panel can take, and long enough for the core's other tasks.
constexpr uint32_t kAfterPictureMs = 5;
// While the screen is off, and between two reports of progress.
constexpr uint32_t kRestingPollMs = 100;
}  // namespace

bool LKBX::onMenuPage() const {
    // Add any states that you want to support here.
    return sm->is("home.idle"_s) || sm->is("home"_s) ||
           sm->is("home.settings"_s) || sm->is("lockMenu"_s);
}

// Puts a menu page on the screen: the first picture here and now, on the
// task that enters the page, and the menu task then follows the dial.
void LKBX::showMenu(const MenuItem *items, int size) {
    encoder.setAcceleration(0);
    encoder.setBoundaries(0, size - 1, true);
    encoder.setEncoderValue(0);

    // A page being entered and restoreMenu can both get here.
    std::lock_guard<std::mutex> lock(menuTaskStart);
    activeMenu = items;
    menuSize = size;
    menuVisit.fetch_add(1);

    {
        DisplayFrame frame(frameDiag::Part::MENU);
        if (frame) {
            // Without a buffer the menu fills in slowly, so it is left to
            // the menu task and this one only clears the page.
            if (display.buffered()) {
                MenuUI::draw(display, 0, size, items);
            } else {
                clearScreen(display);
            }
        }
    }

    // The task of the menu before this one goes on with the new menu. It is
    // never deleted from here: it may be holding the display.
    if (TaskHandles::drawMenu != nullptr) return;

    ESP_LOGD(TASKDEBUG_TAG, "Creating draw menu task");
    // The stack of the page's task before this one is freed a moment after
    // the page was left, so a first attempt can fail where a second succeeds.
    // If it still does not fit, the menu follows the dial once it does
    // (restoreMenu).
    startTaskWithRetry(drawMenuTask, Tasks::drawMenu, this,
                       &TaskHandles::drawMenu);
}

// The main menu and the settings. The lock menu has a way in of its own
// (drawEmergencyMenu), and the emulator runs tell the two apart by it.
void LKBX::drawMenu(const MenuItem *items, int size) { showMenu(items, size); }

// Follows the dial for as long as a menu page is up, whichever menu it is.
void LKBX::runMenu() {
    const MenuItem *items = nullptr;
    int size = 0;
    uint32_t visit = 0;
    bool drawn = false;
    int drawnValue = 0;
    // How often a page had been cleared when the menu was drawn: a page drawn
    // since has wiped it (utils/clearDisplay.h).
    uint32_t drawnClears = 0;
    uint32_t reportedMs = 0;

    while (true) {
        if (menuVisit.load() != visit) {
            std::lock_guard<std::mutex> lock(menuTaskStart);
            items = activeMenu;
            size = menuSize;
            visit = menuVisit.load();
            drawn = false;
        }
        if (!onMenuPage()) {
            std::lock_guard<std::mutex> lock(menuTaskStart);
            // A menu entered since the look counts on this task.
            if (menuVisit.load() != visit) continue;
            TaskHandles::drawMenu = nullptr;
            return;
        }

        if (static_cast<uint32_t>(millis() - reportedMs) >= kRestingPollMs) {
            reportedMs = millis();
#ifdef RAD_HIL_VARIANT
            radHilProgress(sm->is("home.idle"_s) && isUnlocked() &&
                           !isPaddleLocked());
#endif
            // Continue reporting normal task progress when the screen
            // dims/sleeps. A heartbeat from another task alone must not hide
            // a frozen menu task.
            if (drawn && sm->is("home.idle"_s)) hardwareHealthMenuProgress();
        }

        // If we're sleeping, don't draw anything (poll often so encoder ISR
        // wake is noticed quickly).
        if (idleState != IdleState::NOT_IDLE) {
            doze::pause(kRestingPollMs);
            continue;
        }

        const int value = encoder.readEncoder();
        const bool due = !drawn || value != drawnValue;
        if (due) {
            DisplayFrame frame(frameDiag::Part::MENU);
            // Looked at again with the display held. Another page draws
            // itself after the state has changed, so a menu drawn while this
            // still is the box's page never covers the page after it.
            if (frame && menuVisit.load() == visit && onMenuPage()) {
                const bool stillUp =
                    drawn && screenClears.load(std::memory_order_relaxed) ==
                                 drawnClears;
                MenuUI::draw(display, value, size, items,
                             stillUp ? drawnValue : MenuUI::kNothingShown);
                drawn = true;
                drawnValue = value;
                drawnClears = screenClears.load(std::memory_order_relaxed);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(due ? kAfterPictureMs : kDialPollMs));
    }
}

void LKBX::drawMenuTask(void *pvParameters) {
    static_cast<LKBX *>(pvParameters)->runMenu();
    vTaskDelete(nullptr);
}

// A menu page needs its task to follow the dial. If the task could not be
// created when the page was entered (no free block of internal RAM for its
// stack), the menu stood still for as long as the box sat on it, and after a
// memory shortage that is the home menu. So the task is started here once it
// fits (utils/missingTask.h). Called from the activity log task.
void LKBX::restoreMenu() {
    const bool onMenu = sm->is("home.idle"_s) || sm->is("home.settings"_s) ||
                        sm->is("lockMenu"_s);
    if (!menuWatch.due(onMenu, TaskHandles::drawMenu != nullptr, millis())) {
        return;
    }

    std::lock_guard<std::mutex> lock(menuTaskStart);
    // The page started its own task since the look.
    if (TaskHandles::drawMenu != nullptr) return;

    // One attempt: this is tried again at the next look. A task started for
    // a page that has just been left ends by itself on its first pass.
    if (startTaskChecked(drawMenuTask, Tasks::drawMenu, this,
                         &TaskHandles::drawMenu)) {
        ESP_LOGW(MENU_UI_TAG,
                 "The menu task was not running; started it, the menu "
                 "follows the dial now");
    }
}

void LKBX::drawEmergencyMenu() {
    bool localLock = false;
    bool isEUnlock = false;
    bool isBreak = false;

    // get preferences access
    if (xSemaphoreTake(preferencesMutex, portTICK_PERIOD_MS * 1000) == pdTRUE) {
        preferences.begin(Keys::base);
        localLock = preferences.getBool(Keys::Base::isLocalPlay, false);
        preferences.end();
        preferences.begin(Keys::session);
        isEUnlock = preferences.getBool(Keys::Session::isEUnlock, true);
        isBreak = preferences.getBool(Keys::Session::isBreak,
                                      kBreakAllowedWhenUnset);
        preferences.end();
        xSemaphoreGive(preferencesMutex);
    }

    // A local lock never takes the settings of a dashboard offer still in the
    // session store (rad-app#3452).
    const LockMenuSettings settings = lockMenuSettingsFor(
        localLock, isEUnlock, isBreak, !readVoteUrl().isEmpty());
    const MenuList menu = lockedMenuFor(settings.emergencyUnlock, settings.breaks);

    // With a voting link the menu offers it right after Go Back, and a hidden
    // timer the dashboard decides offers Unlock after that. A box with an
    // owner offers Bluetooth Pairing after Wi-Fi Settings, or in place of it
    // when it is switched to Bluetooth only. The longest menu with all of them
    // still fits (maxLockedMenuItems).
    const bool offersVote = settings.voteLink;
    const bool offersUnlock = lockMenuAsksToUnlock();
    const bool offersPairing =
        lockbox::security::kBlePairingRequired && boxOwner::exists();
    const bool offersWifi = !bluetoothOnly::on();
    const int extras =
        int(offersVote) + int(offersUnlock) + int(offersPairing);
    if ((extras == 0 && offersWifi) ||
        menu.size + extras > maxLockedMenuItems) {
        showMenu(menu.items, menu.size);
        return;
    }

    static MenuItem lockedMenuWithExtras[maxLockedMenuItems];
    int size = 0;
    for (int i = 0; i < menu.size; i++) {
        const bool isWifi = menu.items[i].id == MenuItemE::WIFI_SETTINGS;
        if (offersWifi || !isWifi)
            lockedMenuWithExtras[size++] = menu.items[i];
        if (offersPairing && isWifi)
            lockedMenuWithExtras[size++] = pairingMenuItem;
        if (menu.items[i].id != MenuItemE::BACK) continue;
        if (offersVote) lockedMenuWithExtras[size++] = voteMenuItem;
        if (offersUnlock) lockedMenuWithExtras[size++] = askUnlockMenuItem;
    }
    showMenu(lockedMenuWithExtras, size);
}
