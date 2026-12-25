#ifndef SOFTWARE_UPDATE_H
#define SOFTWARE_UPDATE_H

#include <Arduino.h>
#include <WiFi.h>
#include <esp_flash.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>

#include "FirmwareUpdateRuntime.h"
#include "constants/PerferenceKeys.h"
#include "constants/Version.h"
#include "services/settings.h"
#include "utils/getEfuseMac.h"
#include "utils/updateCheck.h"

#include "../constants/LogTags.h"

#ifndef FIRMWARE_TRACK
#define FIRMWARE_TRACK "main"
#endif

#ifndef FIRMWARE_BUILD_SHA
#define FIRMWARE_BUILD_SHA "unknown"
#endif

// The firmware update check and install (utils/update.cpp).
//
// What a check staged (the dashboard's decision, about 1 KB, and the image
// hash its signature vouches for) lives in update.cpp, once. It used to be
// defined in this header, in an anonymous namespace, and the state machine's
// header includes this one: each of the 17 source files that include it got
// a copy of its own, 16.7 KB of internal RAM for as long as the box is up, of
// which only the copy in LKBX.wifi.cpp was ever used. Keep state out of this
// header.

// What this firmware reports about itself to the dashboard's update check.
firmware::DeviceReport currentFirmwareReport();

// Asks the dashboard whether an update is due and stages a verified offer.
// True only for an offer the box will install. What it found is recorded for
// the Updating page (utils/updateCheck.h): a check that got no answer or an
// offer that was refused is not "up to date".
bool checkDatabaseForUpdate();

// The boot check: an update is due and this release has not already failed
// to install by itself. Always false on a community build, which stays until
// its owner asks for the official release (utils/communityBuild.h).
bool shouldForceUpdate();

// A check has staged a verified release that is due, so nothing is left to
// ask before installing it.
bool firmwareUpdateIsStaged();

// Stages a release (unless one is staged) and records the attempt, before
// anything is stopped for the install.
bool prepareSoftwareUpdate();

// Installs the staged release and restarts. Returns only when it failed.
bool updateSoftware();

bool confirmRunningFirmwareIfPending();
void finalizeHealthyFirmwareBoot();

// On a community build, at start: forgets which signed release this box ran
// before. On any other build it does nothing.
void forgetReplacedRelease();

#endif  // SOFTWARE_UPDATE_H
