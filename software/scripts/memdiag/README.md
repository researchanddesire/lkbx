# Memory and task diagnostics

What the Lockbox runs short of is internal RAM: task stacks, the blocks the
encryption hardware needs for every TLS record and what the Wi-Fi and
Bluetooth drivers ask for cannot come from PSRAM. This folder measures where
it goes on real hardware, with Wi-Fi, TLS and the broker up, which the
emulator runs (`../emulator/`) do not have.

| File | What it is |
| --- | --- |
| `pio_memdiag.py` | PlatformIO pre-script for a bench build with the diagnostics |
| `sdkconfig.memdiag.defaults` | the SDK settings that build adds (task run times and cores) |
| `lkbx_mem_session.py` | Test Rig session: writes the bench image, follows a list of steps, keeps the `Diag` lines, writes the unit's own firmware back |
| `memdiag.py` | turns a session's `diag.jsonl` into figures per step, compares two sessions, or lists a build's static objects in internal RAM |
| `test_memdiag.py` | `python -m unittest discover -s software/scripts/memdiag -p 'test_*.py'` |

## The bench build

```bash
cd software/firmware
PLATFORMIO_EXTRA_SCRIPTS="pre:../scripts/memdiag/pio_memdiag.py" pio run -e staging-r8 -j 2
```

The pre-script adds `-D LKBX_MEM_DIAG` and the settings in
`sdkconfig.memdiag.defaults`, with an sdkconfig of its own
(`.pio/sdkconfig.staging-r8-memdiag`). The flags differ from an ordinary
build's, so PlatformIO rebuilds everything, and again when you go back: use a
separate worktree. It refuses production profiles and CI. Nothing in the
repository builds it, and a bench image is never published or left on a unit.

With `LKBX_MEM_DIAG` the activity log task logs every ten seconds
(`src/services/memoryDiag.h`):

```
Diag M up=<ms> free=<n> largest=<n> lowest=<n> failed=<n> ext=<n> tasks=<n> run=<n>
Diag T <name>,<core>,<priority>,<least stack left>,<run time>;<name>,...
Diag F <part>,<pictures>,<draw us>,<send us>,<longest us>,<intervals>,<moving ms>,<busy>;...
```

`T` is for every task in the system, the SDK's own included (Wi-Fi, lwIP, the
Bluetooth controller and host, the MQTT client). `free`, `largest` and
`lowest` are internal RAM; a core of `-` is a task that may run on either;
the run time is in microseconds and wraps after 71 minutes. For internal bytes
per task (`Diag H`), add `CONFIG_HEAP_POISONING_LIGHT=y` and
`CONFIG_HEAP_TASK_TRACKING=y` to a copy of the overlay: the heap then records
who allocated each block, at a cost of about 12 bytes per block, so take the
RAM figures from a build without it.

`F` is what was drawn in the last ten seconds, by part of the screen
(`src/services/frameDiag.h`): the pictures sent, the time to make them and to
send them, the longest one, and `intervals` pictures over `moving ms`, which is
the frame rate while the page moved (a gap of more than a second is a page at
rest and is not counted). `busy` counts pictures that were not sent because
another task held the display. `press` is the time from a button press to the
end of the first page, menu or dial drawn after it. A `DisplayFrame`
(`src/services/display.h`) names its part and times itself; in every other
build that costs nothing.

## A session on the Test Rig

```
C:\rad-hil\venv\Scripts\python.exe -u lkbx_mem_session.py --variant r8 ^
    --harness C:\rad-hil\harness --image firmware.bin --steps steps.json --output out1
```

A manual, preemptible bench session, like the other bench tools: it holds
`lockbox.lock`, checks the unit's factory MAC and flash size, backs up NVS,
otadata and app0, writes the image to app0, follows the steps and writes the
backups back.
The image is a staging build, so the unit joins the bench network and the
staging dashboard with its own stored credentials and identity.

