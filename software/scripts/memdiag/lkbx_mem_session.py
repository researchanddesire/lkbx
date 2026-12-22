r"""Test Rig memory session for a Lockbox (README.md).

    C:\rad-hil\venv\Scripts\python.exe -u lkbx_mem_session.py --variant r8 ^
        --harness C:\rad-hil\harness --image firmware.bin --steps steps.json --output out1

A manual, preemptible bench session. It holds lockbox.lock (and the legacy
fixture lock) as rig runs do, checks the unit's factory MAC and flash size,
backs up its NVS, otadata and app0, writes the bench image to app0 and resets
the box into it. It then follows the steps, keeping the box's `Diag` lines and
its memory warnings, each with the time and the step's mark, in
`<output>/diag.jsonl`: nothing in that file names a device or a network. The
raw serial log stays in `<output>/serial.log` on the rig and is not for
sharing. At the end the backups are written back and the box is reset into
its own firmware.

A pull-request or release run that asks for the Lockbox ends the session: the
rig's watchdog stops a manual holder within about a second, so nothing is
written back then (a write cut off inside NVS would cost the unit its stored
network and identity). The run writes its own firmware. The backups stay in
`<output>`; `--restore-only --output <output>` writes them back later if the
unit should have them (a pull-request run has given it newer firmware).

Without --image nothing is written or reset: the session only listens to the
firmware that is on the box.

Steps (a JSON list, done in order; every step may carry "mark": a name for
the samples that follow):
    {"sleep": 60}                       wait, listening
    {"wait_line": "regex", "timeout": 90}   until a log line matches
    {"send": "text"}                    a serial command, for an image with a bench hook
    {"send": "text", "expect": "regex", "timeout": 10, "tries": 3}
                                        sent again, up to `tries` times, until a line matches
A step that does not get what it waits for ends the session ("optional": true
lets it carry on). Leave the box unlocked: end the steps on a wait for the
state that says so.

The file may instead be {"steps": [...], "settle": [...]}. The settle steps
run only when the session ends early (a step failed, the time limit passed;
a run that wants the Lockbox leaves no time for them), before the backups are
written back, and get at most 90 s: a wait for a short timer lock to end, so
the paddle is open when the box goes back to its own firmware.
"""
from __future__ import annotations

import argparse
import json
import queue
import re
import sys
import threading
import time
from contextlib import ExitStack
from pathlib import Path

LKBX = 'researchanddesire/lkbx'
SESSION_LIMIT_S = 25 * 60
SETTLE_LIMIT_S = 90
REGIONS = {'nvs': (0x9000, 0x5000), 'otadata': (0xe000, 0x2000), 'app0': (0x10000, 0x640000)}

KEEP = re.compile(r'Diag [MTHF] |Internal RAM:|Could not start|esp-aes|Error create|Wi-Fi setup closed|'
                  r'Network recovery|stack left|Guru Meditation|Backtrace:|abort\(\)|Rebooting|rst:0x|'
                  r'BENCH_STATE|Stack canary|stack overflow|[Uu]pdate check|firmware update|OTA|'
                  r'Firmware check failed|secure connection')
NOTES = {'"event":"boot"': 'boot', '"event":"wifi_connected"': 'wifi_connected',
         '"event":"mqtt_connected"': 'mqtt_connected'}
REDACT = [(re.compile(r'([0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}'), '<mac>'),
          (re.compile(r'\b\d{1,3}(\.\d{1,3}){3}\b'), '<ip>'),
          (re.compile(r'"(device_id|factory_id|ip|broker)":"[^"]*"'), r'"\1":"<redacted>"')]


def redact(text):
    for pattern, replacement in REDACT:
        text = pattern.sub(replacement, text)
    return text[:400]


