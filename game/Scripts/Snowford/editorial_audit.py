#!/usr/bin/env python3
"""Audit the Snowford director as an editor and a camera operator.

The game trace already contains the applied camera pose, the selected story
beat, visible subjects and the projectile state.  This tool turns that trace
into a reviewable timeline.  It deliberately uses the applied pose instead of
the desired pose, because that is what the audience actually sees.

The audit is diagnostic only.  It does not alter the simulation and it has no
runtime cost in a normal game launch.
"""

from __future__ import annotations

import argparse
import csv
import os
import json
import math
import re
import statistics
from collections import Counter, defaultdict
from pathlib import Path
from urllib.parse import quote


from analyze_director import grenade_coverage, grenade_person_context_visible, read_trace as parse_trace
from review_motion import pair_frames


VECTOR = re.compile(r"\((-?[\d.]+),(-?[\d.]+),(-?[\d.]+)\)")
LOCAL_SHOTS = {"1", "2", "4", "6"}
DETAIL_SHOTS = {"1", "2", "6"}
LENS_V1_ENVELOPE = {
    "reveal": (1., 5.), "push": (1.2, 6.), "run": (3.2, 10.),
    "lift": (1.8, 6.), "district": (3.6, 12.), "join": (2.6, 10.),
}


def number(row: dict[str, str], key: str, default: float = 0.0) -> float:
    try:
        return float(row[key])
    except (KeyError, TypeError, ValueError):
        return default


def integer(row: dict[str, str], key: str, default: int = -1) -> int:
    try:
        return int(row[key])
    except (KeyError, TypeError, ValueError):
        return default


def vector(row: dict[str, str], key: str) -> tuple[float, float, float]:
    value = row.get(key, "(0,0,0)")
    match = VECTOR.fullmatch(value)
    return tuple(float(item) for item in match.groups()) if match else (0.0, 0.0, 0.0)


def length(value: tuple[float, float, float]) -> float:
    return math.sqrt(sum(item * item for item in value))


def dot(a: tuple[float, float, float], b: tuple[float, float, float]) -> float:
    return sum(left * right for left, right in zip(a, b))


