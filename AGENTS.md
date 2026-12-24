# AGENTS.md - Chastity Lockbox (LKBX)

## Repository

- `researchanddesire/Open-Source-Chastity-Lockbox_LKBX` is the canonical LKBX firmware, hardware and assembly-docs repository. Its history restarts at a single 2026-10-20 import of firmware 1.21.62; never rewrite `main` or `staging` history again.
- `researchanddesire/__legacy_Lockbox` (formerly `Lockbox`) is retired: its Actions and GitHub Pages are off. Do not land work there.
- Use `AJ <ajay.koenig@gmail.com>` for commits. GitHub-facing text never mentions AI agents or tools.

## Branch and Release Policy

These rules are the same in every R+D repository (rad-app, OSSM, LKBX, DTT, RADR and RadBLE) and apply to everyone who changes this one, people and coding agents alike. The repository's own details follow them.

### What `main` and `staging` mean

- **`main` is production.** What is on `main` is what customers get: the live dashboard, the published documentation and the firmware release line. Treat every merge into `main` as a release. Firmware has one more manual step after `main`; see "Firmware releases after `main`" below.
- **`staging` is release-candidate work.** It holds finished, reviewed work that is waiting to go to production. `staging` is promoted to `main` as a whole, in one same-repository `staging` → `main` pull request, so everything merged into `staging` reaches production at the next promotion. Nothing is left out at promotion time: keep `staging` ready to ship.

### Which pull request your work needs

1. **A hotfix opens a pull request into `main`.** A hotfix is an urgent fix for a problem in production. Branch from `origin/main`, keep the change to the fix itself, and open a ready-for-review pull request into `main`. After it merges, `main` is carried back into `staging`.
2. **A feature opens a pull request into `staging`.** Features, improvements, non-urgent repairs, refactors and tooling are feature work. Branch from `origin/staging` and open a ready-for-review pull request into `staging` once the work is complete, tested and meant to ship. It is checked and tested before it is merged into `staging`. `staging` is merged into `main` when a release is due; do not open or merge a `staging` → `main` promotion unless AJ asks for one.
3. **Experimental or unfinished work opens a draft pull request into `staging`.** Prototypes, concepts, spikes, hardware concepts, work that still needs design or testing, and anything nobody has agreed to ship stay in a **draft** pull request into `staging`. A draft is never merged. Mark it ready for review only when the work is finished and meant to ship; from then on it is feature work. If you are not sure whether work is ready, leave it as a draft.

Never merge a draft, and never merge experimental work into `staging` just to keep it somewhere: the next promotion takes it to production. A promotion has already carried experimental work into `main` this way.

### Firmware releases after `main`

A firmware merge into `main` does not reach customer devices by itself. It allocates the next version, then builds, signs and publishes an immutable `validating` candidate. Once the candidate passes validation it becomes the latest build, on the Internal channel that only R+D devices follow. A person then checks it and promotes it by hand on the admin firmware page: Alpha (early testers), then Beta (wider testing), then Production (all customers). Never skip, automate or work around that step.

### In this repository

- Persistent branches are lowercase `staging` and `main`. Fetch before branching.
- The firmware directory is the PlatformIO project in `software/firmware/` (`src/`, `include/`, `lib/`, `boards/`, `test/`, `platformio.ini`, `partition.csv`, `sdkconfig*`, `CMakeLists.txt` and the build hooks) plus `software/scripts/patch_sdk_security.py`, which every device build applies. `FIRMWARE_PATHS` in `pr-firmware.yml` and `pr-target-policy.yml` and the `publish_firmware.yml` push paths define it; keep them in sync.
- Firmware feature work enters `staging` first: branch from `origin/staging` and open the PR into `staging`. Promote with a same-repository `staging` → `main` PR.
- A firmware hotfix goes to `main` directly from a `fix/<issue>` branch (an owner prefix such as `AJ/fix/<issue>` also works) started from `origin/main`. `PR target policy` refuses firmware changes into `main` from any other branch except the `staging` promotion, and counts both only from branches of this repository, never from a fork.
- `PR target policy` lets changes outside the firmware directory (documentation, hardware, BOMs, workflows) into either branch, and they need no build or hardware checks. The check does not choose the target for you; the rules above do. Documentation and BOM corrections for what already ships go to `main`, because the documentation site publishes from `main` only (see "Documentation (rad-app hub spoke)" below); documentation for work that has not reached `main` waits until it has. A workflow or tool that is broken on `main` gets a hotfix. New hardware, workflow and tooling work is feature work for `staging`, and hardware concepts are experimental: keep them as drafts.
- Drafts are validated like ready pull requests: `pr-firmware.yml` runs when a pull request opens and on every push, not when it is marked ready. Each push to a firmware draft takes a turn on the shared Test Rig, so push a draft when you want it validated.
- On every push to `main` and once a day, `hotfix-sync.yml` merges `main` back into `staging` directly as `rad-version-control[bot]` (main wins documentation and the firmware version). It opens a non-draft `main` → `staging` PR only when staging changed the same code.
- Firmware versions are allocated only for merges into `main`: `publish_firmware.yml` runs `.github/scripts/allocate_version.sh` (identical in every firmware repository), commits `AUTO: Version bump main <version>` to `Version.h` and `version.json` as `rad-version-control[bot]`, then builds, signs and publishes the candidate. Staging merges allocate nothing. Never hand-edit the version.
- `rad-version-control[bot]` bypasses every branch ruleset so version bumps and syncs push directly.
- Squash feature and fix PRs into one focused commit with a concise, imperative title. Merge `staging` → `main` promotions and `main` → `staging` sync PRs with a merge commit; never squash or rebase them.
- Staging firmware reports the `staging` track and uses `https://staging.researchanddesire.com`; main firmware reports `main` and uses `https://dashboard.researchanddesire.com`.

## Firmware Releases

