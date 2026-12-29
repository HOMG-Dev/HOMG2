"""Summarize unattended Snowford director logs and flag visible composition faults."""

from __future__ import annotations

import argparse
import json
import math
import re
from collections import Counter, defaultdict
from pathlib import Path



FIELD = re.compile(r"(?:^|\s)([A-Za-z_]\w*)=([^\s]+)")
FRAME_TAG = re.compile(r"\[\s*(\d+)\]Log(?:Combat|Temp):")
VECTOR2 = re.compile(r"focus=\((-?[\d.]+),(-?[\d.]+)\)")
LOCAL_SHOTS = {"1", "2", "4", "6"}
DETAIL_SHOTS = {"1", "2", "6"}
MAX_LOCAL_HOP_CM = 6800.0


def failure_cause(row: dict[str, str]) -> str:
    if row.get("ground") == "0":
        return "camera_below_ground_or_in_geometry"
    if row.get("path") == "0":
        return "camera_path_blocked"
    if row.get("shot") == "3" and row.get("stage") == "2":
        if grenade_person_context_visible(row):
            return "grenade_context_visible"
        if row.get("ordrocket") == "0":
            return "grenade_context_not_visible"
        return "projectile_occluded" if row.get("ordfr") == "1" else "projectile_out_of_frame"
    if row.get("shot") == "3" and row.get("stage") == "3":
        return "impact_occluded" if row.get("focusfr") == "1" else "impact_out_of_frame"
    if row.get("palive") == "0":
        return "primary_inactive"
    if row.get("pfr") == "0":
        return "primary_out_of_frame"
    if row.get("plos") == "0":
        return "primary_occluded"
    if row.get("salive") == "0" and row.get("shot") != "4":
        return "secondary_inactive"
    if row.get("sfr") == "0":
        return "secondary_out_of_frame"
    if row.get("slos") == "0":
        return "secondary_occluded"
    return "shot_semantic_condition"


def number(row: dict[str, str], key: str, default: float = 0.0) -> float:
    try:
        return float(row[key])
    except (KeyError, ValueError):
        return default


def grenade_person_context_visible(row: dict[str, str]) -> bool:
    if row.get("shot") != "3" or row.get("stage") != "2" or row.get("ordrocket") != "0":
        return False
    if row.get("path") == "0" or row.get("ground") == "0":
        return False
    thrower, receiver = (all(row.get(prefix + field) == "1" for field in ("vis", "fr", "los"))
                         for prefix in ("p", "s"))
    landing = row.get("landingvis") == "1"
    return (receiver and landing) or (row.get("receiving") != "1" and thrower and (receiver or landing))


def grenade_coverage(rows: list[dict[str, str]]) -> dict:
    context = good = total = run = longest = 0.
    previous = None
    timed = all(number(row, "dt") > 0 for row in rows)
    for row in rows:
        step = number(row, "dt") if timed else 1.
        total += step
        people = grenade_person_context_visible(row)
        context += int(people)
        if (row.get("cut") == "1" or not previous or row.get("seq") != previous.get("seq") or
                row.get("key") != previous.get("key") or
                number(row, "t") - number(previous, "t") > max(.15, 1.5 * step)):
            run = 0.
        if (people or row.get("ordvis") == "1") and row.get("path") != "0" and row.get("ground") != "0":
            good += step
            run += min(.1, step) if timed else 1.
            longest = max(longest, run)
        else:
            run = 0.
        previous = row
    return dict(visible_context_samples=int(context), readable_fraction=round(good / total, 4) if total else None,
                readable_flight=total > 0 and good >= total * .5 and longest >= (.15999 if timed else 2))


def percentile(values: list[float], q: float) -> float | None:
    if not values:
        return None
    ordered = sorted(values)
    at = (len(ordered) - 1) * q
    lo = int(at)
    hi = min(lo + 1, len(ordered) - 1)
    return ordered[lo] + (ordered[hi] - ordered[lo]) * (at - lo)


def camera_timing(rows, clock):
    """Controller frame times. Do not infer real GPU throughput from benchmark logs."""
    if not rows:
        return None
    samples = [(1000. * number(r, "dt"), number(r, "t")) for r in rows if number(r, "dt") > 0]
    if not samples:
        return None
    durations = [dt for dt, _ in samples]
    slowest, at = max(samples, key=lambda x: x[0])
    return dict(mode=clock[-1]["mode"] if clock else "unknown", frames=len(samples),
                rate_hz=round(len(samples)*1000. / sum(durations), 2),
                p50_ms=round(percentile(durations, .50), 2),
                p95_ms=round(percentile(durations, .95), 2),
                p99_ms=round(percentile(durations, .99), 2),
                over_33ms=sum(dt > 1000/30+.001 for dt in durations),
                over_50ms=sum(dt > 50.001 for dt in durations),
                max_ms=round(slowest, 2), max_at=at)


