"""Validate and summarize a complete schema-2 Area diagnostic capture."""

import argparse
import csv
import json
import math
import sys
from pathlib import Path


STAGES = ("move_group", "rotate_group", "transform_group", "tint_group", "transform_objects")
LEVEL = 133260800
PERCENT_TOLERANCE = 0.0001  # CSV percentages are rounded to six decimal places.


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, f"duplicate JSON key {key}")
        result[key] = value
    return result


def decode(line):
    def finite_float(value):
        number = float(value)
        require(math.isfinite(number), f"nonfinite number {value}")
        return number

    return json.loads(line, object_pairs_hook=unique_object, parse_float=finite_float,
                      parse_constant=lambda value: finite_float(value))


def json_rows(path):
    with path.open(encoding="utf-8-sig") as stream:
        for number, line in enumerate(stream, 1):
            try:
                row = decode(line)
                require(isinstance(row, dict), "expected JSON object")
                yield row
            except ValueError as error:
                raise ValueError(f"{path.name}:{number}: {error}") from error


def count(value, label):
    require(type(value) is int and value >= 0, f"invalid {label}")
    return value


def number(value, label):
    require(type(value) in (int, float) and math.isfinite(value) and value >= 0,
            f"invalid {label}")
    return value


def close(a, b):
    return math.isclose(a, b, rel_tol=1e-6, abs_tol=1e-6)


def metadata(path):
    events = {}
    wanted = {"save_isolation", "target_window", "started", "level_identity", "mod_profile",
              "mod_inventory", "comparison_variant", "test_quality", "coverage", "finished"}
    order = []
    last_event = None
    core_checks = []
    window_started = False
    for row in json_rows(path):
        event = row["event"]
        last_event = event
        require(event != "death", "run contains a death")
        if event == "progress" and number(row["percent"], "progress percent") >= 96:
            window_started = True
        # A deferred scene replacement can attach the overlay twice at startup.
        # A later replacement or any change to the requested settings invalidates it.
        if event == "test_quality" and event in events:
            require(not window_started and row == events[event], "scene or quality changed during run")
            continue
        if event == "canonical_core_v10":
            require(type(row["native"]) is bool and row["active"] is True
                    and count(row["inactive_frames"], "inactive_frames") == 0,
                    "canonical core inactive")
            require(number(row["percent"], "core percent") <= 100, "invalid core percent")
            core_checks.append(row["native"])
        if event in wanted:
            require(event not in events, f"duplicate {event}")
            events[event] = row
            order.append(event)
    require(events.keys() == wanted, "missing required run events")
    require(order[0] == "save_isolation" and order[-2:] == ["coverage", "finished"]
            and last_event == "finished",
            "invalid event order")
    require(events["save_isolation"]["verified"] is True, "save isolation not verified")
    target = events["target_window"]
    require(target["enabled"] is False and target["from"] == 0 and target["to"] == 100
            and target["native_gameplay_before_window"] is True, "targeted run")
    start = events["started"]
    require(start["level"] == LEVEL and start["collisions"] == "native" and start["noclip"] is False,
            "wrong level or collision mode")
    identity = events["level_identity"]
    require(identity["source_id"] == identity["effective_id"] == LEVEL
            and identity["preserve_source_id"] is True and identity["dont_save"] is True,
            "invalid level identity")
    profile = events["mod_profile"]
    require(profile["name"] == "isolated" and profile["expected_mods_verified"] is True,
            "mod profile not verified")
    mods = events["mod_inventory"]["mods"]
    ids = [mod["id"] for mod in mods]
    require(len(ids) == len(set(ids)) and all(type(mod["loaded"]) is bool for mod in mods),
            "invalid mod inventory")
    loaded_ids = {mod["id"] for mod in mods if mod["loaded"]}
    require("local.chlorium.audit" in loaded_ids
            and loaded_ids <= {"geode.node-ids", "geode.loader", "local.chlorium.audit", "local.chlorium"},
            "unexpected loaded mod")
    variant = events["comparison_variant"]
    loaded, enabled = variant["production_loaded"], variant["production_enabled"]
    require(type(loaded) is bool and type(enabled) is bool and loaded == enabled
            and ("local.chlorium" in loaded_ids) == loaded and variant["measurement_only"] is True
            and start["native"] is (not enabled), "inconsistent production mode")
    require(core_checks and all(native is (not enabled) for native in core_checks),
            "missing or inconsistent canonical core")
    quality = events["test_quality"]
    require(quality["low_detail_requested"] is False and quality["low_detail_effective"] is False
            and type(quality["disable_shake_requested"]) is bool
            and quality["skip_camera_shake_effective"] is quality["disable_shake_requested"],
            "detail or camera setting mismatch")
    coverage = events["coverage"]
    require(coverage["completed"] is True and coverage["targeted"] is False
            and coverage["target_completed"] is False and count(coverage["deaths"], "deaths") == 0
            and count(coverage["renderer_inactive_frames"], "renderer_inactive_frames") == 0,
            "incomplete or nonzero-death run")
    finish = events["finished"]
    require(finish["success"] is True and finish["reason"] == "Auto level reached its normal completion",
            "run did not finish normally")
    observed = count(coverage["observed_frames"], "observed_frames")
    require(count(coverage["excluded_frames"], "excluded_frames") == observed,
            "capture contains non-diagnostic frames")
    return enabled, observed, {"low_detail_effective": quality["low_detail_effective"],
                               "skip_camera_shake_effective": quality["skip_camera_shake_effective"]}


