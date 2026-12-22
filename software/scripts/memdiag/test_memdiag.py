import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import memdiag
from lkbx_mem_session import KEEP, Console, load_plan, redact, restore_choice, run_plan, run_steps

PREFIX = '[ 12345][I][memoryDiag.cpp:90] serviceMemoryDiag(): [MemoryDiagnostics] '


def m(up, free, largest, lowest=2000, failed=0, tasks=3):
    return (f'{PREFIX}Diag M up={up} free={free} largest={largest} lowest={lowest} failed={failed} '
            f'ext=8000000 tasks={tasks} run=0')


def t(*tasks):
    return PREFIX + 'Diag T ' + ';'.join(','.join(str(part) for part in task) for task in tasks)


class Parsing(unittest.TestCase):
    def test_lines(self):
        self.assertEqual(memdiag.parse_diag(m(1000, 40000, 18000))[1]['largest'], 18000)
        kind, tasks = memdiag.parse_diag(t(('Tmr Svc', '-', 1, 1500, 10), ('IDLE', 0, 0, 700, 990000)))
        self.assertEqual(kind, 'T')
        self.assertEqual(tasks[0], {'name': 'Tmr Svc', 'core': '-', 'priority': 1, 'left': 1500, 'run': 10})
        self.assertEqual(memdiag.parse_diag(PREFIX + 'Diag H wifi,8584,31;boot,34372,120')[1][1]['bytes'], 34372)
        self.assertIsNone(memdiag.parse_diag('Internal RAM: largest free block 1 bytes'))
        self.assertIsNone(memdiag.parse_diag(PREFIX + 'Diag M up=abc'))

    def test_colour_codes_around_a_line_are_ignored(self):
        kind, value = memdiag.parse_diag('\x1b[0;32mI (4438) MemoryDiagnostics: Diag M up=4430 free=51039 '
                                         'largest=43008 lowest=50983 failed=0 ext=8351963 tasks=26 run=4432888\x1b[0m')
        self.assertEqual((kind, value['free'], value['run']), ('M', 51039, 4432888))
        kind, tasks = memdiag.parse_diag('\x1b[0;32mI (1) x: Diag T Tmr Svc,0,1,1304,14\x1b[0m')
        self.assertEqual(tasks, [{'name': 'Tmr Svc', 'core': '0', 'priority': 1, 'left': 1304, 'run': 14}])

    def test_a_line_with_a_check_is_kept_only_when_it_matches(self):
        body = 'drawMenu,1,1,644,123;wifi,0,23,3740,9'
        check = 0
        for char in body.encode():
            check ^= char
        good = f'I (1) MemoryDiagnostics: Diag T {body}*{check:02X}'
        self.assertEqual([task['name'] for task in memdiag.parse_diag(good)[1]], ['drawMenu', 'wifi'])
        self.assertIsNone(memdiag.parse_diag(good.replace('drawMenu', 'headedrawMenu')))
        self.assertTrue(memdiag.has_check(good))
        # Without a check a line is taken as it is, unless the file's other lines carry one.
        plain = f'Diag T {body}'
        self.assertIsNotNone(memdiag.parse_diag(plain))
        self.assertIsNone(memdiag.parse_diag(plain, require_check=True))
        memory = 'up=1 free=2 largest=3 lowest=4 failed=0 ext=5 tasks=2 run=0'
        check = 0
        for char in memory.encode():
            check ^= char
        samples, _ = memdiag.read_samples([{'t': 1, 'line': f'Diag M {memory}*{check:02X}'}, {'t': 1, 'line': good},
                                           {'t': 1, 'line': 'Diag T cut,1,1,5,5'}])
        self.assertEqual(len(samples), 1)
        self.assertEqual(sorted(samples[0]['tasks']), ['drawMenu@1', 'wifi@0'])

    def test_an_entry_that_is_no_task_is_left_out(self):
        _, tasks = memdiag.parse_diag('Diag T httpWorker,0,1,39yDiagnostics: Diag T tiT,-,18,2740,5;ok,7,1,5,5;fine,1,1,5,5')
        self.assertEqual([task['name'] for task in tasks], ['fine'])

    def test_the_pictures_drawn(self):
        kind, parts = memdiag.parse_diag('Diag F menu,12,9000,60000,7100,11,1320,1;press,3,0,240000,90000,0,0,0;cut,1,2')
        self.assertEqual(kind, 'F')
        self.assertEqual([part['name'] for part in parts], ['menu', 'press'])
        self.assertEqual(parts[0], {'name': 'menu', 'pictures': 12, 'compose_us': 9000, 'flush_us': 60000,
                                    'longest_us': 7100, 'intervals': 11, 'moving_ms': 1320, 'busy': 1})

    def test_a_cut_entry_is_left_out(self):
        self.assertEqual(len(memdiag.parse_diag(PREFIX + 'Diag T a,0,1,100,5;b,1,2')[1]), 1)