- Releases go only to the R+D firmware control plane (`/api/internal/firmware/v1`) and Supabase Storage bucket `lkbx-firmware`. Devices and the RAD app update only through `/api/firmware/v1/check` and the web-flasher catalog. Never publish firmware through GitHub Pages, `docs/`, or committed binaries.
- Devices download artifacts only from the dashboard's own Storage hosts, `acjajruwevyyatztbkdf.supabase.co` (production) and `meuaxbjzqrszxdvmacug.supabase.co` (staging), on every build track (`TRUSTED_ARTIFACT_HOSTS` in `lib/FirmwareUpdateProtocol`): the control plane can move a box to the other track. Moving firmware Storage to another host (a custom domain, a new project) needs a firmware release that trusts it first.
- `publish_firmware.yml` runs on firmware-input pushes to `main`: it allocates the next version, commits `AUTO: Version bump main <version>` as `rad-version-control[bot]`, builds R2 and R8, and publishes immutable *validating* candidates with signed provenance. Do not hand-edit `software/firmware/src/constants/Version.h` to release.
- `finalize_release.yml` (manual, production) tags a main release only after the control plane reports both variants ready with build, unit, integration, artifact and hardware validations passed. Rollout stays a control-plane action.
- A box installs a Wi-Fi update only when the release's signed provenance verifies and covers exactly what the dashboard offers (`provenance::stageUpdate` and `checkSignedOffer` in `lib/FirmwareUpdateProtocol`): a token from a trusted release key for the offered track, device type, board (`r2` or `r8`), version, build, kind and application image. An offer that requires any image besides that application (a filesystem included) is refused, and the download is checked against the signed hash (`installSignedApplication`). A refusal is logged as `Refusing firmware update release=... version=...: <reason>` and the box carries on without the update. An older signed release is installed like a newer one, so a rollback set on the admin firmware page reaches boxes. Releases up to 1.21.41 were signed as one `default` image without a board, so a rollback to one of them is refused as other hardware; every release from 1.21.42 names its board. Never add an install path that skips these checks.
- Settings > Update Device (and an update the dashboard pushes) ends on "You're up to date!" only when the dashboard answered that no update is due. A check that got no answer, an offer the box refused and an update that could not start end on "Update Check Failed", which says which and offers Retry and Back (`utils/updateCheck.h`, `state/UpdateResultTransitions.inc`, `test_update_check`; rad-app#3398). The boot check still carries on without an update when it fails.
- `publish_immutable_firmware.py` publishes every release with its provenance and fails when the control plane will not take it; it sends the publish token only to the fixed dashboard hosts (`control_plane_urls`).
- Environments: `firmware-production` (branch `main`) holds `FIRMWARE_PUBLISH_TOKEN`, `FIRMWARE_PROVENANCE_SIGNING_KEY_PEM` and `RAD_VERSION_CONTROL_PRIVATE_KEY`; `firmware-staging` (branch `staging`) holds the staging publish token and signing key, and no workflow here deploys it, because only `main` publishes. `version-control` (branch `main`) holds `RAD_VERSION_CONTROL_PRIVATE_KEY` for `hotfix-sync.yml` and `trigger-assembly-docs.yml`, with `deployment: false` so it records no deployments. A job that reads the App key runs only from `main`, declares one of these environments, pins its actions by SHA and mints its token with named `permission-*` inputs; pull-request workflows never read it (`.github/scripts/test_workflow_secrets.py`). Never print, log or commit secret values.
- `.github/scripts/firmware_provenance_test_vector.json` is signed by a throwaway key (kid `rd-fw-test-vector-2026-11-04`, private half destroyed), never a release key. Tests trust its `publicKeyPem` explicitly; the release trust maps in the scripts and `FirmwareProvenance.h` must never list it. To change the claims, sign a new vector with a new throwaway key. Never sign test data with a release key.

## Supabase

- The only Supabase project agents and workflows address is `acjajruwevyyatztbkdf`. Name it explicitly in every remote operation; never infer a project from a URL, environment variable, cached CLI link, neighboring repository or prior conversation.
- Workflows never read the organization secret `SUPABASE_ACCESS_TOKEN` (a Supabase management token) or any other Supabase key that is not bound to a protected environment; `.github/scripts/test_hil_evidence.py` fails if a workflow reads one.
- Firmware releases reach it only through the dashboard firmware API. PR hardware evidence videos go to its private `hil-evidence` bucket through the dashboard: `/api/internal/firmware/v1/pr-evidence` signs uploads and links for the PR workflow attempt's GitHub OIDC identity, inside that attempt's own folder.

## Documentation (rad-app hub spoke)

- `assembly-docs/**` on `main` is authoritative for the LKBX assembly site. The rad-app hub imports this spoke's current `main` head (product `lockbox`, path `assembly-docs`); it keeps no spoke SHAs or baselines. `trigger-assembly-docs.yml` notifies the hub on `main` pushes only.
- Documentation changes land on `main` only and reach `staging` through the main → staging back-merge; `main` wins docs conflicts. Never sync or reconcile docs on `staging`.
- Every `assembly-docs` change on `main`, including a deletion, reaches the live site within minutes without review. Ask AJ before any change that could remove written documentation.
- Keep `assembly-docs/_bom/source.json` at `{"repo": "Open-Source-Chastity-Lockbox_LKBX", "commit": "main"}`. Whenever `_bom/bom.csv` changes, regenerate `_bom/bom.json` (same repo/commit, columns and rows parsed from the CSV) in the same commit, or the hub import fails.
- Never rewrite `main` history, and keep `trigger-assembly-docs.yml` on `main`.
- `developer-docs/**` is not published automatically. The old `trigger-dev-docs.yml` dispatch was removed on 2026-11-04: its token was invalid and `researchanddesire/dev-docs` no longer listens for it.
- Keep assembly docs as English Fumadocs MDX with `meta.json`; keep `_bom/` CSV, provenance and generated JSON together. Hardware sources live in `hardware/cad/`, `hardware/pcb/` and `hardware/cables/`. Do not commit generated assembly-site output, rendered BOM HTML, `.DS_Store`, `cable-export/` or cable render outputs.
- Product BOMs list cable harnesses as top-level assemblies; link Wireviz `.bom.tsv` output instead of copying child cable rows into `hardware/bom.csv`.

## Technician Build PC

- Use the `$build-pc` skill for the Windows workstation technicians use to build and flash devices for sale. Keep its checkout on a clean, current `main`; preserve unexpected work before synchronizing.
- Repair build-machine tooling there, but fix tracked code or configuration in this repository through the normal branch workflow.

## Overview

Lockbox is an ESP32-S3 smart lock device firmware. It controls a DC motor lock mechanism with magnetic sensors, a TFT display, rotary encoder UI, and communicates with the RAD Dashboard via MQTT and HTTP. Built with PlatformIO, Arduino framework, and Boost.SML state machine.

## Tech Stack

- **MCU:** ESP32-S3-DevKitC-1-N16R8V
- **Framework:** Arduino + FreeRTOS
- **C++ Standard:** C++17 (gnu++17)
- **State Machine:** Boost.SML (header-only, `include/boost/sml.hpp`)
- **Display:** Adafruit ST7789 (320x240 TFT)
- **Motor:** DC motor with INA219 current sensing
- **Comms:** MQTT (esp_mqtt_client), WiFi (WiFiManager), BLE (NimBLE — on from boot and kept beside MQTT on every build profile; released only for a firmware update)
- **Build:** PlatformIO development/staging/production R2 and R8 profiles, plus native test profiles

## Quick Commands

```bash
cd software/firmware
pio run -e development-r8          # Use r2 for the verified R2 board
pio run -e staging-r2 -e staging-r8 # Build both staging artifacts
pio run -e production-r2 -e production-r8 # Compile both production profiles
pio run -e test -t test          # Run unit tests (native platform)
pio check                        # Run clang-tidy static analysis
```

## Project Structure

All software lives in `software/`:

```
software/
├── firmware/   # PlatformIO project; run `pio` here
├── scripts/    # build-hook helpers, release, screen capture and rig (hil/) tooling
└── dev/        # local services: compose.yaml, dev_services.py, fixture/ (Mosquitto fixtures or local RAD App front)
```

Firmware sources in `software/firmware/`:

```
src/
├── main.cpp                 # Entry point, FreeRTOS task setup (WiFi, Button, Idle)
├── constants/               # Pin definitions, colors, sizes, config, menu structure
│   ├── Pins.h/cpp          # Hardware pin assignments (extern for calibration swap)
│   ├── Config.h            # Font and LED config
│   ├── Colors.h            # ST77xx display color definitions
│   ├── Sizes.h             # Display dimensions (320x240)
│   ├── Menu.h              # Menu item definitions
│   ├── PerferenceKeys.h    # NVS preference key namespaces
│   ├── Version.h           # Version info
│   └── copy/               # Localization strings (en-us.h, fr.h)
├── motor/
│   └── Motor.h/cpp         # DC motor lock/unlock with INA219 current monitoring
├── services/                # Hardware drivers and system services
│   ├── board.h             # Board init (pins, NTP, MQTT, WiFi)
│   ├── display.h/cpp       # The display, its mutex and DisplayFrame (see "Drawing")
│   ├── bufferedDisplay.h/cpp # ST7789 TFT driver that draws in a picture in PSRAM
│   ├── frameDiag.h/cpp     # Frame meter, bench builds only
│   ├── encoder.h           # Rotary encoder (AiEsp32RotaryEncoder)
│   ├── ina.h               # INA219 power monitor
│   ├── magnetics.h         # Hall effect + TMR sensors (paddle detection)
│   ├── mqtt.h/cpp          # MQTT client (esp_mqtt_client, QoS 2)
│   ├── nimble.h            # BLE server, service, characteristic, legacy write queue
│   ├── ntp.h               # NTP time sync
│   ├── wm.h                # WiFi Manager (captive portal)
│   ├── machine.h           # State machine container
│   ├── settings.h          # NVS Preferences wrapper (mutex-protected)
│   ├── tasks.h             # FreeRTOS task handles
│   └── helpers/initMQTT.h  # MQTT event handler & init
├── state/                   # Boost.SML state machine (core logic)
│   ├── LKBX.h/cpp          # State machine definition (~62 states)
│   ├── LKBX.animation.cpp  # Animation states
│   ├── LKBX.BasicPages.cpp # Basic UI pages
│   ├── LKBX.break.cpp      # Break feature
│   ├── LKBX.menu.cpp       # Menu rendering
│   ├── LKBX.timer.cpp      # Timer countdown
│   ├── LKBX.wifi.cpp       # WiFi states
│   ├── Events.h            # Event structs (ButtonPress, Lock, Unlock, etc.)
│   ├── Actions.h           # Transition actions (lambdas)
│   └── Guard.h             # Transition guards (isLocked, isOnline, etc.)
├── structs/                 # Data structures (MenuItem, Action, Version, etc.)
├── ui/                      # Icon bitmaps and menu rendering
├── pages/                   # Text-based UI page definitions
└── utils/                   # Helpers (OTA update, formatting, BLE protocol, etc.)
    ├── StateLogger.h        # Boost.SML event logger
    ├── syncState.h          # Server state synchronization
    ├── update.h             # OTA firmware updates
    ├── RecusiveMutex.h      # Thread-safe recursive mutex wrapper
    └── dashboard.hpp        # Dashboard message parsing
```

Repository root: `assembly-docs/` (self-contained OHAI-style assembly docs), `hardware/pcb/` (KiCad PCB source, footprints, symbols, datasheets, STEP exports and production fab files), and `hardware/cad/` (mechanical enclosure CAD).

## Hardware Pin Map

| Function      | Pin(s)      | Notes                                    |
|---------------|-------------|------------------------------------------|
| Motor A       | 46          | Extern — can be swapped by calibration   |
| Motor B       | 45          | Direction control                        |
| Motor Mode    | 47          | Enable pin                               |
| Button Enter  | 12          | Extern — can be swapped by calibration   |
| Button Back   | 0           | Navigation                               |
| Power Detect  | 8           | USB power switch                         |
| TFT DC        | 7           | SPI data/command                         |
| TFT CS        | 1           | SPI chip select                          |
| TFT Reset     | 16          |                                          |
| TFT MOSI      | 5           | SPI data                                 |
| TFT SCLK      | 2           | SPI clock                                |
| TFT Backlight | 11          | PWM (LEDC channel 0)                     |
| Hall 1        | 6           | Backplate detection                      |
| Hall 2        | 15          | Backplate detection                      |
| TMR 1-3       | 17, 18, 21  | Paddle lock position (2 of 3 = locked)   |
| INA219 SDA    | 9           | I2C power sensor                         |
| INA219 SCL    | 10          | I2C power sensor                         |
| Encoder A/B   | 13, 14      | Rotary encoder                           |
| USB Detect    | 4           | High when USB powered                    |
| Accessory PWR | 48          | External accessory enable                |

## Key Patterns

### State Machine (Boost.SML)

The core logic lives in `src/state/LKBX.h`. The state machine has ~62 states with transitions defined in a table format:

```cpp
// Transition format: source_state + event [guard] / action = target_state
"home"_s + event<ButtonPress> [isCalibrated] / lockAction = "locking"_s
```

- **Thread Safety:** `sml::thread_safe<ESP32RecursiveMutex>`
- **Logging:** `StateLogger` traces all events, guards, actions, and state changes
- **Events:** `ButtonPress`, `BackPress`, `LongPress`, `Lock`, `Unlock`, `Break`, `ForceUpdate`, `WifiConnected`, `Done`, `Error`
- **Guards:** `isLocked()`, `isPaddleLocked()`, `isOnline()`, `isCalibrated()`, `isEmergencyBlocked()`

### FreeRTOS Tasks

Tasks created in `setup()` (`main.cpp`) that run for as long as the box is up:

| Task    | Core | Purpose                                      |
|---------|------|----------------------------------------------|
| Delay   | 1    | Timed steps (`Done`), the start of each boot step's task, the Chaster question, the state read, the deadline of a locked page whose countdown task is missing, the Bluetooth pairing pages, the legacy Bluetooth Wi-Fi setup write, starting to advertise again |
| Button  | 0    | Process button inputs (25ms tick, max prio)  |
| Idle    | 0    | Power management (idle → sleep transitions), the status bar's icons (every 250 ms while the screen is on), waking the screen |
| Activity log | 0 | Sensor and state logs, countdown restore, report retries (the emergency report included), Wi-Fi setup portal, MQTT restart, Wi-Fi station keeper, network recovery |

### Internal RAM and task load

Internal RAM is what the box runs out of (task stacks, TLS, AES DMA blocks, Wi-Fi and Bluetooth buffers); PSRAM is plentiful. These rules came out of the 2026-12-18 memory work (`software/scripts/memdiag/`, emulator scenarios `lock-cycles` and `page-visits`); keep them when adding code.

- **No task for a poll.** A task that only looks at a queue or a flag every so often costs its whole stack for as long as the box is up. The legacy Bluetooth write queue had one (6.6 KB for one Wi-Fi setup message in a box's life); the delay task serves it now (`serviceLegacyBle`). Give new periodic work to the delay task (100 ms) or the activity log task before creating a task, and keep each pass non-blocking.
- **A task that ends clears its handle, and no task ends another.** A task deleted from outside keeps what it held. Opening a menu deleted the menu task of the page before; when that task was sending its picture, the display lock was gone for good, no page was drawn from then on and the box restarted by itself (2026-12-21 rig run on R8, rad-app#3519). A page that needs a running task to do something else tells it so (`menuVisit`, `stopIdleTask`), and the task ends by itself once its page has gone. Only the update ends another task, the sign-in task, with the settings and the display held (`software/scripts/test_task_endings.py`).
- **A page's task ends with its page.** The worker of the pairing pages stayed for good and kept its 5 KB stack until the box restarted. A page entered again just as its task ends gets it back from the activity log task (`restoreMenu`, `restorePairingPoll`, `utils/missingTask.h`).
- **Boot steps get their tasks from the delay task** (`utils/bootStep.h`, `LKBX::serviceBootSteps`, `test_boot_step`). A step's page only asks for its task; the delay task starts it 30 to 130 ms later, when the step before has ended and the idle task has given its stack back. Started from the entry action, as before, each new stack was taken while the old one was still held, and offline (every step ends at once) three or four stacks stood at the same time. A new boot step is added to `bootStep::Step`, `wantsBootStep` and `startBootStep`, never started from its entry action.
- **Work out what a page says, then draw it only when that changed** (`ui/countdownFrame.h`, `test_countdown_frame`). The countdown task still looks every 100 ms, so it follows a freeze, added time and the deadline closely, but it only makes up the line's text and layout (`countdownFrame::Band`); the band is written and sent when that differs from the one on the screen. The break page and the status bar's icons do the same. A page that clears the screen counts it (`screenClears` in `utils/clearDisplay.h`), which is how the countdown learns that its band is gone: clear a page through `clearScreen`, never with a `fillRect` of your own.
- **Nothing writes to flash on a timer of its own.** Every NVS write stops both cores for a moment. The break page stamped `breakLast` four times a second; it is written on entry, every 5 s and when the page is left.
- **NimBLE's host pools come from PSRAM** (`services/bleHostMemory.cpp`, the two `-Wl,--wrap=nimble_platform_mem_*` flags in `ble_flags`). NimBLE-Arduino asks for internal RAM by name, about 12 KB for packet buffers, GATT tables and connection records that only the host task reads. The controller's own memory is not touched. Without PSRAM the wrap falls back to internal RAM.
- **The MQTT client has no WebSocket transports** (`CONFIG_MQTT_TRANSPORT_WEBSOCKET*` off in `sdkconfig.defaults`): the broker is reached over `mqtts://` on every profile, and each transport kept a 1 KB buffer for the client's lifetime.
- **No state in a header.** An object defined in a header (a `static`, or one in an anonymous namespace) is built into every source file that includes it. The staged update record of `utils/update.h` stood in internal RAM 17 times that way, 16.7 KB of which one copy was used; it lives in `utils/update.cpp` now. `memdiag.py statics` lists what stands in internal RAM and what stands there more than once, and `Firmware CI` fails a build whose repeats take more than 4 KB.
- **The frame MQTT commands are put together in comes from PSRAM** (`commandFrame` in `services/helpers/initMQTT.h`): 8 KB that only the MQTT task touches, taken at the first use and kept. A large buffer that one task fills and reads gets its memory from `lockboxAllocPreferPsram`, not a static array.
- **The Updating page asks on a small stack and installs on a large one** (`LKBX::startUpdate`, `runUpdateCheck`, `test_update_check`). Settings > Update Device and an update the dashboard pushes start `updateCheck` (9.9 KB, the stack of the check at boot). Only a verified release that is due goes on to `updateTask` (26.5 KB), which the delay task starts once the check's stack has come back (`bootStep::Step::UPDATE_INSTALL`). A release the check at boot staged still starts `updateTask` at once. Before, the install task did the asking: online on R8 its stack could not be found in one piece, or left too little for the secure connection of the check, and the page ended on "Update Check Failed" (rad-app#3489). The check takes a TLS turn of its own (`TlsUser::UPDATE`).
- **Measure before changing a stack.** `software/scripts/memdiag/` builds a staging or development image that logs free internal RAM, the largest block, every task's core, stack headroom and run time, and (with heap task tracking) internal bytes per task, every 10 s; `lkbx_mem_session.py` plays a session on a rig unit and `memdiag.py` reports and compares. Emulator figures are offline figures: they show what a change frees, not what R8 has left under TLS.

### Drawing

Every page draws on `BufferedDisplay` (`services/bufferedDisplay.h`), which keeps the 320 x 240 picture the pages draw and a copy of what the panel shows in PSRAM (`lib/FrameBuffer`, 309 KB for both, the same file in the RADR firmware: change both together, `test_frame_buffer`). These rules came out of the 2026-12-21 frame rate work.

- **A drawing is one `DisplayFrame`** (`services/display.h`): it takes `displayMutex`, the page clears its area and draws itself from the top in the picture, and the end of the scope sends the panel only what differs from what it shows. So a page appears at once, a changed digit costs a few milliseconds, and nobody needs a canvas of their own to avoid flicker. Never take `displayMutex` elsewhere, and never draw outside a frame.
- **Test the frame, then the state.** A frame that could not get the display within 100 ms is false: draw nothing and try again on the next pass. A task that draws parts of a page looks again, inside the frame, whether its page is still up (`sm->is` takes no lock), so an old part cannot land on a new page.
- **Nothing slow inside a frame**: no settings, no network, no `process_event`, no delay. Read first, then open the frame.
- **Text that needs a background of its own** goes through `ui::TextCanvas` (1 bit per pixel, PSRAM) and `drawBitmap`. `GFXcanvas1` and `GFXcanvas16` take their memory from internal RAM up to 4 KB.
- **Follow the dial and the buttons every 15 ms, and draw only what they changed.** A click counts when the button is let go: the buttons have no double click handler, because with one the library holds every click back for 400 ms (`utils/pressPair.h` drops the second click of a quick pair instead, as before). Animations keep their pace with `vTaskDelayUntil`.
- **The pages that only wait** (Updating, Calibrating Motor) have their text on the left and the spinner on the right (`ui/loadingPage.h`, `test_qr_page_text`). There is no room for both one above the other: the spinner stood over the words "not turn off the" until a run in the emulator showed it.
- **The panel can lose its picture** (a motor movement beside its cable, a long time dark). `display.sendWhole()` makes the next frame send all of it: the check after every motor movement and waking the screen do that.
- **Measure it.** Builds with the memory diagnostics (`software/scripts/memdiag/`) also log how many pictures each part of the screen got, the time to draw and to send them, and the time from a press to the answer (`services/frameDiag.h`).

### Idle/Sleep States

```
NOT_IDLE → (30s) → IDLE → (2min) → PSEUDO_SLEEP → (5min) → SLEEP (deep sleep)
```

Deep sleep uses ext0 wakeup on button press.

- A box asleep on battery wakes itself for its deadlines (`storedSleepDelayMs`, `utils/timerSleep.h`): two minutes before a visible lock timer (at the deadline itself for a hidden one), and 10 minutes before the end of a break it is on (`kBreakWakeMarginMs`, at least once a day for a longer break). Inside those windows it does not deep-sleep (a delay of 1), nor for 10 minutes after a break's deadline, so the break page ends the break, or reports it missed and locks again, on time. A break still standing after that (an unanswered dashboard end request) sleeps until a press, as before. Before, a sleeping box knew only the lock and emergency deadlines and slept through the end of a break (rad-app#2964).
- A press on a box in deep sleep only restarts it, and End Break is back only after the boot sync (Wi-Fi, sign-in, state read). On boxes whose Enter button calibrated onto GPIO46, which is not an RTC pin, Enter cannot wake the box from deep sleep at all: only Back and USB power do. Keep the break wake margin longer than a slow boot.

### Motor Calibration

On first boot, the motor calibration routine auto-detects:
- **Pin inversion:** Whether motor A/B need swapping
- **Button swap:** Whether enter button and motor pins are swapped (board v1.0 has the button on GPIO46 and MTR1 on GPIO12)
- Stored in NVS preferences: `isMotorInverted`, `isButtonInverted`

Calibrate on the error pages (E-LOCK-1, -2 and -3) runs it again, with the settings the box has. So what it sees says whether those are right, not what they are (`utils/calibration.h`, `test_calibration`): a paddle that follows keeps the direction, one that does the opposite turns it, and one that does not move leaves it and the box uncalibrated. A press on the button's pin keeps the two pins, one on the motor's pin changes them over; `Pins::setButtonSwapped` is the only place that sets them. Before, the result was taken for the wiring itself, and every other calibration turned a box with a turned motor or with its button on GPIO46 round (rad-app#3772). `software/scripts/test_calibration_wiring.py` calibrates all four kinds of box five times in a row with the firmware's own code.

### Communication

**MQTT:**
- Subscribe: `<MAC_ADDRESS>` (receives commands); after a v2 sign-in `v2/<deviceId>` instead (`cloudTopic()`)
- Publish: `<MAC_ADDRESS>` (state), `<MAC_ADDRESS>/log` (activity logs), or the same under `v2/<deviceId>`
- QoS 2, TLS on port 8883 (prod), plain on 1883 (dev)
- The broker's certificate is checked against the firmware's list of root certificates, the one HTTPS uses (`trustBroker` in `services/mqtt.cpp`): ESP-IDF's list and DigiCert's current roots in `certs/digicert-g5.pem`, which that list lacks. Never pin one root again: DigiCert retires the one the broker uses today, and a box that knows no other is then off the broker until it has been updated (rad-app#3769). `certificate_bundle_check.py` fails every build whose list lacks one of them, and `software/scripts/test_broker_roots.py` covers it. A build folder from before a change of `sdkconfig.defaults` keeps its old settings: delete `software/firmware/.pio` and the `sdkconfig.development-*` files beside it.
- Messages: "locked", "unlocked", "disconnected", "break", "emergency"
- Commands are `sync` and `reboot` only. Never re-add a command that moves the motor directly.
- A `sync` with `clear: true` unlocks only when its `sessionId` is the session the device holds (`utils/serverClear.h`); a clear for another session is ignored. A clear without a `sessionId` comes from a dashboard older than rad-app's 2026-11-04 fix: the device pulls its state over HTTPS (`confirmServerClear`) and unlocks only if the dashboard reports no active session. The HTTPS state route's own `clear` stays authoritative.
- While the box holds a locked session (`locked`, `break` or `break_ending`), an MQTT `sync` that names any other session, or none, is never applied (`utils/heldSession.h`): the device pulls its state over HTTPS instead and applies that answer. A second session can therefore never move the paddle by MQTT; the HTTPS answer, the one session the dashboard considers active, still replaces a session that ended while the box was offline. Re-offers of the held session stay no-ops.

**Device identity (`software/firmware/lib/LockboxSecurity/README.md`):**
- `services/deviceIdentity` owns the device secret and command key (NVS namespace `identity`). Never log either value. The secret goes only to the configured RAD server, and is withheld while the running OTA image is pending verification.
- Firmware burns exactly one eFuse key block, once: the v2 device key the dashboard issues through `POST /api/lockbox/v2/provision` (purpose HMAC_UP, read- and write-protected, highest free key block). `burnDeviceKey` in `services/deviceIdentity` is the only firmware burn path, and `services/deviceKeyProvisioning` runs every refusing check (image confirmed, no key yet, free block, USB or battery >= 3.5 V) before it asks for a key. Development builds burn only simulated eFuses (`development-r8-virtual-efuse`) unless built with `LKBX_ALLOW_REAL_EFUSE_BURN`. Never log the key, the token or the v1 secret.
- `software/scripts/provision_device_identity.py` stays a manual factory tool, and rig or CI automation must never run it. A unit it provisioned holds a key the dashboard does not know, so it never signs in with v2; do not use it on units that will run 2.x firmware.
- With a burned key the device signs in only through `/api/lockbox/v2/*` with its token (HMAC of `lkbx-device-token-v2`) and never presents its MAC as proof. Only a 404 or a 401 `unknown_device` from v2 falls back to the v1 routes for that boot; an outage, a 429 or any other refusal retries v2, so it can never switch signing off. A v2 200 must carry `commandKey` and this chip's `deviceId`. Keep the shared vectors in `test/test_device_key` identical to rad-app's `v2Vector.spec.ts`.
- After a v2 sign-in the box is named by its device id, never its MAC: lowercase hex of the first 16 bytes of HMAC(key, `lkbx-device-id-v2`). Topics become `v2/<deviceId>`, commands v3 envelopes bound to the id, reports v3 seals. A v1 sign-in keeps the MAC topics and v2 formats. The id is an address, not proof.
- A device holding a command key accepts only verified envelopes (`lib/LockboxSecurity/src/CommandEnvelope.h`): v2 bound to the MAC after a v1 sign-in, v3 bound to the device id after v2. Signing is one-way (`lib/LockboxSecurity/src/SigningPolicy.h`): once a box has stored a command key (`identity/cmdSigned`) or has a burned one, an `/auth` 200 without `commandKey` keeps the stored key and the box refuses plain JSON even when it holds none. A new key replaces the old one; only an NVS erase resets the ratchet. A box that never held a key and has no burned one takes plain JSON as it always did.
- The command replay ring and last timestamp persist in NVS (`identity/cmdReplay`) after every accepted command and survive sign-ins, so a reboot never makes a recorded command acceptable again. The gate counts as loaded only after the ring was read from NVS: until then (a busy preferences mutex) no command is opened, no report is sent, and a sign-in does not install its key. Once the clock is server-verified (`isTimeSynced`), a command more than 10 minutes old is stale.
- Keep the shared command-envelope vector in `test/test_command_envelope` identical to the server suite. It runs on the host against a test implementation; `test_integration` runs it on hardware against mbedTLS.
- A device holding a command key seals every state report and activity log (`CommandGate::seal`, labels `lkbx-rpt-mac-v2` / `lkbx-rpt-enc-v2`): r2 over `r2.{ts}.{MAC}.{iv}.{ct}` after a v1 sign-in, r3 over `r3.{ts}.{deviceId}.{k}.{n}.{iv}.{ct}` (kind `state`/`log`, 16-byte random nonce) after v2. The dashboard refuses plain reports from a hardware-bound device, and a box that signs (a burned key, or a v1 box that has held a command key) never sends one: a report it cannot seal is dropped. Keep the report and v3 command vectors in `test/test_command_envelope` identical to rad-app's suites. The `/firmware` provenance stays plain.
- The last will is built before every connection attempt (`MQTT_EVENT_BEFORE_CONNECT`), never once per boot: the client reconnects on its own, and a will reused across connections reads as a repeat of the first disconnect. It is published on the MQTT client id, QoS 2, retained, as before. A box that holds a command key (keyed v1 and v2) registers `{"v":4,"k":"will","ts","n","iv","ct","sig"}`, signed `r4.{ts}.{clientId}.will.{n}.{iv}.{ct}` with the report MAC key, where `ct` is the report encryption of `{"id":"{n}","state":"disconnected","createdAt":0,"firmwareProvenanceId"}` and `n`, `iv` and `ts` are new for every attempt (`CommandGate::sealLastWill`). A box that has never signed keeps the plain will, with a new `id` per attempt. A box that signs never registers a plain will: without a key or with a clock before 2024 it connects without one (`utils/lastWillPolicy.h`). `buildLastWill` in `utils/lastWill.h` is the only place that chooses the will; `applyLastWill` hands it to the client through `esp_mqtt_set_config`, which also replaces the TLS settings and task stack, so it starts from the settings `rememberMqttSettings` kept. Keep the will vector in `test/test_command_envelope` identical to rad-app's `lastWill.spec.ts`.
- Task stacks come from internal RAM, which TLS and AES DMA also need; on staging hardware the boot peak leaves only a few KB. The MQTT client task runs with 10 KB (`mqtt_cfg.task_stack`: 6 KB overflowed opening envelopes, 12 KB could not be created at boot) and `syncLockState`/`mqttConnect` with 10x the minimum (the v2 state parse overflowed 6x). Its message buffers are 8 KB so they come from PSRAM: allocations of up to 4096 bytes stay internal (`SPIRAM_MALLOC_ALWAYSINTERNAL`). Before growing any stack or internal buffer, measure `uxTaskGetStackHighWaterMark` and `heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)` on a staging build on both rig units. A boot sync that cannot start carries on as a failed pull. An MQTT client whose task does not fit at boot is kept, not destroyed: the sign-in task tries briefly (3 times for a box that has been set up, 10 during first setup), then hands it to the activity log task (`retryMqttStartLater`), which starts it every 2 s until it fits, and ends itself so its own 8.3 KB stack is free for the client's. Never go back to destroying the client on a failed start: the box then stays off the broker until it restarts.
- A task's stack is one contiguous block of internal RAM, and on R8 the largest free block is at times under 8 KB (2026-11-15 rig run: 7.7 KB; 183 bytes free in all with the Wi-Fi portal and MQTT both up). Never assume `xTaskCreate*` succeeded on a UI or lock path: create through `startTaskChecked` / `startTaskWithRetry` (`tasks/TaskStart.h`), which log the largest free block, and give the failure a way out (an error page, a fallback event, a later retry). A boot step that cannot start its task reports itself done through the delay task; a locked timer's countdown task is restarted by `restoreUnlockTimer` while it is missing, and for as long as it still cannot be created the delay task watches the deadline in its place (`LKBX::serviceCountdownWatch`, `utils/countdownWatch.h`): a local timer is released, Ready to unlock is shown and the emergency lockout ends on time, and only the drawing of the time left waits for the task (2026-11-16 rig run on R8: the task could not be created 22 times in a row). The task is not given a stack of its own for good: that would take about 5 KB of internal RAM at all times, boot included. Prefer running short work on a task that already exists over creating one: the Chaster question and the state read (`confirmServerClear`) run on the delay task for this reason, and the activity log task opens the Wi-Fi setup portal and repeats unsent reports. The delay task and the activity log task are created in `setup()` and the box restarts if either cannot be.
- The state read (`LKBX::confirmServerClear`, `utils/stateRead.h`) only notes that a read is wanted (after a start of the MQTT client, after every reconnect, and where an MQTT message cannot be applied as it is); `LKBX::serviceStateRead` runs it on the delay task, one non-blocking step per 100 ms pass (`startSessionPull` / `takeHttpResult` / `applySessionResponse`). It is tried until one read has completed: every 5 s, after 6 failures in a row every 30 s, and it never gives up. A read wanted while one is in flight gets its own. Local play skips it, and an answer that arrives after a local session started is dropped. Do not move it back to a task of its own: after a reconnect the 8.3 KB `confirmClear` task could not be created 5 times in 6 (2026-11-16 rig run).
- A state report that cannot be sealed or queued (no internal RAM for AES right after a reconnect) is not dropped: `sendMessage` keeps the newest one in plain form (`utils/unsentReport.h`, storage from PSRAM, nothing in it allocates or throws) and the activity log task seals and sends it again every 5 s while connected, 12 times at most. Any later state report replaces it. LOCKED keeps its own tracker; DISCONNECTED (sent on the way to sleep) is neither kept nor clears the kept report. EMERGENCY is the one report kept in flash (`utils/emergencyReport.h`, see "Emergency unlock" below).
- One secure connection is set up at a time (`utils/tlsGate.h`, `services/tlsTurn.h`). A TLS handshake is the most internal RAM a connection ever needs, and R8 does not have enough for two at once (2026-11-16 rig run: `esp-aes: Failed to allocate memory` in 5 of 7 reconnects, the MQTT connection dropped, and twice the box stayed without network until it was restarted). The MQTT client takes a turn in `MQTT_EVENT_BEFORE_CONNECT` and keeps it until 1.5 s after `MQTT_EVENT_CONNECTED` (its subscription, provenance record and waiting reports go out then) or until `MQTT_EVENT_DISCONNECTED`; the HTTP worker takes one around `esp_http_client_open`; the firmware update check takes one around its request (`TlsUser::UPDATE`, `utils/update.cpp`); on staging builds the rig probe (`services/radHil.cpp`) takes one for its request. Every wait is bounded and the caller then connects anyway: MQTT waits 4 s at most (it waits on the MQTT task, which holds the client's lock, so a report queued meanwhile waits too), an HTTPS request 4 s and never more than a third of the time it has left, and a turn nobody gave back ends after 15 s. Any new code that opens a TLS connection of its own must take a turn. Do not hold a turn for longer than the handshake.
- The state is read after every MQTT connection that follows a drop, not only after a start (`MqttReconnect` in `utils/mqttPause.h`, reported by `serviceMqttPause`): the client connects with a clean session, so the broker keeps nothing for a box that was away and a command published during a short drop is never delivered. The first connection since boot is left to the boot sequence.
- A task function ends with `vTaskDelete(nullptr)`, which never returns, so nothing declared in the task function is ever destroyed: a `String`, a `GFXcanvas`, a `JsonDocument` or a sign-in answer declared there stays allocated for good each time the task ends. The countdown task's 1,920-byte canvas leaked this way every time the box left its locked pages, about 6 KB of internal RAM per Wi-Fi page visit and unlock, until TLS and task creation failed on R8. A task that owns memory does its work in a `run*` function and only calls that and `vTaskDelete` (`LKBX::runUnlockTimer`, `runMqttConnection`, `runWifiConnection`, `runHello`, `runBreakTimer`). Allocations of up to 4096 bytes come from internal RAM.
- Secure connections take turns (`utils/tlsGate.h`, `services/tlsTurn.h`): the MQTT client while it connects and settles, an HTTPS request from before it connects until its connection is closed. The HTTP worker runs one request at a time, so at most one HTTPS session is open beside the MQTT session. The rig probe (`services/radHil.cpp`, staging builds) connects only with a turn of its own and with at least 20 KB of internal RAM free and a 4 KB block; otherwise it skips and looks again five seconds later. Hardware AES bounces every TLS record through two internal blocks of up to 1.6 KB, because the record buffers are in PSRAM; `esp-aes: Failed to allocate memory` means internal RAM was gone at that moment.
- The box offers P-256 first for its key exchange (`services/tlsGroups.cpp`, the `-Wl,--wrap=mbedtls_ecp_grp_id_list` flag in `tls_flags`, `test_tls_group_order`). mbedTLS lists the largest group first and the dashboard takes the first it is offered, so every HTTPS request ran on P-521 and cost 1.0 s of processor time instead of 0.55 s (both dashboards and rig units, 2026-12-22; the broker picks P-256 itself). All groups stay on offer, only their order changed. A list that does not fit its array leaves the order as it was, with a warning in the log: look at the time per request on a unit (`memdiag.py`, task `httpWorker`) after a change of the platform.
- A start asks each thing once: `updateTime()` returns whether the dashboard's health check has just answered with its date, and `runWifiConnection` asks again only when it has not; the sign-in says whether the box is paired, and `syncLockStateOnBootTask` asks for that only when it did not. A secure connection costs a second or more, so do not open one for an answer the box already has.
- `services/memoryWatch` notes every failed allocation that had to be internal (task stacks, AES DMA blocks, driver buffers) and logs the internal RAM picture once a minute (`MemoryDiagnostics: Internal RAM: ...`). After a failed allocation, network recovery asks the dashboard 20 seconds after the broker is lost instead of 60 (`utils/networkRecovery.h`); the steps themselves do not change.
- The MQTT outbox keeps a copy of every queued message in internal RAM and is only sent from, and expired, while the client is connected (it is emptied when the client's task stops, not when its connection is closed). Off the broker, activity logs are queued only until the outbox holds 4 KB (`utils/logBacklog.h`); state reports are always queued.
- A menu page whose task could not be created gets it once memory is back (`LKBX::restoreMenu`, `utils/missingTask.h`), as a locked page gets its countdown (`restoreUnlockTimer`). When the motor's current watch cannot get a task it runs on the calling task, so the paddle is still pressed home before the motor is switched off. The watch of a movement (`utils/motorWatch.h`, `test_motor_watch`) looks after every wait, and again right before it switches the motor off, whether a newer movement has the motor, and then ends without touching it: a watch that looked only before its 50 ms wait cut the power of a lock accepted about 0.2 s after its offer, and the box showed E-LOCK-1 (rad-app#3634).
- Retained messages on the command topic are dropped in both modes.
- The broker returns every state report on the topic it was published to, which is the command topic. `openCloudCommand` drops a frame that is one of the last reports the box sealed (`utils/ownReports.h`) without a log line; every other frame is still opened and its refusal logged. Do not change the topics to avoid this: they are the dashboard's contract.
- A failed or refused authentication (401 backs off to 60 seconds) only keeps the device off the broker. It must never lock, unlock or discard a session.

**Bluetooth control (`lib/LockboxSecurity/src/BleControlPolicy.h`):**
- Staging and production builds take no Bluetooth control. The RAD BLE command handler (`handleCommand` in `services/rad_ble.cpp`) answers `sensor.read` and `setting.read` and refuses every other operation with `unsupported` before it looks at it. Their catalog lists the target and event resources as unavailable and the settings as read-only. Development builds (`VERSIONDEV`) keep the whole surface for bench work. Open control on another build only together with client authentication. `test_ble_control` covers the policy and `software/scripts/test_ble_control_wiring.py` checks that the handlers apply it.
- The legacy characteristic takes one write on every build, Wi-Fi setup (`9;ssid;password`), which the state machine accepts on the welcome page only (`LegacyBleInput.h`). Reads stay as they were.

**Bluetooth pairing (`kBlePairingRequired` in `BleControlPolicy.h`, `state/LKBX.BasicPages.cpp`, `state/BlePairingTransitions.inc`):**
- Staging and production builds run rad-ble in `Security::Paired`: a phone or computer pairs (LE Secure Connections, passkey, bonded) by typing the six-digit code the box shows, and until then can read only Protocol Info and the device name. The legacy characteristic is created with `radble::protectedProperties` before `initRadBle`, so its read, its Wi-Fi setup write and its subscription need a paired link too. Development builds stay open for bench tools that cannot type a code; `-D LKBX_BLE_REQUIRE_PAIRING` turns pairing on there. `RADBLE_LOG_PASSKEY` (the code on serial) does not compile without `VERSIONDEV`. Pairing does not open Bluetooth control: the policy above still applies to paired clients.
- The pairing window lasts two minutes and closes after one pairing. If the two minutes run out while a code is on screen, rad-ble keeps the window open for that pairing until it pairs, fails or the client leaves (at most 35 s more), so the page ends on Bluetooth Paired or, after a failure, on the closed page with Retry; no new code is shown after the two minutes. Settings > Bluetooth Pairing opens it only for a press of the box's own buttons (`pressedOnTheBox`: the button task), never for a Bluetooth request that sends the same events. The welcome page opens one on entry and keeps one open until something has paired, so the app can send the Wi-Fi network during first setup. Leaving either page closes the window. Settings > Forget Bluetooth removes every pairing (`forgetAllPairings`) and disconnects connected clients; the page tells the user to remove the box from the phone's Bluetooth settings as well.
- rad-ble's pairing callbacks run on the NimBLE host task and only record into `blePairingUi` (`utils/blePairingUi.h`). The delay task (`serviceBlePairing`) turns each change into a `BlePairingChanged` for the page on screen, so the drawing runs there and no task is created. `test_ble_pairing_ui` dispatches the exact fragment, and `software/scripts/test_ble_control_wiring.py` checks the wiring.
- A box without a client always advertises, except while an update has paused Bluetooth. `onDisconnect` starts it again (`services/nimble.h`), but NimBLE reports neither a connect nor a disconnect for a connection that breaks while it is being set up (NimBLE-Arduino 2.3 and later), and the box could then not be found until it restarted (rad-app#3618). So the delay task starts advertising again when it has been off for two seconds without a client (`serviceBleAdvertising`, `utils/advertisingKeeper.h`, `test_advertising_keeper`).
- NimBLE keeps 3 pairings and 48 subscriptions in NVS (`ble_flags` in `platformio.ini`: 16 subscribable characteristics on a release build). Every pairing logs the host task's stack headroom and the internal RAM picture (`Bluetooth pairing done; host task stack left ...`).

**Bluetooth session rules (`utils/bleSessionPolicy.h`, tested in `test_ble_session_policy`):** the wearer can pair a phone too, so these hold for every client on every build.
- While a session hides its timer (`session/isTimeDisp` false), no Bluetooth read reports its end or the time left: `session.lockEnd` and the `lockEnd` of `session.definition` and the Motion surface read 0, and the Essential surface's `lockTimeRemainingMs` is null (`bleSession::visibleLockEnd`; `timeDisplayed` in `SessionTiming`). `timeDisplay` still says that the timer is hidden. Any new read that reports the end or the time left goes through `visibleLockEnd`; `software/scripts/test_ble_control_wiring.py` checks every `lockEnd` read in `services/rad_ble.cpp`.
- rad-ble runs `wifi.configure`, `wifi.connect` and `wifi.forget` itself, so `handleCommand` never sees them. It asks `authorizeRequest` (rad-ble's `authorizeHandler`) first, which refuses them while the box is stored as locked or holds a `locked`, `break` or `break_ending` session, or when that cannot be read: a box taken off its network cannot be reached by the dashboard, and a Chaster session never opens offline. First setup and an open box with no session are unchanged; `wifi.scan` and `wifi.status` stay available.

**HTTP (Server Sync):**
- `GET/POST {RAD_SERVER}/api/lockbox/state/{MAC_ADDRESS}`
- TLS on every build: release builds check the dashboard's certificate against the firmware's list of roots, development builds against the local services' own authority.

**Event log over Bluetooth (`software/firmware/lib/LockboxEventLog/README.md`):**
- The box keeps a 32-event ring of `lock`, `timer_lock`, `unlock`, `emergency`, `break_start` and `break_end` in NVS namespace `events` (one u64 per event plus a head), each with a sequence number, UTC seconds, whether the clock was trusted (`isTimeSynced`) and a source (`button`, `ble`, `cloud`, `timer`, `unknown`). Bluetooth clients read it with the read-only rad-ble resource `lockbox.events` (`sensor.read`, optional `after` and `limit`); there is no Bluetooth write, clear or command for it.
- Events are written where the box settles, never where a command arrives: `LKBX::startPreflight` (confirmed lock or open paddle), the entry of `home.idle` and `acceptLock` while the paddle reads open, the common `locked.break` entry and the emergency unlock action. Only a change of phase is written, so restarts, wakes and repeated dashboard answers write nothing to flash. An emergency that could not be stored is kept in RAM and written first the next time the box settles. Keep new lock or unlock paths going through these points, and keep the table's actions to a single out-of-line call: a condition inlined in a transition action is copied into every file that dispatches events (about 5 KB of flash for one sensor check).
- The `locking` entry notes who asked for the movement (`eventLog::noteMotorCommand`), and the check takes it. A task that sends lock, unlock or break events to the state machine marks its source with `eventLog::SourceScope` (button task, rad-ble handler, MQTT handler, the state read and reconnect reconcile, the boot read, the Chaster answer, the countdown and break timers). The sources live in a small task-handle table, not `thread_local`, which would reserve a TLS block at the top of every task's stack; a task that ends closes its scope before `vTaskDelete`.

**Chaster sessions ask before they open (`utils/chasterAsk.h`, `state/ChasterAskTransitions.inc`):**
- The dashboard marks a session Chaster controls with `chasterControlled` in the HTTP state and the MQTT sync; the older `requiresPermission` means the same, and either one being true makes the box ask. The box stores it with the session (`session/chaster`); a payload with neither field keeps the stored value, and a new session starts without it.
- Such a session never opens on the box's own decision. Before a break from the wearer's menu, and before unlocking at the end of its timer (for a hidden timer, when the wearer chooses Unlock in the lock menu), the box asks: `POST /api/lockbox/v2/ask` `{deviceToken, sessionId, action}` after a v2 sign-in, `POST /api/lockbox/ask` `{macAddress, deviceSecret, sessionId, action}` otherwise, with `action` `break` or `unlock`. The answer is `200 {ok, sessionId, action, allowed, code, reason}` and must repeat the session and action it answers.
- Only `allowed: true` opens the box. A refusal shows Chaster's reason; `code: "unavailable"`, any other status, a timeout, no Wi-Fi or a malformed body is no answer, and the box stays locked on a page that says so. Offline, a Chaster session never unlocks or opens for a break. `code: "no_session"` makes the box read its state again. The page only words the answer (`askAnswerPage`, rad-app#3438): `unavailable` says Chaster could not be reached and to try again in a few minutes, `no_session` shows the Checking text until the state read replaces the page, and only no answer at all tells the wearer to check Wi-Fi.
- Emergency unlock, a clear from the dashboard and local (non-Chaster) sessions never ask. Every answer page leads back to the lock menu, where emergency unlock is. Do not add an automatic unlock after a time offline.
- The dashboard holds a session Chaster would refuse to unlock through the freeze fields, with a reason that starts with `Waiting for Chaster`. The held page then reads "WAITING for Chaster" instead of "FROZEN by Chaster", and its reason line shows only the detail.
- A break the dashboard starts (`Break`) opens the box from every locked page. On a Chaster session a break does not end because the box's own deadline passed.
- The question runs on the delay task (`LKBX::serviceChasterAsk`), one non-blocking step per 100 ms pass: `postDetached` hands the request to the HTTP worker, `takeHttpResult` is polled, and the answer's transition runs on the delay task's stack. No task is created per question. A question the HTTP worker cannot take is handed over once more after 500 ms, then reported as no answer.

**WiFi:**
- WiFiManager captive portal: AP name "Lockbox Setup". The setup network is open, so the portal serves only the root page, the network form, its save and exit; WiFiManager's other routes (`/erase`, `/restart`, `/info`, `/param`, `/paramsave`, `/close`, `/status`, `/update`, `/u`) answer 404 (`lib/LockboxSecurity/src/PortalRoutes.h`).
- Power saving: `WIFI_PS_MAX_MODEM`
- The setup portal and a connected MQTT client do not fit in R8's internal RAM together, and the portal's own task (`wifiTask`) does not always fit beside the client either. So a Wi-Fi setup page only asks for its portal (`requestWifiPortal`, from the page's entry action), and the activity log task opens it (`serviceWifiPortal`, `services/wm.cpp`): it takes the client off the broker (`pauseMqttForPortal`), then creates the portal task, retrying while the client's memory comes back. If the task still cannot be created the client connects again and the page shows "Wi-Fi Setup Not Open" instead of a QR code for a network that does not exist. One portal at a time: a page left and entered again gets a new portal after the old one has closed. The activity log task has the client connect again two seconds after the last portal closed (or timed out with its page still up) (`serviceMqttPause`, `utils/mqttPause.h`). Each connection is a new one with its own last will. Once connected again the box asks for one state read (`confirmServerClear`), for whatever was published while it could not listen. Never call `pauseMqttForPortal` or `releaseMqttTaskForPortal` from the MQTT task or a state machine action, and never create the portal task before the client is off the broker.
- The portal task's stack (`Tasks::wifi`) must fit the blocks R8 has: when a setup page opens, its largest free internal block is 7,680 to 8,192 bytes (2026-11-25 rig runs), and the former 8,280-byte stack at times needed three tries. It is 7,452 bytes, and a `static_assert` keeps it within 7,680 (a request of up to the reported largest free block always fits). Joining a network runs the page's `WifiConnected` transition, and the entry actions of the page it leads to, on this task. Every portal logs what its task left free when it closes (`Wi-Fi setup closed: at least N bytes of its M-byte stack have stayed free`); before changing the size, measure that on both rig units for opening the page, loading its pages, joining a network and leaving it.
- Pausing the client closes its connection and keeps its task (`closeClientConnection` in `services/mqtt.cpp`): auto-reconnect is turned off (`esp_mqtt_set_config`, which replaces every setting, so `applyLastWill` carries the same flag), then `esp_mqtt_client_disconnect`, a clean MQTT disconnect, so the broker publishes no last will. In the pinned esp-mqtt (ESP-IDF 4.4.7) that closes the transport, which frees the TLS session, and leaves the task waiting in `MQTT_STATE_WAIT_RECONNECT`; `esp_mqtt_client_stop` instead ends the task (`vTaskDelete`) and `esp_mqtt_client_start` creates a new one with a new 10 KB stack. Stopping it used to give the portal that stack, but the block had to be found again in one piece afterwards, and on R8 it was not always there: `Error create mqtt task` every 2 s for more than ten minutes, with at most 5.6 KB in one piece, until the box was reflashed (2026-11-16 rig run). A task that never ends never has to be created again; resuming is `esp_mqtt_client_reconnect`. The request to disconnect is dropped when a connection attempt begins, so `serviceMqttPause` repeats it for a kept client that turns out to be connected. The task is stopped after all only when the portal's own task cannot be created beside it (`releaseMqttTaskForPortal`), when the client does not let go of its connection within 5 s, and for network recovery step 1 and a firmware update; a client stopped that way needs a new task afterwards, tried every 2 s. Do not lower the 10 KB stack to make it fit: 6 KB overflowed, and one rig measurement (5.7 KB left free) is not a peak. Do not go back to stopping the task for every portal.
- The Arduino core connects the station again once per disconnect event, and not at all in three cases: that attempt fails without a further event, the access point sends the station away with reason 8 (which the core takes for the box's own wish), or the setup portal was opened while the box was offline (WiFiManager turns the station off and on closing reconnects only from `WL_IDLE_STATUS`, which the core does not report there). So the activity log task begins a station that has stayed down for 30 s again with its saved credentials, every 30 s (`serviceWifiStation`, `utils/stationKeeper.h`), never while a setup portal is open or wanted. The disconnect reason and the memory picture are logged (`Wi-Fi station disconnected (reason N)`, at most every 10 s). The firmware never turns Wi-Fi off on purpose; if that changes, the keeper must be told.
- A box can be cut off while its station stays associated and no disconnect event comes, which the station keeper never sees (2026-11-16 rig run on R8: connections timed out, then every name lookup failed, for 8 and for 40 minutes, with internal RAM in pieces of at most 3.2 KB). The activity log task brings such a box back in steps (`serviceNetworkRecovery` in `services/wm.cpp`, `utils/networkRecovery.h`), each logged as `Network recovery: ...` with the memory picture. Off the broker for 60 s with the station up, it asks the dashboard (`GET /api/health-check`, no identity, 15 s). Any HTTP response means only the broker is out of reach: nothing is done and the question is asked again after 5 minutes. No response is step 1: the MQTT client is stopped (its task stack and TLS session come back) and started again through `serviceMqttPause`, and the station is connected again (`WiFi.reconnect()`). Still off the broker 120 s later, counted from when the station is back up, and still no response is step 2: the box restarts (`esp_restart`) once it is at rest. Being back on the broker ends it at any point.
- A dashboard that answers does not prove the fault is the broker's: the box's own MQTT client can be the part that is missing. `mqttClientCannotStart()` (`services/mqtt.cpp`) is true while the client is meant to run and the last attempt to create its task failed (not while a portal holds it, and not while it only waits for its next attempt). When that has lasted 120 s with the station up (`kClientDownMs`), network recovery wants the same restart at rest, whatever the dashboard said (`RecoveryStep::CLIENT_DOWN`, logged as `Network recovery: the MQTT client could not be started for two minutes; restarting once the box is at rest`). On the 2026-11-16 rig run the dashboard answered HTTP 200 twice while the client could not be created, the box logged "only the broker is out of reach; nothing to do" and stayed off the broker for good.
- The recovery restart is the only restart the firmware makes on its own judgement. It is safe for the reason a deep-sleep wake is: lock state, session and deadline are in NVS and the boot sequence restores them; the wall clock survives a software restart. It only happens when all of this holds for 5 s without a break (`atRestForRestart`): no button, dial, cable or message for 30 s (`idleState` is not `NOT_IDLE`); the motor is off (no `currentWatch` task); no setup portal is open, closing or wanted; the page is `home.idle`, `locked`, `locked.timer`, `locked.ready` or `locked.frozen`; and the box holds no local session (`isLocalPlay`). The emergency lockout page is left out as well. Both exclusions date from when a boot ended a local session and locked a session again after an emergency unlock; a boot now keeps both (see "Emergency unlock and local sessions across a restart"), but the exclusions stay until that has been confirmed on the rig. It never happens while the station is down (an access point that is off must not restart the box), never before the box has been on the broker once since it started (so a restart that did not help is not followed by another), and never on a "no response" older than a minute. Reports that were still waiting in RAM are lost by it, as by any restart; the decisions the dashboard needs (locked, declined, completed) are repeated from NVS after the next connection. Do not add pages to the list without checking that a boot leads back to them with the lock unchanged.

### Emergency unlock and local sessions across a restart

Every boot of an online, paired box asks the dashboard for its session (`syncLockStateOnBootTask`), and so does the state read after a reconnect. What the dashboard says must never undo what the wearer did on the box. The rules are in `utils/emergencyRecord.h` (decisions, unit-tested in `test_emergency_record`) and `utils/emergencyStore.h` (the record in flash).

- **A local session is never ended by the dashboard's answer.** A box that holds a local lock (`isLocalPlay` and `isLocked`) does not ask at boot (`bootKeepsLocalSession`): it goes on to its saved lock, as it does offline. The dashboard has no session for a local lock and answers `clear: true`, which cleared the stored lock and opened the box before its timer had run out (2026-11-16 rig run on R2, every restart with Wi-Fi up). The state read skips a local session too, and an MQTT sync is only applied when it names another session, which is the existing rule for a new offer. A local session ends when its timer runs out (`TimerExpired`, `acceptLocalTimerUnlock`) or through emergency unlock.
- **A local lock never takes a dashboard offer's settings.** A declined (or never accepted) offer stays in the session store until the dashboard clears it, and that clear is skipped while a local lock runs. So while `isLocalPlay` the lock menu always offers Emergency Unlock and never Take A Break or a voting link (`lockMenuSettingsFor` in `structs/MenuItem.h`, `test_lock_menu`; rad-app#3452). Accepting or applying a dashboard session ends local play (`saveState`), so a dashboard lock follows its own settings.
- **A session ended by emergency unlock is never locked again.** The emergency unlock records the session it ended (`lockbox/eSession`; empty for a local session). `saveState`, the one place a dashboard session is stored, refuses that session (`refusesEmergencyEndedSessionLocked`): nothing is stored, the motor does not move, and the report is owed again. Before, a box whose EMERGENCY report was lost restarted online, was told the session was still locked and drove the paddle back to locked under the "Emergency Unlocked" page (2026-11-16 rig run on R2). Never add a path that stores a dashboard session without going through `saveState`.
- **The EMERGENCY report is owed until the broker has acknowledged it.** It is written to flash in plain form before it is sent (`lockbox/eReport`, `lockbox/eOwed`; `LKBX::reportEmergencyUnlock`) and the activity log task seals and sends the same bytes (`LKBX::serviceEmergencyReport`, `utils/emergencyReport.h`): at once, again every 10 s without an acknowledgement, 12 times per connection. The dashboard knows a report by its `id` and answers a second copy with "Event already tracked", so repeats are harmless. A report for a dashboard session is sent at the emergency unlock itself and after that only while the dashboard is seen to still hold the session: after every new connection and after a restart it waits for the state the box reads (`Owed::onConnected`, `Owed::restore`), and the refusal above is what sends it (`Owed::owe`). If that state has not come after 30 s on a live connection (the boot's read failed), the state read is asked for once. Do not send it on connecting alone: whether it has gone out is how the box tells the two clears below apart. A report for a local session goes out on any connection.
- **What a dashboard clear does to the lockout.** The dashboard ends the session in answer to every emergency report, and a database trigger then publishes a `clear` for it; a state read answers `clear: true` from then on. That answer must not end the lockout the report announces. So: while the report was still owed, "the session is no longer active at the dashboard" means the dashboard ended it by itself and never heard of the emergency, and the lockout is lifted and the report dropped (`EmergencySettle::LIFT_LOCKOUT`); once the broker had acknowledged the report, the lockout stays (`KEEP_LOCKOUT`). Either way the session's name is forgotten, so a session started again under the same id is an ordinary offer. A lockout with no dashboard session on record (a local session, or one already settled) is not touched by a clear. It ends after its 24 hours or when a new lock is accepted on the box, as before. The same rules apply at boot, in the state read and to an MQTT clear (`emergencyLockoutOutlastsClear`).
- A lockout that was already running when a box was updated to this firmware has no session on record: it runs out by time or a new lock, and a dashboard clear no longer lifts it.
- **Nothing else ends a running lockout.** While its flag is set and its stored end (`lockbox/emergencyEnd`) is still ahead on the box's clock (`isEmergencyLockoutRunning`, `utils/emergencyLockout.h`), the emergency pages ignore an `Unlock`, `Lock` or `LockTimer`, whatever sent it: an MQTT sync, BLE or the reconnect reconcile (`state/EmergencyTransitions.inc`, tested in `test_emergency_machine`). The lockout ends only when its end passes (the countdown task offers the unlock again every second until the page takes it), when a dashboard clear lifts it (the flag is cleared before the unlock is sent), or when the wearer accepts a new lock on the box (an offer still reaches the accept page). A record that cannot be read lets the event through, as before. Before, any unlock that reached the box ended E-LOCK-20 at once (seen 2026-10-27 on 1.21.64).

### NVS Preferences

Persistent storage with mutex protection. Namespaces: `lockbox`, `session`, `mqtt`, `identity`, `events` (the Bluetooth event log). Keys defined in `PerferenceKeys.h`. Reading a string key that does not exist logs an error in the Arduino core; look for it with `isKey` first (`emergencyStringLocked`), or read it with `preferences.getStoredString` (`utils/storedString.h`), which does. The freeze reason is stored only for sessions that have been frozen and the countdown reads it once a second, so every reader uses `getStoredString` (rad-app#3418: about 37 error lines a minute on a locked box before); `software/scripts/test_settings_cache.py` holds it. `identity` also records the dashboard's final answer to the one-time key request (`v2Refused`, `v2RetryAt`) and the last E-LOCK-999 code (`v2Failure`); erasing NVS lets a unit without a key ask once more.

### Error Codes

| Code      | Meaning                                 |
|-----------|-----------------------------------------|
| E-LOCK-1  | Could not lock                          |
| E-LOCK-2  | Could not unlock                        |
| E-LOCK-3  | No backplate detected                   |
| E-LOCK-10 | WiFi connection failed                  |
| E-LOCK-11 | MQTT broker connection failed           |
| E-LOCK-12 | Dashboard health check failed           |
| E-LOCK-13 | Dashboard sign-in rate limited (429)    |
| E-LOCK-14 | Dashboard sign-in failed                |
| E-LOCK-20 | Emergency unlock used (24hr lockout)    |
| E-LOCK-999 | Device key could not be stored in eFuse (first setup only; signs in with v1) |

## Build Configuration

### Environments

| Profiles | Purpose | Hardware |
| --- | --- | --- |
| development-r2/r8 | Isolated local services | Verified R2/R8 |
| staging-r2/r8 | Staging dashboard; PR bench observation (adds the `radHil` observer: a 6 KB task and its own HTTPS request every 30 s) | Both R2 and R8 |
| production-r2/r8 | Production dashboard; compile on every PR | Both R2 and R8 |
| test, test_native | Native software checks | Host only |

### Build Scripts

- `software/firmware/pre_build_script.py` applies `software/scripts/patch_sdk_security.py` to every device profile and, for development profiles only, force-includes the generated `software/dev/.dev/local/include/lkbx_dev_config.h` from `software/dev/dev_services.py`. Outside CI, each development build reconfigures for this machine's current private LAN IP (set `LKBX_DEV_LAN_IP` to pin one), and a digest of that header forces a rebuild whenever it changes. Development builds never contact cloud services.
- `dev_services.py up` (also run by development uploads and device tests) serves the generated endpoints from a local RAD App when EMQX (`:18083/status`) and RAD App (`:3000/api/health-check`) both answer on loopback, through `fixture/rad_app_front.py`, which reuses the local certificate, forwards only to those host ports, drops the fixture bearer and answers `/api/firmware/*` with no update. Otherwise it falls back to the Mosquitto fixtures. `--backend`/`LKBX_DEV_BACKEND` (`auto`, `fixture`, `rad-app`) overrides; under CI, `auto` always uses `fixture`. The firmware header is identical for both backends.
- Local fixtures support `configure --api-port <port> --mqtt-port <port>` to coexist with other bench services. Reconfiguration preserves the selected primary device and ports; Windows configuration directories use explicit user/SYSTEM ACLs because `chmod` does not restrict Windows access.
- The pinned ESP-IDF 4.4 mbedTLS hostname verifier checks only dNSName SANs. Local certificates include exact literal-IP dNSNames alongside proper IP SANs; certificate-profile migration preserves the existing CA, leaf key and validity interval so firmware trust and cached clocks remain usable.
- Older OpenSSL 3.x micro-CA mode requires self-signed certificate input. Migrate local leaf names through private transient signing, and atomically install only after the existing CA, IP/DNS names, public key and exact validity dates pass verification; never install or trust the transient certificate.
- ESP-IDF builds on Windows require project and PlatformIO core paths without spaces, such as an isolated checkout under `C:\rad-hil\projects` and `PLATFORMIO_CORE_DIR=C:\rad-hil\platformio`.
- `firmware_build_metadata.py` (with `serial_identity_build.py`) stamps firmware provenance and serial identity.

### Flash Partitions

`partition.csv`: NVS (20KB), OTA data (8KB), App0/App1 (6.25MB each), SPIFFS (3.375MB), Coredump (64KB)

## Libraries

`software/firmware/platformio.ini` is the source of truth; keep this table in step with it.

| Library                          | Purpose                    |
|----------------------------------|----------------------------|
| RadBLE (git, pinned commit)      | RAD BLE service            |
| NimBLE-Arduino 2.6.0             | BLE stack                  |
| Adafruit GFX 1.13.0              | Graphics primitives        |
| Adafruit ST7735/ST7789 1.12.0    | TFT display driver         |
| Adafruit BusIO 1.17.4            | I2C/SPI abstraction        |
| Adafruit INA219 1.2.3            | Current sensor             |
| QRCode 0.0.1                     | QR code generation         |
| ArduinoJson 7.4.3                | JSON parsing               |
| Ai Esp32 Rotary Encoder 1.7.0    | Rotary encoder             |
| OneButton 2.6.2                  | Button debouncing          |
| WiFiManager (git, pinned commit) | WiFi config portal         |
| ArduinoFake 0.4.0                | Test mocking (test only)   |

The platform is `espressif32@6.13.0` (Arduino core 2.0.17 on ESP-IDF 4.4.7). ESP-IDF 4.4 is past Espressif's end of support, so SDK fixes reach this firmware only as backports in `software/scripts/patch_sdk_security.py`.

Keep every pin in `platformio.ini` exact: a registry version or a full commit hash. `dependency-pins.yml` compares them with the latest upstream releases every Monday. It fails when a pin is behind a newer release of its own line (same major version), and when Espressif has published a security advisory for ESP-IDF after the day the workflow names (`--advisories-read`). Read a new advisory against the pinned SDK and this firmware's settings, backport what applies, then move the day; the result of the reading belongs in the private issue, not here.

## Testing

- Native firmware (from `software/firmware/`): `pio test -e test` and `pio test -e test_native` (Unity + ArduinoFake; suites under `test/`).
- Tooling: `python -m unittest discover -s software/scripts -p 'test_*.py'`, `python -m unittest discover -s software/scripts/memdiag -p 'test_*.py'`, `python -m unittest discover -s software/scripts/emulator -p 'test_*.py'`, `python -m unittest discover -s software/dev -p 'test_*.py'`, `python -m unittest discover -s software/scripts/hil -p 'test_*.py'`, and `python -m unittest discover -s .github/scripts -p 'test_*.py'`.
- Local services: `python software/dev/fixture/test_http_fixture.py` and `python software/dev/fixture/test_rad_app_front.py`, then with `software/dev/dev_services.py up --backend fixture --lan-ip 127.0.0.1 --device-id AA:BB:CC:DD:EE:FF --device-id AA:BB:CC:DD:EE:FE`, `python software/dev/fixture/test_compose_integration.py`.
- Sanitizer suites: `python software/scripts/test_http_worker_security.py` and `python software/scripts/test_firmware_runtime.py`.
- Secret/boundary scan: `python software/scripts/check_software.py` (needs gitleaks). CI also scans the whole repository and its history (`gitleaks dir .` and `gitleaks git . --log-opts=--all`) with `.gitleaks.toml`, which waives only the `jwt` rule on the provenance test vector. Allowlist only verified false positives, with a comment.

## Important Rules

- Never commit credentials or certificates
- Motor pins are extern and may be swapped by calibration — don't hardcode assumptions
- The display is drawn on inside a `DisplayFrame` only (see "Drawing"); preferences access must use its mutex
- State machine is the single source of truth for device behavior — all logic flows through `LKBX.h`
- Every page a locked box can rest on has a row for `Unlock`. A clear from the dashboard ends the stored lock before the event is sent, so a page that drops it leaves the box shut with nothing stored as locked (rad-app#3576: the break pages, Wi-Fi Settings and the update result pages did). Rows for pages that an open box shows too look at the paddle first (`state/LateUnlockTransitions.inc`, `test_late_unlock`). `software/scripts/test_unlock_rows.py` names every page without a row and why it needs none: decide it there for a new page.
- Report a break from the common `locked.break` entry after its start timestamp is persisted; dashboard requests bypass the local break-preflight page. Native dispatch tests use the exact shared transition fragment.
- The box's clock is set only from the dashboard's verified HTTPS time (`updateTime` in `services/ntp.h`, through the TLS bootstrap in `utils/trustedClock.cpp`). SNTP is only a hint for the TLS handshake, no clock is restored from NVS, and there is no general setter, so no Bluetooth client or other input moves the clock. Lock deadlines, the emergency lockout, breaks and the age check on signed commands all run on it. A box that lost power keeps an unset clock until it reaches the dashboard, and its local timers run on that clock. When the dashboard's time arrives, the end of a local timer moves with the clock only if it was made on the clock that jumped: a timer started in this run of the box, or an earlier one whose end was made on a clock that had never been set (`storedEndMovesWithClock` in `utils/clockCorrection.h`, `software/scripts/test_clock_correction.py`). Before, a timer that was running when the box lost all power ended in 2083 (rad-app#3575). `software/scripts/test_clock_sources.py` fails when anything else sets the system clock.
- BLE `connectivity.server` describes the last completed configured-RAD HTTPS operation (2xx, plus a valid Date for clock probes). It has no inferred expiry; Wi-Fi disconnect invalidates it and stale in-flight results cannot restore it. It is telemetry and never authorizes device behavior.
- Pairing QR screens use a RAM-only authenticated code lease and `pairingCodeExpiresAt` UTC expiry, clear the QR before expiry, and refresh in a bounded worker. Never substitute a permanent MAC or production URL for an unavailable code. Development QR links use the private `--dashboard-origin`; release links use their explicit RAD origin.
- BLE provenance defaults to bounded v2 metadata; retrieve the complete signed proof through reference-bound 64-byte base64url pages. Preserve signature/runtime-image verification, NVS and the 509-byte transport cap. A metadata summary alone is not verified proof.
- While a session hides its timer, nothing on the screen may depend on the time left: the box does not wake its screen for the last seconds, sleeps until the deadline itself instead of waking two minutes early, treats the Sleep item the same at any time, does not wake its screen for a sync that leaves the page as it is (`syncWakesScreen`: the dashboard moves a hidden timer's end shortly before it runs out), and never shows an unlock hold on its own page (`holdShownOnScreen`). The hold still holds. Keep `test_chaster_ask` and `test_timer_sleep` covering the minutes before the end.
- A hidden timer the dashboard decides (a Chaster session or any other session the dashboard gave the box, `endKeptFromWearer` in `utils/chasterAsk.h`) keeps its end from the wearer after the end too (Chaster's Guess the timer, Gorgias ticket 289779418). At the box's deadline nothing changes: the box never shows Ready to unlock for it (`showsReadyToUnlock` guards every route to `locked.ready`; `isReadyToUnlock` still decides whether it may open), the countdown page goes on drawing as before the deadline, a break does not end at the lock window, and the box neither wakes from sleep for the deadline nor stays up after it (`storedSleepDelayMs`). The lock menu offers Unlock for such a timer at any time (`lockMenuOffersUnlock`), and choosing it asks the dashboard exactly as Ready to unlock does; the box opens only on an answer that allows it and once its own deadline has passed. A hidden timer the wearer started on the box still releases itself at its end. Do not add a route to `locked.ready`, a wake or anything else on screen that depends on a hidden timer's deadline.
- Emergency unlock triggers a 24-hour lockout period. A session it ended is never locked again by what the dashboard says, and its report is repeated until the broker has it (see "Emergency unlock and local sessions across a restart")
- A local timer locks only once its deadline is stored: the `saveLocalTimer` guard (`state/LocalTimerTransitions.inc`) commits it through `saveLocalLockTimerDuration`, which reads the value back, and refuses the press otherwise. The timer page's duration is zero until the dial has drawn it. Never move the lock action in front of that guard.
- The countdown page (`locked.timer`) and the held page (`locked.frozen`) are often entered on the task that received a sync (MQTT, Bluetooth) while the countdown task is drawing its band, and an entry that finds the display busy for 100 ms draws nothing. `drawLockedActions` records the page it put on the screen (`lockedPageOnScreen`), and the countdown task draws the page again whenever the screen does not show the one its state wants (`ui/lockedPage.h`, rad-app#3417; before, a freeze arriving on the countdown left the padlock with the held band over it). Inside its frame, the countdown also puts its band on the screen only when it fits the page that is there (`bandFits`): a band worked out before another task changed the page waits for the next pass. Draw these two pages only through `paintLockedPage`.
- The lock menu keeps the countdown task of the page it was opened from, and starts it again when it is entered from a page that ends it (the break pages, the emergency page, a Chaster answer), so it still moves to Ready to unlock, or releases a local timer, at the deadline (`lockMenuCountsDown`, `utils/lockMenuCountdown.h`). It does not start it for a managed session that is already ready to unlock: the countdown would send the wearer straight back to Ready to unlock and the menu, with its emergency unlock, could not be reached from the page that says Chaster refused.
- An offered lock (`LockOffered`) opens the paddle and the offer page only while the stored session is still `pending`: every row for it has the `isLockOffered` guard (`state/LockOfferTransitions.inc`, `test_lock_offer`), and `software/scripts/test_offer_rows.py` names the two rows without one and why. One offer can send the event twice, with its message and from `LKBX::checkOfferedLock`, and a press of Accept or Decline can get its turn between the two. Before, the second event opened a box whose wearer had just accepted, and left it on an offer page that Accept no longer answered (rad-app#3630). Store an offer before sending its event. An event the guard drops is not lost: `checkOfferedLock` sends it again every 50 ms while an offer has no page.
- A lock the box has confirmed stays closed when a later check of it fails. The check after every motor movement (`LKBX::startPreflight`, `utils/heldLock.h`) also runs on every restart and wake of a locked box and whenever the dashboard's answer sends it through the locking pages again; it reads the paddle and backplate sensors once. It sets `lockbox/lockHeld` when it passes with the box locked, and `Motor::unlock` clears the mark every time the paddle is told to open (a break, an offer, an unlock, an emergency unlock, an error page), as do `clearState` and a stored offer. While the mark is set a failed check presses the paddle home again and carries on to the locked page (`Preflight::KEEP_CLOSED`); only a lock that never passed its check gets the error pages that open the paddle. Before, one bad reading after a restart opened a locked session. The same mark decides whether a stored break record is a break the box is on (`breakRecordStands`): every break clears the mark, so a record beside a held lock was left behind by a break that has ended. A restart does not resume it, which would open the box, and the record is removed when the lock is next confirmed (`markLockHeld`); the break task no longer writes a record once its page has been left. Never open the paddle from a sensor reading alone, and never add a path that opens it without going through `Motor::unlock`.
- A session is stored as finished only once its paddle has opened. The unlock at the end of a timer (the press on Ready to unlock, a granted answer to the Chaster question, a local timer that runs out) is accepted by `acceptExpiredTimer`, which stores nothing and notes the unlock in `naturalUnlock::tracker` (`utils/naturalUnlock.h`). `unlockAction` then opens the paddle with `Motor::unlock(false)`, so the stored lock does not end, and `clearLocalPlay` in front of it does nothing. The check after the movement decides (`LKBX::startPreflight`, `naturalUnlock::checkPaddle`). Paddle open: `finishNaturalUnlock` stores `completed` and the end of the lock, and the box reports `unlocked` on its way home. Paddle still closed: `keepLockAfterFailedUnlock` puts the held mark back, the motor presses the paddle home, and the unlock-error page (E-LOCK-2, `state/UnlockErrorTransitions.inc`) stands over a session that is still locked. That session takes the dashboard's messages (`boxEndedSession` is false for it), goes back to its locked pages through the check when time is added or a freeze lands, and opens on a clear; Retry restarts into the stored lock, where Unlock tries again. Over a lock that has already ended (a clear or an emergency unlock whose paddle stayed closed) Retry runs the unlock again instead (`isStoredLockEnded`): a restart would boot to the home menu with the key still locked in (rad-app#3415). A stored lock that cannot be read counts as running, so Retry restarts. What the tracker holds is in RAM and tied to the motor's movement count (`Motor::lockId`): a restart or any other movement between the unlock and its check leaves a stored lock that is not finished. Before, `completed` and the end of the lock were stored before the motor moved; a box whose paddle stayed closed ignored the dashboard from then on, time added included, and later opened on its old end time (rad-app#2799). Never store `completed`, or end the stored lock for this unlock, before the check has seen the paddle open.
- A break the dashboard reports opens a locked box only when it is new (`isStaleServerBreak`, `utils/breakTiming.h`; `serverBreakIsStale` in `utils/syncState.h`). The dashboard dates the break (`breakStart` in the HTTP state and the MQTT sync, 0 for a break no box has opened for yet) and the box stamps `breakLast` for as long as it is on one, so a break that began no later than `breakLast` is one the box has already taken and closed: the dashboard keeps showing it while the box's LOCKED report is lost or not yet recorded. Such a break, and the echo of one ended within the last minute, is ignored at all three places the dashboard's word arrives: the MQTT sync, the state read after a reconnect, and the read at boot, which had no check at all. The state read repeats the LOCKED report so the dashboard catches up. While the box is on a break its reports carry its own `breakStart`, so the dashboard dates the break from the box. Do not open for a dashboard break anywhere without asking `serverBreakIsStale` first.
- The motor pins are driven low in `initMotorGPIO` before they become outputs. A restart that is not a power cycle keeps the last pin levels, so a restart in the middle of a movement would otherwise leave the motor running until the first movement of the next boot. Nothing moves the motor at boot before the state machine restores the stored lock.
- Bluetooth firmware updates (the rad-ble direct OTA channel) are built only into the development profiles: `LKBX_BLE_DIRECT_OTA`, which refuses to compile without `VERSIONDEV`. There rad-ble installs only releases whose signed provenance verifies for this board (`otaVerification.hardwareVariant`, either track). Even there `prepareOta` takes one only on an open, idle box (`home.idle` or `home.settings`, nothing stored as locked, no `locked`, `break` or `break_ending` session, the paddle open; `utils/bleUpdatePolicy.h`, tested in `test_ble_update_policy`). Staging and production update over Wi-Fi from the dashboard or over USB. Do not add the channel to a staging or production profile until the library verifies a signed image before it can boot. A Bluetooth restart goes through the same handler and keeps its own rule (not while the motor moves, not on a low battery).
- The page fonts (Adafruit GFX FreeSans) draw only printable ASCII. Text from the dashboard or Chaster (ask answers, the held page's reason, the keyholder, lock and requester names) goes through `printableText` (`utils/printableText.h`, `test_printable_text`) before it is drawn: "…" becomes "...", dashes "-", curly quotes straight ones, accented letters plain ones, and anything else is left out without a double space. A new page that draws dashboard text uses it too.
- The battery and motor sensor (INA219) is read only through `ina` (`PowerSensor` in `services/ina.h`), which lets one call in at a time, and nothing else uses the `Wire` library. The Arduino core's `Wire` notes that a reading has begun and only then whose it is; a second task that looks in between gives back a lock it does not hold and the box restarts. On the Test Rig that hit the watch of a motor movement beside the Bluetooth telemetry, half a second into a lock (2026-12-23, rad-app#3623). `software/scripts/test_power_sensor.py` runs the file with five threads and finds any other user of the bus.
- TMR sensor consensus: 2 of 3 sensors must agree for "paddle locked" status
- Current assembly docs use the newer build guide as source of truth: 4x 4mm magnets and T7 Torx driver.

## Hardware BOMs

When editing any `hardware/<product>/bom.csv`, follow the RAD BOM standard (fixed columns, closed category codes, `–` for empty cells). See `.cursor/rules/bom.mdc` for the inline contract and https://dev.researchanddesire.com/meta/bom-standard/ for the full reference. The vendored schema is `.github/workflows/scripts/bom.schema.json` (read-only); the `bom-lint` check enforces conformance.

## Workflow

- Commit and publish completed, verified work through the branch policy above; stage only task files.
- Be opinionated but explain reasoning.
- If you learn something new about this project, add it to this file.
- Always verify state machine transitions when modifying device behavior.

## Bounded Hardware Verification

- A request to reproduce, test, or repair the connected LKBX authorizes bounded BLE tests and installing the task firmware on that identified bench unit. Match the device identity before sending controls.
- Prefer camera evidence when available. If it is unavailable, proceed with BLE magnetic paddle/backplate sensors and available logs, without another confirmation. Preserve before/after evidence, bound the test duration, retain an unlock/stop cleanup path, and leave the unit unlocked unless the user requested a different final state.
- Report missing visual evidence. A sensor-based functional test does not satisfy a request to verify screen appearance or a release gate that explicitly requires visual evidence.

## PR hardware validation

- PRs into `staging` or `main` that change the firmware directory, or the validation tooling (`software/scripts/hil/`, `pr-firmware.yml`, `hardware-run.yml`, `.github/scripts/hil_evidence.py`), build every hardware variant and run the exact staging bundle for the PR merge SHA on the shared Test Rig. Other PRs skip both; `Build validation` and `Hardware validation` then pass without work.
- `PR target policy`, `Build validation` and `Hardware validation` are required on `staging` and `main`.
- The rig records the product's camera for the whole run; `Hardware evidence` comments on the PR with each device's video and result, pass or fail, and the result of every named step of the run, so a failure says which part failed. A picture decides one thing only: an OSSM run fails when nothing ever appeared on its controller's screen, unless the rig's host-only camera settings waive that for a screen that is out of order.
- Merging a firmware change into `main` allocates the next version and publishes a signed candidate through `publish_firmware.yml`; staging merges do not.
- Firmware bundles and hardware evidence are Actions artifacts, never tracked files.
- The reviewed harness and fixture inventory live outside the runner work directory.
- Never infer product identity or flash capacity from a COM port or advertising name.
- Follow software/scripts/hil/README.md for enrollment, shared-device locks, and rollout.
- When dashboard admission is enabled, PRs and merged firmware candidates share one priority queue. The rig finishes the active run before starting the next. Hold fixtures through `rig_lock`. A reviewed PR can still preempt a manual bench session. Its OSSM guard checks, including latch recovery before flashing, still apply.
- The shared Windows Test Rig (`C:\rad-hil`, runner `lkbx-rig-01`; keep its host name and network details out of this repository) serves every firmware product. Mirror the shared PR harness files, including `catalog.py` and `reviewed-workflows.json`, across LKBX, DTT, OSSM and RADR. Reinstall the reviewed harness with `install.ps1` and keep the `rad-firmware-validation` runner group allowlist pinned to the exact reviewed `hardware-run.yml@<sha>` refs. Install the dedicated release queue worker from LKBX with `install-release-queue.ps1`.
- `pr-firmware.yml` calls the reviewed wrapper by full SHA. Keep that commit reachable (branch `AJ/reviewed-hardware-runner`).
- The release worker (`release_queue.py`, `release_health.py`) observes each product's always-on production health line (`LKBX_HEALTH`, `OSSM_HEALTH`, `DTT_HEALTH`, `RADR_HEALTH`) before falling back to `RAD_HEALTH`. The one 16 MB OSSM fixture with `allow_larger_flash: true` serves both `ossm:v1` and `ossm:v2`, and every OSSM release runs With HAT (`hat auto`) and No HAT (`hat off`), then restores `hat auto`. A restore it could not do (its guard latched) stays owed in `release-worker/hat-restore-owed.json` and is done before the worker claims more work, once the guard is ready; the worker never clears a latch for it. Never reset the OSSM unless the guard is ready; park it in its ROM loader instead.
- Keep Wi-Fi credentials, fixture identities, and raw device logs outside the repository.
- A missing device or incomplete three-minute observation must fail validation.

## Test Rig host health

- `software/scripts/rig-health/` is the only source of the watchdogs that keep the shared Test Rig itself up (see its `README.md`): four SYSTEM scheduled tasks named `RAD Rig Health ...` that keep it on Wi-Fi and the tailnet, relieve memory pressure, clean the system drive by retention rules and put each other back. They serve every firmware product; do not copy them into the other repositories.
- Install or update from a reviewed checkout with `Install-RigHealth.ps1` (elevated); it installs to `C:\rad-hil\rig-health`. Run `Test-RigHealth.ps1` on the rig's Windows PowerShell 5.1 first. The directory is outside the firmware directory and the validation tooling, so a change needs no build or hardware run.
- The watchdogs never open a serial port, take a fixture lock, talk to a device or touch the RS-485 guard, and that must stay so. A hardware job in progress (a live `*.holder`, a fresh `*.preempt`, `Runner.Worker`, a release job on file) blocks a restart of Windows and makes cleanup rules marked `skipWhenBusy` wait.
- Restarting Windows is the last rung of the network ladder and is off by default (`network.allowReboot`): a restart boots every device on the rig, and the OSSM must not boot or home without a fresh guard.
- The janitor removes only what a rule in `disk.rules` names and never anything matched by `disk.neverDelete`. Add a new evidence or build location as a rule; a new location that must survive goes in `neverDelete`. Never clean the rig's drive by hand-written `Remove-Item` loops.
- Host values (Wi-Fi profile, adapter, extra rules, expendable programs) live only in `C:\rad-hil\rig-health\config.json` on the rig. Set `maintenance.flag` there while working on the rig's network or disks and remove it afterwards.
- A rig that "dropped off Wi-Fi" may have stopped altogether: read `state\events.jsonl` and the System event log (Kernel-Power 41, BugCheck 1001) before blaming the network. `README.md` there lists what to check.

## Emulator runs

- `software/scripts/emulator/` boots the unchanged `staging-r8` image under Espressif's QEMU (`-M esp32s3`) with a modelled motor, paddle, TMR and hall sensors, INA219, dial and buttons, plays a scenario and writes a run file (`*.radrun.json`, `rad-run/1`). Use the `$emulator-runs` skill; `software/scripts/emulator/README.md` is the reference.
- The `Emulator runs` workflow runs `boot-home`, `timer-lock`, `lock-cycles`, `page-visits`, `held-lock-restart`, `failed-unlock-restart` and `first-boot` on pull requests and pushes that touch the firmware or the tooling, and uploads `emulator-runs-<sha>`. It uses no secrets, gives the emulated box no network, takes no Test Rig turn and is not a required check.
- Never change `software/firmware/` to make a run work: stand-ins are debugger-side (`stubs-lkbx.json`, `gdbside/`). Never commit or upload an ELF, a flash image or a raw serial log.
- Three things about QEMU's ESP32-S3 that the tooling works around, each listed with its stand-in in `stubs-lkbx.json`: its octal PSRAM model crashes on a flash write (the quad model runs instead), a quad I/O flash read comes back two bytes late (NVS then looks corrupt and is erased at every start, so the driver is set to fast read), and hashing the app image through the flash mapping takes minutes (the world answers with the digest of the same bytes).
- The Xtensa toolchain at times writes a block with a negative length into the debug info: an inlined call that holds no code, with `DW_AT_high_pc` 0xffffffff (four in the 2026-12-19 build, all from `LKBX.wifi.cpp`; none in the builds before). GDB adds start and length as 64-bit numbers, so it takes all code above that start for the block: a stop in `__digitalRead` looks like a stop deep in the state machine's templates, each look-up of a name from there takes it over a minute, and `boot-home` played 65 s of firmware in 1,526 s and ran into its wall time limit. `build` sets such lengths to zero in the build folder's copy of the ELF (`debuginfo.py`, `debug_info_repairs` in `build.json`); the image that is flashed holds no debug info. A run that crawls is first a question about what the debugger reads, not about the firmware.
- A change to calibration, to the motor's direction or to its pins is played on both kinds of box that differ from the usual one: `turned-motor-lock` (its motor turns the other way round) and `old-board-lock` (board v1.0). Each plays two starts before its own, about four minutes in all, so they are not in the workflow's list; start it by hand with them.
- `lock-cycles` (four local timer locks) and `page-visits` (three rounds of Wi-Fi Settings and Bluetooth Pairing) leave a `memory mark` on the home menu after each round and fail when the free internal RAM at the last mark is more than 512 bytes under the first (`ram_free_drift_at_most`): a canvas, a task stack or a portal that a page did not give back. A new page that allocates gets a visit in `page-visits`.
- `held-lock-restart` starts a box again that lost its power while locked (`"boot": {"after": "locked-box"}`), with the backplate reading open, and fails when the motor is driven towards open (`"never": ["motor unlock"]`, rad-app#2780). `failed-unlock-restart` starts a box again whose paddle stuck at the end of its timer and expects it back on its locked page (rad-app#2799). A change to the check after a motor movement, the held mark or the start of a locked box gets a scenario like it for the case it touches.
- A staging build sends every log line to its USB serial port once `radHilStart` has run (about 3 s after power on; `serialLog` in `services/radHil.cpp`), so UART0 goes quiet from then on. QEMU shows no USB serial port: the world copies each `HWCDC::write` to `usb.jsonl` and the packer merges it with `serial.log`. A log line missing from a run is first a question about that capture, not about the task that prints it.
- A run file shows the box's screen. The world reads the picture the firmware keeps of the panel (`display.frame_.sent_`) whenever `BufferedDisplay::send` returns, so nothing in the firmware is there for it; when one of those two names changes, change it in `gdbside/world.py` too, or runs lose their `screen` (`gdb.log` then says `no screen`).
- Emulator figures compare builds; they are not rig figures. There is no Wi-Fi association, TLS, MQTT or display traffic in a run, which is where R8 runs short of internal RAM. Never lower a floor in a scenario's `expect` to make a failing run pass.

## Development display capture

- Development builds expose the read-only USB `screen` command; staging and production omit it.
- Follow docs/development-screen-capture.md; use the display mutex for snapshots and keep serial transmission outside it.
- The capture reads the picture every page is drawn in (`BufferedDisplay::shown`), so new drawing needs nothing for it. Keep capture files outside Git.

## Serial identity

- All firmware tracks expose the read-only boot/`info` identity described in docs/serial-identity.md.
- Keep one serial input reader; development screen commands register with it.
- In rig builds a `RAD_HEALTH` record has the USB console to itself (`emitHealth` in `services/radHil.cpp`, `test_console_drain`): every log goes through `serialLog`, which waits while a record leaves the queue. The Arduino core's USB driver cuts up to 62 bytes out of a packet when a task on the other core writes while the packet is being filled, and reports a full write (rad-app#2961). It can also stop sending with the PC still there; `ConsoleDrain` starts it again. Do not print to `Serial` directly from a task that runs beside the observer, and never call `Serial.flush()`: it closes packets the same way and empties the queue when the PC seems to be gone.
- Report target memory and measured memory separately; a label never authorizes flashing or motion.
