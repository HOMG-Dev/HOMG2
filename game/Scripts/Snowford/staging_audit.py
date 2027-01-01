"""Review one battle per log, keeping actual camera samples separate from proposed beats."""

import argparse
from collections import Counter, defaultdict
from html import escape
from itertools import groupby
import json
from pathlib import Path
import re
from statistics import median
from urllib.parse import quote

from analyze_director import read_trace
from editorial_audit import integer, number, percentile, photography_review, timed_rows
from review_motion import inspect, pair_frames


def selected(trace, label, shadow=False):
    return [row for row in trace.get(label, ()) if integer(row, "shadow", 0) == int(shadow)]


def mask_people(mask):
    return [person for person in range(32) if mask & (1 << person)]


def occurrence(row, kind, **details):
    return dict(t=number(row, "t"), seq=integer(row, "seq"), kind=kind, **details)


def frames_for(trace, shadow):
    proof = selected(trace, "evidence", shadow)
    samples = selected(trace, "beat_sample", shadow)
    if not proof:
        raise ValueError("缺少逐帧实播或推演证据，请检查 -SnowfordDirectorTrace 及 --shadow")
    if len(selected(trace, "staging", shadow)) > 1:
        raise ValueError("请每份日志只记录一局")
    cameras = timed_rows(trace)
    movie = {row["engineframe"]: row for row in cameras}
    by_id = {row["engineframe"]: row for row in samples}
    if len(by_id) != len(samples) or len(cameras) != len(movie):
        raise ValueError("重复帧号，不能用最后一条覆盖")
    prior = None
    elapsed = 0.
    for row in proof:
        frame = integer(row, "engineframe")
        if prior and (frame <= integer(prior, "engineframe") or number(row, "t") < number(prior, "t")):
            raise ValueError("帧号或战斗时钟回退")
        stage = by_id.get(row["engineframe"], {})
        camera = movie.get(row["engineframe"], {})
        if not shadow and (not camera or camera["seq"] != row["seq"]):
            raise ValueError(f"实拍相机与读数不匹配，帧 {frame}")
        if samples and (not stage or stage["seq"] != row["seq"] or stage["plan_id"] != row["plan_id"]):
            raise ValueError(f"拍号对不上，帧 {frame}")
        step = number(camera, "dt")
        if shadow and not step and prior:
            step = number(row, "now") - number(prior, "now")
        if prior:
            advance = number(row, "now") - number(prior, "now") if "now" in prior and "now" in row else 0.
            elapsed += advance if advance > 0. else max(0., step)
        yield dict(row, stage_sample=stage, step=step if 0 < step < .15 else 0., playback=elapsed)
        prior = row


def handoff_review(samples):
    passed = set()
    bridges = set()
    split = []
    prior = None
    for row in samples:
        beat = row["beat_id"]
        if row.get("shared") == "1" or row.get("via") == "1":
            bridges.add(beat)
        if row.get("passed") == "1" and beat not in passed:
            if (beat not in bridges or row["first"] == row["second"] or integer(row, "second") < 0 or
                    number(row, "to_s") < .299 or not integer(row, "visible", 0) & (1 << integer(row, "second"))):
                split.append(occurrence(row, "unsupported_transfer", beat=beat))
            passed.add(beat)
        if prior and beat == prior["beat_id"] and (row["first"], row["second"]) != (prior["first"], prior["second"]):
            split.append(occurrence(row, "cast_changed", beat=beat))
        prior = row
    return len(passed), len(bridges), split


def retired_holds(beats, exits, samples, plans):
    observed = {sample["beat_id"] for sample in samples}
    retired = {}
    ended = {event["beat_id"]: event for event in exits}
    actions = {plan["plan_id"]: plan for plan in plans}
    for before, after in zip(beats, beats[1:]):
        identity = before["beat_id"]
        if identity in observed or after["beat_id"] not in observed:
            continue
        end = ended.get(identity, {})
        if (before["choice"] == "hold" and before["cut"] == "0" and before["kind"] == "none"
                and actions.get(before["plan_id"], {}).get("event") == "rest"
                and after["choice"] == "cut" and actions.get(after["plan_id"], {}).get("recovery") == "1"
                and before["t"] == after["t"] == end.get("t") and before["now"] == after["now"]
                and end.get("exit") == "safety" and end.get("passed") == "0"
                and number(end, "first", -1.) == number(end, "second", -1.) == 0.):
            retired[identity] = occurrence(before, "rest_before_recovery", beat=identity, replaced_by=after["beat_id"])
    return retired