`<output>/diag.jsonl` holds the `Diag` lines, the box's memory warnings and
the marks of the steps; nothing in it names a device or a network. The raw
serial log (`serial.log`) stays on the rig: do not copy it into the
repository, a pull request or an issue.

A pull-request or release run that asks for the Lockbox ends the session:
the rig's watchdog stops a manual holder within about a second. Nothing is
written back then, because a write cut off inside NVS would cost the unit its
stored network and identity; the run writes its own firmware, and the backups
stay in `<output>`. After a pull-request run the unit has newer firmware than
the backup and needs nothing more. When it does need its backup (a release
run that used the other unit), write it back once the rig is free:

```
C:\rad-hil\venv\Scripts\python.exe -u lkbx_mem_session.py --variant r8 ^
    --harness C:\rad-hil\harness --restore-only --output out1
```

Either way delete the backups afterwards: the NVS backup holds the bench
network's credentials. A session that ends by itself deletes them.

A box that restarts during a session takes its USB serial port away for a
moment; the reader opens it again for up to a minute and notes both in
`diag.jsonl` (`serial port lost`, `serial port back`).

Steps are a JSON list (the script's docstring has the forms). Without a list
the session listens for three minutes: boot, sign-in and the idle home menu.
`send` steps are for an image that takes serial commands; no profile in this
repository does. Whatever the steps do, end them on a wait for the state that
says the box is unlocked with its paddle open (`"ready":true` in the
`RAD_HEALTH` heartbeat): the NVS written back holds no lock, and a unit left
with its paddle closed fails the next hardware validation. A session that
locks the box gives its file as `{"steps": [...], "settle": [...]}`: the
settle steps run only when the session ends early (a step failed or the time
limit passed), for 90 s at most, before the backups are written back (a wait
for a one-minute timer lock to end). A run that wants the Lockbox leaves no
time for them, so keep any lock in the steps to a minute: the box opens by
itself when its timer runs out. A session ends after 25 minutes;
`--limit-minutes` gives a soak more.

## Reading a session

```bash
python software/scripts/memdiag/memdiag.py report out1/diag.jsonl --stack-sizes sizes.json
python software/scripts/memdiag/memdiag.py compare before/diag.jsonl after/diag.jsonl
```

`report` prints, for each mark, the least free internal RAM and the smallest
largest block, the load of each core (one minus its idle task's share) and the
busiest tasks, then every task's least free stack. `--stack-sizes` takes a
JSON object of task name to stack bytes and adds the most each task used; the
sizes of the firmware's own tasks are in `src/tasks/TaskParams.h`
(`configMINIMAL_STACK_SIZE` is 828 bytes here) and an emulator run lists them
all.

What a figure means:

- **Least stack left** is over the whole session, steps included, and only for
  what the session did. A task that did not run its worst case shows more than
  it needs. Before shrinking a stack, measure the path that fills it, on both
  rig units (`AGENTS.md`).
- **Largest block** is what a new task's stack must fit in. It moves more than
  the free total and matters more.
- **Lowest ever** is the heap's low-water mark since boot; it only goes down.
- Figures of two sessions compare only when the steps, the unit and the
  network were the same.
- Every `Diag` line ends in `*` and two hex digits, the XOR of its characters
  after the kind. On the USB port a long line is at times cut by another
  task's log line; `memdiag.py` drops a line whose check does not match, so a
  sample can miss a few tasks but never names one that does not exist.

## What stands in internal RAM before anything runs

```bash
~/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-nm -S -C \
    software/firmware/.pio/build/staging-r8/firmware.elf \
  | python software/scripts/memdiag/memdiag.py statics -
```

`statics` reads the symbol table of any build (no bench image needed) and
prints the static objects in internal RAM, largest first, and the objects that
are built in more than once with what the further copies take. An object
defined in a header is built into every source file that includes it; that is
how one 980-byte record came to stand in internal RAM 17 times. `Firmware CI`
runs it on every profile with `--fail-repeated 4096`.
