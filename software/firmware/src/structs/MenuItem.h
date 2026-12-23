#ifndef LOCKBOX_MENUITEM_H
#define LOCKBOX_MENUITEM_H

#include <Arduino.h>

#include "BleControlPolicy.h"
#include "constants/PerferenceKeys.h"
#include "constants/menuPalette.h"
#include "constants/strings.h"
#include "ui/iconsSmall.h"

// numeric enum for every menu item ever.
enum MenuItemE {
    LOCK,
    LOCK_TIMER,
    WIFI_SETTINGS,
    UPDATE,
    SLEEP,
    PAIRING,
    ENROL_IN_ALPHA,
    UNENROL_FROM_ALPHA,
    ABOUT,
    SETTINGS,
    RESTART,
    BACK,
    EMERGENCY,
    BREAK,
    VOTE,
    BLUETOOTH_PAIRING,
    FORGET_BLUETOOTH,
    UNLOCK,
    REMOVE_OWNER,
    BLUETOOTH_ONLY,
};

// struct for menu item. Assignable, so the lock menu can be assembled at run
// time (see LKBX::drawEmergencyMenu).
struct MenuItem {
    MenuItemE id;
    const char* name;
    const uint8_t* bitmap;

    int color = -1;
    int unfocusedColor = -1;

    const char* setting = "";
};

// MainMenu
static const MenuItem mainMenu[] = {
    {MenuItemE::LOCK_TIMER, Str::Menu::LOCK, bitmap_clock},
    {MenuItemE::LOCK, Str::Menu::LOCK_FOREVER, bitmap_locked},
    {MenuItemE::SETTINGS, Str::Menu::SETTINGS, bitmap_settings},
    {MenuItemE::SLEEP, Str::Menu::SLEEP, bitmap_sleep},
};

static const int numMainMenu = sizeof(mainMenu) / sizeof(mainMenu[0]);

// EmergencyMenu
static const MenuItem lockedMenu[] = {
    {MenuItemE::BACK, Str::Menu::GO_BACK, bitmap_back},
    {MenuItemE::SLEEP, Str::Menu::SLEEP, bitmap_sleep},
    {MenuItemE::WIFI_SETTINGS, Str::Menu::WIFI_SETTINGS, bitmap_wifi},
    {MenuItemE::BREAK, Str::Menu::TAKE_A_BREAK, bitmap_coffee,
     .setting = Keys::Session::isBreak},
    {MenuItemE::EMERGENCY, Str::Menu::EMERGENCY_UNLOCK, bitmap_emergency,
     MenuPalette::emergencyFocused, MenuPalette::emergencyUnfocused,
     .setting = Keys::Session::isEUnlock},
    {MenuItemE::RESTART, Str::Menu::RESTART_DEVICE, bitmap_restart},
};

static const MenuItem settingsMenu[] = {
    {MenuItemE::BACK, Str::Menu::GO_BACK, bitmap_back},
    {MenuItemE::WIFI_SETTINGS, Str::Menu::WIFI_SETTINGS, bitmap_wifi},
    {MenuItemE::PAIRING, Str::Menu::PAIRING, bitmap_link},
#if LKBX_BLE_PAIRING
    // Phones and computers pair over Bluetooth by typing the code this page
    // shows (BleControlPolicy.h, LKBX.BasicPages.cpp).
    {MenuItemE::BLUETOOTH_PAIRING, Str::Menu::BLUETOOTH_PAIRING,
     bitmap_ble_connect},
    {MenuItemE::FORGET_BLUETOOTH, Str::Menu::FORGET_BLUETOOTH, bitmap_ble_off},
#endif
    {MenuItemE::UPDATE, Str::Menu::UPDATE_DEVICE, bitmap_update},
    {MenuItemE::ENROL_IN_ALPHA, Str::Menu::ENROL_IN_ALPHA, researchAndDesireBeaker02},
    {MenuItemE::RESTART, Str::Menu::RESTART_DEVICE, bitmap_restart},
    // Last, so the menu of a box without an owner ends before them
    // (settingsMenuFor).
#if LKBX_BLUETOOTH_ONLY
    {MenuItemE::BLUETOOTH_ONLY, Str::Menu::BLUETOOTH_ONLY, bitmap_ble_on},
#endif
#if LKBX_OWNER
    {MenuItemE::REMOVE_OWNER, Str::Menu::REMOVE_OWNER, bitmap_link_broken},
#endif
};

