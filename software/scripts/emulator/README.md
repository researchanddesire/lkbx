# Lockbox emulator runs

Build any commit of the Lockbox firmware, boot its unchanged `staging-r8` image under Espressif's
QEMU (`-M esp32s3`), play a scenario against a modelled box, and keep the result as a run file
(`*.radrun.json`, schema `rad-run/1`) that can be checked, compared and replayed. The
`Emulator runs` workflow does this for every pull request that touches the firmware or this folder.

Nothing in `software/firmware/` is changed or built differently for the emulator. Everything that
stands in for hardware is a debugger breakpoint (`stubs-lkbx.json`, `gdbside/`) or a QEMU option.

```bash
python -m pip install --require-hashes --only-binary :all: -r .github/requirements/platformio.txt   # if `pio` is missing
bash software/scripts/emulator/setup.sh                 # QEMU 9.2.2 + Xtensa GDB, sha256-checked
python3 software/scripts/emulator/lkbx_emu.py doctor
python3 software/scripts/emulator/lkbx_emu.py build --ref origin/staging
python3 software/scripts/emulator/lkbx_emu.py run --ref origin/staging --scenario timer-lock --out /tmp/runs
python3 software/scripts/emulator/lkbx_emu.py check /tmp/runs
```

Builds, tools and raw run folders live under `~/.cache/lkbx-emulator` (`LKBX_EMU_HOME`), never in
the repository. Never commit or upload an ELF, a flash image, `serial.log` or `usb.jsonl`.

## Commands

| Command | What it does |
|---|---|
| `doctor` | which tools are installed |
| `build --ref <ref>` | PlatformIO build of `staging-r8` in a worktree (`-j 2`), the 16 MB flash image, then the primed image |
| `run --ref <ref> --scenario <id or file> --out <dir>` | play a scenario, write `<id>.radrun.json` (`--gzip`: `.gz`) and `index.json`. Exit 0 pass, 1 fail, 2 incomplete |
| `check <files or folders>` | schema, size, forbidden content and credential scan; `--strict` also fails on a verdict other than pass |
| `compare <A> <B>` | summary differences of two runs as a Markdown table |
| `summary <folder> [--base <folder>]` | the table the workflow writes |
| `index <folder>` | rewrite `index.json` (`rad-run-index/1`) |
| `fetch-base --branch staging --out <dir>` | a branch's newest `emulator-runs-*` artifact |

## How the box is booted

