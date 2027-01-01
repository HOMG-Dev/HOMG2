"""Read Snowford v1 fixed-step traces. See 01-实战复盘.md for the exact sample and definitions."""

from argparse import ArgumentParser
from collections import Counter, defaultdict
from itertools import groupby
from math import atan2, degrees, dist
from pathlib import Path
from statistics import median


def read_trace(path):
    entries = defaultdict(list)
    with path.open(encoding="utf-8", errors="replace") as source:
        for line in source:
            if "SnowfordDirector " in line:
                record = line.partition("SnowfordDirector ")[2]
                kind = record.partition(" ")[0]
                if kind in {"evidence", "plan", "predicted_vs_observed"}:
                    fields = dict(field.split("=", 1) for field in record.split() if "=" in field)
                    if fields["shadow"] == "0":
                        entries[kind].append(fields)
            elif "LogCombat: Display: " in line:
                fields = line.partition("LogCombat: Display: ")[2].split()
                if fields and fields[0] in {"unit", "shot", "prepare"}:
                    entries[fields[0]].append(fields)
    frames = entries["evidence"]
    if not frames or not entries["unit"] or not entries["plan"]:
        raise ValueError(f"{path.name}: expected -CombatTrace and -SnowfordDirectorTrace")
    for before, after in zip(frames, frames[1:]):
        if int(after["engineframe"]) != int(before["engineframe"]) + 1 or abs(
            float(after["now"]) - float(before["now"]) - 1 / 30
        ) > .0001:
            raise ValueError(f"{path.name}: not a continuous 30 Hz capture at {after['t']}")
    return entries


def team(person):
    return int(int(person) >= 7 and int(person) != 14)


def xy(record):
    return tuple(map(float, record[3:5]))


def street_windows(data):
    by_person = defaultdict(list)
    for sample in data["unit"]:
        by_person[sample[2]].append(sample)
    for runner, samples in by_person.items():
        for begin, first in enumerate(samples[:-2]):
            if first[21] != "0" or samples[begin + 1][21] != "1":
                continue
            end = next((index for index in range(begin + 2, min(len(samples), begin + 7))
                        if samples[index][21] == "0"), None)
            if end is None or dist(xy(first), xy(samples[end])) < 4:
                continue
            if any(float(row[8]) <= 0 for row in samples[begin:end + 1]):
                continue
            start, finish = float(first[1]), float(samples[end][1])
            shots = [row for row in data["shot"] if row[3] == runner and row[13] == "1"
                     and start - 1.2 <= float(row[1]) <= finish]
            if not shots:
                continue
            shooter = Counter(row[2] for row in shots).most_common(1)[0][0]
            distance = min(float(row[4]) for row in shots if row[2] == shooter)
            frames = [row for row in data["evidence"] if start <= float(row["t"]) <= finish]
            if frames:
                yield runner, shooter, distance, frames


def launch_group(report):
    if not report:
        return "unknown"
    if int(report["cancel"]):
        return "cancel"
    if int(report["gap"]) or report["result"] == "expired" or float(report["release"]) < 0:
        return "unknown"
    if int(report["fallen"]):
        return "down"
    return "wound" if int(report["affected"]) else "no_injury"


def area_count(data, actor, at):
    matches = [row for row in data["prepare"] if row[3] == "rpg" and row[2] == actor
               and 0 <= at - float(row[1]) <= 1]
    if len(matches) != 1:
        raise ValueError(f"Ambiguous prepare for {actor} at {at}")
    prepare = matches[0]
    point = tuple(map(float, prepare[6:8]))
    earlier = {row[2]: row for row in data["unit"] if 0 < float(prepare[1]) - float(row[1]) <= 1.01}
    if len(earlier) != 16:
        raise ValueError(f"Incomplete roster before {prepare[1]}")
    nearby = sum(team(person) != team(actor) and float(row[8]) > 0 and dist(xy(row), point) <= 10
                 for person, row in earlier.items())
    return min(2, nearby)