static const int numSettingsMenu =
    sizeof(settingsMenu) / sizeof(settingsMenu[0]);

#if LKBX_BLUETOOTH_ONLY
// Settings of a box that is switched to Bluetooth only
// (services/bluetoothOnly.h): nothing that needs Wi-Fi.
static const MenuItem bluetoothOnlySettingsMenu[] = {
    {MenuItemE::BACK, Str::Menu::GO_BACK, bitmap_back},
    {MenuItemE::BLUETOOTH_ONLY, Str::Menu::BLUETOOTH_ONLY, bitmap_ble_on},
#if LKBX_BLE_PAIRING
    {MenuItemE::BLUETOOTH_PAIRING, Str::Menu::BLUETOOTH_PAIRING,
     bitmap_ble_connect},
    {MenuItemE::FORGET_BLUETOOTH, Str::Menu::FORGET_BLUETOOTH, bitmap_ble_off},
#endif
    {MenuItemE::RESTART, Str::Menu::RESTART_DEVICE, bitmap_restart},
    {MenuItemE::REMOVE_OWNER, Str::Menu::REMOVE_OWNER, bitmap_link_broken},
};
#endif

static const MenuItem lockedMenuNoEUnlock[] = {
    {MenuItemE::BACK, Str::Menu::GO_BACK, bitmap_back},
    {MenuItemE::SLEEP, Str::Menu::SLEEP, bitmap_sleep},
    {MenuItemE::WIFI_SETTINGS, Str::Menu::WIFI_SETTINGS, bitmap_wifi},
    {MenuItemE::BREAK, Str::Menu::TAKE_A_BREAK, bitmap_coffee,
     .setting = Keys::Session::isBreak},
    {MenuItemE::RESTART, Str::Menu::RESTART_DEVICE, bitmap_restart},
};

// rad-app#3406: this list used to offer Take A Break too, so a session with
// breaks off showed it and then answered "Breaks Not Enabled".
static const MenuItem lockedMenuNoBreak[] = {
    {MenuItemE::BACK, Str::Menu::GO_BACK, bitmap_back},
    {MenuItemE::SLEEP, Str::Menu::SLEEP, bitmap_sleep},
    {MenuItemE::WIFI_SETTINGS, Str::Menu::WIFI_SETTINGS, bitmap_wifi},
    {MenuItemE::EMERGENCY, Str::Menu::EMERGENCY_UNLOCK, bitmap_emergency,
     MenuPalette::emergencyFocused, MenuPalette::emergencyUnfocused,
     .setting = Keys::Session::isEUnlock},
    {MenuItemE::RESTART, Str::Menu::RESTART_DEVICE, bitmap_restart},
};

static const MenuItem lockedMenuNoBreakNoEUnlock[] = {
    {MenuItemE::BACK, Str::Menu::GO_BACK, bitmap_back},
    {MenuItemE::SLEEP, Str::Menu::SLEEP, bitmap_sleep},
    {MenuItemE::WIFI_SETTINGS, Str::Menu::WIFI_SETTINGS, bitmap_wifi},
    {MenuItemE::RESTART, Str::Menu::RESTART_DEVICE, bitmap_restart},
};

// One of the menus above, with its length.
struct MenuList {
    const MenuItem* items;
    int size;
};

