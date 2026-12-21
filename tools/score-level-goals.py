"""Score one isolated level-goal report and its unfiltered frame trace."""

import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import sys

from audit_json import read_events


PHASES = ('update_ms', 'visibility_ms', 'scene_ms', 'commands_ms', 'move_ms',
          'rotation_ms', 'transform_ms', 'area_ms', 'follow_ms',
          'collisions_ms', 'particles_ms', 'swap_ms', 'loop_gap_ms', 'previous_harness_ms')
REQUIRED = ('frame', 'elapsed', 'game_time', 'percent', 'cpu_ms', 'frame_ms',
            'raw_frame_ms', 'segment', 'draws', 'foreground', 'context', 'paused',
            'dead1', 'dead2', 'included', 'reason', *PHASES)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def number(value, label):
    result = float(value)
    require(math.isfinite(result), f'{label}: non-finite value')
    return result


def unique(events, name):
    found = [e for e in events if e['event'] == name]
    require(len(found) == 1, f'expected exactly one {name} event')
    return found[0]


def validate_events(events, goals):
    goal_event = unique(events, 'frame_goal')
    matches = [g for g in goals if g['level'] == goal_event.get('level')]
    require(len(matches) == 1, 'unknown or duplicate goal level')
    goal = matches[0]
    for key in ('level', 'fps', 'from', 'to'):
        require(goal_event.get(key) == goal[key], f'frame_goal {key} mismatch')
    require(goal_event.get('cap_fps') == 240 and goal_event.get('metric') == 'swap_return',
            'invalid frame cap or timing source')
    source = unique(events, 'downloaded')
    require(source.get('level') == goal['level'] and source.get('bytes', 0) > 0 and
            source.get('name'), 'missing level source')
    quality = unique(events, 'test_quality')
    require(all(quality.get(key) is False for key in ('low_detail_requested', 'low_detail_effective',
            'disable_shake_requested', 'skip_camera_shake_effective')), 'altered visual quality')
    require(unique(events, 'mod_profile').get('name') == 'isolated', 'unexpected mod profile')
    started = unique(events, 'started')
    require(started.get('level') == goal['level'] and
            started.get('collisions') == 'native' and started.get('noclip') is False
            and isinstance(started.get('native'), bool), 'invalid start conditions')
    require(unique(events, 'save_isolation').get('verified') is True, 'save isolation failed')
    require(unique(events, 'goal_focus').get('verified') is True, 'foreground start not verified')
    identity = unique(events, 'level_identity')
    require(identity.get('source_id') == goal['level'] and identity.get('effective_id') == 0
            and identity.get('dont_save') is True and identity.get('preserve_source_id') is False,
            'level identity is not isolated')
    variant = unique(events, 'comparison_variant')
    native = started['native']
    require(variant.get('measurement_only') is True and
            variant.get('production_loaded') is (not native) and
            (native or variant.get('production_enabled') is True), 'invalid comparison variant')
    pacing = unique(events, 'frame_pacing')
    require(pacing.get('target_fps') == 240 and pacing.get('verified') is True and
            pacing.get('swap_interval') == 0 and
            abs(number(pacing.get('interval_seconds'), 'pacing interval') - 1 / 240) < 1e-6,
            'invalid frame pacing')
    samples = [e for e in events if e['event'] == 'pacing_sample']
    require(len(samples) >= 2 and samples[0].get('stage') == 'scene' and
            all(s.get('stage') == 'game' for s in samples[1:]), 'missing in-game pacing samples')
    for sample in samples:
        require(sample.get('verified') is True and sample.get('cap_fps') == 240 and
                sample.get('app_vsync') is False and sample.get('gd_vsync') is False and
                sample.get('swap_interval') == 0 and
                abs(number(sample.get('interval_seconds'), 'sampled interval') - 1 / 240) < 1e-6,
                'pacing changed in game')
    window = unique(events, 'target_window')
    targeted = goal['from'] > 0 or goal['to'] < 100
    require(window.get('enabled') is targeted and window.get('from') == goal['from'] and
            window.get('to') == goal['to'] and window.get('native_gameplay_before_window') is True,
            'invalid target window')
    coverage = unique(events, 'coverage')
    require(coverage.get('targeted') is targeted and coverage.get('target_from') == goal['from']
            and coverage.get('target_to') == goal['to'] and
            (coverage.get('target_completed') is True if targeted else coverage.get('completed') is True)
            and coverage.get('deaths') == 0 and coverage.get('renderer_inactive_frames') == 0,
            'incomplete or invalid coverage')
    start = unique(events, 'goal_start')
    finish = unique(events, 'goal_finish')
    end = unique(events, 'attempt_end')
    require(end.get('completed') is True and end.get('foreground') is True and
            end.get('minimized') is False, 'attempt incomplete or not in foreground')
    require(finish.get('isolated') is True and finish.get('level') == goal['level'] and
            finish.get('practice') is False and finish.get('presses') == 0 and
            finish.get('restarted') is False and finish['attempt'] == start['attempt'] and
            0 <= number(start['percent'], 'start percent') < 1,
            'invalid goal finish')
    require(events[-1] is unique(events, 'finished') and events[-1].get('success') is True,
            'benchmark did not finish successfully')
    require(events.index(goal_event) < events.index(started) < events.index(start) <
            events.index(finish) < events.index(coverage),
            'invalid event order')
    bad = {'death', 'visual_watch', 'visual_anomaly', 'dark_frame', 'visual_read_error',
           'visual_gl_error', 'visual_probe_missing', 'coverage_gap'}
    for event in events:
        name = event['event']
        require(name not in bad and not name.endswith('_diagnostic') and
                not name.startswith(('native_field_watch_', 'native_rotation_trace_',
                                     'native_root_geometry_', 'live_root_draw_')),
                f'diagnostic or invalid event: {name}')
    return goal, coverage