def frames(path, observed, diagnostic_only_unfocused=False):
    result = {}
    total = 0
    previous_percent = None
    verified_below_window = False
    preceding = None
    focused = unfocused = 0
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        numeric = {"elapsed", "game_time", "percent", "cpu_ms", "frame_ms", "raw_frame_ms", "update_ms",
                   "visibility_ms", "scene_ms", "commands_ms", "move_ms", "rotation_ms", "transform_ms",
                   "area_ms", "follow_ms", "collisions_ms", "particles_ms"}
        integers = {"frame", "segment", "draws", "foreground", "context", "paused", "dead1", "dead2", "included"}
        required = numeric | integers | {"reason"}
        require(reader.fieldnames and required <= set(reader.fieldnames)
                and len(reader.fieldnames) == len(set(reader.fieldnames)), "invalid frame header")
        previous = -1
        for row in reader:
            require(None not in row and all(value is not None for value in row.values()), "malformed frame row")
            frame = count(int(row["frame"]), "frame")
            require(frame > previous, "duplicate or unordered CSV frame")
            preceding_frame = previous
            previous = frame
            total += 1
            for key in numeric:
                number(float(row[key]), key)
            for key in integers:
                count(int(row[key]), key)
            for key in ("foreground", "context", "paused", "dead1", "dead2", "included"):
                require(row[key] in ("0", "1"), f"invalid {key}")
            percent = number(float(row["percent"]), "frame percent")
            require(percent <= 100, "frame percent exceeds 100")
            if percent < 96:
                require(not result, "progress fell below the census window")
                safe = (row["context"] == "1" and row["paused"] == "0"
                        and row["dead1"] == row["dead2"] == "0" and int(row["draws"]) > 0)
                verified_below_window = safe and (row["foreground"] == "1" or
                    (diagnostic_only_unfocused and row["included"] == "0"
                     and row["reason"] == "unfocused|area_work_diagnostic"))
                preceding = {"frame": frame, "percent": percent, "foreground": row["foreground"] == "1",
                             "context": row["context"] == "1", "paused": row["paused"] == "1",
                             "dead": row["dead1"] == "1" or row["dead2"] == "1", "draws": int(row["draws"]),
                             "reason": row["reason"]}
                previous_percent = percent
                continue
            require(verified_below_window, "no verified progress before the census window")
            require(previous_percent is not None and percent + PERCENT_TOLERANCE >= previous_percent,
                    "progress moved backward in census window")
            require(frame == preceding_frame + 1, "gap in diagnostic CSV frames")
            reason = ("area_work_diagnostic" if row["foreground"] == "1" else
                      "unfocused|area_work_diagnostic")
            require((row["foreground"] == "1" or diagnostic_only_unfocused) and row["context"] == "1"
                    and row["paused"] == "0"
                    and row["dead1"] == row["dead2"] == "0" and int(row["draws"]) > 0
                    and row["included"] == "0" and row["reason"] == reason,
                    f"invalid diagnostic frame {frame}")
            focused += row["foreground"] == "1"
            unfocused += row["foreground"] == "0"
            result[frame] = (previous_percent, percent, number(float(row["area_ms"]), "frame area_ms"))
            previous_percent = percent
    require(total == observed and result, "CSV coverage mismatch or empty window")
    require(previous_percent >= 99, "CSV does not reach final portion of level")
    return result, {"scope": "CSV frames at or above 96 percent and preceding frame",
                    "status": "verified" if not unfocused and preceding["foreground"] else "unverified",
                    "frames": len(result), "focused": focused, "unfocused": unfocused,
                    "preceding_frame": preceding}