def staging_review(beats, rows):
    results, warnings, failures = [], [], []
    ordered = {}
    sampled = set()
    for beat in beats:
        identity = beat["beat_id"]
        if identity in ordered:
            failures.append(occurrence(beat, "duplicate_beat", beat=identity))
        ordered[identity] = beat
    for identity, samples in groupby(rows, key=lambda row: row["stage_sample"].get("beat_id")):
        if not identity:
            continue
        sampled.add(identity)
        group = list(samples)
        first = group[0]
        beat = ordered.get(identity)
        if not beat or first["plan_id"] != beat["plan_id"] or first["seq"] != beat["seq"]:
            failures.append(occurrence(first, "uncommitted_beat", beat=identity))
            continue
        data = [row["stage_sample"] for row in group]
        contradicted = next((sample for sample in data if sample.get("wake_lens") == "1"
                             and (integer(sample, "visible", 0) or integer(sample, "result_figures", 0))), None)
        if contradicted:
            failures.append(occurrence(contradicted, "read_through_wake", beat=identity))
        if beat.get("inplace") == "1" and beat["cut"] == "1":
            failures.append(occurrence(first, "cut_for_background", beat=identity))
        if beat["kind"] == "risk" and beat.get("level") == "1" and beat["cut"] == "1":
            failures.append(occurrence(first, "cut_for_incidental", beat=identity))
        if beat["choice"] == "hold":
            continue
        planned = beat.get("reveal", data[0].get("reveal")) == "1"
        from_seen = max(number(row, "from_s") for row in data)
        to_seen = max(number(row, "to_s") for row in data)
        together = max(number(row, "overlap") for row in data)
        recipient = integer(beat, "second", -1)
        appeared = next((row for row in data if number(row, "to_s") >= .299), None)
        delay = round(number(appeared, "t") - number(first, "t"), 4) if appeared else None
        duration = sum(row["step"] for row in group)
        confirmed = from_seen >= .199 and to_seen >= .299 and together >= .199
        if planned and beat["kind"] == "consequence" and beat.get("natural") == "1":
            both = (1 << integer(beat, "first")) | (1 << recipient)
            continuous, confirmed = 0., False
            for frame in group:
                readable = integer(frame["stage_sample"], "result_figures", 0)
                continuous = continuous + min(.0834, frame["step"]) if (readable & both) == both else 0.
                if continuous >= .3998:
                    confirmed = True
                    delay = round(number(frame, "t") - number(first, "t"), 4)
                    break
            if not confirmed:
                delay = None
        lead = 0.
        joint = next((index for index, row in enumerate(data) if number(row, "overlap") > 0.), len(group))
        if joint < len(group):
            lead = max((number(row, "from_s") for row in data[:joint]), default=0.)
        visible_before = any(number(row, "to_s") > 0. for row in data[:joint])
        presentation = ("unread" if not confirmed else "together" if lead < .199
                        else "separated" if visible_before else "arrival")
        if planned and not confirmed:
            warnings.append(occurrence(first, "missed_reveal", beat=identity, to=recipient, span=round(duration, 3)))
        for channel in ("body", "gaze"):
            if any(number(later, channel) + .0001 < number(earlier, channel)
                   for earlier, later in zip(data, data[1:])):
                failures.append(occurrence(first, "trajectory_reversed", beat=identity, channel=channel))
        results.append(dict(id=identity, t=number(first, "t"), seq=integer(first, "seq"), form=beat["form"],
                            kind=beat["kind"], planned=planned, confirmed=confirmed, delay=delay,
                            presentation=presentation, lead=lead, natural=beat.get("natural") == "1",
                            depth=beat.get("depth") == "1", field=number(beat, "field"),
                            duration=round(duration, 3), first=integer(beat, "first"), second=recipient,
                            start_read=from_seen, end_read=to_seen, together=together, stop=data[-1]["stop"]))
    for identity, beat in ordered.items():
        if identity not in sampled:
            failures.append(occurrence(beat, "unsampled_beat", beat=identity))
    return results, warnings, failures


def feature_review(mode, work, rows):
    features = {"arc": "arc", "pan": "pan", "passage": "passage", "edge": "passage"}
    failures = []
    shots = defaultdict(list)
    for row in rows:
        shots[integer(row, "seq")].append(row)
    for route in work:
        key = features.get(route["form"])
        if key and mode.get(key) == "0":
            failures.append(occurrence(route, "disabled_form", feature=key, beat=route["id"]))
        if not route["depth"]:
            continue
        if mode.get("depth") == "0":
            failures.append(occurrence(route, "disabled_form", feature="depth", beat=route["id"]))
        people = route["first"], route["second"]
        if min(people) < 0 or max(people) >= 32 or people[0] == people[1]:
            failures.append(occurrence(route, "invalid_depth_cast", beat=route["id"]))
            continue
        mask = (1 << people[0]) | (1 << people[1])
        total, longest, continuous = 0., 0., 0.
        bad_field = not 7. <= route["field"] <= 34.
        for sample in shots[route["seq"]]:
            if number(sample, "t") < route["t"]:
                continue
            stage = sample["stage_sample"]
            bad_field |= abs(number(stage, "fov") - route["field"]) > .021
            if (integer(stage, "visible", 0) & mask) != mask or sample["step"] <= 0.:
                continuous = 0.
                continue
            elapsed = min(.0834, sample["step"])
            total += elapsed
            continuous += elapsed
            longest = max(longest, continuous)
        if bad_field:
            failures.append(occurrence(route, "depth_field_changed", beat=route["id"]))
        route.update(pair_seconds=round(total, 4), pair_longest=round(longest, 4))
    return failures