def read_frames(path, goal, coverage):
    frames = []
    count = 0
    previous = None
    with path.open(encoding='utf-8-sig', newline='') as stream:
        reader = csv.DictReader(stream)
        require(reader.fieldnames and len(set(reader.fieldnames)) == len(reader.fieldnames)
                and set(REQUIRED) <= set(reader.fieldnames), 'invalid frame CSV header')
        for row in reader:
            count += 1
            require(None not in row and all(v is not None for v in row.values()), 'malformed CSV row')
            frame = int(row['frame'])
            elapsed = number(row['elapsed'], 'elapsed')
            percent = number(row['percent'], 'percent')
            for key in ('game_time', 'cpu_ms', 'frame_ms', 'raw_frame_ms', *PHASES):
                row[key] = number(row[key], key)
                require(row[key] >= 0, f'negative {key}')
            require(row['raw_frame_ms'] > 0 and elapsed >= 0 and goal['from'] <= percent and
                    (percent < goal['to'] or percent == goal['to'] == 100),
                    'frame outside valid window')
            require(row['foreground'] == '1' and row['context'] == '1' and row['paused'] == '0'
                    and row['dead1'] == '0' and row['dead2'] == '0' and int(row['draws']) > 0,
                    'unfocused, paused, dead or unrendered frame')
            if previous is not None:
                require(frame == previous[0] + 1 and elapsed > previous[1] and row['game_time'] >= previous[2],
                        'frame sequence gap or game time reset')
            previous = (frame, elapsed, row['game_time'])
            require(row['included'] == '1' and not row['reason'],
                    f"excluded frame {frame}: {row['reason']}")
            row.update(frame=frame, elapsed=elapsed, percent=percent)
            frames.append(row)
    require(frames and count == coverage.get('observed_frames') and
            count - len(frames) == coverage.get('excluded_frames'), 'frame count mismatch or empty trace')
    return frames


def percentile(sorted_values, p):
    # Linear interpolation between adjacent order statistics.
    pos = (len(sorted_values) - 1) * p
    lo = int(pos)
    return sorted_values[lo] + (sorted_values[min(lo + 1, len(sorted_values) - 1)] - sorted_values[lo]) * (pos - lo)