def empty():
    return {"n": 0, "physics_phases": 0, "visible_phases": 0, "dt_sum": 0.0, "value_calls": 0,
            "transform_reset_calls": 0, "transform_reset_members": 0,
            "area_inclusive_ms": 0.0, "root_residual_ms": 0.0,
            "stages": {name: {"calls": 0, "members": 0, "value_calls": 0,
                              "inclusive_ms": 0.0, "exclusive_ms": 0.0} for name in STAGES}}


def add(summary, row):
    summary["n"] += 1
    for key in ("physics_phases", "visible_phases", "dt_sum", "value_calls", "transform_reset_calls",
                "transform_reset_members", "area_inclusive_ms"):
        if row[key] is not None:
            summary[key] += row[key]
    summary["root_residual_ms"] += row["area_exclusive_ms"]
    for stage in row["stages"]:
        for key in ("calls", "members", "value_calls", "inclusive_ms", "exclusive_ms"):
            if stage[key] is not None:
                summary["stages"][stage["name"]][key] += stage[key]


def shares(summary, value_calls_recorded):
    root = summary["area_inclusive_ms"]
    if not value_calls_recorded:
        summary["value_calls"] = None
    for stage in summary["stages"].values():
        if not value_calls_recorded:
            stage["value_calls"] = None
        for key in ("inclusive", "exclusive"):
            stage[key + "_share"] = stage[key + "_ms"] / root if root else 0
    summary["root_residual_share"] = summary["root_residual_ms"] / root if root else 0
    return summary