// Settings: Bluetooth Only and Remove Owner only while an app controls the box
// (services/owner.h).
inline MenuList settingsMenuFor(bool hasOwner,
                                [[maybe_unused]] bool bluetoothOnly) {
#if LKBX_BLUETOOTH_ONLY
    if (bluetoothOnly) {
        return {bluetoothOnlySettingsMenu,
                sizeof(bluetoothOnlySettingsMenu) /
                    sizeof(bluetoothOnlySettingsMenu[0])};
    }
#endif
    constexpr int forOwners = int(lockbox::security::kOwnerControlEnabled) +
                              int(lockbox::security::kBluetoothOnlyEnabled);
    return {settingsMenu, numSettingsMenu - (hasOwner ? 0 : forOwners)};
}

// The lock menu for a session's settings: Take A Break only when breaks are
// allowed, Emergency Unlock only when emergency unlock is allowed
// (LKBX::drawEmergencyMenu; test_lock_menu pins every combination).
inline MenuList lockedMenuFor(bool emergencyUnlockAllowed, bool breakAllowed) {
    if (emergencyUnlockAllowed && breakAllowed)
        return {lockedMenu, sizeof(lockedMenu) / sizeof(lockedMenu[0])};
    if (emergencyUnlockAllowed)
        return {lockedMenuNoBreak,
                sizeof(lockedMenuNoBreak) / sizeof(lockedMenuNoBreak[0])};
    if (breakAllowed)
        return {lockedMenuNoEUnlock,
                sizeof(lockedMenuNoEUnlock) / sizeof(lockedMenuNoEUnlock[0])};
    return {lockedMenuNoBreakNoEUnlock,
            sizeof(lockedMenuNoBreakNoEUnlock) /
                sizeof(lockedMenuNoBreakNoEUnlock[0])};
}

// What the lock menu follows: the settings of the lock that is running.
struct LockMenuSettings {
    bool emergencyUnlock;
    bool breaks;
    bool voteLink;
};

// A local lock (Lock Forever or the wearer's own timer) has no keyholder: it
// always offers Emergency Unlock and never Take A Break or a voting link, as on
// a box that has never held a session. The session store can still hold a
// dashboard offer that was declined, or never accepted, before the local lock
// began (the declined id is kept until the dashboard clears it): its settings
// are not this lock's (rad-app#3452). Accepting or applying a dashboard
// session ends local play (saveState), so a dashboard lock always follows its
// own settings (LKBX::drawEmergencyMenu; test_lock_menu).
inline LockMenuSettings lockMenuSettingsFor(bool localLock,
                                            bool storedEmergencyUnlock,
                                            bool storedBreaks,
                                            bool storedVoteLink) {
    if (localLock) return {true, false, false};
    return {storedEmergencyUnlock, storedBreaks, storedVoteLink};
}

// Added to the lock menu, right after Go Back, while the session has a voting
// link (Chaster Share links). It opens the link as a QR code.
static const MenuItem voteMenuItem = {MenuItemE::VOTE, Str::Menu::VOTE_LINK,
                                      bitmap_link};

// Added to the lock menu, right after Go Back (and the vote item), for a hidden
// timer the dashboard decides: the wearer asks to unlock from here, because
// the box never shows Ready to unlock for it (utils/chasterAsk.h).
static const MenuItem askUnlockMenuItem = {MenuItemE::UNLOCK, Str::Menu::UNLOCK,
                                           bitmap_unlocked};

// Added to the lock menu, right after Wi-Fi Settings, while an app controls
// the box: its owner's phone may have to be paired while the box is locked.
static const MenuItem pairingMenuItem = {MenuItemE::BLUETOOTH_PAIRING,
                                         Str::Menu::BLUETOOTH_PAIRING,
                                         bitmap_ble_connect};

// Room for the longest lock menu plus the items above.
static constexpr int maxLockedMenuItems =
    lockbox::security::kOwnerControlEnabled ? 9 : 8;

#endif  // LOCKBOX_MENUITEM_H
