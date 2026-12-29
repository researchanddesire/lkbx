// Compile the real sleep service against hardware fakes, keeping its guards,
// event handler, wake-source setup and peripheral sequencing under test.
#define LOCKBOX_DISPLAY_H
#define LOCKBOX_INA_H
#define LOCKBOX_LOCAL_ENDS_H
#define LOCKBOX_MOTOR_H
#define LOCKBOX_SAVED_TIMER_SLEEP_H
#define LOCKBOX_SERVICES_OWNER_SESSION_H
#define RTC_DATA_ATTR
#include "sleep_fakes.h"
#include "../../src/services/sleep.cpp"

namespace Pins { namespace Buttons { int buttonEnter = 12; } }
