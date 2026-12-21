"""Score an installed-game capture directory without filtering frame times."""

import argparse
import csv
import json
import math
from pathlib import Path
import sys


TIMERS = ('main_ms', 'swap_ms', 'update_ms', 'visibility_ms', 'area_ms', 'draw_ms')
COUNTERS = ('foreground', 'paused', 'dead', 'swaps', 'submitted', 'late',
            'ready', 'declines', 'failures')
FIELDS = ('frame', 'percent', 'game_time', 'interval_ms', *TIMERS, *COUNTERS)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def number(value, name):
    value = float(value)
    require(math.isfinite(value) and value >= 0, f'invalid {name}')
    return value


def integer(value, name):
    if isinstance(value, str):
        require(value.isascii() and value.isdecimal(), f'invalid {name}')
        value = int(value)
    require(type(value) is int and value >= 0, f'invalid {name}')
    return value


def read_events(path):
    with path.open(encoding='utf-8-sig') as stream:
        events = [json.loads(line) for line in stream]
    require(all(isinstance(e, dict) and isinstance(e.get('event'), str) for e in events),
            'invalid event')
    return events


def validate_events(events, goals):
    required = ('start', 'source', 'ready', 'end')
    selected = []
    for name in required:
        matches = [(i, e) for i, e in enumerate(events) if e['event'] == name]
        require(len(matches) == 1, f'expected one {name} event')
        selected.append(matches[0])
    require([i for i, _ in selected] == sorted(i for i, _ in selected), 'invalid event order')
    start, source, ready, end = [e for _, e in selected]
    matches = [g for g in goals if g['level'] == start.get('level')]
    require(len(matches) == 1, 'unknown level')
    goal = matches[0]
    require(start.get('mode') in ('r80', 'reference'), 'invalid mode')
    require(source.get('level') == goal['level'] and integer(source.get('version'), 'version') > 0
            and integer(source.get('bytes'), 'bytes') > 0, 'invalid source')
    require(number(ready.get('percent'), 'start percent') < 1 and ready.get('attempt') == 1
            and ready.get('id') == 0 and ready.get('dont_save') is True
            and ready.get('ldm') is False and ready.get('shake_off') is False
            and integer(ready.get('objects'), 'objects') > 0, 'invalid ready state')
    require(end.get('completed') is True and end.get('reason') == 'finish'
            and end.get('attempt') == 1 and end.get('practice') is False
            and all(type(end.get(k)) is int and end[k] == 0 for k in ('deaths', 'presses', 'resets')),
            'incomplete or altered run')
    require(not any(e['event'] in ('death', 'pause', 'focus_lost', 'reset', 'practice') for e in events),
            'invalid run event')
    return goal, end, start['mode']


def read_frames(path, goal, end):
    frames = []
    with path.open(encoding='utf-8-sig', newline='') as stream:
        reader = csv.DictReader(stream, strict=True)
        require(reader.fieldnames and len(set(reader.fieldnames)) == len(reader.fieldnames)
                and set(FIELDS) <= set(reader.fieldnames), 'invalid CSV header')
        for raw in reader:
            require(None not in raw and all(v is not None for v in raw.values()), 'malformed CSV row')
            row = {k: number(raw[k], k) for k in ('percent', 'game_time', 'interval_ms', *TIMERS)}
            row.update({k: integer(raw[k], k) for k in ('frame', *COUNTERS)})
            require(row['interval_ms'] > 0 and row['percent'] <= 100,
                    'frame outside target or invalid interval')
            require(row['foreground'] == 1 and row['paused'] == row['dead'] == 0
                    and row['swaps'] == 1, 'unfocused, paused, dead or missing swap')
            if frames:
                prev = frames[-1]
                require(row['frame'] == prev['frame'] + 1 and row['game_time'] >= prev['game_time']
                        and row['percent'] >= prev['percent'], 'frame gap or time reset')
            else:
                require(row['frame'] in (0, 1) and row['percent'] < 1,
                        'missing start of target')
            frames.append(row)
    require(frames and len(frames) == integer(end.get('frames'), 'end frames'), 'frame count mismatch')
    minimum = 99 if goal['from'] == 96 else 98
    require(frames[-1]['percent'] >= minimum, 'premature finish')
    return frames


def percentile(values, p):
    values = sorted(values)
    pos = (len(values) - 1) * p
    lo = int(pos)
    return values[lo] + (values[min(lo + 1, len(values) - 1)] - values[lo]) * (pos - lo)


def summarize(frames, budget):
    times = [r['interval_ms'] for r in frames]
    over = run = longest = 0
    for t in times:
        if t > budget:
            over += 1
            run += 1
            longest = max(longest, run)
        else:
            run = 0
    return {'frames': len(times), 'average_fps': 1000 * len(times) / sum(times),
            'p50_ms': percentile(times, .5), 'p95_ms': percentile(times, .95),
            'p99_ms': percentile(times, .99), 'worst_ms': max(times), 'over_budget': over,
            'longest_over_budget_run': longest}


def score(directory, goals=None):
    if goals is None:
        goals = json.loads(Path(__file__).with_name('level-goals.json').read_text(encoding='utf-8-sig'))
    goal, end, mode = validate_events(read_events(directory / 'events.jsonl'), goals)
    full_frames = read_frames(directory / 'frames.csv', goal, end)
    frames = [r for r in full_frames if goal['from'] <= r['percent'] <= goal['to']]
    require(frames, 'no target frames')
    budget = 1000 / goal['fps']
    overall = summarize(frames, budget)
    bins = {i: [] for i in range(goal['from'], goal['to'])}
    for row in frames:
        bins[min(int(row['percent']), goal['to'] - 1)].append(row)
    missing = [i for i, rows in bins.items() if not rows]
    passages = [{'from': i, 'to': i + 1, **summarize(rows, budget)} for i, rows in bins.items() if rows]
    gpu_frames = sum(r['submitted'] > 0 for r in frames)
    slow = [r for r in frames if r['interval_ms'] > budget]
    timers = {k: {'p50_ms': percentile([r[k] for r in frames], .5),
                  'slow_p95_ms': percentile([r[k] for r in slow], .95) if slow else None} for k in TIMERS}
    gpu = {'frames_with_submission': gpu_frames, 'coverage_percent': 100 * gpu_frames / len(frames),
           'warning': None if gpu_frames else 'No GPU submissions recorded',
           **{k: sum(r[k] for r in frames) for k in ('submitted', 'late', 'ready', 'declines', 'failures')}}
    if mode == 'reference':
        require(not any(gpu[k] for k in ('submitted', 'late', 'ready', 'declines', 'failures')),
                'R80 was active in the reference')
        gpu['warning'] = None
    passed = (not missing and overall['over_budget'] == 0 and (mode == 'reference' or gpu_frames > 0)
              and gpu['failures'] == 0)
    return {'valid': True, 'passed': passed, 'goal': goal, 'mode': mode, 'budget_ms': budget,
            'full_level_frames': len(full_frames), **overall, 'gpu': gpu, 'timers': timers,
            'missing_percent_bins': missing, 'percent_bins': passages,
            'worst_passage': max(passages, key=lambda p: p['worst_ms'])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    try:
        result = score(args.directory)
    except (OSError, ValueError, TypeError, KeyError, OverflowError, csv.Error) as error:
        print(json.dumps({'valid': False, 'passed': False, 'error': str(error)}))
        return 2
    print(json.dumps(result, allow_nan=False))
    return 0 if result['passed'] else 3


if __name__ == '__main__':
    sys.exit(main())