class Console:
    """USB serial reader: the raw log to one file, the lines worth keeping to another."""

    def __init__(self, port, raw_path, diag_path, started, reopen=None, reopen_for_s=60):
        self.port = port
        self.reopen = reopen
        self.reopen_for_s = reopen_for_s
        self.started = started
        self.lines = queue.Queue()
        self.raw = raw_path.open('a', encoding='utf-8')
        self.diag = diag_path.open('a', encoding='utf-8')
        self.lock = threading.Lock()
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._read, daemon=True)
        self._thread.start()

    def now(self):
        return round(time.monotonic() - self.started, 2)

    def record(self, entry):
        with self.lock:
            self.diag.write(json.dumps({'t': self.now(), **entry}) + '\n')
            self.diag.flush()

    def _read(self):
        pending = b''
        while not self._stop.is_set():
            try:
                chunk = self.port.read(4096)
            except Exception:
                # A box that restarts takes its USB serial port away for a moment.
                if not self._reopen():
                    return
                pending = b''
                continue
            if not chunk:
                continue
            pending += chunk
            while b'\n' in pending:
                raw, pending = pending.split(b'\n', 1)
                line = raw.decode('utf-8', 'replace').rstrip('\r')
                self.raw.write(f'{self.now():.2f} {line}\n')
                if KEEP.search(line):
                    self.record({'line': redact(line)})
                for needle, note in NOTES.items():
                    if needle in line:
                        self.record({'note': note})
                self.lines.put(line)

    def _reopen(self):
        if self.reopen is None:
            return False
        self.record({'note': 'serial port lost'})
        deadline = time.monotonic() + self.reopen_for_s
        while not self._stop.is_set() and time.monotonic() < deadline:
            try:
                self.port.close()
            except Exception:
                pass
            try:
                self.port = self.reopen()
                self.record({'note': 'serial port back'})
                return True
            except Exception:
                time.sleep(1)
        return False

    def send(self, text):
        self.raw.write(f'{self.now():.2f} >> {text!r}\n')
        try:
            self.port.write(('\n' + text + '\n').encode('ascii'))
            self.port.flush()
        except Exception:
            # The port is away (a restart); the step's wait decides what that means.
            self.raw.write(f'{self.now():.2f} !! not sent\n')

    def drain(self):
        while not self.lines.empty():
            self.lines.get_nowait()

    def wait_for(self, pattern, timeout, stop):
        regex = re.compile(pattern)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline and not stop():
            try:
                line = self.lines.get(timeout=0.5)
            except queue.Empty:
                continue
            if regex.search(line):
                return True
        return False

    def close(self):
        self._stop.set()
        self._thread.join(timeout=2)
        self.raw.close()
        self.diag.close()


def run_steps(console, steps, stop, say):
    """Follows the steps; returns None, or why the session ended early."""
    for index, step in enumerate(steps):
        if stop():
            return 'stopped: the Lockbox is wanted or the session limit passed'
        if 'mark' in step:
            console.record({'mark': step['mark']})
            say(f"mark {step['mark']}")
        ok = True
        if 'send' in step:
            for _ in range(step.get('tries', 1)):
                console.drain()
                console.send(step['send'])
                if 'expect' not in step:
                    break
                ok = console.wait_for(step['expect'], step.get('timeout', 10), stop)
                if ok or stop():
                    break
        elif 'wait_line' in step:
            ok = console.wait_for(step['wait_line'], step.get('timeout', 60), stop)
        if 'sleep' in step:
            end = time.monotonic() + step['sleep']
            while (left := end - time.monotonic()) > 0 and not stop():
                time.sleep(min(left, 0.5))
        if not ok:
            what = step.get('send') or step.get('wait_line')
            console.record({'note': f'step {index} did not get what it waited for'})
            say(f'step {index} ({what!r}) did not get what it waited for')
            if not step.get('optional'):
                return f'step {index} did not get what it waited for'
    return None


