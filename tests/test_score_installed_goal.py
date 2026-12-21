"""Synthetic captures for score-installed-goal.py. Run with python -B."""

import csv
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / 'tools' / 'score-installed-goal.py'
spec = importlib.util.spec_from_file_location('installed_goal', SCRIPT)
score_module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(score_module)


class ScoreInstalledGoalTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name)
        self.events = [
            {'event': 'start', 'level': 127429461, 'mode': 'r80'},
            {'event': 'source', 'level': 127429461, 'version': 1, 'bytes': 1118784},
            {'event': 'ready', 'percent': 0, 'attempt': 1, 'id': 0, 'dont_save': True,
             'ldm': False, 'shake_off': False, 'objects': 85412},
            {'event': 'end', 'completed': True, 'reason': 'finish', 'frames': 101,
             'attempt': 1, 'deaths': 0, 'presses': 0, 'resets': 0, 'practice': False},
        ]
        self.rows = []
        for i in range(101):
            row = dict.fromkeys(score_module.FIELDS, 0)
            row.update(frame=i, percent=i, game_time=i / 240, interval_ms=4,
                       foreground=1, swaps=1, submitted=1)
            self.rows.append(row)

    def write(self):
        (self.path / 'events.jsonl').write_text(''.join(json.dumps(e) + '\n' for e in self.events),
                                                encoding='utf-8')
        with (self.path / 'frames.csv').open('w', encoding='utf-8', newline='') as stream:
            writer = csv.DictWriter(stream, fieldnames=score_module.FIELDS)
            writer.writeheader()
            writer.writerows(self.rows)

    def run_cli(self):
        self.write()
        result = subprocess.run([sys.executable, '-B', str(SCRIPT), str(self.path)],
                                capture_output=True, text=True, check=False)
        return result.returncode, json.loads(result.stdout)

    def test_pass_and_strict_budget(self):
        code, result = self.run_cli()
        self.assertEqual(code, 0)
        self.assertEqual(result['over_budget'], 0)
        self.rows[4]['interval_ms'] = self.rows[5]['interval_ms'] = 4.2
        code, result = self.run_cli()
        self.assertEqual(code, 3)
        self.assertTrue(result['valid'])
        self.assertEqual(result['longest_over_budget_run'], 2)

    def test_invalid_capture(self):
        for key, value in [('frame', 8), ('foreground', 0), ('paused', 1), ('dead', 1),
                           ('swaps', 2), ('interval_ms', 'nan'), ('draw_ms', 'inf')]:
            with self.subTest(key=key):
                original = self.rows[3][key]
                self.rows[3][key] = value
                self.assertEqual(self.run_cli()[0], 2)
                self.rows[3][key] = original
        self.events[-1]['completed'] = False
        self.assertEqual(self.run_cli()[0], 2)

    def test_missing_gpu_and_reference(self):
        for row in self.rows:
            row['submitted'] = 0
        code, result = self.run_cli()
        self.assertEqual(code, 3)
        self.assertTrue(result['gpu']['warning'])
        self.events[0]['mode'] = 'reference'
        self.assertEqual(self.run_cli()[0], 0)
        self.rows[5]['late'] = 1
        self.assertEqual(self.run_cli()[0], 2)

    def test_orbit_window_and_skipped_percent(self):
        self.events[0]['level'] = self.events[1]['level'] = 133260800
        self.rows[5]['interval_ms'] = 100
        self.assertEqual(self.run_cli()[0], 0)
        self.rows[98]['percent'] = 97
        code, result = self.run_cli()
        self.assertEqual(code, 3)
        self.assertIn(98, result['missing_percent_bins'])
        self.assertEqual(result['over_budget'], 0)
        self.rows[-1]['percent'] = self.rows[-2]['percent'] = 98
        self.assertEqual(self.run_cli()[0], 2)

    def test_event_order_and_count(self):
        self.events[1], self.events[2] = self.events[2], self.events[1]
        self.assertEqual(self.run_cli()[0], 2)
        self.events[1], self.events[2] = self.events[2], self.events[1]
        self.events[-1]['frames'] -= 1
        self.assertEqual(self.run_cli()[0], 2)


if __name__ == '__main__':
    unittest.main()
