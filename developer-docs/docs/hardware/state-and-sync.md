# State and Sync

Firmware details of non-volatile state persistence, dashboard synchronization, timer storage, and motor calibration. For the user-facing behavior, see [Offline Mode](https://docs.researchanddesire.com/lockbox/technical/offline-mode/), [Timer Duration Limits](https://docs.researchanddesire.com/lockbox/technical/timer-duration-limits/), and [Calibration](https://docs.researchanddesire.com/lockbox/device-states/calibration/).

## NVS persistence

State is preserved across restarts, power cycles, WiFi disconnections, and deep sleep using non-volatile storage (NVS):

| Data | Storage |
|------|---------|
| Lock state (locked/unlocked) | Non-volatile memory |
| Lock end time | Non-volatile memory |
| Session settings | Non-volatile memory |
| WiFi credentials | Non-volatile memory |
| Calibration data | Non-volatile memory |

After a complete power loss the device restores its locked state on boot.

## Dashboard sync (MQTT)

Sync happens over MQTT for real-time responsiveness (subscribe/publish on the device MAC, QoS 2, TLS in production). Payload categories:

### Outgoing (device → dashboard)

- Lock state changes
- Button presses
- Sensor readings
- Emergency unlock usage
- Break timing

### Incoming (dashboard → device)

The device takes two MQTT commands and nothing else (`src/services/helpers/initMQTT.h`):

- `sync`: the session the dashboard holds (lock state, start and end time, break settings, timer display, freeze and Chaster control). The device applies it through its state machine. While it holds a locked session, a sync that names another session, or none, is not applied: the device reads its state from the dashboard over HTTPS instead.
- `reboot`: clears the pairing flag and restarts.

The direct lock, unlock and timer commands were removed in firmware 1.21.70. A device that has been given a command key accepts only encrypted, signed commands.

## WiFi reconnection

When WiFi drops during operation the device keeps running locally and attempts automatic reconnection every **30 seconds**. On reconnection it syncs state with the dashboard.

## Timer storage and unit conversion

Lock durations are stored internally in **milliseconds**. Unit → millisecond conversion constants:

| Unit | Milliseconds |
|------|--------------|
| 1 second | 1,000 |
| 1 minute | 60,000 |
| 1 hour | 3,600,000 |
| 1 day | 86,400,000 |
| 1 week | 604,800,000 |
| 1 month | 2,629,746,000 (~30.44 days) |
| 1 year | 31,556,952,000 (~365.24 days) |

Month and year use average lengths (`2629746000` ms and `31556952000` ms) to account for varying month lengths and leap years.

### Encoder unit-range mapping

The encoder maps to a time unit based on the current value; crossing a range boundary switches the active unit and resets the arc indicator:

| Unit | Range | Increment |
|------|-------|-----------|
| Seconds | 30–59 s | 1 second |
| Minutes | 1–119 min | 1 minute |
| Hours | 2–23 h | 1 hour |
| Days | 1–27 days | 1 day |
| Weeks | 4–7 weeks | 1 week |
| Months | 2–11 months | 1 month |
| Years | 1–1000 years | 1 year |

The encoder has acceleration enabled: slow turns produce single-increment changes; fast turns jump in larger steps. The page opens at 1 minute. The table is `utils/timerDial.h`: every step is longer than the one before it, also where the unit changes.

## Motor calibration (firmware)

On first boot (or after a reflash/factory reset that clears NVS), the device auto-detects hardware orientation and persists the result to NVS:

- `isMotorInverted` — whether the motor drive direction must be inverted for this hardware
- `isButtonInverted` — whether the Enter/Back button pins are swapped

Calibration waits for a press of the right button, which shows which of the two pins it is on, and then runs a sensor-verified lock/unlock cycle to detect motor inversion:

1. Motor attempts to lock
2. Sensors verify the lock position
3. Motor attempts to unlock
4. Sensors verify the unlock position

The resulting `isMotorInverted` / `isButtonInverted` flags are written to NVS. Calibration runs again when NVS is cleared, or when someone chooses Calibrate on the page of E-LOCK-1, E-LOCK-2 or E-LOCK-3. It then runs with the stored flags, so its result keeps them or turns them round: a paddle that follows both commands keeps `isMotorInverted`, one that does the opposite flips it. Sensor verification uses the same TMR/Hall logic described in [Sensor System](/lockbox/hardware/sensor-system/).

## Related developer pages

- [Sensor System](/lockbox/hardware/sensor-system/) — TMR/Hall detection logic used during calibration
- [Power Management](/lockbox/hardware/power-management/) — sleep states and timer-based wake
- [Architecture](/lockbox/architecture/) — MQTT/HTTP/BLE communication and NVS usage