| Part | In the emulator | Where |
|---|---|---|
| CPU, ROM, flash, eFuse, timers, UART, SHA/AES/RSA/HMAC, RNG | Espressif QEMU 9.2.2, `-M esp32s3`, instruction-counted clock (`-icount shift=3`) | `emulator.py` |
| Console | UART0 carries the boot log and `LKBX_HEALTH`, kept as `serial.log` in the raw folder. A staging build then moves every log line (ESP-IDF, Arduino, `RAD_HEALTH`) to its USB serial port, once its rig observer has started (`radHilStart`, about 3 s after power on). QEMU shows no USB serial port, so the world copies what the firmware writes there (`HWCDC::write`) to `usb.jsonl`, and the packer puts both back in the order they were written. The firmware's own write carries on as on a box with no cable | `gdbside/world.py`, `pack.py` |
| PSRAM, 8 MB octal (R8) | QEMU's octal PSRAM model crashes QEMU on the first flash page program, so the machine runs its quad model (`-m 8M`) and the octal driver's set-up is replaced: `psram_enable` returns 0 and `psram_get_size` the R8's size. The firmware's own memory test and its 64 KB write/read check then pass on the modelled RAM | `stubs-lkbx.json` |
| Flash reads | QEMU's flash answers a quad I/O read two bytes late (NVS then looks corrupt and is erased on every start). The flash driver is told to use fast read before it probes the chip; same data, one line | `stubs-lkbx.json` (`set`) |
| App image hash | hashing the 4 MB image through QEMU's flash mapping takes minutes and the firmware does it several times at boot. The world answers `bootloader_sha256_flash_contents` for the running image with the digest it computed from the same bytes and checked against the image's appended SHA-256 | `emulator.py`, `gdbside/world.py` |
| Debug info | The Xtensa toolchain at times gives an inlined call that holds no code a length of -1 (`DW_AT_high_pc` 0xffffffff). GDB then takes every address above its start, in any other source file, for a part of that call: a stop in `digitalRead` looks like a stop eleven template calls deep in the state machine, a look-up of a name from there takes more than a minute, and call sites get the wrong names. `build` sets such a length to zero in the build folder's copy of the ELF and writes how many it found to `build.json` (`debug_info_repairs`); a folder from before is checked at its next run. The image that is flashed holds no debug info | `debuginfo.py` |
| Sketch MD5 | `EspClass::getSketchSize` returns 0, so the MD5 the firmware logs is the MD5 of no data (reading the image back over SPI takes over an hour) | `stubs-lkbx.json` |
| Backlight (LEDC) | `ledcSetup`, `ledcAttachPin` return; `ledcWrite` records the duty | |
| Display (ST7789 on SPI2) | the panel is not modelled: what the firmware sends goes nowhere. The world reads the picture the firmware keeps of the panel (`display.frame_`, 320 x 240) each time `BufferedDisplay::send` has changed it, so the run file shows every page as it was drawn. A build without that picture has no screen, and its pages are known by milestones only | |
| INA219 (I2C) | `begin` succeeds; current, bus voltage and power come from the motor model (9 mA idle, +32 mA moving, +190 mA against the stop) | `gdbside/world.py` |
| Motor and paddle | `Motor::lock`, `Motor::unlock`, `Motor::clear` drive a paddle that takes 350 ms end to end. Which way it goes follows from the levels the firmware gives its two motor pins, the board and the way the motor turns | `gdbside/world.py`, `gdbside/wiring.py` |
| TMR 1-3, hall 1-2, USB detect, Enter, Back | `digitalRead` answers from the model: the TMR sensors trip at 80, 85 and 90 % of travel, the backplate is on, USB power is present | `gdbside/world.py` |
| Dial | its counter is written, four counts per detent; it stops at the ends the page has set, or goes round, as the library does. The library's acceleration is left out | `gdbside/world.py`, `gdbside/dial.py` |
| Bluetooth | the controller is replaced by a small HCI responder; NimBLE starts and advertises to nobody | `gdbside/fake_hci.py` |
| Wi-Fi | `esp_wifi_start` returns without a radio. The box has no network: it never reaches the dashboard or the broker. Only the logins of the setup page get an answer (`wifi_save`): `esp_wifi_connect` and `esp_wifi_disconnect` then return success, and the end of a login is written where the core and the firmware keep it (`WiFi.status()`, `lostReason` in `services/setupJoin.cpp`) | `gdbside/world.py` |
| Update check | offline the firmware finds that no update is due. A scenario can have one offered (`"update"`): the task that asks sees a network, the world answers `checkDatabaseForUpdate` for it and writes the decision that a verified offer leaves behind. The Updating page, the hand-over to the install task, the note of the attempt, what the box stops for an install and the guard against trying a failed release again are the firmware's own. The download is not played: `updateSoftware` returns that it failed | `gdbside/world.py`, `gdbside/offer.py` |
| Watchdogs | disabled in QEMU (`wdt_disable`); a watchdog or brownout line in the log is still a finding | |
| eFuse | a blank 1 KB file, new for every run: the MAC reads zero, no device key is burned, nothing persists | |

First setup is played, not skipped: `build` boots the blank image through calibration (Enter, the
motor finds its direction, the firmware restarts), then through onboarding (Back on the welcome
page, Enter on the Wi-Fi setup page) and keeps the flash as the primed image. Scenarios start from
it unless they say `"boot": {"primed": false}`. A box without a saved network stops at the Wi-Fi
setup page on every start, so every scenario presses Enter there first, except those that start with a
stored lock: such a box goes on to its lock by itself.

## Scenarios

