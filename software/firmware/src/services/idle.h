#ifndef LOCKBOX_IDLE_H
#define LOCKBOX_IDLE_H

// Dims and darkens the screen, puts the box to sleep, and keeps the status
// bar up to date while the screen is on (ui/statusBar.h).
void initIdleTask();

// Asks the idle task to end and waits for it. It is never deleted from
// outside: it may be holding the display or the settings. False when it is
// still there after two seconds; it then ends on its own.
bool stopIdleTask();

#endif  // LOCKBOX_IDLE_H
