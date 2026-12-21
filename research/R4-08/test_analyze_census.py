"""Synthetic tests for the offline schema-2 census reader."""

import csv
import json
import tempfile
import unittest
from pathlib import Path

import analyze_census as census


class CensusTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.orbit = Path(self.temp.name) / "orbit.jsonl"
        self.csv = Path(str(self.orbit) + ".frames.csv")
        self.work = Path(str(self.orbit) + ".area-work.jsonl")
        self.events = [
            dict(event="save_isolation", verified=True),
            dict(event="target_window", enabled=False, **{"from": 0, "to": 100},
                 native_gameplay_before_window=True),
            dict(event="started", level=census.LEVEL, collisions="native", noclip=False, native=True),
            dict(event="level_identity", source_id=census.LEVEL, effective_id=census.LEVEL,
                 preserve_source_id=True, dont_save=True),
            dict(event="mod_profile", name="isolated", expected_mods_verified=True),
            dict(event="mod_inventory", mods=[dict(id="local.chlorium.audit", loaded=True)]),
            dict(event="comparison_variant", production_loaded=False, production_enabled=False,
                 measurement_only=True),
            dict(event="test_quality", low_detail_requested=False, low_detail_effective=False,
                 disable_shake_requested=True, skip_camera_shake_effective=True),
            dict(event="canonical_core_v10", percent=95, native=True, active=True, inactive_frames=0),
            dict(event="coverage", completed=True, targeted=False, target_completed=False, deaths=0,
                 observed_frames=4, excluded_frames=4, renderer_inactive_frames=0),
            dict(event="finished", success=True, reason="Auto level reached its normal completion"),
        ]
        numeric = ("elapsed game_time percent cpu_ms frame_ms raw_frame_ms update_ms visibility_ms "
                   "scene_ms commands_ms move_ms rotation_ms transform_ms area_ms follow_ms "
                   "collisions_ms particles_ms").split()
        self.csv_rows = []
        for frame, percent, area in ((9, 95.5, 0), (10, 96, 0), (11, 97, 5), (12, 99.3, 5)):
            row = dict.fromkeys(numeric, 0)
            row.update(frame=frame, percent=percent, area_ms=area, segment=0, draws=1,
                       foreground=1, context=1, paused=0, dead1=0, dead2=0, included=0,
                       reason="area_work_diagnostic")
            self.csv_rows.append(row)
        self.samples = []
        for phase, frame, director, percent in ((0, 11, 100, 96.2), (1, 11, 101, 97), (2, 12, 102, 99.1)):
            stages = [dict(name=name, calls=0, members=0, value_calls=0,
                           inclusive_ms=0, exclusive_ms=0) for name in census.STAGES]
            stages[-1].update(calls=2, members=3, value_calls=2, inclusive_ms=3, exclusive_ms=3)
            self.samples.append(dict(schema=2, phase=phase, audit_frame=frame, director_frame=director,
                                     percent=percent, window_ended=True, capacity_exceeded=False,
                                     diagnostic_only=True, native_calls_preserved=True,
                                     physics_phases=1, visible_phases=1, visible=True, dt_sum=0.01,
                                     value_calls=2, transform_reset_calls=1, transform_reset_members=2,
                                     area_inclusive_ms=5, area_exclusive_ms=2, stages=stages))

    def write_capture(self):
        for path, rows in ((self.orbit, self.events), (self.work, self.samples)):
            path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
        with self.csv.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=self.csv_rows[0].keys())
            writer.writeheader()
            writer.writerows(self.csv_rows)

    def event(self, name):
        return next(row for row in self.events if row["event"] == name)

    def test_complete_capture(self):
        self.write_capture()
        result = census.analyze(self.orbit)
        self.assertTrue(result["value_calls_recorded"])  # Historical rows omit the flag.
        self.assertEqual(result["joined_audit_frames"], 2)
        self.assertEqual(result["total"]["n"], 3)
        self.assertEqual(result["total"]["area_inclusive_ms"], 15)
        self.assertAlmostEqual(result["total"]["root_residual_share"], 0.4)
        self.assertAlmostEqual(result["percent_bins"]["97"]["stages"]["transform_objects"]["exclusive_share"], 0.6)
        self.assertTrue(result["test_quality"]["skip_camera_shake_effective"])
        self.assertEqual(result["focus_verification"]["frames"], 3)
        self.assertEqual(result["peak_area_frame"]["audit_frame"], 11)
        self.assertEqual(result["peak_area_frame"]["census"]["area_inclusive_ms"], 10)

    def omit_value_calls(self):
        for sample in self.samples:
            sample.update(value_calls_recorded=False, value_calls=None)
            for stage in sample["stages"]:
                stage["value_calls"] = None

    def test_unrecorded_value_calls(self):
        self.omit_value_calls()
        self.write_capture()
        result = census.analyze(self.orbit)
        self.assertFalse(result["value_calls_recorded"])
        for summary in [result["total"], *result["percent_bins"].values(),
                        result["peak_area_frame"]["census"]]:
            self.assertIsNone(summary["value_calls"])
            self.assertTrue(all(stage["value_calls"] is None for stage in summary["stages"].values()))

    def test_invalid_value_call_recording(self):
        changes = (
            lambda: self.samples[0].update(value_calls_recorded=True),
            lambda: self.samples[0].update(value_calls_recorded=0),
            lambda: self.samples[0].update(value_calls=0),
            lambda: self.samples[0]["stages"][0].update(value_calls=0),
            lambda: self.samples[0].pop("value_calls_recorded"),
        )
        for change in changes:
            with self.subTest(change=change):
                self.setUp()
                self.omit_value_calls()
                change()
                self.write_capture()
                with self.assertRaises(ValueError):
                    census.analyze(self.orbit)

    def test_mixed_value_call_recording(self):
        self.omit_value_calls()
        self.samples[0].update(value_calls_recorded=True, value_calls=2)
        for stage in self.samples[0]["stages"]:
            stage["value_calls"] = 0
        self.samples[0]["stages"][-1]["value_calls"] = 2
        self.write_capture()
        with self.assertRaises(ValueError):
            census.analyze(self.orbit)

    def test_completion_frame_in_final_bin(self):
        self.csv_rows[-1].update(percent=100)
        self.write_capture()
        bins = census.analyze(self.orbit)["percent_bins"]
        self.assertNotIn("100", bins)
        self.assertEqual(bins["99"]["area_inclusive_ms"], 5)

    def test_production_capture(self):
        self.event("started")["native"] = False
        self.event("comparison_variant").update(production_loaded=True, production_enabled=True)
        self.event("mod_inventory")["mods"].append(dict(id="local.chlorium", loaded=True))
        self.event("canonical_core_v10")["native"] = False
        self.write_capture()
        self.assertTrue(census.analyze(self.orbit)["production_enabled"])

    def test_unfocused_requires_explicit_diagnostic_mode(self):
        for row in self.csv_rows:
            row.update(foreground=0, reason="unfocused|area_work_diagnostic")
        self.write_capture()
        with self.assertRaises(ValueError):
            census.analyze(self.orbit)
        result = census.analyze(self.orbit, diagnostic_only_unfocused=True)
        self.assertTrue(result["diagnostic_only"])
        self.assertFalse(result["performance_eligible"])
        focus = result["focus_verification"]
        self.assertEqual((focus["status"], focus["focused"], focus["unfocused"]), ("unverified", 0, 3))
        self.assertEqual(focus["preceding_frame"]["frame"], 9)
        self.csv_rows[1].update(paused=1, reason="unfocused|paused|area_work_diagnostic")
        self.write_capture()
        with self.assertRaises(ValueError):
            census.analyze(self.orbit, diagnostic_only_unfocused=True)

    def test_unfocused_mode_rejects_other_exclusions(self):
        for field in ("paused", "dead1", "dead2", "context", "draws"):
            with self.subTest(field=field):
                self.setUp()
                row = self.csv_rows[0]
                row.update(foreground=0, reason="unfocused|area_work_diagnostic")
                row[field] = 1 if field in ("paused", "dead1", "dead2") else 0
                self.write_capture()
                with self.assertRaises(ValueError):
                    census.analyze(self.orbit, diagnostic_only_unfocused=True)

    def test_identical_quality_before_window(self):
        self.events.insert(-2, self.event("test_quality").copy())
        self.write_capture()
        self.assertEqual(census.analyze(self.orbit)["joined_audit_frames"], 2)
        self.events.insert(-3, dict(event="progress", percent=96))
        self.write_capture()
        with self.assertRaises(ValueError):
            census.analyze(self.orbit)

    def test_incomplete_or_invalid_capture(self):
        changes = (
            lambda: self.events.pop(),  # no finished event
            lambda: self.event("coverage").update(completed=False),
            lambda: self.event("coverage").update(observed_frames=5),
            lambda: self.event("coverage").update(renderer_inactive_frames=1),
            lambda: self.event("canonical_core_v10").update(active=False),
            lambda: self.event("canonical_core_v10").update(native=False),
            lambda: self.event("canonical_core_v10").update(inactive_frames=1),
            lambda: self.events.remove(self.event("canonical_core_v10")),
            lambda: self.event("test_quality").update(skip_camera_shake_effective=False),
            lambda: self.samples[0].update(window_ended=False),
            lambda: self.samples[0].update(capacity_exceeded=True),
            lambda: self.samples[0].update(audit_frame=9),
            lambda: self.samples[0].update(area_exclusive_ms=4),
            lambda: self.samples.pop(),  # positive Area time without a census
            lambda: self.csv_rows[1].update(foreground=0),
            lambda: self.csv_rows[-1].update(percent=98),
            lambda: self.samples[-1].update(percent=98),
            lambda: self.samples[0].update(percent=97),
            lambda: self.csv_rows[0].update(frame=8),
            lambda: [sample.update(percent=96) for sample in self.samples],
            lambda: self.samples[-1].update(percent=100),
            lambda: self.csv_rows[0].update(foreground=0),
            lambda: self.csv_rows.pop(0),
        )
        for change in changes:
            with self.subTest(change=change):
                self.setUp()
                change()
                self.write_capture()
                with self.assertRaises(ValueError):
                    census.analyze(self.orbit)

    def test_duplicate_json_keys(self):
        with self.assertRaises(ValueError):
            census.decode('{"schema":2,"schema":1}')


if __name__ == "__main__":
    unittest.main()