class Summary(unittest.TestCase):
    def records(self):
        return [
            {'t': 0, 'mark': 'idle'},
            {'t': 1, 'line': m(10000, 40000, 18000)},
            {'t': 1, 'line': t(('IDLE', 0, 0, 700, 9_000_000), ('IDLE', 1, 0, 700, 5_000_000),
                               ('unlockTimer', 1, 1, 2248, 4_000_000))},
            {'t': 11, 'line': m(20000, 39000, 17000, lowest=1900)},
            {'t': 11, 'line': t(('IDLE', 0, 0, 690, 18_000_000), ('IDLE', 1, 0, 700, 10_000_000),
                                ('unlockTimer', 1, 1, 2000, 9_000_000))},
            {'t': 12, 'mark': 'later'},
        ]

    def test_ram_stacks_and_load(self):
        summary = memdiag.summarise(*memdiag.read_samples(self.records()), stack_sizes={'unlockTimer': 4956})
        self.assertEqual(summary['ram']['free_min'], 39000)
        self.assertEqual(summary['ram']['largest_min'], 17000)
        self.assertEqual(summary['ram']['lowest_ever'], 1900)
        self.assertEqual(summary['tasks']['unlockTimer@1']['used_max'], 2956)
        self.assertEqual(summary['tasks']['IDLE@0']['left_min'], 690)
        idle = summary['phases'][0]
        self.assertEqual(idle['load'], {'0': 0.1, '1': 0.5})
        self.assertEqual(idle['busiest'], {'unlockTimer@1': 0.5})
        self.assertEqual(summary['phases'][1]['samples'], 0)
        self.assertIn('unlockTimer@1 (1, 1): 2000 / 4956, 2956 used (60%)', memdiag.render(summary))

    def test_run_time_wraps(self):
        first = {'m': {'up': 0}, 'tasks': {'IDLE@0': {'run': memdiag.WRAP - 1_000_000}}}
        last = {'m': {'up': 10000}, 'tasks': {'IDLE@0': {'run': 4_000_000}}}
        self.assertEqual(memdiag.cpu(first, last)['load'], {'0': 0.5})

    def test_a_task_started_again_under_its_name_counts_from_its_start(self):
        # A menu page's task ends and a new one starts with a counter at zero: the difference
        # is negative, and as a wrapped counter it read as 21,445 % of a core.
        first = {'m': {'up': 0}, 'tasks': {'IDLE@1': {'run': 1_000_000}, 'drawMenu@1': {'run': 465_867}}}
        last = {'m': {'up': 10000}, 'tasks': {'IDLE@1': {'run': 6_000_000}, 'drawMenu@1': {'run': 200_000}}}
        usage = memdiag.cpu(first, last)
        self.assertEqual(usage['tasks']['drawMenu@1'], 0.02)
        self.assertEqual(usage['load'], {'1': 0.5})

    def test_a_core_that_idles_all_the_time_is_not_a_busy_one(self):
        # The idle task is read some microseconds after the clock, so it can have run for
        # longer than the time that passed. It read as a core at 100 %.
        first = {'m': {'up': 0}, 'tasks': {'IDLE@0': {'run': 1_000_000}, 'wifi@0': {'run': 0}}}
        last = {'m': {'up': 10}, 'tasks': {'IDLE@0': {'run': 1_010_020}, 'wifi@0': {'run': 10}}}
        self.assertEqual(memdiag.cpu(first, last)['load'], {'0': 0.0})

    def test_a_sample_without_its_first_line_is_left_out(self):
        # Its tasks were counted to the sample before, so ten seconds of idling fitted in none.
        records = [{'t': 1, 'line': m(10000, 40000, 18000)},
                   {'t': 1, 'line': PREFIX + 'Diag T IDLE,0,0,690,1000000;wifi,0,23,3860,500'},
                   {'t': 2, 'line': PREFIX + 'Diag T IDLE,0,0,690,11000000;wifi,0,23,3860,900'},
                   {'t': 2, 'line': PREFIX + 'Diag F menu,10,20000,300000,40000,9,900,0'},
                   {'t': 3, 'line': m(30000, 40000, 18000)},
                   {'t': 3, 'line': PREFIX + 'Diag T IDLE,0,0,690,11000000;wifi,0,23,3860,1500'}]
        samples, _ = memdiag.read_samples(records)
        self.assertEqual([sample['tasks']['IDLE@0']['run'] for sample in samples], [1000000, 11000000])
        self.assertEqual(samples[0]['frames'], {})
        self.assertEqual(memdiag.cpu(*samples)['load'], {'0': 0.5})

    def test_a_restart_starts_a_new_run(self):
        samples, _ = memdiag.read_samples(
            [{'t': 1, 'line': m(50000, 1, 1)}, {'t': 2, 'line': m(9000, 1, 1)}])
        self.assertEqual(len(memdiag.boots(samples)), 2)

    def test_drawing_adds_up_over_a_step(self):
        records = [{'t': 0, 'mark': 'menu'},
                   {'t': 1, 'line': m(10000, 40000, 18000)},
                   {'t': 1, 'line': PREFIX + 'Diag F menu,10,20000,300000,40000,9,900,0'},
                   {'t': 11, 'line': m(20000, 40000, 18000)},
                   {'t': 11, 'line': PREFIX + 'Diag F menu,10,40000,100000,35000,9,900,2'}]
        summary = memdiag.summarise(*memdiag.read_samples(records))
        self.assertEqual(summary['phases'][0]['frames'], {'menu': {
            'pictures': 20, 'busy': 2, 'draw_ms': 3.0, 'send_ms': 20.0, 'longest_ms': 40.0, 'fps': 10.0}})
        self.assertEqual(summary['frames'], summary['phases'][0]['frames'])
        self.assertIn('menu: 20 drawn, 3.0 ms to draw + 20.0 ms to send, longest 40.0 ms, 10.0 a second while moving, '
                      '2 not drawn (display busy)', memdiag.render(summary))
        self.assertIn('  menu: draw 3.0 -> 3.0 ms, send 20.0 -> 20.0 ms, 10.0 -> 10.0 a second',
                      memdiag.compare(summary, summary))

    def test_a_build_without_picture_counts_has_none(self):
        summary = memdiag.summarise(*memdiag.read_samples(self.records()))
        self.assertNotIn('frames', summary)
        self.assertNotIn('frames', summary['phases'][0])

    def test_compare(self):
        before = memdiag.summarise(*memdiag.read_samples(self.records()))
        later = self.records()
        later[1]['line'] = m(10000, 52000, 30000)
        later[3]['line'] = m(20000, 51000, 29000)
        text = memdiag.compare(before, memdiag.summarise(*memdiag.read_samples(later)))
        self.assertIn('free_min: 39000 -> 51000 (+12000)', text)
        self.assertIn('idle: free 39000 -> 51000, largest 17000 -> 29000', text)