def director_cost(trace):
    """Time spent synchronously in Director.Tick. Only opt-in game audits emit this."""
    samples = trace.get("timings", [])
    if not samples:
        return None
    costs = [number(row, "tickms") for row in samples]
    return dict(frames=camera_timing(samples, trace.get("clock", [])),
                enabled=samples[0].get("enabled") == "1",
                active_frames=sum(r.get("active") == "1" for r in samples),
                mean_ms=round(sum(costs)/len(costs), 4),
                p95_ms=round(percentile(costs, .95), 4),
                p99_ms=round(percentile(costs, .99), 4),
                max_ms=max(costs), max_at=number(samples[costs.index(max(costs))], "t"),
                over_2ms=sum(cost > 2. for cost in costs))


def summarize_motion(rows: list[dict[str, str]]) -> dict:
    result = {}
    for phase in sorted({row.get("phase", "unknown") for row in rows}):
        group = [row for row in rows if row.get("phase", "unknown") == phase]
        speeds = [number(row, "speed") for row in group]
        yawrates = [number(row, "yawrate") for row in group]
        pitchrates = [number(row, "pitchrate") for row in group]
        result[phase] = {
            "samples": len(group),
            "speed_cm_s_p50": round(percentile(speeds, 0.50) or 0.0, 1),
            "speed_cm_s_p95": round(percentile(speeds, 0.95) or 0.0, 1),
            "speed_cm_s_max": round(max(speeds, default=0.0), 1),
            "yaw_deg_s_p95": round(percentile(yawrates, 0.95) or 0.0, 1),
            "yaw_deg_s_max": round(max(yawrates, default=0.0), 1),
            "pitch_deg_s_p95": round(percentile(pitchrates, .95) or 0.0, 2),
            "pitch_deg_s_max": round(max(pitchrates, default=0.0), 2),
            "high_speed_samples_over_60m_s": sum(value > 6000.0 for value in speeds),
            "fast_yaw_samples_over_90deg_s": sum(value > 90.0 for value in yawrates),
        }
    return result


def visibility_summary(camera: list[dict[str, str]]) -> dict:
    stable = [row for row in camera if row.get("phase") != "transition"]
    by_stage: dict[str, list[dict[str, str]]] = defaultdict(list)
    for row in stable:
        by_stage[f"shot{row.get('shot', '?')}_stage{row.get('stage', '?')}"].append(row)

    stages = {}
    for label, rows in sorted(by_stage.items()):
        comp_rows = [row for row in rows if "comp" in row]
        focus_rows = [row for row in rows if "focusvis" in row]
        haze = [number(row, "haze") for row in rows if "haze" in row]
        stages[label] = {
            "samples": len(rows),
            "composition_visible_percent": round(
                100.0 * sum(row.get("comp") == "1" for row in comp_rows) / max(1, len(comp_rows)), 1
            ) if comp_rows else None,
            "composition_samples": len(comp_rows),
            "focus_visible_percent": round(
                100.0 * sum(row.get("focusvis") == "1" for row in focus_rows) / max(1, len(focus_rows)), 1
            ) if focus_rows else None,
            "focus_samples": len(focus_rows),
            "haze_p95": round(percentile(haze, .95) or 0.0, 3) if haze else None,
            "haze_over_block_threshold": sum(value >= .64 for value in haze),
            "lost_seconds_max": round(max((number(row, "lost") for row in rows), default=0.0), 2),
        }

    # Do not stitch repeated visits to a person or two stages of a shot together.
    loss_episodes = []
    run = []

    def close_loss():
        if not run:
            return
        first, last = run[0], run[-1]
        seconds = max(number(last, "lost"), sum(number(row, "dt") for row in run),
                      number(last, "t") - number(first, "t"))
        if seconds >= .38:
            causes = Counter(failure_cause(item) for item in run)
            loss_episodes.append({
                "t": number(first, "t"), "duration_seconds": round(seconds, 3),
                "shot": first.get("shot"), "stage": first.get("stage"), "seq": first.get("seq"),
                "key": first.get("key"), "primary": first.get("primary"), "secondary": first.get("secondary"),
                "haze_peak": round(max(number(item, "haze") for item in run), 3),
                "main_cause": causes.most_common(1)[0][0], "cause_samples": dict(causes),
            })
        run.clear()

    for row in stable:
        if run and (row.get("comp") != "0" or row.get("cut") == "1" or
                    any(run[-1].get(k) != row.get(k) for k in ("seq", "key", "stage")) or
                    number(row, "t") - number(run[-1], "t") > .6):
            close_loss()
        if row.get("comp") == "0":
            run.append(row)
    close_loss()
    loss_episodes.sort(key=lambda item: item["duration_seconds"], reverse=True)

    visible_subject_rows = [row for row in stable if row.get("shot") in LOCAL_SHOTS]
    primary = [row for row in visible_subject_rows if "pvis" in row]
    secondary = [row for row in visible_subject_rows
                 if "svis" in row and row.get("shot") in {"1", "2", "4", "6"}]
    lost_rows = [row for row in stable if row.get("comp") == "0"]
    causes = Counter(failure_cause(row) for row in lost_rows)
    close_to_edge = [row for row in primary if row.get("pfr") == "1"]
    return {
        "samples": len(stable),
        "composition_samples": sum("comp" in row for row in stable),
        "composition_visible_percent": round(
            100.0 * sum(row.get("comp") == "1" for row in stable if "comp" in row) /
            max(1, sum("comp" in row for row in stable)), 1
        ) if any("comp" in row for row in stable) else None,
        "focus_in_frame_percent": percentage(stable, "focusfr"),
        "focus_visible_percent": round(
            100.0 * sum(row.get("focusvis") == "1" for row in stable if "focusvis" in row) /
            max(1, sum("focusvis" in row for row in stable)), 1
        ) if any("focusvis" in row for row in stable) else None,
        "smoke_blocked_focus_samples": sum(
            number(row, "haze") >= .64 and row.get("focusvis") == "0" for row in stable
        ),
        "composition_failure_causes": dict(causes),
        "local_composition_percent": percentage(visible_subject_rows, "comp"),
        "local_bad_seconds": round(sum(number(row, "dt") for row in visible_subject_rows
                                        if row.get("comp") == "0"), 3),
        "primary_within_12_percent_of_frame_edge_percent": round(
            100.0 * sum(max(abs(number(row, "px")), abs(number(row, "py"))) >= .88
                        for row in close_to_edge) / max(1, len(close_to_edge)), 1
        ) if close_to_edge else None,
        "non_ordnance_primary_visible_percent": round(
            100.0 * sum(row.get("pvis") == "1" for row in primary) / max(1, len(primary)), 1
        ) if primary else None,
        "non_ordnance_secondary_visible_percent": round(
            100.0 * sum(row.get("svis") == "1" for row in secondary) / max(1, len(secondary)), 1
        ) if secondary else None,
        "loss_episodes_over_0_38s": loss_episodes,
        "by_shot_stage": stages,
    }