def inspect_pressure(data, counts, seed):
    latest = defaultdict(dict)
    last_window = defaultdict(lambda: -10.)
    frames = data["evidence"]
    first, final = float(frames[0]["t"]), float(frames[-1]["t"])
    for shot in data["shot"]:
        now, actor, target = float(shot[1]), shot[2], shot[3]
        if not first <= now <= final or shot[13] != "1" or shot[19] != "0":
            continue
        bearing = degrees(atan2(float(shot[15]) - float(shot[17]), float(shot[14]) - float(shot[16])))
        latest[target][actor] = (now, bearing)
        if now - last_window[target] < 4:
            continue
        others = [(abs((angle - bearing + 180) % 360 - 180), start, other)
                  for other, (start, angle) in latest[target].items() if actor != other and now - start <= 1]
        if not others:
            continue
        angle, start, other = max(others)
        if angle < 30:
            continue
        last_window[target] = now
        anchors = {frame["near"] for frame in frames if frame["valid"] == "1"
                   and start - .3 <= float(frame["t"]) < now + 2}
        counts["two_bearings"] += 1
        counts["recipient_near"] += target in anchors
        counts["any_of_three_near"] += bool({actor, other, target} & anchors)
        print(f"bearing {seed} {start:.3f}–{now:.3f} {other}+{actor}->{target} {angle:.1f}° near={sorted(anchors)}")


def sustained_near(frames):
    sustained = set()
    previous = None
    streak = 0
    for row in frames:
        actor = int(row["near"])
        if row["valid"] != "1" or actor < 0 or float(row["visible_height"]) < .105:
            streak = 0
        else:
            streak = streak + 1 if actor == previous and row["cut"] != "1" else 1
            if streak >= 10:
                sustained.add(actor)
        previous = actor
    return sustained


def inspect_relay(take, still, counts):
    named = {row["near"] for row in take if row["valid"] == "1" and int(row["near"]) >= 0}
    sustained = sustained_near(take)
    counts["multiple_near"] += len(named) >= 2
    counts["relay"] += len(sustained) >= 2
    counts["relay_still"] += still and len(sustained) >= 2
    counts["relay_opposing"] += len({team(actor) for actor in sustained}) >= 2
    counts["relay_three"] += len(sustained) >= 3


def inspect_exchanges(data, bands):
    frames = data["evidence"]
    first, final = float(frames[0]["t"]), float(frames[-1]["t"])
    latest = {}
    last_window = defaultdict(lambda: -10.)
    for shot in data["shot"]:
        now, actor, target = float(shot[1]), int(shot[2]), int(shot[3])
        if not first <= now <= final or shot[13] != "1" or shot[19] != "0" or team(actor) == team(target):
            continue
        pair = tuple(sorted((actor, target)))
        start, previous_range = latest.get((target, actor), (-10., 0.))
        latest[actor, target] = now, float(shot[4])
        if now - start > 1.500001 or now - last_window[pair] < 5.999999 or now + 2 > final:
            continue
        last_window[pair] = now
        distance = max(float(shot[4]), previous_range)
        label = next((f"<={limit}" for limit in (30, 75, 150) if distance <= limit), ">150")
        counts = bands[label]
        window = [row for row in frames if now <= float(row["t"]) < now + 2]
        featured = sustained_near(window).intersection(pair)
        counts["windows"] += 1
        counts["one_or_more"] += bool(featured)
        counts["both"] += len(featured) == 2


def inspect_rescue(section, counts):
    streak = 0
    for index, frame in enumerate(section):
        readable = frame["stage"] in {"7", "9"} and frame["valid"] == "1" and int(frame["proof_mask"]) & 4
        streak = streak + 1 if readable else 0
        if streak == 14:
            tail = len(section) - index - 1
            counts["pair_during_care"] += 1
            counts["tail_frames"] += tail
            counts["tail_at_least_1.5s"] += tail >= 45
            break


def inspect_launches(data, counts, groups, chosen):
    reports = {row["event_uid"]: row for row in data["predicted_vs_observed"] if row["payload"] == "rpg"}
    counts["rpg_prepares"] += sum(row[3] == "rpg" for row in data["prepare"])
    counts["rpg_reports"] += len(reports)
    for plan in data["plan"]:
        if plan["cut"] == "1" and plan["event"] == "rpgReady":
            counts["windup_cuts"] += 1
            counts["deadline"] += plan["reason"] == "deadline"
            outcome = launch_group(reports.get(plan["question_id"]))
            counts["cut_" + outcome] += 1
            chosen[area_count(data, plan["primary"], float(plan["t"]))][outcome] += 1
    for report in reports.values():
        result = launch_group(report)
        if result == "unknown":
            continue
        if result != "cancel":
            counts["rpg_released"] += 1
            counts["rpg_injury"] += bool(int(report["affected"]))
            counts["rpg_observed_any"] += bool(int(report["observed_victims"]))
        if result == "down":
            fallen = int(report["fallen"])
            observed = fallen & int(report["observed_victims"])
            counts["rpg_down_events"] += 1
            counts["rpg_down_selected"] += int(report["selected"])
            counts["rpg_down_release_seen"] += int(report["visible"])
            counts["rpg_down_people"] += fallen.bit_count()
            counts["rpg_down_read"] += observed.bit_count()
            if fallen.bit_count() >= 2:
                counts["rpg_multi_down_events"] += 1
                counts["rpg_multi_down_any_read"] += bool(observed)
        actor = report["source"]
        at = float(report["ended"] if result == "cancel" else report["release"])
        groups[area_count(data, actor, at)][result] += 1