class Session(unittest.TestCase):
    def test_what_is_kept_names_no_device(self):
        line = 'RAD_HEALTH {"event":"boot","device_id":"A1B2C3D4E5F6","ip":"10.1.2.3"} AA:BB:CC:DD:EE:FF 192.168.1.20'
        self.assertFalse(KEEP.search(line))
        cleaned = redact(line)
        for secret in ('A1B2C3D4E5F6', '10.1.2.3', 'AA:BB:CC:DD:EE:FF', '192.168.1.20'):
            self.assertNotIn(secret, cleaned)
        self.assertTrue(KEEP.search(m(1, 2, 3)))

    def test_steps(self):
        class Console:
            def __init__(self):
                self.sent, self.records, self.answers = [], [], {'bench-state': True}

            def record(self, entry):
                self.records.append(entry)

            def drain(self):
                pass

            def send(self, text):
                self.sent.append(text)

            def wait_for(self, pattern, timeout, stop):
                return pattern == 'home'

        console = Console()
        steps = [{'mark': 'a', 'send': 'bench-state', 'expect': 'home'},
                 {'wait_line': 'never', 'timeout': 0, 'optional': True},
                 {'send': 'bench-press enter', 'expect': 'timer'},
                 {'send': 'not reached'}]
        ended = run_steps(console, steps, lambda: False, lambda text: None)
        self.assertEqual(ended, 'step 2 did not get what it waited for')
        self.assertEqual(console.sent, ['bench-state', 'bench-press enter'])
        self.assertEqual(console.records[0], {'mark': 'a'})
        self.assertEqual(run_steps(Console(), steps, lambda: True, lambda text: None)[:7], 'stopped')

    def test_a_short_sleep_is_not_rounded_up(self):
        import time
        started = time.monotonic()
        self.assertIsNone(run_steps(None, [{'sleep': 0.05}] * 4, lambda: False, lambda text: None))
        self.assertLess(time.monotonic() - started, 1)

    def test_a_send_is_repeated_until_it_is_answered(self):
        class Console:
            def __init__(self):
                self.sent = []

            def record(self, entry):
                pass

            def drain(self):
                pass

            def send(self, text):
                self.sent.append(text)

            def wait_for(self, pattern, timeout, stop):
                return len(self.sent) == 3

        console = Console()
        steps = [{'send': 'bench-state', 'expect': 'home', 'tries': 5}]
        self.assertIsNone(run_steps(console, steps, lambda: False, lambda text: None))
        self.assertEqual(len(console.sent), 3)


