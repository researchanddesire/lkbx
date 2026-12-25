# Architecture

Source paths below are relative to the PlatformIO project in `software/firmware/`.

## State machine

Everything the Lockbox does goes through one Boost.SML state machine with about
70 states. `src/state/LKBX.h` holds the table of transitions, and the
`src/state/LKBX.*.cpp` files draw the pages and do the work. Events include
`ButtonPress`, `Lock`, `Unlock`, `Break`, `WifiConnected`, `Done` and `Error`.
Guards cover lock status, paddle position, online state, calibration and
emergency lockout. `StateLogger` logs events, guards, actions and transitions.

A source file that sends an event to the state machine makes the compiler work
through all of its states, which takes a lot of memory. The build therefore
compiles only two such files at a time. When you add one, add it to
`software/firmware/heavy_sources.py` too; a test tells you if you forget.

## FreeRTOS tasks

These run for as long as the Lockbox is up. Names, stack sizes and priorities
are in `src/tasks/TaskParams.h`.

| Task | Core | Role |
|------|------|------|
| Button | 0 | Reads the buttons every 25 ms |
| Delay | 1 | Timed steps between pages, questions to Chaster, reading the state from the dashboard |
| Idle | 0 | Dims the screen, puts the Lockbox to sleep, draws the status bar |
| Activity log | 0 | Sensor and state logs, repeated reports, the Wi-Fi setup portal, reconnecting |
| HTTP worker | 0 | One HTTPS request at a time |

A page that moves, such as a menu, a countdown or an animation, has a drawing
task on core 1 that ends with the page. A task's stack is one block of internal
memory, which is short on this chip, so start tasks with the functions in
`src/tasks/TaskStart.h` and handle the case that one could not be created.

## Idle / sleep

`NOT_IDLE` → (30 s) → `IDLE` → (2 min) → `PSEUDO_SLEEP` → (10 min) → deep sleep, all counted from the last interaction. A button wakes the Lockbox up. See [Power Management](hardware/power-management.md).

## Motor calibration

First boot auto-detects motor pin inversion and button swap; stored in NVS (`isMotorInverted`, `isButtonInverted`).

## Communication

- **MQTT:** one command topic and one topic each for state reports and logs, QoS 2, TLS in production. Once the dashboard has given a Lockbox its command key, commands and reports are encrypted and signed. See [State and Sync](hardware/state-and-sync.md).
- **HTTP:** `{RAD_SERVER}/api/lockbox/...` for sign-in and state sync.
- **BLE:** NimBLE, on from boot and kept beside MQTT on every build profile; it is released only for a Wi-Fi firmware update. Staging and production builds answer Bluetooth reads only (`sensor.read`, `setting.read`) and accept one legacy write, Wi-Fi setup on the welcome page; development builds keep the full control surface for bench work (`lib/LockboxSecurity/src/BleControlPolicy.h`).

`RAD_SERVER`, `MQTT_SERVER` and `MQTT_PORT` are build flags in `platformio.ini`.
Development builds get theirs from `software/dev/dev_services.py`.

## Build profiles

| Profile | Dashboard | Use |
|---------|-----------|-----|
| `community` | dashboard.researchanddesire.com | [Your own firmware](build-your-own.md) on your own Lockbox. Finds out whether the board is R2 or R8 |
| `development-r2`, `development-r8` | Services on your own computer | Work on the firmware with full logs and debug information |
| `staging-r2`, `staging-r8` | Staging | Our automatic hardware tests |
| `production-r2`, `production-r8` | dashboard.researchanddesire.com | Official releases |
| `test`, `test_native` | None | Unit tests on your computer |
