# Lockbox — Developer Documentation

Lockbox is ESP32-S3 firmware for a smart chastity lock: DC motor, magnetic sensors, TFT + rotary encoder UI, MQTT/HTTP dashboard sync, BLE.

**[Build your own firmware](build-your-own.md)** takes you from a fresh copy of the source to your own firmware on a Lockbox.

States, sensors and timing limits, as a person using the Lockbox meets them, are in the reference at [dev.researchanddesire.com/lkbx](https://dev.researchanddesire.com/lkbx).

## Tech stack

| Component | Detail |
|-----------|--------|
| MCU | ESP32-S3-WROOM-1, N16R8 or N16R2 (16 MB flash, 8 MB or 2 MB PSRAM) |
| Framework | Arduino 2.0.17 on ESP-IDF 4.4.7, FreeRTOS |
| C++ | gnu++17 |
| State machine | Boost.SML (`include/boost/sml.hpp`) |
| Display | Adafruit ST7789 320×240 |
| Motor | DC + INA219 current sense |
| Comms | MQTT, WiFi (WiFiManager), NimBLE |

## Build

```bash
cd software/firmware
pio run -e community -t upload   # your own firmware on the connected Lockbox
pio test -e test                 # unit tests, no Lockbox needed
```

[Architecture](architecture.md) lists the other build profiles, and [`software/dev/`](https://github.com/researchanddesire/lkbx/blob/main/software/dev/README.md) explains the local services that the development builds talk to.

## Repository layout

- `software/firmware/`: the PlatformIO project (`src/`, `include/`, `lib/`, `boards/`, `test/`, `platformio.ini`).
- `software/scripts/`: build-hook helpers, release, screen capture and rig tooling.
- `software/dev/`: local HTTPS and MQTT services for development builds.
- `hardware/`: parts list, printed parts, circuit board and cables.
- `assembly-docs/`: the assembly guide.

See [Architecture](architecture.md) for state machine and task structure. Full reference: [`AGENTS.md`](https://github.com/researchanddesire/lkbx/blob/main/AGENTS.md) in the repository root.
