# PR firmware and shared bench validation

A pull request into `staging` or `main` that changes the firmware directory, or
this validation tooling, builds the GitHub PR merge commit and runs it on the
shared Test Rig. `RELEASE_BUILD_SHA` is `github.sha`, never the PR head SHA.
Production profiles compile; only staging artifacts reach fixtures. Other pull
requests skip the build and the rig, and `Build validation` and `Hardware
validation` pass without work. Each repository's `FIRMWARE_PATHS` in
`pr-firmware.yml` and `pr-target-policy.yml` defines its firmware directory.

| Repositories | Staging and production suffixes | Physical coverage |
| --- | --- | --- |
| lkbx | r2, r8 | Both 16 MB ESP32-S3 boards, verified R2/R8 PSRAM |
| dtt | v1, v2 | 4 MB and 16 MB profiles; actual chip capacities recorded separately |
| OSSM | 4mb, 16mb | One ESP32, selected by measured capacity |
| radr | existing staging/production aliases | Enrolled 16 MB R8 remote, application and LittleFS |

OSSM retains its original development/staging/production aliases. Its restored
Software tree comes from this repository's main firmware; staging hardware and
assembly documentation remain separate. The Trainer keeps its SDK security
patches and both deployed partition tables.

OSSM's 4 MB profiles use the standard 4 MB min_spiffs layout and size optimization;
16 MB profiles and the existing aliases retain main's custom `min_spiffs.csv`.
Measured capacity alone does not authorize a partition migration. A 16 MB fixture
still carrying the older 4 MB table fails preflight until a separately reviewed,
storage-preserving migration has been completed. Never relabel it as a 4 MB board.
The one exception is the dual-lane OSSM below: release V1 jobs leave the reviewed
4 MB OSSM table on it, and the next 16 MB write puts its own table back. Both
tables keep NVS, otadata and app0 at the same offsets, the write verifies NVS
byte for byte, and the OSSM stores nothing in its filesystem or coredump partitions.

## Interfaces and trust boundary

`catalog.py` is the reviewed policy for products, physical variants, partition
layouts and writable regions. `bundle.py` emits schema 2 `manifest.json` plus
per-variant images. It records repository, merge SHA, run ID/attempt, product,
environment, chip, flash bytes, PSRAM, offsets, byte lengths, SHA-256 checksums,
and the application digest reported at boot. All variants must be present.
Bootloader, partition table, boot-selection image, application, ELF, and RADR's
LittleFS are included. ELF is retained for debugging and never executed/flashed.

Bundles are **data only**. The Windows worker never checks out PR source or runs
downloaded Python, PowerShell, or other artifact files. It calls the installed
`C:\rad-hil\harness\launch.py` with isolated Python. The host's catalogue and
validator, not a manifest supplied by a PR, decide writable offsets and limits.
The manifest must match the caller's repository, merge SHA, run ID and attempt.
Artifact names include the attempt. Use **Re-run all jobs** to create a fresh
bundle; rerunning only a failed hardware job must not reuse an older attempt's images.

The fixture is schema 1 JSON, stored only at `C:\rad-hil\fixture.json`. Its
`products` object has `lockbox` (r2/r8), `dtt` (v1/v2), `ossm` (exactly one of
4mb/16mb), and `radr` (r8). Each device contains:

```json
{
  "product": "dtt",
  "enrolled": false,
  "device_id": "REPLACE_WITH_VERIFIED_FACTORY_MAC",
  "chip": "esp32",
  "flash_bytes": 4194304,
  "psram": null,
  "usb_vid": 4292,
  "usb_pid": 60000,
  "usb_location": "REPLACE_WITH_VERIFIED_USB_LOCATION"
}
```