def rocket_flight_summary(camera: list[dict[str, str]]) -> dict:
    samples = [row for row in camera if row.get("ordrocket") == "1"]
    visible = [row for row in samples if row.get("ordvis") == "1"]
    centered = [row for row in visible
                if max(abs(number(row, "ordx")), abs(number(row, "ordy"))) <= .75]
    impact_spikes = []
    for row in camera:
        if row.get("shot") != "3" or row.get("stage") != "3" or row.get("cut") == "1":
            continue
        speed = number(row, "speed")
        yawrate = number(row, "yawrate")
        if speed > 2500.0 or yawrate > 45.0:
            impact_spikes.append({
                "t": number(row, "t"), "key": row.get("key"),
                "speed_cm_s": round(speed), "yaw_deg_s": round(yawrate, 1),
                "focus_in_frame": row.get("focusfr"),
            })
    return {
        "samples": len(samples),
        "visible_samples": len(visible),
        "visible_percent": round(100.0 * len(visible) / max(1, len(samples)), 1)
        if samples else None,
        "centered_within_75_percent_samples": len(centered),
        "centered_percent": round(100.0 * len(centered) / max(1, len(visible)), 1)
        if visible else None,
        "camera_to_rocket_cm_p50": round(percentile(
            [number(row, "orddist") for row in visible], .50) or 0.0, 1)
        if visible else None,
        "impact_motion_spikes": impact_spikes,
    }


def percentage(rows, field):
    measured = [row for row in rows if field in row]
    return round(100 * sum(row[field] == "1" for row in measured) / len(measured), 1) if measured else None


def read_trace(path):
    """One parser for the report and pass/fail checks. Preserve paths with spaces."""
    records = defaultdict(list)
    with path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            if "LogInit: Command Line: " in line:
                fixed = bool(re.search(r"(?:^|\s)-(?:benchmark|UseFixedTimeStep)(?:\s|$)", line, re.I))
                records["clock"].append({"mode": "fixed" if fixed else "realtime"})
            if "LogCombat: Display: release " in line:
                fields = line.split("Display: release ", 1)[1].split()
                if len(fields) >= 3 and fields[2] in ("rpg", "frag"):
                    launch = dict(t=fields[0], primary=fields[1], payload=fields[2])
                    if stamp := FRAME_TAG.search(line):
                        launch["frame_tag"] = stamp[1]
                    records["combat"].append(launch)
            if "SnowfordDirector " not in line:
                continue
            record = line.split("SnowfordDirector ", 1)[1].strip()
            label = "shot" if record.startswith("shot=") else record.partition(" ")[0]
            row = dict(FIELD.findall(record))
            if label == "camera" and (stamp := FRAME_TAG.search(line)):
                row["frame_tag"] = stamp[1]
            if label in ("capture", "motion_frame") and " file=" in record:
                row["file"] = record.split(" file=", 1)[1]
            records[label].append(row)
    return records