class Restart(unittest.TestCase):
    class Port:
        def __init__(self, chunks):
            self.chunks = list(chunks)
            self.closed = False
            self.written = []

        def read(self, size):
            import time
            if self.closed:
                raise OSError('closed')
            if not self.chunks:
                time.sleep(0.01)
                return b''
            chunk = self.chunks.pop(0)
            if isinstance(chunk, Exception):
                raise chunk
            return chunk

        def write(self, data):
            if self.closed:
                raise OSError('closed')
            self.written.append(data)

        def flush(self):
            pass

        def close(self):
            self.closed = True

    def test_the_reader_follows_a_box_that_restarts(self):
        import tempfile
        import time
        with tempfile.TemporaryDirectory() as folder:
            first = self.Port([b'before the restart\nhalf a li', OSError('device gone')])
            second = self.Port([b'BENCH_STATE state home.idle\n'])
            opened = []

            def reopen():
                opened.append(1)
                if len(opened) == 1:
                    raise OSError('not back yet')
                return second

            console = Console(first, Path(folder) / 'serial.log', Path(folder) / 'diag.jsonl', time.monotonic(),
                              reopen=reopen, reopen_for_s=5)
            try:
                self.assertTrue(console.wait_for('before the restart', 2, lambda: False))
                self.assertTrue(console.wait_for(r'BENCH_STATE state home\.idle', 5, lambda: False))
                console.send('bench-state')
                self.assertEqual(second.written, [b'\nbench-state\n'])
            finally:
                console.close()
            self.assertTrue(first.closed)
            notes = [json.loads(line).get('note') for line in
                     (Path(folder) / 'diag.jsonl').read_text(encoding='utf-8').splitlines()]
            self.assertEqual([note for note in notes if note], ['serial port lost', 'serial port back'])
            # The half line the restart cut is not joined to what follows it.
            self.assertNotIn('half a li', (Path(folder) / 'serial.log').read_text(encoding='utf-8'))

    def test_without_a_way_back_the_reader_ends_and_a_send_does_not_raise(self):
        import tempfile
        import time
        with tempfile.TemporaryDirectory() as folder:
            port = self.Port([OSError('device gone')])
            console = Console(port, Path(folder) / 'serial.log', Path(folder) / 'diag.jsonl', time.monotonic())
            try:
                self.assertFalse(console.wait_for('anything', 0.2, lambda: False))
                port.close()
                console.send('bench-state')
            finally:
                console.close()
            self.assertIn('not sent', (Path(folder) / 'serial.log').read_text(encoding='utf-8'))


class Settle(unittest.TestCase):
    class Console:
        def __init__(self, answers):
            self.sent, self.records, self.answers = [], [], answers

        def record(self, entry):
            self.records.append(entry)

        def drain(self):
            pass

        def send(self, text):
            self.sent.append(text)

        def wait_for(self, pattern, timeout, stop):
            return self.answers.get(pattern, False)

    def test_a_plan_is_a_list_or_steps_with_settle(self):
        self.assertEqual(load_plan('[{"sleep": 1}]'), ([{'sleep': 1}], []))
        self.assertEqual(load_plan('{"steps": [{"sleep": 1}], "settle": [{"send": "x"}]}'),
                         ([{'sleep': 1}], [{'send': 'x'}]))

    def test_settle_steps_run_only_when_the_session_ends_early(self):
        settle = [{'send': 'bench-state', 'expect': 'open'}]
        done = self.Console({'home': True})
        self.assertEqual(run_plan(done, [{'send': 'a', 'expect': 'home'}], settle, lambda: False, lambda t: None),
                         'all steps done')
        self.assertEqual(done.sent, ['a'])

        cut = self.Console({'open': True})
        ended = run_plan(cut, [{'send': 'a', 'expect': 'home'}], settle, lambda: False, lambda t: None)
        self.assertEqual(ended, 'step 0 did not get what it waited for; settled')
        self.assertEqual(cut.sent, ['a', 'bench-state'])
        self.assertIn({'mark': 'settle'}, cut.records)

    def test_settle_runs_although_the_lockbox_is_wanted_and_ends_at_its_limit(self):
        settle = [{'send': 'bench-state', 'expect': 'open', 'tries': 5}]
        wanted = self.Console({'open': True})
        ended = run_plan(wanted, [{'sleep': 0}], settle, lambda: True, lambda t: None)
        self.assertTrue(ended.startswith('stopped'))
        self.assertTrue(ended.endswith('; settled'))
        self.assertEqual(wanted.sent, ['bench-state'])

        ticks = iter(range(0, 100000, 60))                    # every look at the clock is a minute later
        late = self.Console({})
        ended = run_plan(late, [{'sleep': 0}], settle, lambda: True, lambda t: None, clock=lambda: next(ticks))
        self.assertTrue(ended.endswith('; not settled'))
        self.assertLessEqual(len(late.sent), 2)