def shot_review(rows, plans, beats):
    by_shot = defaultdict(list)
    for beat in beats:
        by_shot[beat["seq"]].append(beat)
    entries = {(row["seq"], row["t"]): row for row in plans if row["cut"] == "1"}
    shots, warnings, failures = [], [], []
    for seq, stream in groupby(rows, key=lambda row: row["seq"]):
        frames = list(stream)
        first = frames[0]
        entry = entries.get((seq, first["t"]), {})
        if first["cut"] == "1" and not entry:
            failures.append(occurrence(first, "unlogged_cut"))
        if first["cut"] != "1" and shots and first.get("gate") != "opening":
            warnings.append(occurrence(first, "resumed_view"))
        if any(row["cut"] == "1" for row in frames[1:]):
            failures.append(occurrence(first, "multiple_cuts_in_take"))
        recovery = entry.get("recovery") == "1"
        if recovery and not (entry.get("safety_basis") == "collision" or
                             (entry.get("safety_basis") == "lost" and number(entry, "lost_before") >= .3499)):
            failures.append(occurrence(first, "unsupported_recovery"))
        work = by_shot[seq]
        for before, after in zip(work, work[1:]):
            if (after["question_id"] == before["question_id"] and after["kind"] == before["kind"] and
                    after["choice"] == "hold" and number(after, "t") - number(before, "t") < .25 and
                    (after["first"], after["second"]) != (before["first"], before["second"])):
                warnings.append(occurrence(after, "rapid_recast", beat=after["beat_id"]))
        travel = sum(max(0., number(row, "speed")) * row["step"] for row in frames)
        turn = sum(max(0., number(row, "turn")) * row["step"] for row in frames)
        duration = sum(row["step"] for row in frames)
        active = sum(row["step"] for row in frames if row["event"] not in ("rest", "finish") and row["valid"] == "1")
        rest = sum(row["step"] for row in frames if row["event"] == "rest")
        lost = max(number(row, "lost") for row in frames)
        if rest > 3.2:
            warnings.append(occurrence(first, "long_rest", duration=round(rest, 3)))
        stops = list(dict.fromkeys(row["stop"] for row in frames if row["stop"] not in {
            "world_anchor", "hold", "landed", "committed"}))
        if "blocked" in stops or "rig_adjusted" in stops:
            warnings.append(occurrence(first, "interrupted_path", stops=stops))
        forms = list(dict.fromkeys(beat["form"] for beat in work if beat["choice"] != "hold"))
        shots.append(dict(seq=int(seq), start=number(first, "t"), duration=round(duration, 3),
                          active=round(active, 3), rest=round(rest, 3), lost=lost, recovery=recovery,
                          card=first["card"], travel=round(travel, 6), turn=round(turn, 6), stops=stops, forms=forms,
                          subjects=[int(key) for key, _ in groupby(row["near"] for row in frames)],
                          kinds=[key for key, _ in groupby(beat["kind"] for beat in work)],
                          passed=any(row["stage_sample"].get("passed") == "1" for row in frames)))
    return shots, warnings, failures


def exchange_review(rows, facts):
    if not facts or not rows or not rows[0]["stage_sample"]:
        return None
    records = sorted(facts, key=lambda event: (number(event, "t"), integer(event, "serial")))
    previous, firing, inactive, durations = {}, {}, set(), Counter()
    cursor = 0
    for row in rows:
        stage = row["stage_sample"]
        at = number(row, "t")
        while cursor < len(records) and number(records[cursor], "t") <= at + .00011:
            fact = records[cursor]
            cursor += 1
            shooter, target = integer(fact, "source"), integer(fact, "target")
            if fact["kind"] == "0":
                firing.pop(shooter, None)
                if fact.get("sight") == "1" and fact.get("wall") == "0" and shooter >= 0 and target >= 0:
                    firing[shooter] = (target, number(fact, "t"))
            if fact["kind"] == "10":
                inactive.discard(target)
            for person in mask_people(integer(fact, "fallen", 0)):
                inactive.add(person)
                firing.pop(person, None)
        people = set(mask_people(integer(stage, "visible", 0))) - inactive
        recent = [(shooter, target) for shooter, (target, stamp) in firing.items()
                  if shooter in people and target in people and at - stamp <= .75]
        if row["cut"] == "1":
            previous.clear()
        previous = {pair: previous.get(pair, 0.) + min(row["step"], .0834) for pair in recent}
        durations["screen"] += row["step"]
        if recent:
            durations["dual"] += row["step"]
        if any(value >= .2999 for value in previous.values()):
            durations["sustained"] += row["step"]
        if len(people) >= 2:
            durations["group"] += row["step"]
        if number(row, "visible_height") >= .25:
            durations["close"] += row["step"]
    return {key: round(durations[key], 4) for key in ("screen", "group", "close", "dual", "sustained")}