def vector(row, name):
    return tuple(float(v) for v in row.get(name, "(0,0,0)").strip("()").split(","))


def hold_motion(camera):
    """Check a lens settling into a hold, including deceleration and both rotation axes."""
    speeds, turns, spikes = [], [], []
    for previous, row in zip(camera, camera[1:]):
        if (row.get("phase") != "hold" or row.get("stage") != "0" or
                any(r.get("cut") == "1" or number(r, "dt") <= 0 for r in (previous, row))):
            continue
        # One simulation update can cover zero or several 120 Hz combat ticks.
        if not 0 <= number(row, "t") - number(previous, "t") <= number(row, "dt") + .017:
            continue
        dt = .5 * (number(previous, "dt") + number(row, "dt"))
        speed = math.dist(vector(previous, "vel"), vector(row, "vel")) / 100.
        turn = math.hypot(*(number(row, k) - number(previous, k) for k in ("yawvel", "pitchvel")))
        speeds.append(speed)
        turns.append(turn)
        # Equivalent to 6 deg/s per 30 Hz frame. Unlike the older speed
        # envelope this also catches sudden changes while slowing down.
        if turn > 180. * dt + .01:
            spikes.append(dict(t=number(row, "t"), seq=row.get("seq"), turn_deg_s=round(turn, 3),
                               acceleration_deg_s2=round(turn/dt, 1)))
    return dict(pairs=len(turns), peak_change_m_s=round(max(speeds), 3) if speeds else None,
                peak_turn_deg_s=round(max(turns), 3) if turns else None, spikes=spikes,
                runner_seconds=round(sum(number(r, "dt") for r in camera if r.get("runner") == "1"), 3),
                brake_seconds=round(sum(number(r, "dt") for r in camera if number(r, "brake") > 0), 3),
                smoke_wait_seconds=round(sum(number(r, "dt") for r in camera if r.get("smoke_wait") == "1"), 3),
                falls=len({(r.get("seq"), r["fallen"]) for r in camera if number(r, "fallen", -1) >= 0}),
                fall_visible_seconds=round(sum(number(r, "dt") for r in camera
                                               if number(r, "fallen", -1) >= 0 and r.get("comp") == "1"), 3))


def continuity(camera):
    # A hard edit has a recorded displacement but no velocity. Inspect continuous
    # stage boundaries as well as the interior of each shot. A rocket chase
    # intentionally matches the projectile speed and is judged separately.
    spikes, reversals, transfers = [], [], []
    paths = defaultdict(list)
    previous = None
    for row in camera:
        phase, shot = row.get("phase"), row.get("shot")
        if phase == "transition":
            paths[row.get("seq", row.get("key"))].append(row)
        if row.get("cut") == "1" or phase == "rocket_follow":
            previous = None
            continue
        if previous is not None and phase != previous.get("phase") and phase in {
                "projectile_handoff", "projectile_reframe", "grenade_follow"}:
            previous = None
        dt = number(row, "dt")
        speed, yaw = number(row, "speed"), number(row, "yawrate")
        pitch = number(row, "pitchrate")
        delta, turn = 0., 0.
        if previous is not None and 0 <= number(row, "t") - number(previous, "t") <= .5:
            delta = abs(speed - number(previous, "speed"))
            turn = max(abs(number(row, k) - number(previous, k)) for k in ("yawvel", "pitchvel"))
            # Only compare consecutive frames, excluding slow movement below 1 m/s.
            if dt and min(speed, number(previous, "speed")) >= 100 and (
                    sum(a * b for a, b in zip(vector(row, "vel"), vector(previous, "vel")))
                    < -.25 * speed * number(previous, "speed")):
                reversals.append({"t": number(row, "t"), "seq": row.get("seq"), "shot": shot})
        if phase in {"projectile_handoff", "projectile_reframe"}:
            speed_limit, yaw_limit, pitch_limit = 6000, 105, 85
        elif phase in {"flight_sector", "flight_shoulder"}:
            speed_limit, yaw_limit, pitch_limit = 600, 18, 15
        elif phase == "grenade_follow":
            speed_limit, yaw_limit, pitch_limit = 3500, 45, 45
        else:
            speed_limit, yaw_limit, pitch_limit = (6000, 45, 45) if phase == "transition" else (2500, 45, 45)
        # A fast projectile can naturally decelerate at the top of its arc.
        # Treat an abrupt acceleration as a camera fault, while allowing a
        # measured slowdown to be reported in the phase summary.
        accelerating = previous is None or speed >= number(previous, "speed")
        if (speed > speed_limit or yaw > yaw_limit or pitch > pitch_limit or
                (dt and accelerating and (delta > 800 or turn > 15))):
            spikes.append({"t": number(row, "t"), "seq": row.get("seq"), "phase": phase, "shot": shot,
                           "stage": row.get("stage"), "key": row.get("key"), "speed_cm_s": round(speed),
                           "speed_jump_cm_s": round(delta), "yawrate_jump_deg_s": round(turn, 1),
                           "yaw_deg_s": yaw, "pitch_deg_s": pitch})
        previous = row

    for seq, rows in paths.items():
        if len(rows) < 2:
            continue
        points = [vector(r, "actual") for r in rows]
        arc = sum(math.dist(a, b) for a, b in zip(points, points[1:]))
        direct = math.dist(points[0], points[-1])
        z = [p[2] for p in points]
        transfers.append(dict(seq=seq, t=number(rows[0], "t"), seconds=round(sum(number(r, "dt") for r in rows), 3),
                              peak_cm_s=max(number(r, "speed") for r in rows),
                              detour_cm=round(max(0., arc - direct), 2),
                              overshoot_cm=round(max(z)-min(z)-abs(z[-1]-z[0]), 2)))
    return spikes, reversals, transfers


