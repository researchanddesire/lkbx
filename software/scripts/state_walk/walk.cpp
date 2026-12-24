// The state walk: see README.md. Unfinished: the firmware's own sources
// compile here as they are, but the walk itself and the functions that
// standins.h only declares are still to be written, so this does not link yet.

#include "standins.h"

// The firmware's own sources, unchanged.
#include "state/LKBX.h"
#include "services/helpers/initMQTT.h"
#include "constants/Pins.cpp"
#include "motor/Motor.cpp"
#include "tasks/TaskParams.cpp"
#include "utils/clockCorrection.cpp"
#include "state/LKBX.cpp"
#include "state/LKBX.break.cpp"
#include "state/LKBX.menu.cpp"
#include "state/LKBX.chaster.cpp"
#include "state/LKBX.acceptLock.cpp"
#include "state/LKBX.wifi.cpp"
