"""Read the Lockbox's `Diag` log lines and summarise them (README.md).

A firmware built with -D LKBX_MEM_DIAG logs, every ten seconds, the internal
RAM picture (`Diag M`), every task's core, priority, least free stack and run
time (`Diag T`), the pictures drawn since the line before (`Diag F`) and, when
the heap records owners, internal bytes per task (`Diag H`). `lkbx_mem_session.py` keeps those lines, with the marks of its
steps, in `diag.jsonl`; this module turns that file into figures per step.

    python memdiag.py report out/diag.jsonl [--stack-sizes sizes.json]
    python memdiag.py compare before/diag.jsonl after/diag.jsonl
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

DIAG = re.compile(r'Diag ([MTHF]) (.*?)\s*$')
COLOUR = re.compile(r'\x1b\[[0-9;]*m')        # the log's colour codes wrap every line of a release build
CHECK = re.compile(r'^(.*)\*([0-9A-F]{2})$')
NAME = re.compile(r'^[A-Za-z0-9_ .:/-]{1,15}$')
WRAP = 1 << 32
FRAME_FIELDS = ('pictures', 'compose_us', 'flush_us', 'longest_us', 'intervals', 'moving_ms', 'busy')


def checked(payload):
    """(payload without its check, True | False | None): None for a line of a build that sent no check."""
    match = CHECK.match(payload)
    if not match:
        return payload, None
    body, value = match.groups()
    total = 0
    for char in body.encode('utf-8', 'replace'):
        total ^= char
    return body, total == int(value, 16)


def has_check(text):
    match = DIAG.search(COLOUR.sub('', text))
    return bool(match) and checked(match.group(2))[1] is not None


def parse_diag(text, require_check=False):
    """One log line -> ('M', {...}) | ('T', [task, ...]) | ('H', [owner, ...]) | ('F', [part, ...]) | None."""
    match = DIAG.search(COLOUR.sub('', text))
    if not match:
        return None
    kind, payload = match.groups()
    payload, good = checked(payload)
    if good is False or (good is None and require_check):
        return None                         # another task's log line landed in the middle of this one
    if kind == 'M':
        fields = dict(part.split('=', 1) for part in payload.split() if '=' in part)
        try:
            return kind, {key: int(value) for key, value in fields.items()}
        except ValueError:
            return None
    entries = []
    for entry in payload.split(';'):
        parts = entry.rsplit(',', {'T': 4, 'H': 2, 'F': len(FRAME_FIELDS)}[kind])
        try:
            if not NAME.match(parts[0]):
                continue
            if kind == 'T' and len(parts) == 5 and parts[1] in ('0', '1', '-', '?'):
                entries.append({'name': parts[0], 'core': parts[1], 'priority': int(parts[2]),
                                'left': int(parts[3]), 'run': int(parts[4])})
            elif kind == 'H' and len(parts) == 3:
                entries.append({'name': parts[0], 'bytes': int(parts[1]), 'blocks': int(parts[2])})
            elif kind == 'F' and len(parts) == 1 + len(FRAME_FIELDS):
                entries.append({'name': parts[0], **dict(zip(FRAME_FIELDS, map(int, parts[1:])))})
        except ValueError:
            continue
    return kind, entries


def task_key(task):
    """Tasks are told apart by name and core: the SDK names some per core."""
    return task['name'] if task['core'] in ('-', '?') else f"{task['name']}@{task['core']}"


def read_samples(records):
    """`diag.jsonl` records -> (samples, marks). A sample is one `Diag M` with its T, F and H lines."""
    samples, marks = [], []
    records = list(records)
    # A build that sends checks sends one on every line: a line without one was cut.
    strict = any(has_check(record.get('line', '')) for record in records)
    headless = False
    for record in records:
        if 'mark' in record:
            marks.append({'t': record['t'], 'name': record['mark']})
            continue
        parsed = parse_diag(record.get('line', ''), require_check=strict)
        if parsed is None:
            continue
        kind, value = parsed
        if kind == 'M':
            headless = False
            samples.append({'t': record['t'], 'm': value, 'tasks': {}, 'heap': {}, 'frames': {}})
        elif samples and kind == 'T':
            # A task listed twice: this is the next sample, whose `Diag M` was lost. What
            # follows belongs to a time nobody knows, up to the next `Diag M`.
            headless = headless or any(task_key(task) in samples[-1]['tasks'] for task in value)
            if headless:
                continue
            for task in value:
                samples[-1]['tasks'][task_key(task)] = task
        elif samples and kind == 'F' and not headless:
            for part in value:
                samples[-1]['frames'][part['name']] = part
        elif samples and kind == 'H' and not headless:
            for owner in value:
                entry = samples[-1]['heap'].setdefault(owner['name'], {'bytes': 0, 'blocks': 0})
                entry['bytes'] += owner['bytes']
                entry['blocks'] += owner['blocks']
    return samples, marks


def load(path):
    with Path(path).open(encoding='utf-8') as handle:
        return read_samples(json.loads(line) for line in handle if line.strip())


def boots(samples):
    """Splits the samples where the box restarted (its uptime went back)."""
    runs = []
    for sample in samples:
        if not runs or sample['m']['up'] < runs[-1][-1]['m']['up']:
            runs.append([])
        runs[-1].append(sample)
    return runs


def cpu(first, last):
    """Per-core load and per-task share of one core between two samples of one boot."""
    wall_us = (last['m']['up'] - first['m']['up']) * 1000
    if wall_us <= 0:
        return None
    shares = {}
    for key, task in last['tasks'].items():
        before = first['tasks'].get(key)
        if before is None:
            continue
        ran = (task['run'] - before['run']) % WRAP
        if key.startswith('IDLE'):
            # Never started again. A core with nothing to do idles a little longer than the
            # time between two samples when the second was taken later in its pass.
            ran = min(ran, wall_us)
        elif ran > wall_us:
            # More than the time that passed: a task that ended and was started again under
            # the same name (a menu page's), whose counter began at zero. Count the new one.
            ran = task['run'] if task['run'] <= wall_us else 0
        shares[key] = ran / wall_us
    if not any(shares.values()):
        return None  # the build keeps no run times
    load = {}
    for core in ('0', '1'):
        idle = shares.get(f'IDLE@{core}', shares.get(f'IDLE{core}@{core}'))
        if idle is not None:
            load[core] = max(0.0, 1.0 - idle)
    busy = {key: share for key, share in shares.items() if not key.startswith('IDLE')}
    return {'load': load, 'tasks': dict(sorted(busy.items(), key=lambda item: -item[1]))}


def drawing(samples):
    """What was drawn in `samples`, by part of the screen: how many pictures, how long one took to
    make and to send, how many a second while the page moved, and how often the display was busy."""
    totals = {}
    for sample in samples:
        for name, part in sample.get('frames', {}).items():
            total = totals.setdefault(name, dict.fromkeys(FRAME_FIELDS, 0))
            for field in FRAME_FIELDS:
                if field == 'longest_us':
                    total[field] = max(total[field], part[field])
                else:
                    total[field] += part[field]
    result = {}
    for name, total in sorted(totals.items()):
        entry = {'pictures': total['pictures'], 'busy': total['busy']}
        if total['pictures']:
            entry['draw_ms'] = round(total['compose_us'] / total['pictures'] / 1000, 1)
            entry['send_ms'] = round(total['flush_us'] / total['pictures'] / 1000, 1)
            entry['longest_ms'] = round(total['longest_us'] / 1000, 1)
        if total['moving_ms']:
            entry['fps'] = round(total['intervals'] * 1000 / total['moving_ms'], 1)
        result[name] = entry
    return result


def render_drawing(frames):
    lines = []
    for name, entry in frames.items():
        text = f"      {name}: {entry['pictures']} drawn"
        if 'draw_ms' in entry:
            text += f", {entry['draw_ms']} ms to draw + {entry['send_ms']} ms to send, longest {entry['longest_ms']} ms"
        if 'fps' in entry:
            text += f", {entry['fps']} a second while moving"
        if entry['busy']:
            text += f", {entry['busy']} not drawn (display busy)"
        lines.append(text)
    return lines


def phases(samples, marks):
    """The samples between one mark and the next, by mark name."""
    result = []
    for index, mark in enumerate(marks):
        end = marks[index + 1]['t'] if index + 1 < len(marks) else float('inf')
        inside = [sample for sample in samples if mark['t'] <= sample['t'] < end]
        result.append((mark['name'], inside))
    return result


def summarise(samples, marks=(), stack_sizes=None):
    stack_sizes = stack_sizes or {}
    summary = {'samples': len(samples), 'boots': len(boots(samples)), 'ram': {}, 'tasks': {}, 'phases': []}
    if not samples:
        return summary
    summary['ram'] = {
        'free_min': min(sample['m']['free'] for sample in samples),
        'largest_min': min(sample['m']['largest'] for sample in samples),
        'lowest_ever': min(sample['m']['lowest'] for sample in samples),
        'failed': max(sample['m']['failed'] for sample in samples),
        'tasks_max': max(sample['m']['tasks'] for sample in samples),
    }
    for sample in samples:
        for key, task in sample['tasks'].items():
            entry = summary['tasks'].setdefault(
                key, {'core': task['core'], 'priority': task['priority'], 'left_min': task['left'], 'seen': 0})
            entry['left_min'] = min(entry['left_min'], task['left'])
            entry['seen'] += 1
    for key, entry in summary['tasks'].items():
        size = stack_sizes.get(key.split('@')[0])
        if size:
            entry['stack'] = size
            entry['used_max'] = size - entry['left_min']
    for name, inside in phases(samples, list(marks)):
        phase = {'name': name, 'samples': len(inside)}
        if inside:
            phase['free_min'] = min(sample['m']['free'] for sample in inside)
            phase['largest_min'] = min(sample['m']['largest'] for sample in inside)
            run = max(boots(inside), key=len)
            usage = cpu(run[0], run[-1]) if len(run) > 1 else None
            if usage:
                phase['load'] = {core: round(value, 3) for core, value in usage['load'].items()}
                phase['busiest'] = {key: round(share, 3) for key, share in list(usage['tasks'].items())[:6]
                                    if share >= 0.005}
            if inside[-1]['heap']:
                phase['heap'] = dict(sorted(((key, value['bytes']) for key, value in inside[-1]['heap'].items()),
                                            key=lambda item: -item[1])[:12])
            frames = drawing(inside)
            if frames:
                phase['frames'] = frames
        summary['phases'].append(phase)
    frames = drawing(samples)
    if frames:
        summary['frames'] = frames
    return summary


def render(summary):
    lines = []
    ram = summary['ram']
    if ram:
        lines.append(f"internal RAM: least free {ram['free_min']}, smallest largest block {ram['largest_min']}, "
                     f"lowest ever {ram['lowest_ever']}, failed allocations {ram['failed']}, "
                     f"tasks at most {ram['tasks_max']} ({summary['samples']} samples, {summary['boots']} boot(s))")
    for phase in summary['phases']:
        if not phase['samples']:
            lines.append(f"  {phase['name']}: no samples")
            continue
        text = f"  {phase['name']}: free >= {phase['free_min']}, largest >= {phase['largest_min']}"
        if 'load' in phase:
            text += ', load ' + ' '.join(f"core{core} {value:.0%}" for core, value in sorted(phase['load'].items()))
            text += ' (' + ', '.join(f'{key} {share:.1%}' for key, share in phase['busiest'].items()) + ')'
        lines.append(text)
        lines += render_drawing(phase.get('frames', {}))
    lines.append('  task (core, priority): least stack left' + (' / stack, most used' if any(
        'stack' in entry for entry in summary['tasks'].values()) else ''))
    for key, entry in sorted(summary['tasks'].items(), key=lambda item: item[1]['left_min']):
        text = f"    {key} ({entry['core']}, {entry['priority']}): {entry['left_min']}"
        if 'stack' in entry:
            text += f" / {entry['stack']}, {entry['used_max']} used ({entry['used_max'] / entry['stack']:.0%})"
        lines.append(text)
    return '\n'.join(lines)


def compare(before, after):
    """Line per figure that both summaries have: before, after, change."""
    lines = []
    for key in ('free_min', 'largest_min', 'lowest_ever', 'failed', 'tasks_max'):
        if key in before['ram'] and key in after['ram']:
            lines.append(f"{key}: {before['ram'][key]} -> {after['ram'][key]} "
                         f"({after['ram'][key] - before['ram'][key]:+d})")
    later = {phase['name']: phase for phase in after['phases']}
    for phase in before['phases']:
        other = later.get(phase['name'])
        if not other or 'free_min' not in phase or 'free_min' not in other:
            continue
        text = (f"{phase['name']}: free {phase['free_min']} -> {other['free_min']}, "
                f"largest {phase['largest_min']} -> {other['largest_min']}")
        if 'load' in phase and 'load' in other:
            text += ', ' + ', '.join(
                f"core{core} {phase['load'][core]:.0%} -> {other['load'][core]:.0%}"
                for core in sorted(phase['load']) if core in other['load'])
        lines.append(text)
        for name, was in phase.get('frames', {}).items():
            now = other.get('frames', {}).get(name)
            if now and 'draw_ms' in was and 'draw_ms' in now:
                text = (f"  {name}: draw {was['draw_ms']} -> {now['draw_ms']} ms, "
                        f"send {was['send_ms']} -> {now['send_ms']} ms")
                if 'fps' in was and 'fps' in now:
                    text += f", {was['fps']} -> {now['fps']} a second"
                lines.append(text)
    return '\n'.join(lines)


# Internal RAM of the ESP32-S3 as data addresses (SOC_DRAM_LOW..SOC_DRAM_HIGH).
INTERNAL_RAM = (0x3FC88000, 0x3FD00000)
DATA_SYMBOLS = 'bBdD'


def read_statics(text):
    """The static objects in internal RAM from `nm -S -C firmware.elf`: [(bytes, name)]."""
    found = []
    for line in text.splitlines():
        parts = line.rstrip().split(' ', 3)
        if len(parts) < 4 or parts[2] not in DATA_SYMBOLS:
            continue
        try:
            address, size = int(parts[0], 16), int(parts[1], 16)
        except ValueError:
            continue
        if INTERNAL_RAM[0] <= address < INTERNAL_RAM[1] and size > 0:
            found.append((size, parts[3]))
    return found


def statics(found, top=15):
    """What stands in internal RAM for as long as the box is up, and what stands there more
    than once: an object defined in a header (a `static`, or one in an anonymous namespace)
    is built into every source file that includes it."""
    by_name = {}
    for size, name in found:
        by_name.setdefault(name, []).append(size)
    repeated = [{'name': name, 'copies': len(sizes), 'bytes': sum(sizes), 'wasted': sum(sizes) - max(sizes)}
                for name, sizes in by_name.items() if len(sizes) > 1]
    repeated.sort(key=lambda item: (-item['wasted'], item['name']))
    largest = sorted(found, key=lambda item: (-item[0], item[1]))[:top]
    return {
        'bytes': sum(size for size, _ in found),
        'objects': len(found),
        'largest': [{'name': name, 'bytes': size} for size, name in largest],
        'repeated': repeated,
        'wasted': sum(item['wasted'] for item in repeated),
    }


def render_statics(summary, top=15):
    lines = [f"static objects in internal RAM: {summary['bytes']} bytes in {summary['objects']} objects",
             'largest:']
    lines += [f"  {item['bytes']:>7}  {item['name']}" for item in summary['largest']]
    lines.append(f"built in more than once: {summary['wasted']} bytes beyond one copy each")
    lines += [f"  {item['wasted']:>7}  {item['copies']} x {item['name']}" for item in summary['repeated'][:top]]
    return '\n'.join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    report = commands.add_parser('report', help='figures of one session')
    report.add_argument('diag', type=Path)
    report.add_argument('--stack-sizes', type=Path, help='JSON object: task name -> stack bytes')
    report.add_argument('--json', action='store_true', help='print the summary as JSON')
    both = commands.add_parser('compare', help='two sessions with the same steps, side by side')
    both.add_argument('before', type=Path)
    both.add_argument('after', type=Path)
    held = commands.add_parser('statics', help='static objects in internal RAM, from `nm -S -C firmware.elf`')
    held.add_argument('symbols', type=Path, help="the nm output, or - for standard input")
    held.add_argument('--json', action='store_true', help='print the summary as JSON')
    held.add_argument('--fail-repeated', type=int, metavar='BYTES',
                      help='fail when objects built in more than once take more than this beyond one copy each')
    args = parser.parse_args(argv)
    if args.command == 'statics':
        if str(args.symbols) == '-':
            text = sys.stdin.read()
        else:
            text = args.symbols.read_text(encoding='utf-8', errors='replace')
        summary = statics(read_statics(text))
        print(json.dumps(summary, indent=1) if args.json else render_statics(summary))
        if args.fail_repeated is not None and summary['wasted'] > args.fail_repeated:
            print(f"FAIL: {summary['wasted']} bytes of internal RAM hold further copies of the same objects "
                  f"(limit {args.fail_repeated}). Define the object in one source file, not in a header.",
                  file=sys.stderr)
            return 1
        return 0
    if args.command == 'report':
        sizes = json.loads(args.stack_sizes.read_text(encoding='utf-8')) if args.stack_sizes else None
        summary = summarise(*load(args.diag), stack_sizes=sizes)
        print(json.dumps(summary, indent=1) if args.json else render(summary))
    else:
        print(compare(summarise(*load(args.before)), summarise(*load(args.after))))
    return 0


if __name__ == '__main__':
    sys.exit(main())
