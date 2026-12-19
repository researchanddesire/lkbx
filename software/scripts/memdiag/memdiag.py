"""Read the Lockbox's `Diag` log lines and summarise them (README.md).

A firmware built with -D LKBX_MEM_DIAG logs, every ten seconds, the internal
RAM picture (`Diag M`), every task's core, priority, least free stack and run
time (`Diag T`) and, when the heap records owners, internal bytes per task
(`Diag H`). `lkbx_mem_session.py` keeps those lines, with the marks of its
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

DIAG = re.compile(r'Diag ([MTH]) (.*?)\s*$')
COLOUR = re.compile(r'\x1b\[[0-9;]*m')        # the log's colour codes wrap every line of a release build
CHECK = re.compile(r'^(.*)\*([0-9A-F]{2})$')
NAME = re.compile(r'^[A-Za-z0-9_ .:/-]{1,15}$')
WRAP = 1 << 32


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
    """One log line -> ('M', {...}) | ('T', [task, ...]) | ('H', [owner, ...]) | None."""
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
        parts = entry.rsplit(',', 4 if kind == 'T' else 2)
        try:
            if not NAME.match(parts[0]):
                continue
            if kind == 'T' and len(parts) == 5 and parts[1] in ('0', '1', '-', '?'):
                entries.append({'name': parts[0], 'core': parts[1], 'priority': int(parts[2]),
                                'left': int(parts[3]), 'run': int(parts[4])})
            elif kind == 'H' and len(parts) == 3:
                entries.append({'name': parts[0], 'bytes': int(parts[1]), 'blocks': int(parts[2])})
        except ValueError:
            continue
    return kind, entries


def task_key(task):
    """Tasks are told apart by name and core: the SDK names some per core."""
    return task['name'] if task['core'] in ('-', '?') else f"{task['name']}@{task['core']}"


def read_samples(records):
    """`diag.jsonl` records -> (samples, marks). A sample is one `Diag M` with its T and H lines."""
    samples, marks = [], []
    records = list(records)
    # A build that sends checks sends one on every line: a line without one was cut.
    strict = any(has_check(record.get('line', '')) for record in records)
    for record in records:
        if 'mark' in record:
            marks.append({'t': record['t'], 'name': record['mark']})
            continue
        parsed = parse_diag(record.get('line', ''), require_check=strict)
        if parsed is None:
            continue
        kind, value = parsed
        if kind == 'M':
            samples.append({'t': record['t'], 'm': value, 'tasks': {}, 'heap': {}})
        elif samples and kind == 'T':
            for task in value:
                samples[-1]['tasks'][task_key(task)] = task
        elif samples and kind == 'H':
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
        shares[key] = ((task['run'] - before['run']) % WRAP) / wall_us
    if not any(shares.values()):
        return None  # the build keeps no run times
    load = {}
    for core in ('0', '1'):
        idle = shares.get(f'IDLE@{core}', shares.get(f'IDLE{core}@{core}'))
        if idle is not None:
            load[core] = max(0.0, 1.0 - idle)
    busy = {key: share for key, share in shares.items() if not key.startswith('IDLE')}
    return {'load': load, 'tasks': dict(sorted(busy.items(), key=lambda item: -item[1]))}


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
        summary['phases'].append(phase)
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
    args = parser.parse_args(argv)
    if args.command == 'report':
        sizes = json.loads(args.stack_sizes.read_text(encoding='utf-8')) if args.stack_sizes else None
        summary = summarise(*load(args.diag), stack_sizes=sizes)
        print(json.dumps(summary, indent=1) if args.json else render(summary))
    else:
        print(compare(summarise(*load(args.before)), summarise(*load(args.after))))
    return 0


if __name__ == '__main__':
    sys.exit(main())