Supply exactly one of `usb_serial` or `usb_location`; never use a transient COM
number as identity. Set `enrolled` only after physically identifying the product,
reading its factory MAC/chip/flash, and verifying PSRAM where relevant. The owner
has authorized a 16 MB Trainer to exercise the 4 MB V1 image/partition profile.
That V1 fixture must retain `flash_bytes: 16777216` and explicitly set
`allow_larger_flash: true`; boot evidence still verifies the actual 16 MB chip.
This is profile coverage, not evidence of testing a physically 4 MB chip.
The single enrolled 16 MB OSSM may set `allow_larger_flash: true` too. It stays
the one `16mb` OSSM fixture (one capacity, one guard) and then serves both
release lanes, `ossm:v1` and `ossm:v2`; PR runs still flash it as `16mb`. The
exception is refused for every other product/variant or capacity. Missing, duplicate, ambiguous,
or incompatible fixtures fail before writes. Every write rechecks chip, MAC,
flash and PSRAM and reads the installed partition table. A different table
requires a separately reviewed storage-preserving migration; no automatic erase
or repartition fallback is permitted. Approved writes exclude NVS, calibration,
identity, coredump and the inactive application slot. RADR writes its filesystem
alongside its matching application.

`RAD_HEALTH` serial JSON schema 1 is the health interface; product control/BLE
protocols are unchanged. Boot evidence binds the runtime image digest and build
SHA to product/variant, factory MAC, physical flash and staging track. The normal
menu/state task supplies progress, independently of the heartbeat task. Lockbox
readiness also retains the existing requirement for a live staging MQTT connection. Health
requires an idle application, a usable IPv4 address on the bench Wi-Fi network
(`bench-network`), and a successful certificate-verified HTTPS request to
staging. Readiness must arrive within 180 seconds, followed by 180 continuous
seconds measured by both host time and device uptime. A heartbeat gap over 20
seconds, stalled progress, network loss, reset,
panic, watchdog, brownout or serial error fails permanently. There is no crash
retry or restarted observation window. Keep Lockboxes unlocked and all devices
idle before starting. No test issues lock commands, and only the OSSM play
phase issues motion commands (see the OSSM repository's copy of this README).

## Provisioning and evidence

Use the existing BLE provisioning service on products that expose it. Obtain the
bench password from the operator's local secret store, never source/build flags,
workflow inputs, artifacts or command-line logs. BLE-disabled Trainers use saved
Wi-Fi settings or their existing setup portal. Verify saved connectivity before
starting the run. Flashing preserves NVS. Do not enable BLE on the public Trainer
to make provisioning easier.

Pull-request firmware from any branch of this repository runs on the bench
units, and because flashing preserves NVS it can read the data they store: the
bench Wi-Fi settings and each unit's staging identity. Only people with push
access can start such a run; fork pull requests never reach the rig. Treat rig
device identities and the bench network as disposable: keep the bench network
isolated from every other network and device, and rotate both the bench Wi-Fi
password and the units' identities after any suspicious run.

Firmware artifacts expire after 14 days. Evidence expires after 30 days and is
uploaded on success and failure: redacted serial/flash logs, per-device JSON,
aggregate JSON, JUnit and workflow diagnostics. Raw serial output can contain
credentials and stays off uploaded logs. Download/setup failure also produces a
failing JUnit report. Current-run evidence replaces Trainer `test/report.json`
freshness; do not commit generated reports.

Anyone with a GitHub account can download the evidence of a public repository,
and the console of the run is its public job log. Both name a unit by its
variant and nothing else: `public.py` takes the boards' factory MACs, Bluetooth
addresses and factory IDs, the bench network's addresses and the command lines
of failed programs out of everything the harness writes there. A camera is named
by its number in `cameras.json`. New output goes through `public()` as well, and
the text of an error through `public_error()`. Logs of release jobs stay on the
rig.

### Memory, task stacks and frame rate

Rig builds also print `RAD_PERF` serial JSON (schema 1) beside `RAD_HEALTH`,
from `services/radPerf.cpp`, which is the same file in all four firmwares:

- `memory`, every heartbeat: internal RAM and PSRAM totals, free bytes, the
  largest free block and the low-water mark since boot.
- `frames`, every heartbeat, for each screen mode that drew: the frames, the
  time spent drawing them and the longest gap between two frames. A wait of a
  second or more is a page at rest, not a slow frame.
- `tasks`, every heartbeat: the next few tasks in the product's
  `services/radPerfTasks.h`, with their stack size and the bytes never used.
  The whole table takes about 30 seconds.

A heartbeat sends one memory record, at most two frames records and one short
tasks record. Keep it that small: the console also carries the health records.
The Lockbox's console is a 2 KB USB queue that loses data when a burst fills
it, so there each record first waits 20 ms for the queue to drain and is left
out unless 1 KB would stay free. A record left out loses nothing: frame counts
keep adding up and the task table resumes where it stopped.

`perf.py` keeps those fields, and each device in `results.json` gains a
`performance` object: the lows and peak fragmentation of each heap (also by
phase of the run), a free-RAM series over the run, every task's peak stack use,
and the average and slowest frame rate of every mode. The PR comment shows them.

Budgets are host policy in `perf.py`, never part of a bundle: internal RAM
floors (12 KB free, an 8 KB largest block, a 4 KB low-water mark), a PSRAM
low-water mark of 5 %, stack use (warning at 85 %, red flag at 95 %) and the
frame rate expected of each product's critical pages (`FRAME_BUDGETS`): 100
frames per second for the Trainer's play loop, sensor and redraw, 30 for the
OSSM's motion pages, the Radar's control pages and the Lockbox's lock
animation and countdowns, and 10 for the Lockbox's loading animation. A frame is
a picture that reached the panel, timed in the one place each firmware sends it;
a redraw that changes nothing is not one. Every frame of a budgeted page must
fit in one frame period, which is all a page that redraws on change can be held
to; a page that redraws on a schedule must also average its rate. A value within
25 % of a floor is a warning and a value past it is a red flag. Findings are
reported. They fail a run only for products named in `ENFORCED`, which is empty
until each product has been measured on the rig. The comment also names every
budgeted page the run never reached: the rig holds products idle, so only the
OSSM play phase reaches a play page today.

A build without the telemetry still passes and says so. An installed harness
older than this records nothing (it ignores `RAD_PERF`); run `install.ps1` from
the reviewed checkout to start recording.

Release jobs observe the immutable production image, which has no `RAD_PERF`.
Where its ordinary heartbeat reports `ram_free` and `ram_largest`, the release
queue stores their lows and peak fragmentation as `memory` in the job summary
(for the OSSM, in each HAT case), with a finding for a value near or under the
same floors. The dashboard's rig result shows it; it never changes an outcome.

### Video evidence and the PR comment

The harness records the camera that sees the product for the whole run: identity
check, flashing, reset and observation. Each device is cropped and rotated from
that stream into `results/video/<variant>.mp4` with an elapsed-time clock, next to
`manifest.json` (camera, views and a timeline of harness events). The PR job
`Hardware evidence` turns every recording into an inline GIF and a web MP4,
stores them in the private `hil-evidence` bucket of Supabase project
`acjajruwevyyatztbkdf`, and comments on the PR with signed links that last 30
days, on pass and fail. The job holds no Supabase credential: the dashboard
(`/api/internal/firmware/v1/pr-evidence`) signs each upload and link for the
workflow attempt's GitHub OIDC identity, inside that attempt's own folder. It
asks production, or staging while production does not serve that endpoint yet;
the repository variable `FIRMWARE_EVIDENCE_ENV` (`production` or `staging`) pins
one. It uploads only media files that sit directly in the run's `results/video`
folder (plain names, `.mp4` recordings and `.jpg` stills, size-limited, never a
symbolic link) and names each device by its variant, such as "R2 bench unit",
never by its device ID. A missing camera or an unreachable dashboard never
changes a result and is reported in the comment. A picture decides one thing
only: whether an OSSM's controller screen showed anything.

Every stage of a run is a named step with its own result, kept in
`results/<variant>-result.json` (`steps`): the identity check and flash, the
boot, the idle soak and, on the OSSM, each part of its play phase. A step is
`passed`, `failed`, `warning` (reported, and does not fail the run) or `skipped`
(never started, because an earlier step failed). The step that was running when
a run failed carries the failure. The comment lists them under "What the
<variant> bench unit did" with what was checked, so a failed run says which
part failed. Text from the rig is escaped before it goes into the comment.

An OSSM run records the rail camera with the run's test data written beside the
picture (`overlay.py`) and photographs of its controller in a corner; the OSSM
repository's copy of this README describes that video, its camera settings
(`main` and `controller` in `cameras.json`) and the play sequence.

The camera map is host-only, like the fixture: `C:\rad-hil\cameras.json` names
the ffmpeg binary (`C:\rad-hil\tools\ffmpeg-7.1`), each Brio 100 by serial and
DirectShow path, and per-product views as a normalized `[x, y, width, height]`
crop plus a clockwise rotation. The Brios look down on the bench, so screens need
rotation:

| Camera | Serial | Views |
| --- | --- | --- |
| 1 | CAM-SERIAL-1 | DTT V1 (right, 180°) and V2 (left, 180°) |
| 2 | CAM-SERIAL-2 | OSSM motor and rail, before/after stills |
| 3 | CAM-SERIAL-3 | Lockbox R2 (left, 180°) and R8 (right, 180°) |
| 4 | CAM-SERIAL-4 | RADR (left, 90°) and OSSM screen (right, 270°) |

The USB topology supports one streaming camera at a time, so a product's
devices share one camera. The recorder uses the bench camera service on
127.0.0.1:8765 when it is running and reads DirectShow directly otherwise. An
open Windows Camera app blocks every camera; close it before rig runs.

### OSSM RS-485 interlock

No OSSM image is written unless the independent RS-485 guard
(`C:\rad-hil\rs485-guard`) protects the 57AIM30 motor: its `status.json` must
be under 5 s old, stream bench telemetry at 30 Hz or more, hold a verified stop
path, report no fault, and be in `collision-only` mode with a verified handback,
which lets the firmware home within the guard's hard-stop contact limits. The
harness watches the guard throughout the run and fails it on any guard fault,
latch or stale status. The guard's before/after state is
`results/rs485-guard.json`, and the comment shows motor stills from camera 2.

The rig's Radar is held in its ROM loader for the whole OSSM run. A running
Radar connects to a booting OSSM over BLE and asks for a mode, which starts a
second homing that the guard latches on. The run takes `radr.lock` with the
usual PR precedence and holds the enrolled Radar before any OSSM is flashed or
reset, checking its factory MAC; a Radar that cannot be held fails the run
before any write. At the end, on every path, each OSSM is parked in its ROM
loader first and the Radar is then reset into its application; if an OSSM cannot
be parked, the Radar stays held. The timeline and `results.json` (`radar`) record
each step, and `results/radar-hold.log` keeps the esptool output. A rig without
an enrolled Radar skips the hold and says so in the log.

The guard allows one homing (two hard-stop contacts, lower and upper) per homing
session, and ends a session only after 10 seconds without motion. Two homings
inside one session trip "Unexpected repeated hard-stop contact". Flashing leaves
the OSSM in its loader; before its observed boot the run waits, for 30 seconds
at most, until the guard reports no contacts and the carriage has been still for
longer than that. The boot's homing is then the only one in its session. If the
session never clears, the run fails before the reset.

### Install the release queue worker

Use the reviewed LKBX checkout as the source of the shared worker. Upgrade the
local Test Bench agent with the matching Dashboard revision, then install the
reviewed base harness. Enroll the USB fixtures before starting the worker. The
queue endpoint needs a dedicated `FIRMWARE_VALIDATION_RIG_TOKEN` scoped to
this rig and its deployment. Configure the same value at the console prompt
below. The task stores it using the bench operator's Windows DPAPI account.
The runner service can read only the short-lived admission receipt. Release
claims, tokens and journals are private to the bench operator. The worker
names the rig as the dashboard does: `FIRMWARE_VALIDATION_RIG_NAME` when set,
otherwise the lowercased Windows computer name followed by `-lkbx-rig-01`.

```powershell
# In the bench operator's elevated PowerShell, from the reviewed checkout
.\software\scripts\hil\install-release-queue.ps1 -Track main
```

The task starts in the current session and on operator logon. It runs the
launcher with `-ExecutionPolicy Bypass`, as the hardware workflow does, because
Windows client editions default to the Restricted policy. Before cutover it sends an empty-lane heartbeat and cannot reserve jobs. At idle it
polls every 15 seconds. Inspect `RAD Firmware Validation Queue` in Task
Scheduler and check **Firmware validation** in the admin dashboard for its
heartbeat and enrolled variants. An OSSM candidate that can emit the required physical evidence may boot on the fixture
only when its enrolled factory ID is in the operator-owned JSON array
`C:\rad-hil\release-worker\motion-devices.json`. Independent guard monitoring,
its verified stop path and its verified handback remain required.
The operator can also pause release testing per product with the JSON array
`C:\rad-hil\release-worker\release-families.json`, for example `["radr"]`,
naming the families that may run (`lkbx`, `dtt`, `ossm`, `radr`). Without the file
every family runs. A claimed release job for a family not listed ends blocked,
before any download, lock, flash or other hardware step, with "Release testing for
<Product> is paused on this rig (operator setting)". A file that is not such an
array blocks every release job and names the problem; it never allows everything.
PR jobs and the advertised lanes are unchanged. The worker reads both files when it
starts, so restart `RAD Firmware Validation Queue` after changing either.
The worker checks the SHA-256 of the published application and whether it can emit the required release health records before claiming operator control. On supported binaries it verifies flash readback, resets the enrolled board, and observes the exact running image and continuing application/network progress for 180 seconds. A serial identity reply or a BLE connection alone cannot qualify a release. Missing instrumentation, incomplete coverage and disconnected fixtures are
visible in the queue. No run can certify another board or another binary.

Ordinary production images print one always-on health line, `<PREFIX>_HEALTH {json}`:
`boot` (identity), network events, and a `heartbeat` at most every 5 seconds with
`main_menu` and `menu_age_ms`. `release_health.py` picks the product's production
observer when the image contains its `boot` and `heartbeat` records (the Lockbox:
also its network records), before falling back to the staging-only `RAD_HEALTH`
observer. Readiness needs these events before the 180-second soak, and a repeat
of any of them during the soak fails the run:

| Product | Prefix | Before the soak |
| --- | --- | --- |
| lkbx | `LKBX_HEALTH` | `wifi_connected`, `mqtt_connected` (production broker) |
| ossm | `OSSM_HEALTH` | `wifi_connected`, `mqtt_connected` (production broker), heartbeat `hat` and `homed` for the case |
| dtt | `DTT_HEALTH` | `wifi_connected`, `cloud_ok` (the app's own `/health-check`) |
| radr | `RADR_HEALTH` | `wifi_connected` |

A damaged record (cut by the reset, merged with the ROM banner, or split by
another writer) never counts as evidence and never starts or extends a deadline.
Before this boot's record, damaged records and the previous boot's records are
ignored. After it, more than five damaged records fail the run; fewer are counted
in the soak check.

A board that booted the candidate and kept sending heartbeats on time (uptime
advancing, no reset, fault or identity mismatch) but never became ready within
180 seconds is **blocked**, not failed: the cause is its environment, such as a
rig Lockbox whose device key production does not accept. The detail names what
never arrived, for example "Readiness not reached in 180 s: production MQTT never
connected; main menu never reached (heartbeats continued)"; OSSM details start
with the HAT case. A reset, panic, watchdog or brownout, an identity mismatch, a
heartbeat gap over 20 seconds, uptime that stops, no heartbeat at all, readiness
lost or a reconnect during the soak, and repeated damaged records still fail.

Every OSSM release job runs two cases on the enrolled board, and passes only if
both pass. Every OSSM boot that homes gets a guard homing session of its own (see
"OSSM RS-485 interlock"): before it the OSSM is parked in its ROM loader and the
worker waits until the guard's session is empty, and after it the OSSM is parked
again. That covers the bench's probe and flash, which start from a parked board
and are parked right after. Each case then:

- boots the OSSM only to store its HAT setting: `hat auto` or `hat off` is sent
  the moment the console starts, until the OSSM acknowledges it with
  `RAD_HAT {"mode":...,"applies":"next_boot"}`. Only a reply naming the requested
  mode counts; a refused write adds `error` and names the unchanged mode, and is
  retried. The OSSM is parked at once, before or while its homing starts;
- waits for the guard's session to clear again and checks the guard;
- resets the OSSM and observes boot, homing and the soak. That homing is the
  only one in its session, and the evidence counts its contacts (two expected).

The cases:

1. **With HAT**: `hat auto`. The guard polls the servo, so the HAT only listens
   and motion stays on STEP/DIR, as in PR runs. Boot reports `hat_mode` `auto`;
   heartbeats need `hat: true` and `homed: true`, and a HAT that takes the bus fails.
2. **No HAT**: `hat off`. The OSSM never transmits on RS-485 and homes on its own
   current sensor. Boot reports `hat_mode` `off`; heartbeats need `hat: false`
   and `homed: true`.

The rig's Radar is kept away from the OSSM for the whole job. A running Radar
connects to a booting OSSM over BLE and asks for a mode, which starts a second
homing that the guard latches on. Before the OSSM is probed, flashed or reset,
the worker takes `radr.lock` (it never preempts a holder), stops bench monitoring
of the Radar and holds the enrolled Radar in its ROM loader, checking that it
answers with its factory MAC. The Radar stays there through both cases and the
restore. On every path out the OSSM is then parked in its ROM loader (checking
its factory MAC) and the Radar is reset into its application and monitored
again; if the OSSM cannot be parked, the Radar stays held. A parked OSSM is not
handed back to bench monitoring, which could reset it. If the Radar is not enrolled, its lock is held or it cannot be held,
the OSSM job is blocked before anything moves. The evidence lists "Radar held in
its bootloader so it cannot connect to the OSSM", "OSSM parked in its bootloader
before the Radar was released" and whether the Radar was released.

Afterwards, including after a failure, the worker sends `hat auto`, resets and
waits for the homed boot. If the guard is not ready at that point it never
resets the board: it parks the OSSM in its ROM loader and reports the job
blocked. The OSSM then still has `hat off` stored, so the worker records the
restore as owed in `release-worker\hat-restore-owed.json` (next to
`current.json`). Before it claims any further job, PR or release, it does the
owed restore once the guard is ready again (a person or a PR run cleared the
latch) and nobody holds `ossm.lock` or `radr.lock`: the same locks, Radar hold,
parked boots and cleared guard sessions as a release, then `hat auto` and the
homed boot. It never clears a latch and never preempts a holder; while the guard
is latched or a fixture is held it looks again on the next poll, and after a
failed attempt it waits 15 minutes. Logs go to `release-worker\hat-restore\`.
A PR run that clears the latch itself still runs before the restore, so at most
that one run sees the OSSM without its HAT (its heartbeats report `hat: false`). The evidence lists each case's checks ("With HAT: ...", "No HAT: ...")
and whether HAT detection was restored. An image without `OSSM_HEALTH` or the
serial HAT switch is blocked before anything is written. The OSSM is never run as
RS-485 bus master with serial motion (a HAT without the guard); that mode is not
qualified. A V1 job on the 16 MB board expects boot `variant` `4mb`, as a DTT
V1 job on its 16 MB board expects `v1`; the board's identity keeps its measured capacity.
The flash request sends `allowLargerFlash` (and the older `allowDttV1On16Mb`)
for such smaller-flash lanes, and for both lanes of the one OSSM: a V1 job leaves
the 4 MB partition table on it, and the next V2 job writes the 16 MB table back.

Each release job keeps its redacted serial logs (the same `safe_line` filter as
PR runs, which keeps production and `main` health records) and the OSSM's
`rs485-guard.json` in `C:\rad-hil\release-worker\<release id>\`.
The published artifacts are downloaded by their immutable production URLs;
the worker does not require the optional Test Bench catalog credential.

**Cutover.** Install the worker first and confirm it polls. Roll out the hosted
admission workflows and default-branch reconciliation workflows in all four firmware repositories. Set the repository variable `FIRMWARE_VALIDATION_QUEUE_ENV=production` in all four, drain existing PR
hardware jobs, then enable physical admission by creating the marker below.
The worker checks the authenticated reservation and creates a fresh receipt.
The approved GitHub wrapper waits for its exact identity. A stale receipt or
a rerun with a different attempt cannot initiate a flash.

```powershell
New-Item -ItemType File 'C:\rad-hil\release-admission\enabled'
```

**Rollback.** Drain the current physical run and its reservation. Disable the
hosted waiters by clearing the repository variable in all four repositories, stop the idle scheduled task, then remove only the `enabled`
marker to restore the earlier PR-only behavior. Keep the private journal if a
lease is still open. Reconcile interrupted runs and their evidence before
retrying. Keep only one queue environment active per physical rig.

### Shared queue and fixture ownership

The dashboard orders PR and release jobs together. Critical jobs can move ahead
of queued jobs. A started run keeps its fixture until cleanup and no queue
reorder interrupts a flash. After queue cutover, the installed launcher
checks a fresh host receipt for the exact repository, run, attempt and SHA.
Manual bench sessions still yield to a reviewed PR. The release queue uses
the same fixture locks as the PR harness and protects a started release run
from watchdog preemption.

- **Fixture.** `rig_lock` records its holder in `<lock>.holder`. A pull-request
  run that finds a fixture taken leaves `<lock>.preempt` and waits up to five
  minutes. The rig watchdog (`C:\rad-hil\watchdog`, scheduled task
  `RAD Rig Watchdog`) terminates a preemptible manual holder. PR and release jobs mark
  their owned fixture as protected. Manual sessions must hold the fixture
  through `rig_lock` and expect to be stopped.
- **Guard.** When the OSSM guard is missing, latched or not handed back, the run
  first holds every OSSM in its ROM loader, so none sends pulses, then leaves
  `locks\ossm-guard.request`. The watchdog starts a missing guard. The guard
  checks that the motor is idle, healthy and between its measured stops, moves
  it slowly to mid-rail, hands it back and clears its latch. It refuses, and the
  run fails before any write, if those checks fail.
- **Record.** The fault that was cleared stays in the guard's `events.jsonl` and
  `latch.cleared.json`, in `results/rs485-guard.json`, and in the "Before
  flashing" line of the PR comment.

The firmware's own stop latch on a guarded bus is not stored, so the reset that
follows flashing clears it.

## Installation and runner migration

1. Review and commit the `hardware-run.yml` wrapper first. Callers and the runner
   group use its full immutable commit SHA from `reviewed-workflows.json`.
   Push that commit with the implementation branch before running its PR. This
   removes the bootstrap dependency on merging a new wrapper onto main first.
   Review wrapper updates and explicitly update the organization allowlist;
   changing a PR workflow alone never authorizes new host code. Follow repository
   manual-commit rules unless the owner explicitly authorizes committing/merging.
2. Run `install.ps1` from the reviewed checkout as the installation owner (or a host administrator). It installs
   the harness outside runner work directories, pins dependencies, records source
   hashes and prevents the runner service account from modifying installed code.
   Fixture JSON and provisioning secrets stay outside source and artifacts.
3. Create one organization runner group named `rad-firmware-validation`, with
   selected access to these six repositories, public repositories permitted,
   `restricted_to_workflows=true`, and exactly the six reviewed wrapper paths.
   `rollout.py prepare` creates reviewable REST payloads; it does not activate rules.
   See [GitHub runner group API](https://docs.github.com/en/rest/actions/self-hosted-runner-groups).
4. Drain and stop the existing Lockbox worker before moving its registration to
   the organization. Keep one worker only and retain `lkbx-rig-01`; add `rad-hil`.
   Register it in this group and run the service as the existing dedicated account.
   Never run it as administrator. Grant write access only to runner work/temp and
   lock directories; grant read/execute access to the harness and fixture.
5. Hardware jobs do not cancel in-progress flashing. One worker serializes jobs
   across repositories; OS locks additionally cover shared product families and
   the legacy Lockbox `C:\lkbx-hil\fixture.lock`, and a pull-request run takes
   them from a bench session (see above). Within a job both required
   variants flash and observe in parallel. A killed flash is a failure and needs
   explicit recovery; it never becomes a passing run on retry.
6. Run real PRs against both persistent branches for each product, plus a
   docs-only PR, which must skip the build and the rig yet pass both checks. Check complete device coverage, runtime merge SHA/image digest,
   180-second observation, network continuity, and the Lockbox migration regression.
   Fork builds remain on hosted runners; move reviewed changes to an internal
   branch before hardware validation can pass.
7. Only after those runs pass, activate the branch ruleset requiring
   `PR target policy`, `Build validation` and `Hardware validation`, integration
   ID 15368 (GitHub Actions), for main and staging. Do not require up-to-date
   branches: every firmware merge adds a version-bump commit, which would force
   another rig run on every open PR. Never bypass failed or skipped devices.

### Updating the installed harness

The rig runs the harness installed under `C:\rad-hil\harness`, never a pull
request's copy, so a harness change takes effect only once it is installed again:

1. Merge the change first. Its own Hardware validation still runs the previous
   harness, and its comment is written by the pull request's `hil_evidence.py`,
   which therefore has to keep reading the previous result format.
2. Wait until no run holds the rig: no `*.holder` in `C:\rad-hil\locks` and no
   `Runner.Worker` process. Copy `C:\rad-hil\harness` and `C:\rad-hil\cameras.json`
   aside so the previous harness can be put back.
3. The release queue worker runs from the same folder and imports `run.py`,
   `monitor.py` and `ossm_guard.py`. Before installing, run its installed tests
   (`test_release_queue.py`, `test_release_health.py`) against the new shared files.
4. Run `install.ps1` from a checkout of the merged commit. It copies that folder's
   `*.py` and `requirements.txt` and leaves every other installed file in place.
   OSSM, DTT and RADR do not carry the worker's `release_*.py`, so an install from
   one of them leaves the worker's code as it is; an install from this repository
   replaces it with this checkout's. A worker that is already running keeps the
   modules it loaded until its task is restarted.
5. Add any view the change needs to `C:\rad-hil\cameras.json`, for example `main`
   and `controller` for the OSSM.
6. The first run on the new harness has to come from a new pull request or a new
   push: the queue does not admit a rerun of a merged pull request's workflow.
   Read that run's comment and watch its video before relying on the harness, and
   mirror the shared files to the other firmware repositories.

## Verification

Run `python -m unittest discover -s software/scripts/hil -p 'test_*.py'` from the checkout.
Tests exercise corrupted/stale bundles, wrong repository/chip/flash, overflowing
regions, missing variants/fixtures, cross-process locks, malformed serial records,
boot loops, stalled tasks, heartbeat gaps and network loss. These synthetic tests
do not replace full real PR checks or physical failure-injection verification.
