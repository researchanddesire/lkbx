# Architecture

Source paths below are relative to the PlatformIO project in `software/firmware/`.

## State machine

Core logic is a Boost.SML state machine in `src/state/LKBX.h` (~62 states). Events include `ButtonPress`, `Lock`, `Unlock`, `Break`, `WifiConnected`, `Done`, `Error`. Guards cover lock status, paddle position, online state, calibration, and emergency lockout.

Logging via `StateLogger` traces events, guards, actions, and transitions.

## FreeRTOS tasks

| Task | Core | Role |
|------|------|------|
| WiFi | 1 | Monitor/reconnect every 30s |
| Button | 0 | Button input 25ms tick |
| Idle | 0 | Idle → pseudo-sleep → deep sleep |

## Idle / sleep

`NOT_IDLE` → (30s) → `IDLE` → (2min) → `PSEUDO_SLEEP` → (5min) → deep sleep (ext0 wakeup on button).

## Motor calibration

First boot auto-detects motor pin inversion and button swap; stored in NVS (`isMotorInverted`, `isButtonInverted`).

## Communication

- **MQTT:** subscribe/publish on device MAC, QoS 2, TLS in production
- **HTTP:** `{RAD_SERVER}/api/lockbox/...` for state sync
- **BLE:** NimBLE, on from boot and kept beside MQTT on every build profile; it is released only for a Wi-Fi firmware update. Staging and production builds answer Bluetooth reads only (`sensor.read`, `setting.read`) and accept one legacy write, Wi-Fi setup on the welcome page; development builds keep the full control surface for bench work (`lib/LockboxSecurity/src/BleControlPolicy.h`)

Configure `RAD_SERVER` and `MQTT_SERVER` in `platformio_private.ini`.