def check_result_frames(rows, changes):
    if not any("result_figures" in row["stage_sample"] for row in rows):
        return []
    failures = []
    for event in changes:
        window = [row for row in rows if event["t"] - .00011 <= number(row, "t") <= event["reported"] + .00011]
        event["reads"] = []
        for person in event["fallen"]:
            previous, elapsed, longest, finish = None, 0., 0., None
            for row in window:
                stage = row["stage_sample"]
                if "result_figures" not in stage:
                    failures.append(occurrence(row, "missing_result_figures", event=event["id"]))
                    break
                if previous != row["seq"] or row["cut"] == "1":
                    elapsed = 0.
                previous = row["seq"]
                visible = integer(stage, "result_figures") & (1 << person)
                elapsed = elapsed + min(.0834, row["step"]) if visible else 0.
                longest = max(elapsed, longest)
                if elapsed >= .3998 and finish is None:
                    finish = number(row, "t")
            event["reads"].append(dict(unit=person, longest=round(longest, 4), first=finish))
            if person in event["seen"] and finish is None:
                failures.append(dict(kind="unsubstantiated_result", t=event["t"], event=event["id"],
                                     unit=person, longest=round(longest, 4)))
    return failures


def outcome_review(outcomes, offers, records):
    failures, changes, blocked = [], [], Counter()
    offered = defaultdict(list)
    for row in offers:
        if row["choice"] == "cut" and integer(row, "level") >= 2:
            offered[row["proof"]].append(row)
            if row["kind"] == "risk":
                blocked[row["reject"]] += 1
    active = {row["serial"]: row for row in records if integer(row, "fallen", 0)}
    complete = set()
    for row in outcomes:
        observed = integer(row, "observed_victims", 0)
        affected = integer(row, "affected", 0)
        if observed & ~affected:
            failures.append(occurrence(row, "wrong_victim", event=row["event_uid"]))
        if row.get("cancel") == "1" and (row.get("visible") == "1" or row.get("flight_cut") == "1"):
            failures.append(occurrence(row, "false_release", event=row["event_uid"]))
        fallen = integer(row, "fallen", 0)
        if not fallen:
            continue
        proof = next((serial for serial, fact in active.items()
                      if fact["source"] == row["source"] and abs(number(fact, "t") - number(row, "ended")) < .00011
                      and integer(fact, "fallen") == fallen and integer(fact, "affected") == affected), None)
        if records and not proof:
            failures.append(occurrence(row, "unmatched_outcome", event=row["event_uid"]))
        complete.add(proof)
        reasons = Counter(item["reject"] for item in offered.get(proof, []))
        changes.append(dict(t=number(row, "ended"), reported=number(row, "t"), payload=row["payload"],
                            source=integer(row, "source"),
                            id=row["event_uid"], fallen=mask_people(fallen), seen=mask_people(fallen & observed),
                            missed=mask_people(fallen & ~observed), reasons=dict(reasons.most_common(5))))
    pending = [occurrence(row, "pending_result", fallen=mask_people(integer(row, "fallen")),
                          impact=integer(row, "kind", -1) == 4)
               for serial, row in active.items() if serial not in complete]
    return changes, pending, blocked, failures