def summarize(frames, budget):
    values = sorted(r['raw_frame_ms'] for r in frames)
    worst = max(frames, key=lambda r: r['raw_frame_ms'])
    over = streak = longest = 0
    previous_frame = None
    for row in frames:
        if previous_frame is not None and row['frame'] != previous_frame + 1:
            streak = 0
        if row['raw_frame_ms'] > budget:
            over += 1
            streak += 1
            longest = max(longest, streak)
        else:
            streak = 0
        previous_frame = row['frame']
    costs = sorted(((key, sum(r[key] for r in frames) / len(frames)) for key in PHASES),
                   key=lambda item: item[1], reverse=True)
    return {'frames': len(frames), 'over_budget': over, 'longest_over_budget_run': longest,
            'over_budget_percent': 100 * over / len(values),
            'excess_ms': sum(max(t - budget, 0) for t in values),
            'average_fps': 1000 * len(values) / sum(values), 'minimum_fps': 1000 / values[-1],
            'mean_ms': sum(values) / len(values), 'p50_ms': percentile(values, .5),
            'p95_ms': percentile(values, .95),
            'p99_ms': percentile(values, .99), 'p99_9_ms': percentile(values, .999),
            'worst': {'frame': worst['frame'], 'percent': worst['percent'], 'ms': worst['raw_frame_ms'],
                      'cpu_ms': worst['cpu_ms'], 'timers_ms': {key: worst[key] for key in PHASES}},
            # Timers may be nested. These are individual inclusive means, never summed.
            'dominant_inclusive_timers_ms': dict(costs[:3]),
            'pacing_p50_ms': {key: percentile(sorted(r[key] for r in frames), .5)
                              for key in ('cpu_ms', 'swap_ms', 'loop_gap_ms', 'previous_harness_ms')}}


def score(path):
    goals = json.loads(Path(__file__).with_name('level-goals.json').read_text(encoding='utf-8-sig'))
    events = read_events(path)
    goal, coverage = validate_events(events, goals)
    trace = Path(str(path) + '.frames.csv')
    receipt = json.loads(Path(str(path) + '.provenance.json').read_text(encoding='utf-8-sig'))
    mode = receipt['mode']
    native = unique(events, 'started')['native']
    require(receipt['goal'] == goal and receipt['exit_code'] == 0 and
            mode in ('r80', 'standard', 'native') and (mode == 'native') == native,
            'campaign identity mismatch')
    expected = {'local.chlorium.audit'} if native else {'local.chlorium.audit', 'local.chlorium'}
    require(set(receipt['packages']) == expected and all(len(bytes.fromhex(value)) == 32
            for value in receipt['packages'].values()), 'invalid package fingerprints')
    data = path.parent / 'references' / f"level-{goal['level']}.level"
    for file, field in ((path, 'events_sha256'), (trace, 'frames_sha256'), (data, 'level_sha256')):
        with file.open('rb') as stream:
            require(hashlib.file_digest(stream, 'sha256').hexdigest().upper() == receipt[field],
                    f'{field} mismatch')
    frames = read_frames(trace, goal, coverage)
    budget = 1000 / goal['fps']
    overall = summarize(frames, budget)
    bins = {i: [] for i in range(goal['from'], goal['to'])}
    for row in frames:
        bins[min(int(row['percent']), goal['to'] - 1)].append(row)
    missing = [i for i, rows in bins.items() if not rows]
    source = unique(events, 'downloaded')
    require(data.stat().st_size == source['bytes'], 'level content length mismatch')
    version = unique(events, 'compatibility')
    resident = [e for e in events if e['event'] == 'resident_groups_r80']
    require((mode == 'r80') == bool(resident), 'unexpected or missing R80 telemetry')
    overlay = unique(events, 'test_overlay')
    label = {'r80': 'AVEC CHLORIUM R80', 'standard': 'AVEC CHLORIUM', 'native': 'SANS CHLORIUM'}[mode]
    require(overlay.get('label') == label and overlay.get('fps') is True, 'wrong on-screen mod status')
    if resident:
        final = resident[-1]
        require(final.get('window_submitted', 0) > 0 and final.get('failures') == 0 and final.get('rejected') == 0,
                'R80 draws unconfirmed or rejected')
    return {'valid': True, 'goal': goal, 'budget_ms': budget, 'missing_percent_bins': missing,
            'source': {'name': source['name'], 'id': source['level'], 'version': version['level_version'],
                       'auto_flag': version['auto']},
            'mode': mode, 'level_sha256': receipt['level_sha256'], 'packages': receipt['packages'],
            'r80': resident[-1] if resident else None,
            'passed': not missing and overall['over_budget'] == 0, 'overall': overall,
            'percent_bins': [{'from': i, 'to': i + 1, **summarize(rows, budget)} if rows else
                             {'from': i, 'to': i + 1, 'frames': 0} for i, rows in bins.items()]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', type=Path)
    args = parser.parse_args()
    try:
        result = score(args.report)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, csv.Error) as error:
        print(json.dumps({'valid': False, 'error': str(error)}, ensure_ascii=False))
        return 2
    print(json.dumps(result, ensure_ascii=False, allow_nan=False))
    return 0 if result['passed'] else 3


if __name__ == '__main__':
    sys.exit(main())