| Id | What it plays | What a pass shows |
|---|---|---|
| `boot-home` | start, Enter on the Wi-Fi setup page, 75 s on the home menu | the image boots to its home menu offline with no panic, restart or failed internal allocation |
| `timer-lock` | home menu, timer page, dial to the shortest timer (30 s), Enter | the local timer is stored, the motor drives the paddle to locked, two of three TMR sensors agree, the countdown runs and the box opens again at the deadline and returns to the menu |
| `lock-cycles` | the local timer four times in one start, with a memory mark on the home menu after each | a lock, its countdown and its unlock leave no internal RAM allocated: the first and the last mark differ by less than a page canvas |
| `page-visits` | Settings, Wi-Fi Settings (the setup portal opens), Back, Settings, Bluetooth Pairing (a pairing window opens), Back, Back; three rounds, a memory mark after each | the pages' tasks, the portal and the pairing window give back what they took |
| `first-boot` | blank flash: calibration page, Enter, motor calibration | calibration is stored and the firmware restarts exactly once |
| `held-lock-restart` | the next start of a box that lost its power while locked (`locked-box`), with both hall sensors reporting the backplate off | the check at the end of the start fails and the box still presses the paddle home, goes to its locked page and never drives the motor towards open |
| `failed-unlock-restart` | the next start of a box whose paddle stuck at the end of its timer (`failed-unlock`), with the paddle free again | the session was not finished: the box comes back locked, and opens at the end of the time that is left |
| `next-locked-restart` | the next start of a locked box whose first setup was never ended (`next-locked-box`); nobody presses a button | the box goes past its welcome page and its Wi-Fi setup page to its locked page by itself |
| `failed-unlock` | the shortest timer, with a paddle that sticks before the deadline; ends on the error page | the motor pushes, nothing moves, the box presses the paddle home and shows the error page; leaves that box's flash |
| `opened-at-once` | the shortest timer; at the deadline the backplate is pulled off as soon as the paddle is open, and its magnets are at two of the paddle's sensors when the box checks the unlock | the box goes by what the paddle did during the movement: it returns to its home menu and does not press the paddle closed |
| `update-not-begun` | the next start of a locked box (`locked-box`) that finds an update and cannot note the attempt, so nothing is installed | the install task gets its 26.5 KB stack, and the start goes on from the Updating page to the locked page with the paddle closed |
| `update-fails-restart` | two starts of a box with an update on offer: it begins the install and the download fails (`update-fails`), then the start after that | the box stops its services for the install and restarts exactly once; at the next start it does not try the same release again by itself and goes to its home menu |
| `locked-box` | home menu, timer page, Enter; ends eight seconds into the lock | leaves the flash of a box that holds a confirmed lock, for scenarios that start after it |
| `next-locked-box` | the start after `first-boot`: Next (Enter) on the welcome page, Enter on the Wi-Fi setup page, a timer lock | leaves the flash of a locked box that was set up with Next |
| `turned-motor-lock` | three starts of a box whose motor turns the other way round: first boot (`turned-motor-first-boot`), a timer without the backplate and Calibrate on its error page (`turned-motor-calibrate`), the start after that | calibrating a box again keeps what it knows about its motor: the box locks for the timer it has stored and opens at its end. A box that lost it drives the paddle open at "lock" and shows that it could not lock |
| `old-board-lock` | the same three starts (`old-board-first-boot`, `old-board-calibrate`) on board v1.0, whose right button and first motor pin have changed places | calibrating a box again keeps the place of its button: the box locks and opens, and Enter works on its home menu. A box that lost it stays there |
| `onboarding` | second start of a calibrated box to the home menu | used for priming; it needs the flash `first-boot` leaves |
| `setup-network` | the Wi-Fi setup page of a first start, left alone until its network has closed; then Enter twice, the first time on the dark screen | the page says that its network is off instead of keeping the QR code, and a touch opens the network again. It takes seven and a half minutes of firmware time, so pull requests don't play it: start the workflow by hand with `scenarios: setup-network` |
| `wifi-setup` | the Wi-Fi setup page of a first start; a phone saves a network with a wrong password, then with the right one | the page says that the box is joining and that the password was wrong, the setup network stays on, and the second try leads on |
| `wifi-wrong-password` | the start after `wifi-setup`, of a box that has a network: Settings, Wi-Fi Settings; a phone saves the network with a wrong password, and Back leaves the page | the page says that the password was wrong, and the box logs in to its own network again |