def restore_choice(written, restored, wanted):
    """What the end of a session does with the backups: 'nothing', 'leave' or 'write'.

    A run that wants the Lockbox has the watchdog stop this process within about a second,
    so a write begun then would be cut off, possibly inside NVS: the backups are left.
    """
    if not written or restored:
        return 'nothing'
    return 'leave' if wanted else 'write'


def load_plan(text):
    """The steps file: a list of steps, or {"steps": [...], "settle": [...]}."""
    plan = json.loads(text)
    if isinstance(plan, dict):
        return list(plan.get('steps', [])), list(plan.get('settle', []))
    return list(plan), []


def run_plan(console, steps, settle, stop, say, clock=time.monotonic):
    """Follows the steps and, when they end early, the settle steps for SETTLE_LIMIT_S at most."""
    ended = run_steps(console, steps, stop, say)
    if ended is None:
        return 'all steps done'
    if settle:
        console.record({'mark': 'settle'})
        say(f'{ended}; settling before the box is given back')
        limit = clock() + SETTLE_LIMIT_S
        settled = run_steps(console, settle, lambda: clock() > limit, say)
        ended += '; settled' if settled is None else '; not settled'
    return ended


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--variant', choices=('r2', 'r8'), required=True)
    parser.add_argument('--image', type=Path, help='bench application image for app0; without it nothing is written')
    parser.add_argument('--steps', type=Path, help='JSON list of steps; without it the session listens for --listen s')
    parser.add_argument('--listen', type=float, default=180)
    parser.add_argument('--limit-minutes', type=float, default=SESSION_LIMIT_S / 60,
                        help='end the session after this long, for a soak that needs more than the default')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--restore-only', action='store_true',
                        help='write the backups an ended session left in --output back, and nothing else')
    parser.add_argument('--harness', type=Path, default=Path(__file__).resolve().parents[1] / 'hil')
    parser.add_argument('--fixture', type=Path, default=Path(r'C:\rad-hil\fixture.json'))
    parser.add_argument('--lock-directory', type=Path, default=Path(r'C:\rad-hil\locks'))
    parser.add_argument('--legacy-lock', type=Path, default=Path(r'C:\lkbx-hil\fixture.lock'))
    args = parser.parse_args(argv)
    steps, settle = load_plan(args.steps.read_text(encoding='utf-8')) if args.steps else (
        [{'mark': 'listen', 'sleep': args.listen}], [])

    sys.path.insert(0, str(args.harness))
    import serial
    from run import esptool, find_port, load_fixture, policy, rig_lock

    args.output.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    owner = 'manual Lockbox memory session'
    summary = {'variant': args.variant, 'started': time.strftime('%Y-%m-%dT%H:%M:%S%z'),
               'image': bool(args.image), 'restored': None, 'ended': None}

    def say(text):
        print(f'{time.strftime("%H:%M:%S")} {text}', flush=True)

    def wanted():
        return (args.lock_directory / 'lockbox.lock.preempt').exists()

    def stop():
        return wanted() or time.monotonic() - started > args.limit_minutes * 60

    device = load_fixture(args.fixture, LKBX)[args.variant]
    spec = policy(LKBX, args.variant)
    backup = {name: args.output / f'backup_{name}.bin' for name in REGIONS}

    def checked_port(log):
        port = find_port(device)
        output = esptool(port, spec, ['flash_id'], log)
        macs = re.findall(r'MAC:\s*([0-9a-fA-F:]{17})', output)
        sizes = re.findall(r'Detected flash size:\s*(\d+)MB', output)
        if not macs or macs[-1].replace(':', '').upper() != device['device_id']:
            raise RuntimeError('Lockbox factory MAC mismatch; refusing to write')
        if not sizes or int(sizes[-1]) * 1024 * 1024 != device['flash_bytes']:
            raise RuntimeError('Lockbox flash capacity mismatch; refusing to write')
        return port

    with ExitStack() as stack:
        stack.enter_context(rig_lock(args.lock_directory / 'lockbox.lock', owner=owner))
        if args.legacy_lock.parent.exists():
            stack.enter_context(rig_lock(args.legacy_lock, owner=owner))
        state = {'written': False, 'restored': False}

        def restore():
            choice = restore_choice(state['written'], state['restored'], wanted())
            if choice == 'leave':
                summary['restored'] = 'left: the Lockbox is wanted'
                say(f'the Lockbox is wanted: nothing written back; the backups stay in {args.output} '
                    '(--restore-only writes them back)')
            if choice != 'write':
                return
            state['restored'] = True
            try:
                with (args.output / 'restore.log').open('a', encoding='utf-8') as log:
                    port = checked_port(log)
                    esptool(port, spec, ['write_flash', '--flash_mode', 'keep', '--flash_freq', 'keep',
                                         '--flash_size', 'keep', '0x9000', str(backup['nvs']),
                                         '0xe000', str(backup['otadata']), '0x10000', str(backup['app0'])],
                            log, timeout=900, after='hard_reset')
                summary['restored'] = True
                say('NVS, otadata and app0 written back; reset into its own firmware')
                # The NVS backup holds the bench network's credentials.
                for path in backup.values():
                    path.unlink(missing_ok=True)
            except Exception as error:
                summary['restored'] = f'failed: {error}'
                say(f'restore failed: {error}; the backups stay in {args.output}')

        stack.callback(restore)

        if args.restore_only:
            for name, (_, size) in REGIONS.items():
                if not backup[name].is_file() or backup[name].stat().st_size != size:
                    raise RuntimeError(f'{args.output} holds no complete {name} backup')
            state['written'] = True
            restore()
            say(json.dumps(summary))
            return 0 if summary['restored'] is True else 1

        if args.image:
            if args.image.stat().st_size > REGIONS['app0'][1]:
                raise RuntimeError('the image does not fit app0')
            with (args.output / 'backup.log').open('a', encoding='utf-8') as log:
                port = checked_port(log)
                for name, (offset, size) in REGIONS.items():
                    esptool(port, spec, ['read_flash', hex(offset), hex(size), str(backup[name])], log, timeout=900)
                    if backup[name].stat().st_size != size:
                        raise RuntimeError(f'{name} backup is incomplete')
            say('NVS, otadata and app0 backed up')
            blank = args.output / 'otadata_blank.bin'
            blank.write_bytes(b'\xff' * REGIONS['otadata'][1])
            with (args.output / 'write.log').open('a', encoding='utf-8') as log:
                port = checked_port(log)
                state['written'] = True
                esptool(port, spec, ['write_flash', '--flash_mode', 'keep', '--flash_freq', 'keep',
                                     '--flash_size', 'keep', '0xe000', str(blank), '0x10000', str(args.image)],
                        log, timeout=300, after='hard_reset')
            say('bench image written to app0; booting')

        def open_port():
            # DTR and RTS stay low: raising them resets the box.
            port = serial.Serial(port=None, baudrate=115200, timeout=.1, write_timeout=1)
            port.dtr = False
            port.rts = False
            port.port = find_port(device)
            port.open()
            return port

        for attempt in range(20):
            try:
                port = open_port()
                break
            except Exception:
                time.sleep(1)
        else:
            raise RuntimeError('the Lockbox serial port did not come back')
        console = Console(port, args.output / 'serial.log', args.output / 'diag.jsonl', started, reopen=open_port)
        try:
            summary['ended'] = run_plan(console, steps, settle, stop, say)
        finally:
            console.close()
            console.port.close()
        say(summary['ended'])

    summary['seconds'] = round(time.monotonic() - started)
    (args.output / 'session.json').write_text(json.dumps(summary, indent=1), encoding='utf-8')
    say(json.dumps(summary))
    return 0 if summary['ended'] == 'all steps done' and summary['restored'] in (None, True) else 1


if __name__ == '__main__':
    sys.exit(main())