def continuous_summary(path, records):
    """A camera move can change scale without a cut. Keep the actual frame order."""
    rows = records["camera"]
    spans, gaps, images = [], [], {}
    previous = None
    for row in rows:
        contiguous = previous is not None and int(row["engineframe"]) == int(previous["engineframe"]) + 1
        if previous is not None and not contiguous:
            gaps.append(number(row, "t"))
        cut = row.get("cut") == "1"
        if cut or not contiguous or previous["seq"] != row["seq"]:
            spans.append(dict(seq=row["seq"], phase=row["phase"], start=number(row, "t"),
                              cut=cut, edit=row.get("edit", "none"), duration=0., travel_m=0.))
        current = spans[-1]
        if contiguous and not cut:
            current["travel_m"] += math.dist(vector(row, "actual"), vector(previous, "actual")) / 100.
        current["duration"] += number(row, "dt")
        current["end"] = number(row, "t")
        if row.get("sample", "0") != "0":
            images[row["sample"]] = row
        previous = row
    for span in spans:
        span["travel_m"] = round(span["travel_m"], 2)
        span["duration"] = round(span["duration"], 3)
    captures = []
    for frame in records.get("motion_frame", []):
        if camera := images.get(frame.get("sample")):
            captures.append(dict(frame, phase=camera["phase"]))
    return dict(file=str(path), moves=spans, gaps=gaps, captures=captures,
                hard_cut_count=sum(move["cut"] for move in spans),
                frame_timing=camera_timing(rows, records.get("clock", [])))