### Write a scenario

```json
{
  "schema": "rad-scenario/1", "id": "my-test", "name": "My test",
  "limits": {"firmware_ms": 120000, "wall_s": 1800},
  "expect": {"restarts": 0, "milestones": ["menu"], "ram_free_min_at_least": 30000},
  "steps": [
    {"after": "wifi setup", "do": [{"at": 3000, "press": 150, "label": "enter pressed", "retry_until": "menu"}]},
    {"after": "menu", "chapter": "Home", "do": [{"at": 5000, "end": true}]}
  ]
}
```

A step waits for a milestone (`after`; `nth`, `timeout_ms`), then runs its actions `at` milliseconds
of firmware time later: `press` (held ms; `which`: `enter` or `back`; `times`, `gap_ms`;
`retry_until` repeats a press the firmware did not take, as the first press after 30 s idle only
wakes the screen), `encoder` (counts; unlike the real dial
it does not light a dark screen) or `encoder_ramp` (`steps`, `each`, `every_ms`), `backplate`
(`true`; `false`: off; `"passing"`: off, with its magnets at the first two sensors of the paddle),
`usb`, `paddle` (`stuck`: it stays where it is and the motor stalls; `free`), `wifi_save` (`"joins"` or
`"fails"`: a phone saves a network on the setup page, and the router takes its password or refuses
it), `end`. `label` puts an event into the run, `chapter` a chapter. Milestones: `hello`,
`calibration`, `motor calibration`, `welcome`, `wifi setup`, `menu`, `timer page`, `locking`,
`locked`, `ready to unlock`, `lock menu`, `motor lock`, `motor unlock`, `restart`, `wifi joined`,
`wifi refused` and `own wifi login` (a login to the saved network, not to one from the setup page);
a scenario can add its own with `"milestones": [{"symbol": "LKBX::drawSettings", "label": "settings"}]`.
`"world"` sets the model: `{"paddle": "locked", "backplate": false, "usb": false, "expect_restart": true}`,
and which box it is: `"board": "v1.0"` has the right button on GPIO46 and the motor's first pin on
GPIO12 (from v1.1 on they are the other way round), and `"motor": "turned"` turns the other way.
The firmware finds both out at its first calibration, so such a box starts with a `first-boot` of its
own (`old-board-first-boot`, `turned-motor-first-boot`).
`"update"` offers the box an update at its start: `not begun` (it cannot note the attempt and installs
nothing) or `fails` (it begins, and the download fails).

`"boot": {"after": "<id>"}` starts from the flash another scenario left instead of the primed image:
`run` plays that scenario first (once per build and scenario file), its end is the power cut, and the
run is the next start of the same box. That scenario can start after another one itself. The model
starts new, so `"world"` has to say which box it is and where the paddle stands (`"paddle": "as left"`
is where the run before left it); the box's clock starts at zero again, as after a power cut without
a network.

`"never"` in `expect` lists milestones that fail the run when they are seen, for what a box must not
do: `"never": ["motor unlock"]` for a lock that has to stay closed. It also fails a run that did not
reach its end.

### Memory marks

An action that is only `{"at": ..., "label": "memory mark"}` notes the free internal RAM at that
moment (the median of the two seconds before it). Leave one each time the box is back at the same
place, the home menu after a lock, say. The summary then carries `ram_free_marks` (`[[t, bytes]]`)
and `ram_free_drift`, the first mark minus the last: what the rounds between them cost for good. A
leak is a positive figure that grows with the number of rounds; `"ram_free_drift_at_most": 512` in
`expect` fails the run on one. Put the first mark after the first round, not before it: the first
visit to a page allocates things that are meant to stay (`lock-cycles` loses 116 bytes between its
first and second mark and nothing after).

## Verdict

`fail` when any of these is seen:

- the panic handler is entered, or the log holds a panic, abort, assert, stack overflow or heap
  corruption line;
- a watchdog or brownout line;
- a restart count other than the scenario's `expect.restarts` (0 unless it says so);
- a failed allocation or task creation that had to come from internal RAM, seen by the recorder
  (`heap_caps_alloc_failed`, `xTaskCreate*` returning an error) or counted by the firmware's own
  `MemoryDiagnostics` line; a failed PSRAM request is not counted, as in `services/memoryWatch`;
- `Error create mqtt task` or another task-creation failure line;
- a milestone listed in `expect.never`;
- the scenario reached its end without one of `expect.milestones`;
- an `expect` such as `ram_free_min_at_least` is not met.

`incomplete` when the scenario did not reach its end and there is no finding (a limit, a press that
was never taken); the workflow treats it as not passed. `pass` otherwise. `check` separately refuses
a run file with the wrong schema or product, missing keys, more than 8 MB, a private key, a URL with
credentials, ELF data, or a value of a credential build flag from `platformio.ini`.

The built-in scenarios carry no RAM floor yet: a floor needs a few runs on the CI runner first (see
the measured figures in the pull request), and it must then sit below them with a margin, never be
lowered to let a failing run through.

## Run files

`rad-run/1`, shared with the other R+D products' emulators: `schema`, `product` (`lkbx`), `variant`
(`r8`), `source`, `scenario`, `emulator`, `mode`, `created`, `summary`, and the recorded data
`log`, `health`, `heap`, `heap_total`, `failures`, `chapters`, `events`, `tasks`, `grid`, `settings`,
`enc`, `button`, `start`, `end`, `meta`. All times are firmware milliseconds.

- `summary`: `duration_ms`, `ram_free_min`, `ram_largest_min`, `ram_min_since_boot`,
  `psram_free_min`, `failed_allocs`, `restarts`, `panics`, `milestones`, `stack_peaks`, `verdict`,
  `notes`.
- `health`: `[t, free, largest block, lowest ever]` from the firmware's `MemoryDiagnostics` line,
  which the activity log task prints on its first pass and then once a minute; the last row's
  "lowest ever" is the summary's `ram_min_since_boot`. A staging build prints it on its USB serial
  port (see "How the box is booted", Console).
- Lockbox keys: `motor` `{t, x, drive, ma}` (paddle position 0 open to 1 locked, drive -1/0/1,
  modelled current), `sensors` `[t, tmr1, tmr2, tmr3, hall1, hall2]` (pin levels),
  `inputs` `[t, name, value]`, `backlight` `[t, duty]`, `ram` `[t, free internal]`,
  `psram` `[t, free PSRAM]`.
- `screen` `{w, h, format: "png", uniq, frames}`: `uniq` holds each picture once (base64 PNG, 320 x 240),
  `frames` is `[[t, index]]`. A picture is kept when the panel has all of it, at most one every 100 ms
  (the newest of a quick series), so an animation is sampled and a page is not. Pictures beyond 600 KB
  are thinned evenly, the first and the last one stay. A build without the picture has no `screen` key.
- `settings` is empty.

## Limits

- Emulator figures compare two builds of the firmware. They are not what a box reports: there is no
  Wi-Fi association, TLS session, MQTT client or display traffic, and those are where a real R8 runs
  out of internal RAM. Confirm on the Test Rig before quoting a figure as fact.
- Speed: about 300 to 450 firmware milliseconds per wall second with the scenario's hooks. A run that
  crawls instead, with stalls of about a minute, is the debugger and not the firmware: it happened when
  the debug info held a block with a negative length ("Debug info" above; boot-home then played 65 s
  of firmware in 1,526 s and ran into its wall time limit). `LKBX_EMU_GDB_EXTRA` takes GDB commands
  for looking into such a run.
- R2 (`staging-r2`, 2 MB quad PSRAM) is wired in (`--env staging-r2`) but has not been run.
- `Dockerfile` holds the same tools for machines that are not Linux x86_64; no workflow builds it yet.
- No live mode yet; the OSSM tooling has one.