def report(trace, shadow=False):
    def rows(label):
        return selected(trace, label, shadow)

    covered = list(frames_for(trace, shadow))
    beats, samples, plans = rows("beat_commit"), rows("beat_sample"), rows("plan")
    retired = retired_holds(beats, rows("beat_exit"), samples, plans)
    beats = [beat for beat in beats if beat["beat_id"] not in retired]
    shots, warnings, failures = shot_review(covered, plans, beats)
    passed, bridges, broken = handoff_review(samples)
    failures.extend(broken)
    work, alerts, faults = staging_review(beats, covered)
    exchanges = exchange_review(covered, rows("stage_fact"))
    warnings.extend(alerts)
    failures.extend(faults)
    mode = next(iter(rows("staging")), {})
    failures.extend(feature_review(mode, work, covered))
    if (mode.get("stories") == "1" or mode.get("motion") == "1") and not samples:
        failures.append(occurrence(covered[0], "missing_staging"))
    outcomes = rows("predicted_vs_observed")
    changes, pending, blocked, violations = outcome_review(outcomes, rows("beat_offer"), rows("stage_fact"))
    failures.extend(violations)
    failures.extend(check_result_frames(covered, changes))
    for entry in pending:
        if number(covered[-1], "t") - entry["t"] > (4.35 if entry["impact"] else 3.35):
            failures.append(entry)
    if not shadow:
        camera = timed_rows(trace)
        lens = photography_review(trace, camera)
        for check in lens["findings"]:
            (warnings if check["kind"] in {"lost_action", "lens_acceleration", "lens_jerk"} else failures).append(check)
        if lens["missing_frames"]:
            failures.append(dict(kind="unmeasured_camera", count=lens["missing_frames"]))
        for row in camera:
            if row.get("path") == "0" or row.get("ground") == "0":
                failures.append(occurrence(row, "unsafe_actual_pose"))
    gaps = [right["start"] - left["start"] for left, right in zip(shots, shots[1:])]
    moving = [shot for shot in shots if shot["travel"] >= 1.]
    total = sum(row["step"] for row in covered)
    if not total:
        raise ValueError("没有可计时的帧")
    actions = [beat for beat in beats if beat.get("choice") != "hold"]
    cuts = Counter(row["event"] for row in plans if row["cut"] == "1")
    weapons = [row for row in outcomes if row.get("payload") in ("rpg", "frag")]
    released = [row for row in weapons if number(row, "release", -1.) >= 0. and row.get("cancel") != "1"]
    portals = rows("beat_portal")
    blocked_lenses = {}
    for row in rows("beat_near"):
        if number(row, "gap") < 55.:
            blocked_lenses.setdefault(row["seq"], occurrence(row, "near_runner", unit=integer(row, "unit")))
    warnings.extend(blocked_lenses.values())
    seen = sum(len(row["seen"]) for row in changes)
    fallen = sum(len(row["fallen"]) for row in changes)
    return dict(mode=mode, layout=next(iter(trace.get("stage_layout", [])), {}), shadow=shadow,
                seconds=round(total, 3), start=number(covered[0], "t"), end=number(covered[-1], "t"),
                aftermath=round(sum(row["step"] for row in covered if row["event"] == "finish"), 3),
                frames=len(covered), takes=len(shots), recovery=sum(shot["recovery"] for shot in shots),
                fastest=round(min(gaps), 3) if gaps else None, median=round(median(gaps), 3) if gaps else None,
                p90=round(percentile(gaps, .90), 3) if gaps else None,
                active=round(sum(shot["active"] for shot in shots) * 100. / total, 2),
                rest=round(sum(shot["rest"] for shot in shots), 2),
                lost=round(sum(row["step"] for row in covered if number(row, "lost") > 0), 2),
                near_still=sum(shot["travel"] < .05 and shot["turn"] < .25 for shot in shots),
                turns=sum(shot["turn"] > 1. for shot in shots), long_moves=len(moving),
                mixed_moves=sum(shot["turn"] > 1. for shot in moving), forms=dict(Counter(row["form"] for row in actions)),
                cuts=dict(cuts), gates=sum(integer(row, "gates") for row in portals),
                admitted=dict(Counter(row["form"] for row in portals if row["approved"] == "1")),
                gate_rechecks=sum(row.get("recheck") == "1" for row in portals),
                gate_retained=sum(row.get("retained") == "1" for row in portals),
                wake_seconds=round(sum(row["step"] for row in covered if row["stage_sample"].get("wake_lens") == "1"), 4)
                if samples and "wake_lens" in samples[0] else None,
                gate_exits=dict(Counter(row["reject"] for row in rows("beat_gate"))),
                stops=dict(Counter(stop for shot in shots for stop in shot["stops"])), bridges=bridges, passed=passed,
                launches=sum(row.get("visible") == "1" for row in released),
                preparations=sum(row.get("gesture") == "1" for row in released)
                if any("gesture" in row for row in weapons) else None,
                airborne=sum(row.get("airborne") == "1" for row in released)
                if any("airborne" in row for row in weapons) else None,
                releases=len(released),
                risk_cuts=sum(row["kind"] == "risk" and row["cut"] == "1" for row in beats), risk_blocked=dict(blocked),
                gestures=len(rows("beat_background")), aid_reads=len(rows("beat_aid")),
                stories=dict(Counter(beat["kind"] for beat in beats)), fallen=fallen, seen=seen, results=changes,
                stage_routes=work, exchanges=exchanges, depth=sum(item["depth"] for item in work),
                stop_actions=dict(Counter(item["action"] for item in rows("beat_stop"))),
                reveals=sum(item["planned"] for item in work),
                opened=sum(item["planned"] and item["confirmed"] for item in work),
                presentations=dict(Counter(item["presentation"] for item in work if item["planned"])),
                pending=pending, retired=list(retired.values()), failures=failures, warnings=warnings, shots=shots)