def analyze(path: Path, trace=None) -> dict:
    records = read_trace(path) if trace is None else trace
    if records.get("camera") and "wide" in records["camera"][0]:
        return continuous_summary(path, records)
    shots, camera, captures = records["shot"], records["camera"], records["capture"]
    reasons = Counter(row.get("reason", "legacy") for row in shots)
    transitions = Counter(row.get("transition", "unknown") for row in shots)
    if not shots:
        raise ValueError(f"{path}: no SnowfordDirector shot records")

    elapsed = 0.0
    transfer_seconds = 0.0
    long_hops = []
    shot_counts: Counter[str] = Counter()
    shot_seconds: Counter[str] = Counter()
    for row in shots:
        shot_counts[row.get("shot", "unknown")] += 1
    for previous, following in zip(shots, shots[1:]):
        interval = number(following, "t") - number(previous, "t")
        if interval < 0:
            raise ValueError(f"{path}: battle restarted, use a single round")
        elapsed += interval
        travel = min(number(previous, "seconds"), interval)
        transfer_seconds += travel
        shot_seconds[previous.get("shot", "unknown")] += interval - travel
        focus_distance = None
        if previous.get("shot") in LOCAL_SHOTS and following.get("shot") in LOCAL_SHOTS:
            prev = VECTOR2.search(" ".join(f"{k}={v}" for k, v in previous.items()))
            nxt = VECTOR2.search(" ".join(f"{k}={v}" for k, v in following.items()))
            if prev and nxt:
                dx = float(nxt.group(1)) - float(prev.group(1))
                dy = float(nxt.group(2)) - float(prev.group(2))
                focus_distance = (dx * dx + dy * dy) ** .5
        anchor_hop = number(following, "anchorhop", -1.0)
        measured_hop = anchor_hop if anchor_hop >= 0.0 else (focus_distance or 0.0)
        if following.get("shot") in LOCAL_SHOTS and measured_hop > MAX_LOCAL_HOP_CM:
            long_hops.append({"t": number(following, "t"),
                              "distance_cm": round(measured_hop),
                              "from": previous.get("shot"), "to": following.get("shot"),
                              "reason": following.get("reason"),
                              "urgent": following.get("urgent"),
                              "major": following.get("major"),
                              "anchor_hop_cm": round(anchor_hop) if anchor_hop >= 0.0 else None})

    # The last shot has no following shot record. Per-frame clocks cover it,
    # including aftermath when the simulation clock has already stopped.
    timed = [r for r in camera if number(r, "dt") > 0]
    if timed:
        elapsed = sum(number(r, "dt") for r in timed)
        transfer_seconds = sum(number(r, "dt") for r in timed if r.get("phase") == "transition")
        shot_seconds.clear()
        for r in timed:
            if r.get("phase") != "transition":
                shot_seconds[r["shot"]] += number(r, "dt")
    cuts = sum(row.get("cut") == "1" for row in timed) if timed else (
        transitions["cut"] + sum(r.get("cut") == "1" for r in records["flight"] + records["impact"]))
    shaky, reversals, transfers = continuity(camera)
    durations = Counter()
    for r in timed:
        durations[r["seq"]] += number(r, "dt")
    # Compare each completed transfer with the visible time it actually
    # earned. The last shot may be truncated by the end of the recording.
    # A new story key can bind to the same lens without a cut (e.g. the
    # shooter already in frame raises an RPG). Stop credit at the next
    # physical edit, even if it happens within the same story.
    useful = Counter()
    active_transfer = None
    for r in timed:
        if r.get("phase") == "transition":
            active_transfer = r["seq"]
        elif r.get("cut") == "1":
            active_transfer = None
        elif active_transfer is not None and r.get("comp") == "1" and r.get("phase") != "blocked":
            useful[active_transfer] += number(r, "dt")
    for transfer in transfers:
        seq = transfer["seq"]
        transfer["visible_hold_seconds"] = round(useful[seq], 3)
        transfer["short_hold"] = (seq != active_transfer and
                                  useful[seq] + .001 < transfer["seconds"])
    ordinary = [r for r in shots[:-1] if r["shot"] in LOCAL_SHOTS and r.get("quick") == "0"
                and r.get("seq") in durations]
    short = [dict(t=number(r, "t"), seq=r["seq"], shot=r["shot"], seconds=round(durations[r["seq"]], 3))
             for r in ordinary if durations[r["seq"]] < 1.2 - .001]
    return {
        "file": str(path),
        "shot_count": len(shots),
        "hard_cut_count": cuts,
        "hard_cuts_per_minute": round(cuts * 60 / max(1., elapsed), 2),
        "short_local_shots": short,
        "reversals": reversals,
        "transfers": transfers,
        "events": {k: records[k] for k in ("release_in_frame", "flight", "impact")},
        "measured_seconds": round(elapsed, 2),
        "transition_seconds": round(transfer_seconds, 2),
        "shots_per_minute": round(len(shots) * 60.0 / max(1.0, elapsed), 2),
        "detail_percent": round(100.0 * sum(shot_seconds[k] for k in DETAIL_SHOTS) /
                                max(1.0, elapsed), 1),
        "shot_counts": dict(shot_counts),
        "shot_seconds": {key: round(value, 2) for key, value in shot_seconds.items()},
        "transition_reasons": dict(reasons),
        "transition_types": dict(transitions),
        "local_focus_hops_over_68m": long_hops,
        "local_continuity_resets": reasons["local_continuity_reset"],
        "camera_samples": len(camera),
        "frame_timing": camera_timing(timed, records.get("clock", [])),
        "director_tick": director_cost(records),
        "blocked_camera_samples": sum(row.get("phase") == "blocked" for row in camera),
        "path_blocked_camera_samples": sum(row.get("path") == "0" for row in camera),
        "ground_blocked_camera_samples": sum(row.get("ground") == "0" for row in camera),
        "camera_motion": summarize_motion(camera),
        "hold_motion": hold_motion(camera),
        "visibility": visibility_summary(camera),
        "rocket_flight": rocket_flight_summary(camera),
        "motion_spikes": shaky,
        "capture_count": len(captures),
        "captures": captures,
        "grenade_visible_percent": percentage([r for r in camera if r.get("shot") == "3" and
                                               r.get("stage") == "2" and r.get("ordrocket") == "0"], "ordvis"),
    }


