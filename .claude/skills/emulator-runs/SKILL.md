---
name: emulator-runs
description: Build any Lockbox (LKBX) commit, play a scenario against it under Espressif QEMU, and read, compare or add emulator run files (the `Emulator runs` workflow and software/scripts/emulator). Use when asked to check a firmware change's internal RAM, stacks, boot flow or a local timer lock without hardware, to record a run for a branch or commit, to reproduce or compare a pull request's emulator run, or to add a scenario.
---

# Emulator runs

The Lockbox staging firmware runs unchanged under Espressif's QEMU (`-M esp32s3`) with a modelled
motor, paddle, TMR and hall sensors, current sensor, dial and buttons around it. A scenario file
drives it and leaves a run file (`*.radrun.json`, schema `rad-run/1`, product `lkbx`) with the
paddle, sensors, inputs, internal RAM and PSRAM, task stacks, failed allocations, the firmware's log
and a verdict. `software/scripts/emulator/README.md` is the full reference; this is the working
order.

## Rules

- Never edit `software/firmware/` to make an emulator run work. The stand-ins live in
  `software/scripts/emulator/` (`stubs-lkbx.json`, `gdbside/`); if the firmware needs a change, say
  so instead.
- Never commit or upload an ELF, a flash image, `serial.log`, `usb.jsonl` or any other raw run file. They stay
  under `~/.cache/lkbx-emulator` (`LKBX_EMU_HOME`). Run files are safe to share only after
  `lkbx_emu.py check` passes.
- Never print, copy or quote a credential. `check` counts occurrences without showing a value.
- The emulated box has no network. Never give QEMU a network device, and never point a run at the
  dashboard or the broker.
- Emulator numbers compare two builds. They are not hardware numbers (no Wi-Fi association, TLS,
  MQTT or display traffic): say "emulator" next to every figure and confirm on the Test Rig before
  quoting one as fact. Do not lower a floor in a scenario's `expect` so that a failing run passes.
- One QEMU run at a time on a shared machine; build with `-j 2` (one file of the state machine
  takes about 5 GB to compile).
- Changes here are tooling: branch from `origin/staging`, pull request into `staging`. They start no
  Test Rig run, because this folder is outside the firmware directory.

## 1. Install (once per machine)

```bash
python -m pip install --require-hashes --only-binary :all: -r .github/requirements/platformio.txt   # if `pio` is missing
bash software/scripts/emulator/setup.sh            # QEMU + Xtensa GDB, sha256-checked
python3 software/scripts/emulator/lkbx_emu.py doctor
```

## 2. Build a commit

```bash
python3 software/scripts/emulator/lkbx_emu.py build --ref <branch|tag|sha>
```

About 10 minutes the first time (PlatformIO build of `staging-r8` in a worktree, 16 MB image, then
two priming boots: calibration and onboarding). Built commits are reused. Fetch first if the ref is
not local.

## 3. Run a scenario and check it

```bash
python3 software/scripts/emulator/lkbx_emu.py run --ref <ref> --scenario timer-lock --out /tmp/runs/mine
python3 software/scripts/emulator/lkbx_emu.py check /tmp/runs/mine
```

- Scenarios: `boot-home`, `timer-lock`, `lock-cycles`, `page-visits`, `held-lock-restart`, `failed-unlock-restart`, `opened-at-once`, `next-locked-restart`, `first-boot`; or a path to a `*.scenario.json`.
- Add `--tasks` only when RAM by owning task is the question; it takes longer.
- Exit code 0 is pass, 1 fail (panic, abort, assert, watchdog or brownout line, a restart the
  scenario does not expect, a failed internal allocation or task creation, a milestone or `expect`
  not met), 2 incomplete (the scenario did not reach its end: run it again before concluding
  anything).
- When a run stops early, read `gdb.log` in the raw folder the command printed.
- When a run crawls (stalls of about a minute, a 90-second scenario that runs into its wall time
  limit), suspect what the debugger reads before the firmware: `build` repairs a block with a negative
  length in the ELF's debug info (`debuginfo.py`, "Debug info" in the README) and logs it when it does.

## 4. Compare two builds

```bash
python3 software/scripts/emulator/lkbx_emu.py run --ref origin/staging --scenario timer-lock --out /tmp/runs/base
python3 software/scripts/emulator/lkbx_emu.py compare /tmp/runs/base/timer-lock.radrun.json \
    /tmp/runs/mine/timer-lock.radrun.json --name-a staging --name-b mine
python3 software/scripts/emulator/lkbx_emu.py summary /tmp/runs/mine --base /tmp/runs/base
```

Run each side twice before calling a difference of a few kilobytes real.

## 5. Read a pull request's run

The `Emulator runs` workflow uploads `emulator-runs-<sha>` (`index.json` and one
`<scenario>.radrun.json.gz` per scenario) and writes the summary table on the workflow run's page.

```bash
gh run download <run id> -n emulator-runs-<sha> -D /tmp/runs/pr
python3 software/scripts/emulator/lkbx_emu.py summary /tmp/runs/pr
python3 software/scripts/emulator/lkbx_emu.py check /tmp/runs/pr
```

A failed `Run <scenario>` job prints the end of the driver's log; the summary's notes say why a run
is `fail` or `incomplete`. The workflow is not a required check.

## 6. Add a scenario

1. Copy a file in `software/scripts/emulator/scenarios/`, give it a new `id` (the file is
   `<id>.scenario.json`) and edit the steps. The format is in the README ("Write a scenario").
2. `python -m unittest discover -s software/scripts -p 'test_*.py'` validates every built-in
   scenario file.
3. Run it locally and look at the events in the output: every `label` appears with its firmware time.
4. To run it on every pull request, add its id to the default `scenarios` in
   `.github/workflows/emulator-runs.yml` (two places).

A scenario that needs something the emulator does not model (a Wi-Fi network, the dashboard, MQTT,
BLE commands from a phone, the pictures on the screen) is not possible yet; the README lists what
stands in for what.