def battle_profile(path):
    command = ""
    mode = {}
    level = None
    units, kits, pieces = {}, {}, []
    latest, finished, closed = 0., None, False
    evidence_end = 0.
    with path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            if "LogInit: Command Line: " in line:
                command = line.partition("LogInit: Command Line: ")[2]
            if "LogLoad: LoadMap: " in line:
                level = line.partition("LogLoad: LoadMap: ")[2].strip().partition("?")[0]
            if "LogExit: Exiting." in line:
                closed = True
            if "SnowfordDirector staging " in line and "shadow=0" in line:
                mode = dict(re.findall(r"(\w+)=(\d+)", line.partition("SnowfordDirector staging ")[2]))
            if "SnowfordDirector evidence t=" in line and "shadow=0" in line:
                evidence_end = float(line.partition("SnowfordDirector evidence t=")[2].partition(" ")[0])
            if "LogCombat: Display: " not in line:
                continue
            message = line.partition("LogCombat: Display: ")[2].strip()
            fields = message.split()
            if len(fields) < 2:
                continue
            if fields[0] == "unit":
                latest = float(fields[1])
                if len(fields) >= 7:
                    units.setdefault(fields[2], [int(fields[6]), *map(float, fields[3:6])])
            elif fields[0] == "kit":
                kits[fields[1]] = fields[2:]
            elif fields[0] == "fracture":
                pieces.append(message)
            elif fields[0] == "end":
                finished = float(fields[1])

    def option(key):
        value = re.search(r"(?:^|\s)-" + key + r"=(-?\d+(?:\.\d+)?)\b", command, re.I)
        return float(value[1]) if value else None

    fixed = re.search(r"(?:^|\s)-(?:benchmark|UseFixedTimeStep)(?:\s|$)", command, re.I)
    return dict(map=level, width=option("ResX"), height=option("ResY"),
                fps=option("fps") if fixed else None, seconds=option("seconds"), seed=option("CombatSeed"),
                layout=int(option("SnowfordStageLayout") or 0), finish=finished, closed=closed, latest=latest,
                initial=units, kits=kits, pieces=pieces, mode=mode, evidence_end=evidence_end)


def match_combat(path, reference, until, profile=None, baseline=None):
    from export_motion import verify_combat

    current = profile or battle_profile(path)
    previous = baseline or battle_profile(reference)
    if not current["fps"] or not previous["fps"]:
        raise ValueError("没有定步长与帧率，不做成对验证")
    for key in ("map", "width", "height", "fps", "seconds", "seed", "layout", "finish", "initial", "kits"):
        if current[key] != previous[key]:
            raise ValueError(f"两个战局的 {key} 不同")
    if current["seconds"]:
        duration = current["finish"] or current["seconds"]
        if not current["closed"] or not previous["closed"] or min(current["latest"], previous["latest"]) < duration - 1.05:
            raise ValueError("战斗日志未正常结束或最后一秒缺失")
        if until < duration - max(.1, 2. / current["fps"]):
            raise ValueError("实播证据提前中断，不用缩短的公共前缀冒充全场")
        if current["pieces"] != previous["pieces"]:
            raise ValueError("破坏记录不同")
        until = duration + .051
    return verify_combat(path, reference, until)


def match_live(trace, reference):
    actual = selected(trace, "evidence")
    other = read_trace(reference)
    expected = selected(other, "evidence")
    fields = ("t", "seq", "question_id", "proof_id", "near", "secondary", "event", "card",
              "cut", "pose_requested", "pose_applied", "observed_victims", "learned", "credit")
    if not actual or len(actual) != len(expected):
        raise ValueError("实播帧数不同或缺失")
    for frame, prior in zip(actual, expected):
        for key in fields:
            if not frame.get(key) or frame[key] != prior.get(key):
                raise ValueError(f"实播不同：{frame['t']} 秒的 {key}")
    cameras = trace.get("camera", [])
    baseline = other.get("camera", [])
    if len(cameras) != len(baseline):
        raise ValueError("实机相机帧数不同")
    for frame, prior in zip(cameras, baseline):
        for key in ("t", "seq", "actual", "yaw", "pitch", "fov", "cut"):
            if not frame.get(key) or frame[key] != prior.get(key):
                raise ValueError(f"实机不同：{frame['t']} 秒的 {key}")
    return len(actual)


def summary(row):
    return (f"{row['name']}  {row['takes']}镜  恢复{row['recovery']}  丢失{row['lost']:.2f}s  "
            f"转角>1° {row['turns']}镜  交接{row['passed']}  倒地读到{row['seen']}/{row['fallen']}  "
            f"待结算{len(row['pending'])}  错误{len(row['failures'])}  提醒{len(row['warnings'])}")


def pixel_review(rows):
    flows = [row["flow"] for row in rows if row.get("flow") is not None]
    warnings = []
    start, duration = None, 0.
    for row in rows:
        if row["cut"] or row["gap"]:
            start, duration = None, 0.
        if row["contrast"] < 14. and row["texture"] < 1.55:
            if start is None:
                start = row
            duration += row["dt"]
            if duration - row["dt"] < .25 - 1e-6 <= duration:
                warnings.append(occurrence(start, "low_texture", contrast=start["contrast"], texture=start["texture"]))
        else:
            start, duration = None, 0.
        for name in ("spike", "sweep", "cut_offset"):
            if row.get(name):
                warnings.append(occurrence(row, name))
    return dict(samples=len(rows), measured=len(flows), p95=round(percentile(flows, .95), 4) if flows else None,
                peak=max(flows, default=None), gaps=sum(row["gap"] for row in rows[1:]), findings=warnings)