def print_report(report: dict) -> None:
    print(f"\n{report['file']}")
    if "moves" in report:
        print(f"  实际切镜 {report['hard_cut_count']} 次")
        for move in report["moves"]:
            transition = f"    切入 {move['edit']}" if move["cut"] else ""
            print(f"  {move['start']:.1f}–{move['end']:.1f} s   {move['phase']:10}  "
                  f"相机移动 {move['travel_m']:.1f} 米{transition}")
        if report["gaps"]:
            print("  记录中断后恢复的时间", report["gaps"])
        return
    print(f"  镜头 {report['shot_count']} 次，覆盖 {report['measured_seconds']:.1f}s，"
          f"实际直切 {report['hard_cut_count']} 次，每分钟 {report['hard_cuts_per_minute']:.1f} 次")
    timing = report.get("frame_timing")
    if timing:
        mode = {"fixed": "固定步长采样", "realtime": "实时相机更新", "unknown": "未知时钟采样"}[timing["mode"]]
        print(f"  {mode} {timing['rate_hz']} Hz，帧时 p50/p95/p99 "
              f"{timing['p50_ms']}/{timing['p95_ms']}/{timing['p99_ms']} ms，"
              f"最慢 {timing['max_ms']} ms @ {timing['max_at']}s，"
              f"超过 33.33/50 ms 各 {timing['over_33ms']}/{timing['over_50ms']} 帧")
    hold = report["hold_motion"]
    if hold["pairs"]:
        print(f"  普通留镜相邻帧速度差峰值 {hold['peak_change_m_s']} m/s，"
              f"转速差峰值 {hold['peak_turn_deg_s']}°/s，转速变化异常 {len(hold['spikes'])} 帧")
        print(f"  跟随前景跃进 {hold['runner_seconds']}s，障碍前制动 {hold['brake_seconds']}s")
        print(f"  等待火箭穿烟 {hold['smoke_wait_seconds']}s，关注倒地 {hold['falls']} 次，"
              f"其中构图有效 {hold['fall_visible_seconds']}s")
    if cost := report.get("director_tick"):
        print(f"  导演 Tick 平均 {cost['mean_ms']} ms，p95/p99 "
              f"{cost['p95_ms']}/{cost['p99_ms']} ms，最慢 {cost['max_ms']} ms "
              f"@ {cost['max_at']}s，超过 2 ms 共 {cost['over_2ms']} 帧")
    print(f"  细节镜头占比 {report['detail_percent']:.1f}%，转场占用 "
          f"{report['transition_seconds']:.1f}s，截图 {report['capture_count']} 张")
    print(f"  普通局部不足 1.2s {len(report['short_local_shots'])} 次，连续帧明显反向 {len(report['reversals'])} 次")
    print(f"  转场原因 {report['transition_reasons']}")
    print(f"  转场方式 {report['transition_types']}")
    print("  转场长于有效留镜", [r["seq"] for r in report["transfers"] if r["short_hold"]])
    for phase, motion in report["camera_motion"].items():
        print(f"  {phase}: 速度 p50/p95/max "
              f"{motion['speed_cm_s_p50']:.0f}/{motion['speed_cm_s_p95']:.0f}/"
              f"{motion['speed_cm_s_max']:.0f} cm/s，转速 p95/max "
              f"{motion['yaw_deg_s_p95']:.1f}/{motion['yaw_deg_s_max']:.1f} deg/s")
    visibility = report["visibility"]
    if visibility["composition_visible_percent"] is not None and visibility["focus_in_frame_percent"] is not None:
        print(f"  稳定镜头构图有效率 {visibility['composition_visible_percent']:.1f}%，"
              f"焦点在画面内 {visibility['focus_in_frame_percent']:.1f}%，"
              f"烟雾遮挡焦点 {visibility['smoke_blocked_focus_samples']} 个样本")
    print(f"  构图丢失超过 0.38s {len(visibility['loss_episodes_over_0_38s'])} 段，"
          f"局部跳区超过 68m {len(report['local_focus_hops_over_68m'])} 次，"
          f"疑似速度或转向突变 {len(report['motion_spikes'])} 次")
    if visibility["composition_failure_causes"]:
        print(f"  失构图原因 {visibility['composition_failure_causes']}")
    flight = report["rocket_flight"]
    if flight["visible_samples"]:
        print(f"  RPG 飞行弹体入画率 {flight['visible_percent']:.1f}%，入画时位于画面中央区域 "
              f"{flight['centered_percent']:.1f}%，镜头到弹体中位距离 "
              f"{flight['camera_to_rocket_cm_p50']:.0f}cm")
    elif flight["samples"]:
        print("  RPG 飞行阶段没有可见弹体")
    if report["grenade_visible_percent"] is not None:
        print(f"  手雷飞行阶段弹体可见率 {report['grenade_visible_percent']}%")
    print(f"  爆炸镜头运动突变 {len(flight['impact_motion_spikes'])} 次")
    if visibility["primary_within_12_percent_of_frame_edge_percent"] is not None:
        print(f"  主体贴近画面边缘的样本 {visibility['primary_within_12_percent_of_frame_edge_percent']:.1f}%")
    print(f"  摄像机移动被挡 {report['blocked_camera_samples']} 次，其中路径 {report['path_blocked_camera_samples']} 次、离地检查 {report['ground_blocked_camera_samples']} 次")
    for sample in visibility["loss_episodes_over_0_38s"][:8]:
        print(f"    构图丢失 t={sample['t']:.2f}s 持续 {sample['duration_seconds']:.2f}s "
              f"shot={sample['shot']} stage={sample['stage']} cause={sample['main_cause']} "
              f"haze={sample['haze_peak']:.2f}")
    for sample in report["motion_spikes"][:8]:
        print(f"    运镜突变 t={sample['t']:.2f}s {sample['phase']} shot={sample['shot']} "
              f"速度差={sample['speed_jump_cm_s']}cm/s 转速差={sample['yawrate_jump_deg_s']:.1f}deg/s")