def analyze(path, diagnostic_only_unfocused=False):
    enabled, observed, quality = metadata(path)
    frame_map, focus = frames(Path(str(path) + ".frames.csv"), observed, diagnostic_only_unfocused)
    total, bins, by_frame = empty(), {}, {}
    previous_frame = -1
    previous_director_frame = -1
    first = last = minimum = maximum = None
    value_calls_recorded = None
    for index, row in enumerate(json_rows(Path(str(path) + ".area-work.jsonl"))):
        require(count(row["schema"], "schema") == 2 and count(row["phase"], "phase") == index
                and row["window_ended"] is True
                and row["capacity_exceeded"] is False and row["diagnostic_only"] is True
                and row["native_calls_preserved"] is True, "invalid or incomplete census")
        frame = count(row["audit_frame"], "audit_frame")
        director_frame = count(row["director_frame"], "director_frame")
        require(frame in frame_map and (frame > previous_frame or
                (frame == previous_frame and director_frame > previous_director_frame)),
                f"unmatched or unordered audit frame {frame}")
        previous_frame = frame
        previous_director_frame = director_frame
        percent = number(row["percent"], "percent")
        require(96 <= percent <= 100, "census outside window")
        before, after, _ = frame_map[frame]
        require(before - PERCENT_TOLERANCE <= percent <= after + PERCENT_TOLERANCE,
                f"census percent inconsistent with CSV frame {frame}")
        if first is None:
            first = minimum = maximum = percent
        last, minimum, maximum = percent, min(minimum, percent), max(maximum, percent)
        phases = count(row["physics_phases"], "physics_phases")
        visible = count(row["visible_phases"], "visible_phases")
        require(phases > 0 and visible <= phases and row["visible"] is (visible != 0), "invalid phases")
        number(row["dt_sum"], "dt_sum")
        recorded = row.get("value_calls_recorded", True)
        require(type(recorded) is bool and (value_calls_recorded is None or recorded is value_calls_recorded),
                "mixed or invalid value_calls_recorded")
        value_calls_recorded = recorded
        if recorded:
            values = count(row["value_calls"], "value_calls")
        else:
            require(row["value_calls"] is None, "unrecorded value_calls must be null")
            values = None
        resets = count(row["transform_reset_calls"], "transform_reset_calls")
        reset_members = count(row["transform_reset_members"], "transform_reset_members")
        root = number(row["area_inclusive_ms"], "area_inclusive_ms")
        residual = number(row["area_exclusive_ms"], "area_exclusive_ms")
        stages = row["stages"]
        require(isinstance(stages, list) and len(stages) == len(STAGES)
                and {stage["name"] for stage in stages} == set(STAGES), "invalid stage names")
        for stage in stages:
            for key in ("calls", "members"):
                count(stage[key], key)
            if recorded:
                count(stage["value_calls"], "value_calls")
            else:
                require(stage["value_calls"] is None, "unrecorded stage value_calls must be null")
            inc = number(stage["inclusive_ms"], "inclusive_ms")
            exc = number(stage["exclusive_ms"], "exclusive_ms")
            require(exc <= inc or close(exc, inc), "exclusive time exceeds inclusive time")
            if not stage["calls"]:
                require(not any(stage[key] for key in ("members", "value_calls", "inclusive_ms", "exclusive_ms")),
                        "nonzero stage without calls")
        transform = next(stage for stage in stages if stage["name"] == "transform_objects")
        require(resets <= transform["calls"] and reset_members <= transform["members"]
                and (not recorded or sum(stage["value_calls"] for stage in stages) <= values),
                "invalid call counts")
        require(close(residual + sum(stage["exclusive_ms"] for stage in stages), root),
                "exclusive times do not conserve Area time")
        add(total, row)
        # Match the historical CSV: progress is sampled after the frame, 100 belongs to [99, 100].
        add(bins.setdefault(min(99, int(after)), empty()), row)
        add(by_frame.setdefault(frame, empty()), row)
    require(total["n"] > 0, "empty census")
    require(minimum < 97 and maximum >= 99, "census does not cover the start and end of the window")
    # The first CSV frame can cross 96% after its last Area phase has run.
    boundary = next(iter(frame_map))
    require(all(frame in by_frame for frame, (_, _, area_ms) in frame_map.items() if frame != boundary and area_ms > 0),
            "missing census frame with positive Area time")
    peak = max(by_frame, key=lambda frame: by_frame[frame]["area_inclusive_ms"])
    return {"schema": 2, "level": LEVEL, "production_enabled": enabled,
            "diagnostic_only": True, "performance_eligible": False,
            "value_calls_recorded": value_calls_recorded,
            "joined_audit_frames": len(by_frame), "diagnostic_csv_frames": len(frame_map),
            "peak_area_frame": {"audit_frame": peak, "end_percent": frame_map[peak][1],
                                "csv_area_ms": frame_map[peak][2],
                                "census": shares(by_frame[peak], value_calls_recorded)},
            "test_quality": quality,
            "focus_verification": focus,
            "boundary": {"first_csv_frame": boundary, "census_present": boundary in by_frame,
                         "note": "The first CSV frame may cross 96% after its final Area phase."},
            "range_percent": {"first": first, "last": last, "min": minimum, "max": maximum},
            "total": shares(total, value_calls_recorded),
            "percent_bins": {str(k): shares(v, value_calls_recorded) for k, v in sorted(bins.items())}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("orbit", type=Path, help="path to orbit.jsonl")
    parser.add_argument("--diagnostic-only-unfocused", action="store_true",
                        help="inspect unfocused frames for diagnostic scope counts only")
    args = parser.parse_args()
    try:
        print(json.dumps(analyze(args.orbit, args.diagnostic_only_unfocused),
                         separators=(",", ":"), allow_nan=False))
    except (OSError, ValueError, KeyError, TypeError, OverflowError, csv.Error) as error:
        print(f"Invalid capture: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