def audit(paths):
    counts = Counter()
    motion, cuts = Counter(), Counter()
    nearby, chosen = defaultdict(Counter), defaultdict(Counter)
    exchanges = {label: Counter() for label in ("<=30", "<=75", "<=150", ">150")}
    distances, rescues = [], []
    for path in paths:
        data = read_trace(path)
        frames = data["evidence"]
        counts["frames"] += len(frames)
        cuts.update(row["action"] for row in data["plan"] if row["cut"] == "1")
        counts["standalone_moves"] += sum(row["winner"] == "move" for row in data["plan"])
        for _, group in groupby(frames, key=lambda row: row["seq"]):
            take = list(group)
            if take[0]["cut"] != "1":
                raise ValueError(f"{path.name}: invalid take at {take[0]['t']}")
            counts["takes"] += 1
            travel = sum(max(0., float(row["speed"])) for row in take) / 30
            rotation = sum(max(0., float(row["turn"])) for row in take) / 30
            still = travel < .05 and rotation < .25
            counts["still"] += still
            inspect_relay(take, still, counts)
            counts["turn_over_1"] += rotation > 1
            counts["travel_1_or_more"] += travel >= 1
            counts["straight_proxy"] += travel >= 1 and rotation <= 1
            counts["with_rest"] += any(row["event"] == "rest" for row in take)
        for row in frames:
            if float(row["speed"]) >= .05:
                motion[row["motion"]] += 1
            if row["event"] == "cross":
                partner = row["secondary"]
                counts["cross_solo" if partner == "-1" else
                       "cross_ally" if team(partner) == team(row["near"]) else "cross_opponent"] += 1
            if row["event"] == "fire" and row["valid"] == "1":
                counts["valid_fire"] += 1
                counts["with_relation"] += bool(int(row["proof_mask"]) & 4)
                counts["without_far"] += not (int(row["participant_mask"]) & (1 << int(row["secondary"])))
        for key, group in groupby(frames, key=lambda row: row["question_id"]
                                  if row["event"] in {"rescue", "aidResult"} else None):
            if key is not None:
                section = list(group)
                rescues.append(len(section) / 30)
                inspect_rescue(section, counts)
        inspect_pressure(data, counts, path.stem.split("Seed")[-1])
        inspect_exchanges(data, exchanges)
        for runner, shooter, distance, window in street_windows(data):
            distances.append(distance)
            counts["runner_near"] += any(row["near"] == runner for row in window)
            paired = [row for row in window if {row["near"], row["secondary"]} == {runner, shooter}]
            counts["pair_named"] += bool(paired)
            counts["pair_relation"] += any(int(row["proof_mask"]) & 4 for row in paired)
        inspect_launches(data, counts, nearby, chosen)
    print(f"{len(paths)} traces: {', '.join(path.stem.split('Seed')[-1] for path in paths)}")
    print("counts", dict(sorted(counts.items())))
    print("entry motion", dict(cuts), "moving samples", dict(motion))
    for label, band in exchanges.items():
        print("reciprocal shots (range band)", label, band["windows"], band["one_or_more"], band["both"])
    if rescues:
        print("rescue runs / total s / median s / >=4 s / longest s:", len(rescues), round(sum(rescues), 2),
              round(median(rescues), 2), sum(value >= 4 for value in rescues), round(max(rescues), 2))
    if distances:
        print("street windows / median m / >=50 m:", len(distances), median(distances),
              sum(value >= 50 for value in distances))
    for number in sorted(nearby):
        print("nearby", number, dict(nearby[number]), "windup cuts", dict(chosen[number]))


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="?", type=Path, default=Path(__file__).resolve().parents[2] / "game/Saved/Logs")
    parser.add_argument("--suite", choices=("Slate", "FieldCheck"))
    options = parser.parse_args()
    for suite in [options.suite] if options.suite else ["Slate", "FieldCheck"]:
        paths = sorted(options.logs.glob(f"LensCheck-{suite}-Seed*.log"))
        if not paths:
            parser.error(f"No {suite} traces under {options.logs}")
        print(suite)
        audit(paths)