def make_contact_sheet(report: dict, output: Path) -> Path | None:
    from PIL import Image, ImageDraw, ImageFont, ImageOps
    captures = []
    for row in report["captures"]:
        image_path = Path(row.get("file", ""))
        if image_path.is_file():
            captures.append((row, image_path))
    captures.sort(key=lambda item: number(item[0], "t"))
    if not captures:
        return None

    # Keep one view for each shot phase and one additional frame per phase
    # when the log recorded multiple visits. Release frames stay distinct.
    selected = []
    seen = Counter()
    if "moves" in report:
        by_move = defaultdict(list)
        for item in captures:
            by_move[item[0]["seq"]].append(item)
        selected = [items[len(items)//2] for items in by_move.values()]
        captures = []
    for item in captures:
        row = item[0]
        group = (row.get("shot", "?"), row.get("stage", "?"),
                 "release" if "_release" in row.get("file", "") else "normal")
        limit = 3 if row.get("stage") == "2" else 2
        if seen[group] < limit:
            selected.append(item)
            seen[group] += 1
    for item in captures:
        if item[0].get("sample") == "9" and item not in selected:
            selected.append(item)
    selected.sort(key=lambda item: number(item[0], "t"))
    if len(selected) > 48:
        indices = [round(index * (len(selected) - 1) / 47) for index in range(48)]
        selected = [selected[index] for index in indices]

    tile_width = 480
    image_height = 270
    caption_height = 30
    columns = 3
    rows = (len(selected) + columns - 1) // columns
    canvas = Image.new("RGB", (tile_width * columns, (image_height + caption_height) * rows),
                       (22, 25, 31))
    draw = ImageDraw.Draw(canvas)
    try:
        font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 15)
    except OSError:
        font = ImageFont.load_default()
    for index, (row, image_path) in enumerate(selected):
        x = index % columns * tile_width
        y = index // columns * (image_height + caption_height)
        with Image.open(image_path) as source:
            thumb = ImageOps.contain(source.convert("RGB"), (tile_width, image_height))
        canvas.paste(thumb, (x + (tile_width - thumb.width) // 2, y))
        release = " release" if "_release" in image_path.name else ""
        if row.get("sample") == "9":
            release = " lost frame"
        caption = (f"t={number(row, 't'):.2f}s  shot={row.get('shot', '?')}  "
                   f"stage={row.get('stage', '?')}{release}")
        if "moves" in report:
            caption = f"t={number(row, 't'):.2f}s    {row['phase']}"
        draw.text((x + 6, y + image_height + 5), caption, fill=(235, 239, 244), font=font)
    output.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(output, quality=88)
    return output


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+")
    parser.add_argument("--save", action="store_true", help="write a JSON report alongside each log")
    parser.add_argument("--json", action="store_true", help="print machine-readable JSON")
    parser.add_argument("--contact-sheet", action="store_true",
                        help="save a visual review sheet beside each log")
    parser.add_argument("--check-motion", action="store_true",
                        help="fail on missing traces, excessive motion or non-cut reversals")
    parser.add_argument("--timing", action="store_true",
                        help="report director tick costs only, including audits with the director disabled")
    args = parser.parse_args()
    if args.timing:
        costs = {str(path): director_cost(read_trace(path)) for path in args.logs}
        if not all(costs.values()):
            parser.error("Use -SnowfordDirectorAudit=45 to collect timing samples")
        print(json.dumps(costs, indent=2))
        return
    reports = [analyze(path) for path in args.logs]
    if args.contact_sheet:
        for report in reports:
            sheet = make_contact_sheet(report, Path(report["file"]).with_suffix(".contact.jpg"))
            report["contact_sheet"] = str(sheet) if sheet else None
    if args.save:
        for report in reports:
            Path(report["file"]).with_suffix(".report.json").write_text(
                json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    if args.json:
        print(json.dumps(reports, ensure_ascii=False, indent=2))
    else:
        for report in reports:
            print_report(report)
    if args.check_motion:
        failed = [report["file"] for report in reports if not report["frame_timing"] or
                  (report["gaps"] if "moves" in report else
                   report["motion_spikes"] or report["reversals"] or report["hold_motion"]["spikes"])]
        if failed:
            raise SystemExit("Missing camera data or discontinuous movement in " + ", ".join(failed))


if __name__ == "__main__":
    main()