def review_file(path, shadow=False, reference=None, timeline=False, pixels=False, verify_live=False):
    trace = read_trace(path)
    result = report(trace, shadow)
    result["name"] = path.stem
    profile = battle_profile(path)
    result["battle"] = {key: value for key, value in profile.items() if key != "pieces"}
    result["battle"]["fractures"] = len(profile["pieces"])
    layout = result["layout"]
    if profile["layout"] and (integer(layout, "pattern") != profile["layout"] or
                             integer(layout, "placed") != integer(layout, "total") or
                             integer(layout, "total") != len(profile["initial"]) or not profile["initial"]):
        result["failures"].append(dict(kind="incomplete_layout", requested=profile["layout"]))
    if (timeline or pixels) and not trace.get("motion_frame"):
        raise ValueError("缺少实拍，请使用 -SnowfordMotionWindows")
    if pixels:
        if shadow:
            raise ValueError("推演不生成像素，不能用于光流复查")
        import cv2
        cv2.setNumThreads(2)
        result["pixels"] = pixel_review(inspect(trace, include_images=False)[0])
        result["warnings"].extend(result["pixels"]["findings"])
    if reference:
        if path.resolve() == reference.resolve():
            raise ValueError("不能拿同一份日志作对照")
        baseline = battle_profile(reference)
        result["combat"] = match_combat(path, reference, result["end"], profile, baseline)
        result["baseline_mode"] = baseline["mode"]
        result["reference"] = reference.stem
        if verify_live:
            result["matching_live_frames"] = match_live(trace, reference)
    if timeline:
        if shadow:
            raise ValueError("推演没有实拍画面，不能生成实拍审片页")
        write_review(path, trace, result, timeline)
    return result


def write_review(path, trace, result, folder):
    images = {camera["engineframe"]: file.resolve().as_uri() for _, camera, file in pair_frames(trace) if file.is_file()}
    if not images:
        raise ValueError("没有找到有效的实拍图片")
    beats = {beat["beat_id"]: beat for beat in selected(trace, "beat_commit")}
    decisions = defaultdict(list)
    for plan in selected(trace, "proposal"):
        decisions[plan["decision_id"]].append(plan)
    entries = {(plan["plan_id"], plan["t"]): plan["decision_id"] for plan in selected(trace, "plan")}
    for beat in beats.values():
        decision = entries.get((beat["plan_id"], beat["t"]))
        proposals = decisions.get(decision, [])
        others = (plan for plan in proposals if plan["question_id"] != beat["question_id"] or plan["choice"] != beat["choice"])
        beat["alternatives"] = sorted(others, key=lambda plan: -number(plan, "score"))[:3]
    frames = []
    for row in frames_for(trace, False):
        stage = row["stage_sample"]
        values = [number(row, "t"), integer(row, "seq"), stage.get("beat_id", ""), row["event"],
                  number(row, "speed"), number(row, "turn"), number(row, "lost"), row["stop"],
                  stage.get("from_uv", ""), stage.get("to_uv", ""), stage.get("passed", "0"),
                  number(stage, "body"), number(stage, "gaze"), images.get(row["engineframe"], ""),
                  number(stage, "load"), number(stage, "overlap"), stage.get("via") == "1",
                  number(stage, "from_s"), number(stage, "to_s"), number(stage, "light_from", -1.),
                  number(stage, "light_to", -1.), integer(stage, "plumes", 0),
                  mask_people(integer(stage, "result_figures", 0)), stage.get("wake_lens") == "1",
                  round(row["playback"], 6), integer(row, "engineframe")]
        frames.append(values)
    template = Path(__file__).with_name("staging_audit.html").read_text(encoding="utf-8")
    first_frame = {}
    for index, frame in enumerate(frames):
        first_frame.setdefault(frame[2], index)
    for route in result["stage_routes"]:
        route["frame"] = first_frame[route["id"]]
        route["image"] = frames[route["frame"]][13]
    data = json.dumps(dict(summary=result, beats=beats, frames=frames), ensure_ascii=False, separators=(",", ":"))
    (folder / (path.stem + ".html")).write_text(template.replace("__DATA__", data.replace("<", r"\u003c")), encoding="utf-8")


def write_index(rows, folder):
    labels = {"pan": "定点摇摄", "slide": "横向显露", "arc": "短弧分层", "passage": "净空穿越",
              "height": "斜升展开", "edge": "擦过前景", "press": "推近", "release": "目送", "follow": "伴行"}
    examples, entries = defaultdict(list), []
    for row in rows:
        page = quote(row["name"]) + ".html"
        for route in row["stage_routes"]:
            if not route.get("image"):
                continue
            purpose = "depth" if route["depth"] else route["form"]
            if route["planned"] and route["natural"] and route["kind"] == "consequence":
                purpose = "dust"
            if purpose not in labels and purpose not in ("dust", "depth"):
                continue
            title = f'{row["name"]} · #{route["seq"]} · {route["t"]:.2f} s'
            if route["depth"]:
                title += f' · 原两端同框最长 {route["pair_longest"]:.2f} s'
            if route["planned"]:
                title += " · " + {"arrival": "依次入画", "separated": "分层", "together": "同框",
                                  "unread": "未读清"}[route["presentation"]]
            link = (f'<a href="{page}#t={route["t"]}"><img loading="lazy" src="{escape(route["image"])}" '
                    f'alt="该拍起幅">{escape(title)}</a>')
            examples[purpose].append(link)
        indicators = (row["takes"], row["near_still"], row["mixed_moves"], row["passed"],
                      f'{row["seen"]}/{row["fallen"]}', len(row["pending"]), row["recovery"],
                      f'{row["lost"]:.2f}', len(row["warnings"]), len(row["failures"]))
        values = "".join(f"<td>{value}</td>" for value in indicators)
        entries.append(f'<tr><td><a href="{page}">{escape(row["name"])}</a></td>{values}</tr>')
    sections = []
    for key, label in {"depth": "长焦交锋", "dust": "烟散交代后果", **labels}.items():
        if examples[key]:
            sections.append(f'<details><summary>{label} · {len(examples[key])} 拍</summary>'
                            f'<section>{"".join(examples[key])}</section></details>')
    template = Path(__file__).with_name("staging_index.html").read_text(encoding="utf-8")
    (folder / "index.html").write_text(template.replace("__ENTRIES__", "\n".join(entries))
                                      .replace("__SECTIONS__", "\n".join(sections)), encoding="utf-8")