NM = """\
3fcaa8f0 000003d4 b (anonymous namespace)::pendingFirmwareDecision
3fca535c 000003d4 b (anonymous namespace)::pendingFirmwareDecision
3fca930c 000003d4 b (anonymous namespace)::pendingFirmwareDecision
3fca6aa0 00002004 b mqttFrame
3fc9a000 00000058 d esp_flash_default_host
3fc9a100 00000028 d esp_flash_default_host
3c0f0000 00001000 d inFlash
42001234 00000040 t someFunction()
3fcb0000 00000100 B wm
         U undefinedSymbol
3fcb0200 b noSize
"""


class GivingTheBoxBack(unittest.TestCase):
    def test_a_finished_session_writes_its_backups_back(self):
        self.assertEqual(restore_choice(written=True, restored=False, wanted=False), 'write')

    def test_a_wanted_lockbox_keeps_its_backups_for_later(self):
        # The watchdog stops the session within about a second of the request; a write
        # begun then would be cut off, possibly inside NVS.
        self.assertEqual(restore_choice(written=True, restored=False, wanted=True), 'leave')

    def test_nothing_is_written_back_twice_or_over_a_box_that_was_not_written(self):
        self.assertEqual(restore_choice(written=True, restored=True, wanted=False), 'nothing')
        self.assertEqual(restore_choice(written=False, restored=False, wanted=False), 'nothing')
        self.assertEqual(restore_choice(written=False, restored=False, wanted=True), 'nothing')


class Statics(unittest.TestCase):
    def test_only_data_in_internal_ram_counts(self):
        found = memdiag.read_statics(NM)
        self.assertEqual(len(found), 7)
        self.assertNotIn('inFlash', [name for _, name in found])
        self.assertNotIn('someFunction()', [name for _, name in found])
        self.assertEqual(memdiag.statics(found)['bytes'], 3 * 980 + 8196 + 88 + 40 + 256)

    def test_an_object_built_into_several_files_is_named_with_what_it_wastes(self):
        summary = memdiag.statics(memdiag.read_statics(NM))
        self.assertEqual(summary['repeated'][0],
                         {'name': '(anonymous namespace)::pendingFirmwareDecision', 'copies': 3,
                          'bytes': 2940, 'wasted': 1960})
        # Two different objects of one name: the larger one is the copy that counts.
        self.assertEqual(summary['repeated'][1]['wasted'], 40)
        self.assertEqual(summary['wasted'], 2000)
        self.assertEqual(summary['largest'][0], {'name': 'mqttFrame', 'bytes': 8196})
        text = memdiag.render_statics(summary)
        self.assertIn('3 x (anonymous namespace)::pendingFirmwareDecision', text)
        self.assertIn('2000 bytes beyond one copy each', text)

    def test_the_limit_fails_the_command(self):
        import contextlib
        import io
        import tempfile
        with tempfile.TemporaryDirectory() as folder:
            symbols = Path(folder) / 'symbols.txt'
            symbols.write_text(NM, encoding='utf-8')
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as errors:
                self.assertEqual(memdiag.main(['statics', str(symbols), '--fail-repeated', '2000']), 0)
                self.assertEqual(memdiag.main(['statics', str(symbols), '--fail-repeated', '1999']), 1)
            self.assertIn('one source file', errors.getvalue())


if __name__ == '__main__':
    unittest.main()
