#ifndef LOCKBOX_DOZE_H
#define LOCKBOX_DOZE_H

#include <Arduino.h>

#include "BleControlPolicy.h"

// What a box that is switched to Bluetooth only (services/bluetoothOnly.h)
// does on battery instead of going into deep sleep, where Bluetooth could not
// reach it: it dozes. The screen is dark, and the chip is in light sleep
// except when it advertises, answers a client, or when the tasks of the box
// have their look around once a second (utils/dozePolicy.h).
//
// The idle task starts and ends a doze. Everything else only asks:
//
// - A loop that looks at something every so many milliseconds waits with
//   pause(). One bare delay of 25 ms anywhere would keep the chip awake for a
//   good part of the time.
// - Whatever needs the box to be awake calls wake(). setNotIdle does, so a
//   change of state, a command of the owner and a pairing code all do. A press
//   comes in by an interrupt.
//
// The chip's pins are set up for it in begin(): the SDK disconnects every pin
// during light sleep that it has not been told to leave alone. A pin that the
// firmware starts to use belongs in the list there
// (software/scripts/test_bluetooth_only_wiring.py).
//
// In a build without the mode (kBluetoothOnlyEnabled) nothing of this exists,
// and pause() is the plain delay it stands for.
namespace doze {

#if LKBX_BLUETOOTH_ONLY

// Before the button pins are set up at a start. A crash in a doze resets the
// processor cores only, so the pins still interrupt as they did in it.
void forgetPresses();

// Once, at the end of setup(). Unless the box is switched to Bluetooth only it
// just keeps the Bluetooth controller from sleeping, which this build's
// SDK settings make it do by itself.
void begin();

// Whether the box stays within reach on battery, so never sleeps deeply. Not
// once its battery is low.
bool replacesDeepSleep();

// enterSleep() is about to choose what may wake the box from deep sleep.
void prepareDeepSleep();

bool dozing();

// The idle task's wait while the screen is dark: `awakeMs`, or until the next
// look around of a box that dozes. Starts and ends the doze.
void rest(uint32_t awakeMs);

// The idle task is about to light the screen, or to do something else that a
// dozing box does not do.
void end();

// The panel takes 120 ms to wake up. Returns once it can show a picture.
void waitForPanel();

// The wait between two looks of a loop, `ms` for a box that is awake.
void pause(uint32_t ms);

// Any task. The box is awake again within a few milliseconds, with a dark
// screen, and stays so for a few seconds.
void wake();

// A phone or computer has just connected, any task. A dark screen shows for a
// few seconds that the box is in use, no brighter than one about to go dark.
void showForAWhile();

// Sleep in the menu of a box that does not sleep deeply: the screen is to go
// dark now. It is asked for on the way to the page that comes after the menu,
// which lights the screen, so the button task does it once that page is there.
void askForDark();
void darkenIfAsked();

#else

inline void forgetPresses() {}
inline void begin() {}
constexpr bool replacesDeepSleep() { return false; }
inline void prepareDeepSleep() {}
constexpr bool dozing() { return false; }
inline void rest(uint32_t awakeMs) { vTaskDelay(pdMS_TO_TICKS(awakeMs)); }
inline void end() {}
inline void waitForPanel() {}
inline void pause(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
inline void wake() {}
inline void showForAWhile() {}
inline void askForDark() {}
inline void darkenIfAsked() {}

#endif  // LKBX_BLUETOOTH_ONLY

}  // namespace doze

#endif  // LOCKBOX_DOZE_H