def verify_suite(rows, suite):
    cases = [(group["layout"], seed) for group in suite["cases"] for seed in group["seeds"]]
    if not cases or len(set(seed for _, seed in cases)) != len(cases):
        raise ValueError("检验集为空或含重复种子")
    actual = []
    initial = {}
    for row in rows:
        profile = row["battle"]
        if row["shadow"] or not row.get("combat") or not row.get("reference"):
            raise ValueError("检验集只接受完成战斗对照的实播日志")
        if suite.get("comparison") == "v2-v1":
            fields = ("stories", "motion", "risk", "aid", "echo", "arc", "pan", "passage", "depth")
            if any(row.get("mode", {}).get(key) != "1" or row.get("baseline_mode", {}).get(key) != "0"
                   for key in fields):
                raise ValueError("预登记要求完整 v2 实播与摄影 v1 对照，不能混入消融或其他版本")
        for key in ("map", "fps", "seconds", "width", "height"):
            if profile[key] != suite[key]:
                raise ValueError(f"{row['name']} 的 {key} 与登记条件不同")
        if len(profile["kits"]) != 16 or len(profile["initial"]) != 16:
            raise ValueError("缺少 16 人的初始部署或装备")
        layout = profile["layout"]
        actual.append((layout, profile["seed"]))
        positions = tuple(sorted(tuple(unit) for unit in profile["initial"].values()))
        if initial.setdefault(positions, layout) != layout:
            raise ValueError("两个阵型出现相同的初始部署")
    if sorted(actual) != sorted(cases):
        raise ValueError("实际阵型和种子与预登记不符，有遗漏、重复或额外对局")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--shadow", action="store_true", help="仅审核独立推演，不套用真实镜头读数")
    parser.add_argument("--reference", help="对照日志或同目录对照前缀，如 LensCheck-Slate")
    parser.add_argument("--verify-live", action="store_true", help="核对影子模式与参照组的每帧实播选择和实机姿态")
    parser.add_argument("--out", type=Path, help="JSON 汇总目录")
    parser.add_argument("--timeline", action="store_true", help="逐帧审片 HTML，原始图片留在本机")
    parser.add_argument("--pixels", action="store_true", help="用已录实拍检查光流、低反差烟幕、切点和画速")
    parser.add_argument("--strict", action="store_true", help="发现硬性错误则返回失败")
    parser.add_argument("--suite", type=Path, help="核对预登记的成对实播清单，例如 holdout-v2.json")
    args = parser.parse_args()
    if args.verify_live and not args.reference:
        parser.error("--verify-live 需要 --reference")
    if args.suite and (args.shadow or not args.reference):
        parser.error("--suite 需要实播日志和 --reference")
    if args.timeline and (not args.out or args.shadow):
        parser.error("--timeline 需要 --out，且仅用于实拍")
    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
    results = []
    for pattern in args.logs:
        paths = sorted(pattern.parent.glob(pattern.name))
        if not paths:
            parser.error(f"没有匹配日志：{pattern}")
        for path in paths:
            reference = None
            if args.reference:
                suffix = re.search(r"(?:-L\d+)?-Seed\d+\.log$", path.name)
                if args.reference.endswith(".log"):
                    reference = Path(args.reference)
                elif suffix:
                    reference = path.with_name(args.reference + suffix[0])
                else:
                    parser.error(f"对照前缀要求文件名以 -Seed数字.log 结束：{path}")
            row = review_file(path, args.shadow, reference, args.out if args.timeline else False, args.pixels,
                              args.verify_live)
            results.append(row)
            print(summary(row), flush=True)
    if args.suite:
        suite = json.loads(args.suite.read_text(encoding="utf-8"))
        verify_suite(results, suite)
        print(f"{suite['suite']}  成对核验 {len(results)} 局，配置、阵型和种子均符合登记")
    if args.out:
        report_path = args.out / ("shadow.json" if args.shadow else "staging.json")
        report_path.write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
        if args.timeline:
            write_index(results, args.out)
    if args.strict and any(row["failures"] for row in results):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
