import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import memdiag
from lkbx_mem_session import KEEP, redact, run_steps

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

    def test_a_restart_starts_a_new_run(self):
        samples, _ = memdiag.read_samples(
            [{'t': 1, 'line': m(50000, 1, 1)}, {'t': 2, 'line': m(9000, 1, 1)}])
        self.assertEqual(len(memdiag.boots(samples)), 2)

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


if __name__ == '__main__':
    unittest.main()