def percentile(values: list[float], fraction: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    position = (len(ordered) - 1) * fraction
    lower = int(position)
    upper = min(lower + 1, len(ordered) - 1)
    return ordered[lower] + (ordered[upper] - ordered[lower]) * (position - lower)


def timed_rows(records: dict[str, list[dict[str, str]]]) -> list[dict[str, str]]:
    # Camera rows are synchronous. Sorting by battle time would splice
    # different rounds together and destroy the order when the clock stops.
    rows = [row for row in records.get("camera", []) if number(row, "dt") > 0]
    if any(number(a, "t") > number(b, "t") for a, b in zip(rows, rows[1:])):
        raise ValueError("战斗时钟重置，请每份日志只记录一局")
    return rows


def neighbors(left, right):
    if not left:
        return False
    if "engineframe" in left and "engineframe" in right:
        return integer(right, "engineframe") == integer(left, "engineframe") + 1
    return 0 <= number(right, "t") - number(left, "t") <= number(right, "dt") + .017


def adjacent(left, right):
    return right.get("cut") != "1" and neighbors(left, right)


def subjects(row):
    return {integer(row, k) for k in ("primary", "secondary")} - {-1}


def visible_people(row):
    # The launcher can be far behind the camera during flight. A shared
    # story ID alone does not give the viewer a visible point of reference.
    return {integer(row, name) for name, field in (("primary", "pvis"), ("secondary", "svis"))
            if integer(row, name) >= 0 and row.get(field) == "1"}


def subject_acquisition(camera):
    """Time from a cut to the first sustained visible view of its protagonist."""
    entries = []
    for i, first in enumerate(camera):
        actor = integer(first, "primary")
        if (first.get("cut") != "1" or not i or not neighbors(camera[i-1], first)
                or first.get("shot") not in LOCAL_SHOTS or actor < 0 or "pvis" not in first):
            continue
        elapsed = streak = 0.
        acquired = False
        for j in range(i, len(camera)):
            row = camera[j]
            if ((j > i and not adjacent(camera[j-1], row)) or integer(row, "primary") != actor
                    or row.get("stage", "0") not in {"0", "1"} or "pvis" not in row):
                break
            dt = number(row, "dt")
            elapsed += dt
            streak = streak + dt if row["pvis"] == "1" else 0.
            if streak >= .20 - .0001:
                acquired = True
                break
        # A truncated span cannot establish how long visibility would take.
        if elapsed < .20 - .0001:
            continue
        entries.append(dict(t=number(first, "t"), seq=first.get("seq"), shot=first.get("shot"),
                            primary=actor, acquired=acquired,
                            duration=round(elapsed - streak if acquired else elapsed, 3)))
    return entries


def eye_jump(a, b):
    """Distance in screen widths of a shared, visible protagonist at a cut."""
    if a.get("stage", "0") not in {"0", "1"} or b.get("stage", "0") not in {"0", "1"}:
        return None
    for actor in (integer(b, "primary"), integer(a, "primary")):
        if actor < 0 or actor not in subjects(a) & subjects(b):
            continue
        x = "p" if integer(a, "primary") == actor else "s"
        y = "p" if integer(b, "primary") == actor else "s"
        if a.get(x + "vis") == b.get(y + "vis") == "1":
            return round(.5 * math.hypot(number(a, x+"x") - number(b, y+"x"),
                                         (number(a, x+"y") - number(b, y+"y")) / max(.1, number(b, "aspect", 16/9))), 3)
    return None


def edit_review(records, camera):
    # A story can change without changing angle. A rocket can also cut
    # twice while keeping the same story ID. Only cut=1 starts a new take.
    shots = defaultdict(list)
    for shot in records.get("shot", []):
        if "seq" in shot:
            shots[shot["seq"]].append(shot)
    plans = {(row["seq"], round(number(row, "t"), 4)): row for row in records.get("plan", [])
             if "seq" in row and row.get("shadow") == "0" and row.get("cut") == "1"}
    clocks = {(row["engineframe"], row["seq"]): number(row, "now") for row in records.get("evidence", [])
              if row.get("shadow") == "0" and "now" in row and "engineframe" in row and "seq" in row}
    edits, ranges, takes = [], [], []
    cut_times = []
    previous = None
    elapsed = 0.
    segment = 0
    for index, row in enumerate(camera):
        # A return from player control starts a new observation. The duration
        # and subject of the missing footage cannot be inferred.
        if previous is not None and not neighbors(previous, row):
            previous = None
            segment += 1
        seq = row.get("seq", "?")
        new_beat = previous is None or seq != previous.get("seq")
        cut = row.get("cut") == "1" and previous is not None
        if cut:
            cut_times.append((index, elapsed, clocks.get((row.get("engineframe"), seq))))
        if new_beat or cut:
            entered = number(row, "t")
            shot = next((item for item in reversed(shots.get(seq, [])) if number(item, "t") <= entered + .0051), {})
            plan = plans.get((seq, round(entered, 4)))
            if plan:
                shot = next((item for item in shots.get(seq, []) if item.get("plan_id") == plan.get("plan_id")), {})
            transition = "cut" if cut else shot.get("transition", "unknown")
            reason = shot.get("reason", "unknown") if new_beat else (
                "flight_angle" if row.get("stage") == "2" else
                "impact_angle" if row.get("stage") == "3" else "internal_cut")
            start = number(row, "t")
            if plan:
                reason = plan["reason"]
            if previous is not None:
                shared = subjects(previous) & subjects(row)
                edits.append(dict(
                    t=round(start, 4), offset=round(elapsed, 4), segment=segment,
                    from_seq=previous.get("seq"), to_seq=seq,
                    from_shot=previous.get("shot"), to_shot=row.get("shot"),
                    reason=reason, transition=transition, hard_cut=cut,
                    quick=integer(row, "quick", 0) > 0, reframe=reason == "editorial_reframe",
                    urgent=shot.get("urgent") == "1", major=shot.get("major") == "1",
                    axis_flip=new_beat and len(shared) == 2 and shot.get("axisflip") == "1",
                    same_primary=integer(row, "primary") in shared and
                                 row.get("primary") == previous.get("primary"),
                    same_exchange=bool(shared),
                    shared_visible=sorted(visible_people(previous) & visible_people(row)),
                    eye_shift_widths=eye_jump(previous, row) if cut else None,
                    seconds_from_previous_edit=round(ranges[-1]["duration"], 4),
                    seconds_from_previous_cut=round(takes[-1]["duration"], 4),
                    anchor_hop_cm=round(number(shot, "anchorhop", -1)),
                    transition_seconds=number(shot, "seconds") if new_beat and not cut else 0.))
            if previous is None or cut:
                takes.append(dict(start=start, offset=elapsed, duration=0., sequences=[]))
            takes[-1]["sequences"].append(seq)
            ranges.append(dict(sequence=seq, start=start, offset=elapsed, duration=0.,
                               shot=row.get("shot"), stage=row.get("stage"),
                               primary=row.get("primary"), secondary=row.get("secondary"),
                               reason=reason, transition=transition, hard_cut=cut))
        dt = number(row, "dt")
        takes[-1]["duration"] += dt
        ranges[-1]["duration"] += dt
        ranges[-1]["end"] = number(row, "t") + dt
        elapsed += dt
        previous = row

    cuts = [edit for edit in edits if edit["hard_cut"]]
    clumps = []
    rapid_triplets = unrelated_triplets = 0
    for i in range(2, len(cuts)):
        first, last = cuts[i-2], cuts[i]
        start_index, start_elapsed, start_clock = cut_times[i-2]
        end_index, end_elapsed, end_clock = cut_times[i]
        interval = end_elapsed - start_elapsed
        precision = max(.00001, (end_index - start_index) * .0000005)
        if start_clock is not None and end_clock is not None:
            interval = end_clock - start_clock
            precision = .00001
        if last["segment"] != first["segment"] or interval >= 5. - precision - 1e-9:
            continue
        rapid_triplets += 1
        if not all(e["same_exchange"] for e in cuts[i-2:i+1]):
            unrelated_triplets += 1
        if clumps and first["offset"] <= clumps[-1]["end_offset"]:
            clumps[-1].update(end_offset=last["offset"], end=last["t"])
            clumps[-1]["count"] += 1
        else:
            clumps.append(dict(t=first["t"], offset=first["offset"], count=3,
                               end=last["t"], end_offset=last["offset"]))
    # Last take is censored by the recording. Count short ordinary cuts
    # separately from deliberately matched action and projectile cutaways.
    intervals = [e["seconds_from_previous_cut"] for e in cuts]
    short = [e for e in cuts if e["seconds_from_previous_cut"] < 2.399 and
             not (e["major"] or e["quick"]) and e["reason"] not in {
                 "throw_preparation", "urgent_event", "action_timing_cut",
                 "flight_angle", "impact_angle", "exit_on_action", "subject_lost_cut"}]
    related = sum(e["same_exchange"] for e in cuts)
    acquisition = subject_acquisition(camera)
    return dict(visible_bridges=sum(bool(e["shared_visible"]) for e in cuts),
                acquisition=acquisition,
                delayed_acquisition=[x for x in acquisition if x["duration"] >= .35 or not x["acquired"]],
                shot_count=len(shots), hard_cut_count=len(cuts), segments=segment+1,
                unrelated_triplets=unrelated_triplets,
                reframe_count=sum(e["reframe"] for e in edits),
                reframe_cuts=[e for e in cuts if e["reframe"]],
                screen_axis_crossings=[e for e in edits if e["axis_flip"]],
                eye_jumps=[e for e in cuts if (e["eye_shift_widths"] or 0) >= .4],
                related_subject_edits=related,
                related_subject_edit_percent=round(100*related/max(1,len(cuts)),1),
                hard_cuts_per_minute=round(60*len(cuts)/max(.001, elapsed), 2),
                ranges=ranges, takes=takes, edits=edits, cut_clumps=clumps, rapid_triplets=rapid_triplets,
                short_attention_edits=short,
                median_edit_interval=round(statistics.median(intervals or [0.]), 3))


def duration(rows):
    return sum(number(row, "dt") for row in rows)


def percent(part, total):
    return round(100 * part / total, 1) if total else None


def occurrences(camera, matches, minimum, *, same_action=False):
    """Maximal runs. Never stitch across dropped frames, cuts or a new subject."""
    run, result = [], []

    def finish():
        seconds = duration(run)
        if run and seconds + .0001 >= minimum:
            a = run[0]
            item = dict(t=number(a, "t"), duration=round(seconds, 3), seq=a.get("seq"),
                        shot=a.get("shot"), stage=a.get("stage"), primary=a.get("primary"),
                        action=a.get("action"))
            points = [(number(row, "px"), number(row, "py")) for row in run if row.get("pfr") == "1"]
            if points:
                item["peak_edge"] = max(max(abs(x), abs(y)) for x, y in points)
                item["subject_spread"] = round(max(max(axis)-min(axis) for axis in zip(*points)), 3)
            if a.get("stage") == "2":
                item["key"] = a.get("key")
                item["payload"] = "rpg" if a.get("ordrocket") == "1" else "frag"
            if same_action and a.get("single") == "0" and integer(a, "secondary") >= 0:
                partner = [(number(r, "sx"), number(r, "sy")) for r in run if
                           r.get("svis") == "1" and r.get("secondary") == a["secondary"] and
                           "sx" in r and "sy" in r]
                if any(r.get("svis") == "1" and r.get("partner_fire") == "1" and
                       r.get("secondary") == a["secondary"] for r in run):
                    item["partner_fire"] = True
                if len(partner) >= 2:
                    item["partner_spread"] = round(max(max(v)-min(v) for v in zip(*partner)), 3)
            result.append(item)
        run.clear()

    for row in camera:
        match = matches(row)
        if run and (not match or not adjacent(run[-1], row) or
                    row.get("primary") != run[-1].get("primary") or
                    (row.get("stage") == "2" and row.get("key") != run[-1].get("key")) or
                    (same_action and row.get("action") != run[-1].get("action"))):
            finish()
        if match:
            run.append(row)
    finish()
    return result


def motion_review(camera):
    speed_jumps, angular_jumps, reversals, speeds, yaws = [], [], [], [], []
    previous = None
    last_continuous = False
    for row in camera:
        continuous = adjacent(previous, row)
        if continuous:
            speeds.append(number(row, "speed"))
            yaws.append(number(row, "yawrate"))
        # A reported cut frame has a synthetic zero velocity. We need three
        # consecutive poses before comparing the two observed velocities.
        if continuous and last_continuous:
            at = dict(t=number(row, "t"), seq=row.get("seq"), shot=row.get("shot"),
                      phase=row.get("phase"))
            a, b = vector(previous, "vel"), vector(row, "vel")
            change = math.dist(a, b) if "vel" in row and "vel" in previous else abs(
                number(row, "speed") - number(previous, "speed"))
            turn = math.hypot(*(number(row, k)-number(previous, k) for k in ("yawvel", "pitchvel")))
            interval = .5 * (number(row, "dt") + number(previous, "dt"))
            if change > max(180., 7800 * interval):
                speed_jumps.append(dict(at, speed_change_cm_s=round(change),
                                        before=round(number(previous, "speed")), after=round(number(row, "speed"))))
            if turn > max(7., 420 * interval):
                angular_jumps.append(dict(at, turn_change_deg_s=round(turn, 2)))
            if min(length(a), length(b)) > 100. and dot(a, b) < -.25 * length(a) * length(b):
                reversals.append(dict(at, from_speed_cm_s=round(length(a)), to_speed_cm_s=round(length(b))))
        previous, last_continuous = row, continuous

    def quiet(r):
        return (r.get("phase") == "hold" and integer(r, "quick", 0) == 0 and
                number(r, "speed") < 35 and max(number(r, "yawrate"), number(r, "pitchrate")) < .45)

    stationary = occurrences(camera, quiet, 1.4)
    # A still camera over a moving actor, aid, a reload, or a burst can be
    # informative. Flag only prolonged holds on an unchanged passive action.
    passive = occurrences(camera, lambda r: quiet(r) and r.get("shot") in DETAIL_SHOTS and
                          r.get("action") in {"16", "17", "18", "19"} and r.get("pvis") == "1",
                          2.4, same_action=True)
    def summary(samples):
        return dict(p50=round(percentile(samples, .5), 2), p95=round(percentile(samples, .95), 2),
                    max=round(max(samples, default=0.), 2))

    return dict(samples=len(camera), continuous_samples=len(speeds), speed_cm_s=summary(speeds),
                yaw_deg_s=summary(yaws), speed_jumps=speed_jumps, angular_jumps=angular_jumps,
                reversals=reversals, stationary_runs=stationary,
                quiet_holds=[s for s in passive if s.get("subject_spread", 1.) <= .12])


def composition_review(camera):
    stable = [r for r in camera if r.get("phase") not in {"transition", "blocked"}]
    measured = [r for r in stable if "comp" in r]
    local = [r for r in measured if r.get("shot") in LOCAL_SHOTS]

    def local_subject(r):
        return (r.get("shot") in LOCAL_SHOTS and integer(r, "primary") >= 0 and
                r.get("phase") != "blocked" and integer(r, "fallen") < 0)

    def paired(r):
        return (local_subject(r) and r.get("single") == "0" and integer(r, "secondary") >= 0
                and r.get("shot") in {"1", "2", "4"})

    def edge(r):
        return (local_subject(r) and r.get("pfr") == "1" and
                max(abs(number(r, "px")), abs(number(r, "py"))) >= .8)

    pairs = [r for r in local if paired(r)]
    def fraction(rows, key):
        return percent(duration(r for r in rows if r.get(key) == "1"), duration(rows)) if rows else 0.

    return dict(stable_samples=len(stable),
                composition_visible_percent=fraction(measured, "comp") if measured else None,
                focus_visible_percent=fraction(measured, "focusvis"),
                local_composition_visible_percent=fraction(local, "comp") if local else None,
                local_primary_visible_percent=fraction(local, "pvis"),
                detail_seconds=round(duration(r for r in measured if r.get("shot") in DETAIL_SHOTS), 3),
                global_seconds=round(duration(r for r in measured if r.get("shot") in {"0", "5"}), 3),
                empty_or_lost_seconds=round(duration(
                    r for r in measured if r.get("comp") == "0"), 3),
                edge_subject_percent=percent(duration(r for r in local if edge(r)), duration(local)),
                paired_samples=len(pairs),
                occluded_secondary_samples=sum(r.get("slos") == "0" for r in pairs),
                occluded_primary_samples=sum(r.get("plos") == "0" for r in local),
                composition_losses=occurrences(camera, lambda r: r.get("comp") == "0" and
                    r.get("phase") not in {"transition", "blocked"}, .35),
                near_edges=occurrences(camera, edge, .2),
                out_of_frame=occurrences(camera, lambda r: local_subject(r) and r.get("pfr") == "0", .2),
                obscured=occurrences(camera, lambda r: local_subject(r) and r.get("pfr") == "1" and
                    r.get("plos") == "0", .35),
                partner_losses=occurrences(camera, lambda r: paired(r) and r.get("svis") == "0" and
                    r.get("phase") == "hold", .55))


def projected_width(row, span_cm):
    """Projected size of a camera-facing span as a fraction of the screen width."""
    # Recover optical depth from the radial range and the projected point.
    fov, distance = number(row, "fov"), number(row, "orddist")
    aspect = number(row, "aspect", 16 / 9)
    x, y = number(row, "ordx", math.nan), number(row, "ordy", math.nan)
    if not (0 < fov < 180 and distance > 0 and aspect > 0 and
            abs(x) <= 1 and abs(y) <= 1 and math.isfinite(distance) and math.isfinite(aspect)):
        return None
    half = math.tan(math.radians(fov / 2))
    depth = distance / math.hypot(1, x * half, y * half / aspect)
    return span_cm / (2 * depth * half) if depth * half > 0 else None


def projected_diameter(row):
    """Collision diameter at 1280 px, excluding the visual flare and trail."""
    if row.get("shot") != "3" or row.get("stage") != "2" or row.get("ordvis") != "1":
        return None
    # CombatOrdnance.h, FCombatThrow::Radius. Smoke is not filmed.
    radius = {"1": 5.8, "0": 4.1}.get(row.get("ordrocket"))
    if radius is None:
        return None
    width = projected_width(row, radius * 2)
    return width * 1280 if width is not None else None


def narrative_review(camera):
    """Keep cut evidence separate from story tags, gaps and wide interludes."""
    episodes = {}
    previous = None
    cut_count = same_thread_cuts = thread_switches = segment = 0
    linked_visible = visible_known = 0
    context_seconds = 0.
    for row in camera:
        if previous is not None and not neighbors(previous, row):
            previous = None
            segment += 1
        thread = integer(row, "thread", 0)
        if row.get("shot") in {"0", "5"}:
            context_seconds += number(row, "dt")
            previous = row
            continue
        if thread <= 0:
            previous = None
            segment += 1
            continue
        item = episodes.setdefault((segment, thread), {
            "segment": segment, "thread": thread, "start": number(row, "t"),
            "seconds": 0.0, "frames": 0, "intents": defaultdict(float),
            "beats": defaultdict(float), "subjects": set(), "shots": set(),
            "cuts": 0,
        })
        dt = number(row, "dt")
        item["end"] = number(row, "t") + dt
        item["seconds"] += dt
        item["frames"] += 1
        item["intents"][row.get("intent", "unknown")] += dt
        item["beats"][row.get("beat", "unknown")] += dt
        item["subjects"].update(subjects(row))
        item["shots"].add(row.get("shot", "?"))
        if (previous is not None and row.get("cut") == "1"
                and previous.get("shot") not in {"0", "5"}):
            item["cuts"] += 1
            cut_count += 1
            if thread == integer(previous, "thread"):
                same_thread_cuts += 1
                if all("pvis" in r and "svis" in r for r in (previous, row)):
                    visible_known += 1
                    linked_visible += bool(visible_people(previous) & visible_people(row))
            else:
                thread_switches += 1
        previous = row

    ordered = []
    for item in episodes.values():
        ordered.append({
            "segment": item["segment"], "thread": item["thread"], "start": round(item["start"], 3),
            "end": round(item["end"], 3), "seconds": round(item["seconds"], 3),
            "frames": item["frames"], "intents": dict(sorted(item["intents"].items())),
            "beats": dict(sorted(item["beats"].items())),
            "subjects": sorted(item["subjects"]), "shots": sorted(item["shots"]),
            "cuts": item["cuts"],
        })
    durations = [item["seconds"] for item in ordered]
    return {
        "thread_count": len(ordered), "thread_switches": thread_switches,
        "comparable_cuts": cut_count, "context_seconds": round(context_seconds, 3),
        "same_thread_cuts": same_thread_cuts, "same_thread_visibility_samples": visible_known,
        "same_thread_visible_bridges": linked_visible if visible_known else None,
        "same_thread_cut_rate_percent": round(100 * same_thread_cuts / cut_count, 1) if cut_count else None,
        "thread_duration_p50_seconds": round(percentile(durations, .5), 3) if durations else 0.0,
        "episodes": ordered,
    }


def flight_handoffs(camera):
    """Compare consecutive camera angles during a single tracked flight."""
    handoffs = []
    last_visible = previous = None
    hidden = 0.
    for row in camera:
        if row.get("shot") != "3" or row.get("stage") != "2" or not row.get("key"):
            previous = None
            continue
        same = neighbors(previous, row) and previous.get("key") == row["key"]
        if not same:
            last_visible, hidden = None, 0.
        visible = {"0": False, "1": True}.get(row.get("ordvis"))
        if same and row.get("cut") == "1":
            shift = None
            if visible and last_visible is not None and hidden is not None and hidden <= .1501:
                aspect = number(row, "aspect", 16 / 9)
                before = number(last_visible, "aspect", 16 / 9)
                coords = [number(r, k, math.nan) for r in (row, last_visible) for k in ("ordx", "ordy")]
                if (all(abs(v) <= 1 for v in coords) and aspect > 0 and math.isfinite(aspect)
                        and math.isclose(aspect, before, rel_tol=.001)):
                    x, y, prev_x, prev_y = coords
                    shift = round(.5 * math.hypot(x - prev_x, (y - prev_y) / aspect), 4)
            handoffs.append(dict(t=number(row, "t"), seq=row.get("seq"), key=row["key"],
                                 payload={"1": "rpg", "0": "frag"}.get(row.get("ordrocket")),
                                 hidden_before_seconds=None if hidden is None else round(hidden, 4),
                                 entry_visible=visible, projectile_shift_widths=shift))
            last_visible, hidden = None, 0.
        if visible:
            last_visible, hidden = row, 0.
        elif visible is None:
            last_visible, hidden = None, None
        elif hidden is not None:
            hidden += number(row, "dt")
        previous = row
    return handoffs


def victim_ids(row, field):
    mask = integer(row, field)
    if mask < 0:
        return None
    return [index for index in range(32) if mask & (1 << index)]


def impact_review(records, camera, payloads):
    """Measure the applied view at each confirmed impact, including an early hit."""
    proof = {row["engineframe"]: row for row in records.get("evidence", [])
             if row.get("shadow") == "0" and "engineframe" in row}
    outcomes = {row["event_uid"]: row for row in records.get("predicted_vs_observed", [])
                if row.get("shadow") == "0" and row.get("payload") in {"rpg", "frag"} and row.get("event_uid")}
    first = {}
    for index, frame in enumerate(camera):
        if frame.get("shot") == "3" and frame.get("stage") == "3" and frame.get("key"):
            first.setdefault(frame["key"], index)
    result = []
    seen = set()
    for event in records.get("impact", []):
        key = event.get("key")
        if not key or key in seen:
            continue
        seen.add(key)
        t = number(event, "t")
        victim = integer(event, "victim")
        uid = event.get("event_uid")
        outcome = outcomes.get(uid, {})
        item = dict(t=t, key=key, payload=payloads.get(key), victim=victim, primary=event.get("primary"),
                    event_uid=uid, aimed=integer(event, "aimed"), affected_ids=victim_ids(event, "affected"),
                    observed_ids=victim_ids(outcome, "observed_victims"),
                    impact_cut=event.get("cut") == "1", scale_percent=None, burst_visible=None,
                    victim_visible_percent=None, victim_readable=None, observed_seconds=0.)
        result.append(item)
        if key not in first:
            continue
        start = first[key]
        frame = camera[start]
        if abs(number(frame, "t") - t) > number(frame, "dt") + .02:
            continue
        item["t"], item["seq"] = number(frame, "t"), frame.get("seq")
        scale = projected_width(frame, 180.)
        if scale is not None:
            item["scale_percent"] = round(100 * scale, 3)
        item["burst_visible"] = {"0": False, "1": True}.get(frame.get("burstvis"))
        if not 0 <= victim < 32:
            continue
        visible = elapsed = streak = longest = 0.
        outcome_read = None
        for i in range(start, len(camera)):
            r = camera[i]
            if (r.get("key") != key or r.get("shot") != "3" or r.get("stage") != "3"
                    or integer(r, "secondary") != victim or r.get("svis") not in {"0", "1"}
                    or (i > start and not adjacent(camera[i - 1], r))):
                break
            if uid:
                sample = proof.get(r.get("engineframe"), {})
                if sample.get("event_uid") != uid or "observed_victims" not in sample:
                    break
                outcome_read = bool(outcome_read or integer(sample, "observed_victims", 0) & (1 << victim))
            elif r.get("outcome_read") in {"0", "1"}:
                outcome_read = bool(outcome_read or r["outcome_read"] == "1")
            step = min(number(r, "dt"), .6 - elapsed)
            elapsed += step
            if r["svis"] == "1":
                streak += step
                visible += step
                longest = max(longest, streak)
            else:
                streak = 0.
            if elapsed >= .5999:
                break
        item["observed_seconds"] = round(elapsed, 4)
        item["victim_visible_percent"] = percent(visible, elapsed)
        read = longest >= .1999 if outcome_read is None else outcome_read
        if read or elapsed >= .5999:
            item["victim_readable"] = read
    return result


def camera_chain(frames, actor, released):
    lead = 0.
    previous = None
    last_ready = None
    for row in reversed(frames):
        if number(row, "t") >= released - .001:
            continue
        if (row.get("stage") != "1" or integer(row, "primary") != actor or row.get("pvis") != "1" or
                number(row, "dt") <= 0 or number(row, "dt") >= .15):
            break
        if previous is None:
            if released - number(row, "t") > .12:
                break
            last_ready = row
        elif not adjacent(row, previous) or row.get("seq") != previous.get("seq"):
            break
        lead += min(.0834, number(row, "dt"))
        previous = row
        if row.get("cut") == "1":
            break
    continuous = last_ready is not None
    visible = burst = False
    previous = last_ready
    for row in frames:
        if number(row, "t") < released - .001:
            continue
        if not neighbors(previous, row) or not 0 < number(row, "dt") < .15:
            continuous = False
        if row.get("stage") == "3":
            burst = row.get("burstvis") == "1"
            break
        if row.get("stage") == "2" and row.get("ordvis") == "1":
            visible = True
        previous = row
    return dict(lead_seconds=round(lead, 4), camera_flight=visible, camera_burst=burst,
                camera_chain=lead >= .28 - 1e-5 and continuous and visible and burst)


def event_review(records, camera):
    # Incoming grenades may be seen from the receiving end. Group by story
    # key, so a good impact cannot complete somebody else's missed launch.
    payloads = {r["key"]: r["payload"] for tag in ("flight", "release_in_frame")
                for r in records.get(tag, []) if "key" in r and "payload" in r}
    flights = defaultdict(list)
    takes = defaultdict(list)
    for r in camera:
        if r.get("shot") == "3" and "key" in r:
            takes[r["key"]].append(r)
        if r.get("stage") == "2" and r.get("shot") == "3" and "key" in r:
            flights[r["key"]].append(r)
            if r.get("ordrocket") in {"0", "1"}:
                payloads.setdefault(r["key"], "rpg" if r["ordrocket"] == "1" else "frag")
    actual = Counter(r.get("payload") for r in records.get("combat", []))
    releases = {r["key"] for r in records.get("release_in_frame", []) if r.get("visible") == "1" and "key" in r}
    entered = {r["key"] for r in records.get("flight", []) if "key" in r}
    visible = {r["key"] for r in records.get("flight", []) if r.get("visible") == "1" and "key" in r}
    impacts = {r["key"] for r in records.get("impact", []) if "key" in r and
               (r.get("visible") == "1" or r.get("arrivalvis" if r.get("cut") == "1" else "lensvis") == "1")}
    fallback = {r["key"] for r in camera if r.get("rocket_fallback") == "1" and "key" in r}
    fallback.update(r["key"] for r in records.get("rocket_track_fallback", []) if "key" in r)
    def coverage(kind):
        keys = {key for key, value in payloads.items() if value == kind}
        frames = [r for key in keys for r in flights[key]]
        seen = visible | {r["key"] for r in frames if r.get("ordvis") == "1"}
        context_frames = [r for r in frames if kind == "frag" and grenade_person_context_visible(r)]
        context_keys = {r["key"] for r in context_frames}
        readable = ({key for key in keys if grenade_coverage(flights[key])["readable_flight"]}
                    if kind == "frag" else seen)
        measured = [(row, size) for row in frames if (size := projected_diameter(row)) is not None]
        measured_seconds = duration(row for row, _ in measured)
        tiny_seconds = duration(row for row, size in measured if size < 1.)
        return dict(scale_samples=len(measured), scale_seconds=round(measured_seconds, 4),
                    subpixel_seconds=round(tiny_seconds, 4),
                    subpixel_percent=percent(tiny_seconds, measured_seconds),
                    combat_releases=actual[kind] if records.get("combat") else None,
                    visible_releases=len(keys & releases), flight_events=len(keys & (entered | set(flights))),
                    visible_flights=len(keys & seen), visible_impacts=len(keys & impacts),
                    context_visible_flights=len(keys & context_keys),
                    context_samples=len(context_frames), context_seconds=round(duration(context_frames), 4),
                    readable_flights=len(keys & readable),
                    complete=len(keys & releases & (readable if kind == "frag" else seen) & impacts),
                    visible_percent=percent(duration(r for r in frames if r.get("ordvis") == "1"), duration(frames)),
                    fallback_events=len(keys & fallback))

    # Relate each real launch to its own story by payload, shooter and
    # simulation time. Never match a later projectile by shooter alone.
    # The preparation window describes concurrent camera activity only.
    filmed = list(records.get("release_in_frame", []))
    tagged = defaultdict(list)
    for index, frame in enumerate(camera):
        if frame.get("frame_tag") and "engineframe" in frame and "t" in frame:
            tagged[frame["frame_tag"]].append((index, frame))
    seen = visible | {r["key"] for rows in flights.values() for r in rows if r.get("ordvis") == "1"}
    launches = []
    windups = defaultdict(list)
    for row in records.get("proposal", []):
        if row.get("shadow") == "0" and row.get("choice") == "cut" and row.get("event") in ("fragReady", "rpgReady"):
            windups[row.get("question_id")].append(row)
    outcomes = [row for row in records.get("predicted_vs_observed", []) if row.get("shadow") == "0" and
                row.get("cancel") != "1" and number(row, "release", -1.) >= 0]
    for launch in records.get("combat", []):
        kind = launch.get("payload")
        if kind not in {"rpg", "frag"}:
            continue
        t = number(launch, "t")
        actor = integer(launch, "primary")
        same_tick = [(index, frame) for index, frame in tagged.get(launch.get("frame_tag"), [])
                     if abs(number(frame, "t") - t) <= .26]
        sample, view = same_tick[0] if len(same_tick) == 1 else (None, {})
        matching = [row for row in filmed if actor >= 0 and integer(row, "primary") == actor and
                    row.get("payload") == kind and abs(number(row, "t")-t) <= .006]
        key = matching[0].get("key") if len(matching) == 1 else None
        if key:
            filmed.remove(matching[0])
        ended = [row for row in outcomes if actor >= 0 and integer(row, "source") == actor and
                 row.get("payload") == kind and abs(number(row, "release") - t) <= .006]
        outcome = ended[0] if len(ended) == 1 else {}
        uid = outcome.get("event_uid")
        if not uid and len(matching) == 1:
            uid = matching[0].get("event_uid")
        votes = Counter(row.get("reject", "unknown") for row in windups.get(uid, []) if uid)
        subject_frames = takes.get(key, []) if key else []
        before = [row for row in camera if t-.85 <= number(row, "t") < t-.28]
        if not before:
            context = "没有准备期记录"
        elif any(row.get("stage") in {"2", "3"} for row in before):
            context = "另一发弹体或爆炸"
        elif any(row.get("shot") == "4" for row in before):
            context = "救援"
        elif any(row.get("stage") == "1" for row in before):
            context = "投掷准备"
        elif all(row.get("phase") == "transition" for row in before):
            context = "连续运镜"
        elif any(row.get("cut") == "1" and t-2.45 < number(row, "t") < t for row in camera):
            context = "刚切换机位"
        else:
            context = "普通留镜"
        launches.append(dict(t=t, primary=actor, payload=kind, key=key, event_uid=uid,
                             release_sample=sample, release_engineframe=view.get("engineframe"),
                             release_camera_t=number(view, "t") if view else None,
                             aimed=integer(outcome, "aimed"), affected_ids=victim_ids(outcome, "affected"),
                             observed_ids=victim_ids(outcome, "observed_victims"),
                             windup_cuts=dict(votes), **camera_chain(subject_frames, actor, t),
                             release_visible=key in releases, flight_visible=key in seen,
                             impact_visible=key in impacts, context=context))

    def counts(kind):
        rows = [launch for launch in launches if launch["payload"] == kind]
        return dict(**coverage(kind), camera_leads=sum(row["lead_seconds"] >= .28 for row in rows),
                    camera_chains=sum(row["camera_chain"] for row in rows))

    small = occurrences(camera, lambda r: (diameter := projected_diameter(r)) is not None and
                        diameter < 1., .2)
    handoffs = flight_handoffs(camera)
    hits = impact_review(records, camera, payloads)
    return dict(rpg=counts("rpg"), frag=counts("frag"), launches=launches, small_projectiles=small,
                impacts=hits,
                distant_hits=[h for h in hits if h["victim"] >= 0 and h["scale_percent"] is not None
                              and h["scale_percent"] < 3.],
                hidden_victims=[h for h in hits if h["victim_readable"] is False],
                handoffs=handoffs,
                handoff_jumps=[h for h in handoffs if (h["projectile_shift_widths"] or 0.) >= .4],
                flight_losses=occurrences(camera, lambda r: r.get("stage") == "2" and
                    r.get("shot") == "3" and r.get("ordvis") == "0" and
                    not grenade_person_context_visible(r), .15))


# Each finding has a time, not just a count. Times are simulation seconds.
ISSUES = (
    ("cut_clump", "cut_clumps", "warn", "五秒内至少三次直切"),
    ("short_attention", "short_attention_edits", "info", "普通切镜间隔过短"),
    ("reframe_cut", "reframe_cuts", "warn", "同主体换构图意外直切"),
    ("screen_axis_crossing", "screen_axis_crossings", "warn", "同一对战者跨越交火轴"),
    ("eye_jump", "eye_jumps", "info", "同角色视线落点跳动超过画宽四成"),
    ("acquisition", "delayed_acquisition", "warn", "切入后主角未持续可见"),
    ("stale_hold", "quiet_holds", "info", "静止人物长时间没有新动作"),
    ("speed_jump", "speed_jumps", "warn", "连续运镜速度突变"),
    ("angular_jump", "angular_jumps", "warn", "转速突变"),
    ("reversal", "reversals", "warn", "连续运镜急反向"),
    ("composition_loss", "composition_losses", "info", "构图连续失效"),
    ("edge", "near_edges", "info", "主角持续贴边"),
    ("offscreen", "out_of_frame", "warn", "主角持续出画"),
    ("occlusion", "obscured", "warn", "主角持续被遮挡"),
    ("pair", "partner_losses", "info", "双人镜头副主体不可见"),
    ("distant_hit", "distant_hits", "info", "受击处 1.8 米参考宽度不足画宽 3%"),
    ("hidden_victim", "hidden_victims", "info", "命中后前 0.6 秒内受击者未连续可见 0.2 秒"),
    ("projectile", "flight_losses", "warn", "RPG 弹体不可见，或手雷与相关人物上下文均不可见"),
    ("handoff_jump", "handoff_jumps", "info", "飞行交接时弹体位置变化达到画宽四成"),
    ("small_projectile", "small_projectiles", "info", "弹体估计直径不足 1 像素，复看尾迹与落点"),
)


def build_findings(*groups):
    findings = []
    for kind, name, level, label in ISSUES:
        rows = next(g[name] for g in groups if name in g)
        for r in rows:
            message = label
            if kind == "screen_axis_crossing" and r.get("to_shot") == "4":
                message = "救援换位跨越两人连线，检查左右顺序"
            elif kind == "acquisition":
                message = "主角进入稳定可见状态用时" if r["acquired"] else "片段内主角未连续可见 0.2 秒，已观察"
                message += f" {r['duration']:.2f} 秒"
            elif kind == "cut_clump":
                message += f" · 连续 {r['count']} 切"
            elif "duration" in r:
                message += f" · {r['duration']:.2f} 秒"
            elif kind == "short_attention":
                message += f" · {r['seconds_from_previous_cut']:.2f} 秒"
            if kind == "stale_hold" and r.get("partner_fire"):
                message += " · 画内同伴有开火动作"
            if kind == "stale_hold" and r.get("partner_spread", 0.) > .12:
                message += " · 同伴位置有变化"
            findings.append(dict(level=level, kind=kind, message=message, **r))
    return sorted(findings, key=lambda x: x["t"])


def photography_review(records, camera):
    evidence = {row["engineframe"]: row for row in records.get("evidence", [])
                if row.get("shadow") == "0" and "engineframe" in row}
    if not evidence:
        return None
    plan_rows = [row for row in records.get("plan", []) if row.get("shadow") == "0"]
    moments = {(row.get("seq"), number(row, "t")): row for row in plan_rows if row.get("cut") == "1"}
    actions = Counter()
    holds = Counter()
    warnings = []
    hard = []
    lost = []
    lost_at = None
    lost_duration = rest_seconds = active_proof = 0.
    continuous_steps = 0
    acceleration_peaks = []
    jerk_peaks = []
    profile = None
    max_acceleration = 0.
    checked = set()
    previous = None
    over_limit = []
    gaps = matched = 0
    travel = readable = covered = peak = 0.
    for frame in camera:
        row = evidence.get(frame.get("engineframe"))
        if not row or row.get("seq") != frame.get("seq"):
            gaps += 1
            previous = None
            continue
        matched += 1
        step = number(frame, "dt")
        at = number(row, "t")
        now = number(row, "now", at)
        contiguous = neighbors(previous, frame)
        if not contiguous:
            hard.clear()
            lost_at = None
        if contiguous and row.get("cut") != "1" and number(row, "speed", -1.) >= 0 and 0 < step < .15:
            continuous_steps += 1
        else:
            continuous_steps = 0
            profile = None
        if row.get("motion") != "hold":
            profile = row.get("motion")
        accel_limit, jerk_limit = LENS_V1_ENVELOPE.get(profile, (4.5, math.inf))
        if continuous_steps >= 2 and number(row, "accel", -1.) >= 0:
            accel = number(row, "accel")
            max_acceleration = max(max_acceleration, accel)
            if accel > accel_limit * 1.02:
                acceleration_peaks.append(dict(t=at, sequence=row["seq"], acceleration=accel,
                                               event=row.get("event"), motion=profile, limit=accel_limit))
                warnings.append(dict(**acceleration_peaks[-1], kind="lens_acceleration", level="warn",
                                     message=f"未切镜时加速度达到 {accel:.2f} m/s²，检查轨道急停或续走"))
        if continuous_steps >= 3 and number(row, "jerk", -1.) > jerk_limit * 1.02:
            jerk = number(row, "jerk")
            jerk_peaks.append(dict(t=at, sequence=row["seq"], jerk=jerk, event=row.get("event"),
                                   motion=profile, limit=jerk_limit))
            warnings.append(dict(**jerk_peaks[-1], kind="lens_jerk", level="warn",
                                 message=f"轨道加加速度 {jerk:.2f} m/s³ 超出 {profile} 档，复查制动"))
        previous = frame
        if row.get("cut") == "1":
            lost_at = None
            plan = moments.get((row["seq"], at), {})
            if plan.get("opening") == "1":
                hard.clear()
            else:
                hard = [last for last in hard if now - last < 4.99999]
                hard.append(now)
                if len(hard) > 2:
                    reason = plan.get("safety_basis")
                    valid_recovery = plan.get("recovery") == "1" and (
                        reason == "collision" or (reason == "lost" and number(plan, "lost_before") >= .3499))
                    exception = valid_recovery or plan.get("event") == "finish"
                    over_limit.append(dict(t=at, sequence=row["seq"], exception=exception, count=len(hard),
                                           basis=reason, lost_before=number(plan, "lost_before", -1)))
                    if not exception:
                        warnings.append(dict(t=at, kind="excess_cut", level="warn", message="五秒内超过两切，无安全或结算依据"))
        motion = row.get("motion", "unknown")
        actions[motion] += step
        holds[row.get("card", "unknown")] += step
        if row.get("valid") == "1":
            readable += step
            if row.get("event") != "rest":
                active_proof += step
        if row.get("event") == "rest":
            rest_seconds += step
        affected = integer(row, "affected", 0)
        eligible = integer(row, "eligible_victims", affected)
        if integer(row, "observed_victims", 0) & ~affected or eligible & ~affected:
            key = ("false_outcome_frame", row.get("question_id", row.get("seq")))
            if key not in checked:
                checked.add(key)
                warnings.append(dict(t=at, kind="false_outcome_frame", level="warn",
                                     message="逐帧读数把实际名单外的人记为受击者"))
        if integer(row, "victim_frame", 0) & ~eligible:
            key = ("stale_outcome_frame", row.get("question_id", row.get("seq")))
            if key not in checked:
                checked.add(key)
                warnings.append(dict(t=at, kind="stale_outcome_frame", level="warn",
                                     message="当帧受击读数不属于该事件仍可确认的伤者，检查后续命中或救起"))
        if number(row, "lost") <= 0:
            lost_at = None
            covered += step
        else:
            if lost_at is None:
                lost_at = at
                lost_duration = 0.
            before = lost_duration
            lost_duration += step
            if before + 1e-6 < .35 <= lost_duration + 1e-6:
                lost.append(dict(t=lost_at, sequence=row["seq"], event=row.get("event"), card=row.get("card")))
        if row.get("cut") != "1" and number(row, "speed") >= 0:
            travel += number(row, "speed") * step
            peak = max(peak, number(row, "static_ref_flow"))
            if number(row, "rig_error") > 6. or number(row, "angle_error") > .4:
                warnings.append(dict(t=at, kind="rig_adjusted", level="warn", message="实机位姿偏离预期，核对纠障"))
    outcomes = Counter()
    for row in records.get("predicted_vs_observed", []):
        if row.get("shadow") != "0":
            continue
        observed = integer(row, "observed_victims", 0)
        if observed & ~integer(row, "affected", 0):
            warnings.append(dict(t=number(row, "t"), kind="false_outcome", level="warn", message="画面确认名单超出了实际受击者"))
        if row.get("cancel") == "1" and (row.get("visible") == "1" or row.get("flight_cut") == "1"):
            warnings.append(dict(t=number(row, "t"), kind="false_release", level="warn", message="取消的投掷被计为真实出手"))
        if row.get("selected") == "1":
            outcomes[row.get("result", "unknown")] += 1
    for item in lost:
        warnings.append(dict(**item, kind="lost_action", level="warn", message="主要动作和有效参照连续丢失超过 0.35 秒"))
    total = sum(actions.values())
    return dict(matched_frames=matched, missing_frames=gaps,
                card_seconds={key: round(value, 3) for key, value in holds.items()},
                motion_seconds={key: round(value, 3) for key, value in actions.items()},
                moving_seconds=round(total-actions["hold"]-actions["unknown"], 3),
                rest_seconds=round(rest_seconds, 3), active_proof_percent=percent(active_proof, total-rest_seconds),
                distance_m=round(travel, 3), peak_anchor_flow=round(peak, 4),
                peak_acceleration=round(max_acceleration, 4), acceleration_peaks=acceleration_peaks,
                jerk_peaks=jerk_peaks,
                proof_percent=percent(readable, total), context_percent=percent(covered, total),
                lost_actions=lost, excess_cuts=over_limit, selected_outcomes=dict(outcomes), findings=warnings)


def audit(path: Path) -> dict:
    records = parse_trace(path)
    camera = timed_rows(records)
    if not camera:
        raise ValueError(f"{path}: 没有带 dt 的 camera 记录")
    edits = edit_review(records, camera)
    motion = motion_review(camera)
    composition = composition_review(camera)
    events = event_review(records, camera)
    narrative = narrative_review(camera)
    findings = build_findings(edits, motion, composition, events)
    photography = photography_review(records, camera)
    if photography:
        findings.extend(photography["findings"])
        findings.sort(key=lambda item: item["t"])
    return {
        "file": str(path),
        "duration_seconds": round(sum(number(row, "dt") for row in camera), 3),
        "edits": edits,
        "motion": motion,
        "composition": composition,
        "events": events,
        "narrative": narrative,
        "photography": photography,
        "findings": findings,
    }


def write_csv(report, destination):
    events = [dict(item, kind="edit", level="", message=item["reason"]) for item in report["edits"]["edits"]]
    events.extend(report["findings"])
    events.extend(dict(item, kind="impact", level="", message="落点与受击者")
                  for item in report["events"]["impacts"])
    events.extend(dict(item, kind="handoff", level="", message="飞行中换机位")
                  for item in report["events"]["handoffs"])
    events.extend(dict(item, kind="launch", level="", message=item["context"])
                  for item in report["events"]["launches"])
    columns = ["kind", "t", "level", "message", "seq", "shot", "primary", "duration", "peak_edge",
               "from_seq", "to_seq", "reason", "transition", "hard_cut", "seconds_from_previous_cut",
               "eye_shift_widths", "same_exchange", "shared_visible", "acquired", "speed_change_cm_s", "turn_change_deg_s",
               "projectile_shift_widths", "hidden_before_seconds", "entry_visible",
               "victim", "impact_cut", "scale_percent", "burst_visible", "victim_visible_percent",
               "victim_readable", "observed_seconds", "partner_fire",
               "subject_spread", "partner_spread", "payload", "key", "release_visible", "flight_visible", "impact_visible", "context",
               "event_uid", "aimed", "affected_ids", "observed_ids", "windup_cuts", "lead_seconds",
               "camera_flight", "camera_burst", "camera_chain", "release_engineframe", "release_camera_t"]
    with destination.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=columns, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(sorted(events, key=lambda item: item["t"]))


def review_data(report, directory):
    trace = parse_trace(Path(report["file"]))
    images = {}
    for _, row, path in pair_frames(trace):
        if path.suffix.lower() not in {".jpg", ".jpeg", ".png"} or str(path).startswith(("//", "\\\\")):
            continue
        if path.is_file():
            try:
                images[id(row)] = quote(Path(os.path.relpath(path, directory)).as_posix())
            except ValueError:  # A report on a different Windows drive.
                images[id(row)] = path.resolve().as_uri()
    frames = []
    offset = 0.
    for r in timed_rows(trace):
        frames.append([round(offset, 5), number(r, "t"), integer(r, "seq"), integer(r, "shot"),
                       integer(r, "stage"), integer(r, "primary"), integer(r, "secondary"),
                       number(r, "speed"), number(r, "yawvel"), integer(r, "comp"), integer(r, "cut"),
                       number(r, "px"), number(r, "py"), integer(r, "pvis"),
                       number(r, "sx"), number(r, "sy"), integer(r, "svis"),
                       number(r, "ordx"), number(r, "ordy"), integer(r, "ordvis"),
                       r.get("phase"), images.get(id(r)),
                       round(size, 2) if (size := projected_diameter(r)) is not None else None,
                       integer(r, "thread", 0), r.get("intent", "unknown"), r.get("beat", "unknown")])
        offset += number(r, "dt")
    return dict(report, file=Path(report["file"]).stem, frames=frames, image_count=len(images))


def write_html(reports, destination):
    data = [review_data(r, destination.parent) for r in reports]
    payload = json.dumps(data, ensure_ascii=False, separators=(",", ":"), allow_nan=False)
    template = Path(__file__).with_name("editorial_audit.html").read_text(encoding="utf-8")
    destination.write_text(template.replace("__EDITORIAL_DATA__", payload.replace("<", "\\u003c")), encoding="utf-8")


def print_report(report: dict) -> None:
    edits = report["edits"]
    motion = report["motion"]
    composition = report["composition"]
    events = report["events"]
    def shown(value, digits=1):
        return "—" if value is None else f"{value:.{digits}f}"
    print(f"\n{report['file']}")
    if summary := report.get("photography"):
        beyond = summary["excess_cuts"]
        print(f"  摄影 v1 匹配 {summary['matched_frames']} 帧，缺 {summary['missing_frames']} 帧，"
              f"运动 {summary['moving_seconds']:.2f}s / {summary['distance_m']:.2f}m，"
              f"加速度峰值 {summary['peak_acceleration']:.2f}m/s²，超加速度 {len(summary['acceleration_peaks'])} 帧，"
              f"超加加速度 {len(summary['jerk_peaks'])} 帧，"
              f"所需事实齐全 {shown(summary['proof_percent'])}%，留镜观察 {summary['rest_seconds']:.2f}s，"
              f"非留镜时事实齐全 {shown(summary['active_proof_percent'])}%，有可读参照 {shown(summary['context_percent'])}%，"
              f"五秒超限 {len(beyond)} 次（无依据 {sum(not item['exception'] for item in beyond)} 次）")
    print(f"  时长 {report['duration_seconds']:.1f}s，切镜 {edits['hard_cut_count']} 次，"
          f"重构图 {edits['reframe_count']} 次，五秒三切 {edits['rapid_triplets']} 组，"
          f"其中含无关联切换 {edits['unrelated_triplets']} 组，每分钟切镜 {edits['hard_cuts_per_minute']:.1f} 次，"
          f"中位镜头间隔 {edits['median_edit_interval']:.2f}s")
    print(f"  直切保留可见人物 {edits['visible_bridges']}/{edits['hard_cut_count']}，"
          f"局部镜头切入待复查 {len(edits['delayed_acquisition'])}/{len(edits['acquisition'])}")
    narrative = report["narrative"]
    rate = "—" if narrative["same_thread_cut_rate_percent"] is None else f"{narrative['same_thread_cut_rate_percent']:.1f}%"
    print(f"  故事线 {narrative['thread_count']} 条，线内切换占比 {rate}，"
          f"线长中位数 {narrative['thread_duration_p50_seconds']:.1f}s")
    if narrative["same_thread_visibility_samples"]:
        print(f"  线内直切保留可见人物 {narrative['same_thread_visible_bridges']}/"
              f"{narrative['same_thread_visibility_samples']}")
    print(f"  构图有效 {shown(composition['composition_visible_percent'])}%，"
          f"局部有效 {shown(composition['local_composition_visible_percent'])}%，"
          f"细节 {shown(composition['detail_seconds'])}s，全局 {shown(composition['global_seconds'])}s，"
          f"丢失 {shown(composition['empty_or_lost_seconds'], 2)}s")
    print(f"  运动速度 p50/p95/max {motion['speed_cm_s']['p50']:.0f}/"
          f"{motion['speed_cm_s']['p95']:.0f}/{motion['speed_cm_s']['max']:.0f} cm/s，"
          f"速度突变 {len(motion['speed_jumps'])}，转向突变 {len(motion['angular_jumps'])}，"
          f"反向 {len(motion['reversals'])}，低运动留镜 {len(motion['stationary_runs'])}")
    for key, label in [("rpg", "RPG"), ("frag", "手雷")]:
        counts = events[key]
        total = counts["combat_releases"] if counts["combat_releases"] is not None else "—"
        visible = "—" if counts["visible_percent"] is None else f"{counts['visible_percent']}%"
        chain = "可读链路" if key == "frag" else "完整链路"
        if counts["combat_releases"]:
            print(f"  {label} 同口径几何对照：出手前连续见人 {counts['camera_leads']}/{total}，"
                  f"三段均在画面 {counts['camera_chains']}/{total}（不证明手势和战果）")
        print(f"  {label} 可见发射 {counts['visible_releases']}/{total}，"
              f"拍到飞行 {counts['flight_events']}，{chain} {counts['complete']}，"
              f"弹体可见率 {visible}，回退 {counts['fallback_events']} 次")
        if key == "frag":
            print(f"    投手/接收侧上下文 {counts['context_visible_flights']} 个事件、"
                  f"{counts['context_seconds']:.2f}s；不要求追满弹体")
        if counts["scale_samples"]:
            print(f"    可见飞行中估计直径不足 1 像素的时长占比 {counts['subpixel_percent']}%（按画宽 1280 估算）")
    print(f"  飞行中换机位 {len(events['handoffs'])} 次，"
          f"偏移达到画宽四成 {len(events['handoff_jumps'])} 次，"
          f"受击远景 {len(events['distant_hits'])} 次，受击者未持续可见 {len(events['hidden_victims'])} 次")
    for item in report["findings"]:
        print(f"  [{item['level']}] {item['t']:6.2f}s  {item['message']}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--out-dir", type=Path)
    parser.add_argument("--html", action="store_true")
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if args.html and not args.out_dir:
        parser.error("--html requires --out-dir")
    reports = [audit(path) for path in args.logs]
    for report in reports:
        print_report(report)
    if args.out_dir:
        args.out_dir.mkdir(parents=True, exist_ok=True)
        for report in reports:
            stem = Path(report["file"]).stem
            output = args.out_dir / f"{stem}.editorial.json"
            output.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
            write_csv(report, args.out_dir / f"{stem}.editorial.csv")
        if args.html:
            write_html(reports, args.out_dir / "editorial_audit.html")
            print(f"\n复查页已写入 {args.out_dir / 'editorial_audit.html'}")
    if args.strict and any(item["level"] == "warn" for report in reports for item in report["findings"]):
        raise SystemExit(2)


if __name__ == "__main__":
    main()
