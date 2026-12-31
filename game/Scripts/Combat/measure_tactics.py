"""Compare per-round combat traces. Requires -CombatTrace, one-second snapshots."""
import argparse
import json
import math
import re
import sys
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict, deque
from pathlib import Path

TRANSIT = {"搜索","移动","跃进","迂回","找掩体","散开","突进","清剿","室内搜索","补给","后撤","匍匐"}
IDLE = {"警戒","对峙","搜索","移动","迂回","跃进","找掩体","散开","突进","室内搜索","清剿","后撤"}
FIGHT = {"警戒","对峙","射击","压制","卧倒","瞄准","隐蔽","盲射","伸枪盲射","举枪盲射","侧伸盲射","掩护","卧射","受压"}


def fire_metrics(rows, window_ms=120):
    """Use actual first/last rounds, including bursts interrupted by cover or a casualty."""
    squads, roles, sides, final = {}, {}, {}, {}
    starts, ends = [], []
    counts = Counter()
    for name, *a in rows:
        if name == "posture":
            squads[a[1]] = a[2]
        elif name == "kit":
            roles[a[0]] = a[1]
        elif name == "release" and a[2] == "frag":
            counts["frag"] += 1
            counts["frag_first_180s"] += float(a[0]) <= 180.
        elif name == "sheltered_fire":
            sides[a[1]] = a[2].split("=")[-1]  # also read pre-side-field logs
        elif name == "shot":
            who = a[1]
            at = round(1000 * float(a[0]))
            if a[7] == "1":
                if who in final:
                    ends.append((final[who], who))
                starts.append((at, who))
                if int(a[9]) != -1 and roles.get(who) == "infantry":
                    counts["cover"] += 1
                    if "hand=1" in a:
                        side = next((v[5:] for v in a if v.startswith("side=")), sides.get(who))
                        counts[{"-1":"left", "1":"right", "0":"overhead"}.get(side, "unknown")] += 1
            if who in final or a[7] == "1":
                final[who] = at
    ends.extend((t, u) for u, t in final.items())

    def simultaneous(events):
        ordered = sorted((at, who) for at, who in events if who in squads)
        times = [t for t, _ in ordered]
        count = 0
        for at, who in ordered:
            low = bisect_left(times, at - window_ms)
            high = bisect_right(times, at + window_ms)
            count += any(other != who and squads[who] == squads[other] for _, other in ordered[low:high])
        return count

    cover = counts["cover"]
    hand = sum(counts[k] for k in ("overhead", "left", "right", "unknown"))
    return dict(bursts=len(starts), squad_bursts=sum(who in squads for _, who in starts),
                window_ms=window_ms, shared_start=simultaneous(starts), shared_end=simultaneous(ends),
                rifle_cover=cover, exposed=cover-hand, overhead=counts["overhead"],
                left=counts["left"], right=counts["right"], hand_unknown=counts["unknown"],
                frag=counts["frag"], frag_first_180s=counts["frag_first_180s"])


def spacing_metrics(rows):
    """Count active person-samples at 1 Hz. A cluster has >=2 friendly neighbours within 5 m."""
    samples = defaultdict(dict)
    teams, squads = {}, {}
    stats = Counter()
    last = {}
    for tag, *a in rows:
        if tag == "posture":
            team = next((int(v[5:]) for v in a if v.startswith("team=")), None)
            # The previous two scenario traces only recorded the original, alternating squad ids.
            squads[a[1]] = int(a[2].split("=")[1])
            teams[a[1]] = squads[a[1]] % 2 if team is None else team
        elif tag == "unit" and float(a[7]) > 0:
            samples[float(a[0])][a[1]] = (float(a[2]), float(a[3]), float(a[11]), a[20] == "1")
        elif tag == "road_audit":
            stats["road_audits"] += 1
            for item in a:
                key, value = item.split("=")
                stats[key] = int(value)
        elif tag == "release" and a[3] == "crossing":
            stats["crossing_smokes"] += 1
    sustained, mixed = Counter(), Counter()
    for t, points in samples.items():
        for who, (x,y,travel,road) in points.items():
            stats["samples"] += 1
            old, walked = last.get(who,(-100,0))
            last[who] = t,travel
            if road:
                stats["road_samples"] += 1
                stats["road_still"] += t-old <= 1.2 and travel-walked <= .2
            if who not in teams:
                continue
            near = {other: math.hypot(x-a, y-b) for other, (a,b,*_) in points.items()
                    if other != who and teams.get(other) == teams[who]}
            stats["pair_3m"] += min(near.values(), default=100.) < 3
            grouped = sum(d < 5 for d in near.values()) >= 2
            cross_squad = grouped and any(d < 5 and squads[other] != squads[who] for other,d in near.items())
            stats["group_5m"] += grouped
            for active, streak, key in ((grouped, sustained, "group_5s"), (cross_squad, mixed, "mixed_5s")):
                if not active or t-old > 1.2:
                    streak[who] = 0
                if active:
                    streak[who] += 1
                    if streak[who] >= 5:
                        stats[key] += 5 if streak[who] == 5 else 1
            stats["longest_group"] = max(stats["longest_group"], sustained[who])
    return dict(stats)


def cover_metrics(rows):
    """Compare physical protection at muzzle time with actual route clearance."""
    counts = Counter()
    distances = []
    offsets = []
    review = {}
    for kind, *a in rows:
        if kind == "shot":
            data = dict(s.split("=", 1) for s in a[26:] if "=" in s)
            counts["shots"] += 1
            counts["no_slot_or_shelter"] += int(a[9]) == -1 and not int(a[11])
            counts["road_shots"] += a[10] != "0"
            counts["moving_shots"] += a[23] != "0"
            if a[22] != "0":
                counts["emergency_shots"] += 1
            counts["room_shots"] += int(a[21])
            counts["unprotected_outdoors"] += not int(a[21]) and data.get("protected_origin") != "1"
            if int(a[21]):
                counts["invalid_room"] += not (a[21] == "1" and a[9] == "-1" and a[17] == a[12] == "1"
                                                and 0 <= float(a[3]) <= 14.5)
            else:
                counts["invalid_post"] += (int(a[9]) < 0 and a[9] != "-2") or "offset_cm" not in data
                if "offset_cm" in data:
                    offset = float(data["offset_cm"])
                    if math.isfinite(offset):
                        offsets.append(offset)
                    counts["too_far"] += not 0 <= offset <= 125.
        elif kind == "cover_leg":
            data = dict(s.split("=", 1) for s in a[2:] if "=" in s)
            rays, screened = int(data["rays"]), int(data["screened"])
            if "width_pct" in data:
                width = int(data["width_pct"])
                counts["width_records"] += 1
                counts["invalid_width"] += width not in (range(60, 101, 10) if rays else (0,))
                counts["edge_legs"] += 0 < width < 100
                counts["six_tenths_legs"] += width == 60
            counts["legs"] += 1
            counts["bent"] += int(data["bends"]) > 0
            counts["screened"] += screened
            counts["uncovered"] += rays > 0 and not screened
            if rays < 0 or screened != int(rays > 0):
                counts["invalid_screen"] += 1
            counts["no_shelter"] += data["shelter"] != "1" and data["pickup"] != "1"
            counts["rescue"] += data["pickup"] == "1"
        elif kind == "exposure_edge":
            data = dict(s.split("=", 1) for s in a[2:] if "=" in s)
            width = int(data["width_pct"])
            counts["edge_steps"] += 1
            counts["six_tenths_steps"] += width == 60
            counts["invalid_width"] += width not in range(60, 100, 10)
        elif kind == "screen_impact":
            data = dict(s.split("=", 1) for s in a[2:] if "=" in s)
            counts["impacts"] += 1
            distance = float(data["clear_m"])
            if math.isfinite(distance):
                distances.append(distance)
            counts["misplaced"] += not (math.isfinite(distance) and distance >= 7.45 and data["between"] == "1")
        elif kind == "exposure_audit":
            counts["exposure_audits"] += 1
            review = {k:int(v) for k,v in (s.split("=",1) for s in a)}
        elif kind == "exposure_violation":
            counts["violations"] += 1
    return dict(**counts, min_clearance_m=min(distances,default=None),
                max_offset_cm=max(offsets,default=None), audit=review)


def smoke_metrics(rows):
    """Reconcile issued, thrown and depot-fired smoke without assuming unit numbering."""
    teams, kits, held, depots, capacity, final = {}, {}, {}, {}, {}, {}
    pending = defaultdict(deque)
    end = None
    counts = Counter()
    errors = []
    # A 120 Hz tick plus rounding of release, fuse and elimination timestamps.
    tolerance = .02

    def launch(at, owner, recipient, fuse):
        start, duration = float(at), float(fuse)
        if not (0 <= start < start + duration < math.inf):
            errors.append(f"invalid screen timing at {at}")
            return
        pending[owner, recipient].append((start, start + duration))

    for name, *a in rows:
        if name == "posture":
            team = next((v[5:] for v in a if v.startswith("team=")), None)
            if team is not None and (team not in ("0", "1") or teams.setdefault(a[1], team) != team):
                errors.append(f"invalid team for {a[1]}")
        elif name == "kit":
            if a[0] in kits or int(a[4]) < 0:
                errors.append(f"invalid kit for {a[0]}")
            kits[a[0]] = held[a[0]] = int(a[4])
        elif name == "smoke_stock":
            side, initial = a
            if side in capacity or int(initial) < 0:
                errors.append(f"invalid initial stock for team {side}")
            capacity[side] = depots[side] = int(initial)
        elif name == "smoke_delivery":
            at, side, n, balance = a
            counts["delivered"] += int(n)
            depots[side] = depots.get(side, 0) + int(n)
            if int(n) < 0 or not depots[side] == int(balance) <= capacity.get(side, -1):
                errors.append(f"delivery at {at}")
        elif name == "smoke_issue":
            at, who, side, n, inventory, balance = a
            counts["issued"] += int(n)
            depots[side] = depots.get(side, 0) - int(n)
            held[who] = held.get(who, 0) + int(n)
            if (teams.get(who) != side or int(n) <= 0 or not 0 <= depots[side] == int(balance)
                    or not held[who] == int(inventory) <= kits.get(who, -1)):
                errors.append(f"issue at {at}")
        elif name == "smoke_call":
            at, launcher, who, side, balance = a[:5]
            counts["depot"] += 1
            depots[side] = depots.get(side, 0) - 1
            if (teams.get(who) != side or int(launcher) != -2-int(side)
                    or not 0 <= depots[side] == int(balance)):
                errors.append(f"depot shot at {at}")
            launch(at, launcher, who, a[7] if len(a) > 7 else 0)
        elif name == "release" and a[2] == "smoke":
            at, who, _, purpose, recipient, inventory = a[:6]
            held[who] = held.get(who, 0) - 1
            counts["thrown"] += 1
            if purpose == "crossing":
                counts["own" if recipient == who else "assisted"] += 1
                if who not in teams or teams[who] != teams.get(recipient):
                    errors.append(f"unknown or cross-team screen at {at}")
                launch(at, who, recipient, a[8] if len(a) > 8 else 0)
            if not 0 <= held[who] == int(inventory):
                errors.append(f"throw at {at}")
        elif name == "screen_impact":
            owner = next((v[6:] for v in a[2:] if v.startswith("owner=")), None)
            flights = pending.get((owner, a[1]))
            if not flights:
                errors.append(f"unmatched screen impact at {a[0]}")
                continue
            start, due = flights.popleft()
            # A depot canister detonates on contact, a hand grenade on its fuse.
            earliest = start if int(owner) < 0 else due - tolerance
            if not earliest <= float(a[0]) <= due + tolerance:
                errors.append(f"invalid screen timing at {a[0]}")
        elif name == "expired" and int(a[1]) < 0:
            errors.append(f"depot screen expired at {a[0]}")
        elif name == "inventory_end":
            if a[1] in final:
                errors.append(f"duplicate inventory for {a[1]}")
            final[a[1]] = int(a[3])
        elif name == "end":
            end = float(a[0])
    if set(capacity) != {"0", "1"}:
        errors.append("expected initial smoke stock for both teams")
    if rows[0][0] == "Round" and (len(rows[0]) < 4 or rows[0][3] != str(len(kits))):
        errors.append("kit count does not match roster")
    if teams.keys() != kits.keys():
        errors.append("missing or unexpected team records")
    if not held or held != final:
        errors.append("missing or mismatched final smoke inventory")
    airborne = []
    for (owner, recipient), flights in pending.items():
        for start, due in flights:
            if end is not None and start - tolerance <= end <= due + tolerance:
                airborne.append(dict(owner=int(owner), recipient=int(recipient),
                                     released_s=start, fuse_deadline_s=round(due, 3)))
            else:
                errors.append(f"missing screen impact for {owner}->{recipient} released at {start}")
    return dict(**counts, airborne=len(airborne), in_flight=airborne, remaining=depots, errors=errors[:5])


def check_round(metrics):
    """Strict acceptance for current traced battles, including combined arms."""
    if not metrics:
        return ["missing fighter snapshots"]
    problems = list(metrics["smoke"]["errors"])
    if metrics["seed"] is None or metrics["end_records"] != 1:
        problems.append("expected one round header and one final result")
    result = metrics["result"] or ""
    match = re.fullmatch(r"end \d+(?:\.\d+)? winner=(-?\d+) elimination remaining (\d+) (\d+)", result)
    if not match:
        problems.append(result or "missing elimination result")
    else:
        winner, blue, red = map(int, match.groups())
        if (blue and red) or winner != (0 if blue else 1 if red else -1):
            problems.append("invalid survivors or winner")
        snapshot = metrics["final_snapshot"]
        if not snapshot["complete"]:
            problems.append("missing final units or inconsistent roster")
        if snapshot["survivors"] != [blue, red]:
            problems.append("survivors do not match final snapshot")
        if snapshot["shot_mismatches"]:
            problems.append(f"shot totals do not match for {snapshot['shot_mismatches']}")
    cover = metrics["protection"]
    road = metrics["spacing"]
    audit = cover["audit"]
    if cover.get("exposure_audits") != 1 or road.get("road_audits") != 1:
        problems.append("expected one exposure_audit and one road_audit")
    if not cover.get("shots") or not cover.get("legs"):
        problems.append("missing shots or cover legs")
    for key in ("legs", "screened"):
        if audit.get(key) != cover.get(key, 0):
            problems.append(f"{key} does not match cover_leg records")
    for fields, keys in (
        (audit, ("stopped", "gaps", "no_shelter")),
        (road, ("stops", "fighting", "unscreened")),
    ):
        for key in keys:
            if fields.get(key) != 0:
                problems.append(f"{key}={fields.get(key)}")
    if not 0 <= audit.get("sightlines", -1) <= audit.get("transit", -1):
        problems.append("invalid exposure sample counts")
    # Keep historical traces readable, but never accept partial width auditing.
    if any(key in fields for fields in (cover, audit) for key in ("edge_legs", "edge_steps")):
        if cover.get("width_records") != cover.get("legs") or cover.get("invalid_width"):
            problems.append("missing or invalid smoke width")
        for key, limit in (("edge_legs", "screened"), ("edge_steps", "sightlines")):
            if audit.get(key) != cover.get(key, 0) or not 0 <= audit[key] <= audit.get(limit, -1):
                problems.append(f"{key} does not match width records")
    if not 0 <= road.get("entries", -1) <= road.get("steps", -1):
        problems.append("invalid road sample counts")
    for key in ("uncovered", "invalid_screen", "no_shelter", "misplaced", "road_shots", "moving_shots",
                "emergency_shots", "unprotected_outdoors", "invalid_room", "invalid_post", "too_far", "violations"):
        if cover.get(key):
            problems.append(f"{key}={cover[key]}")
    return problems


def measure(lines):
    samples = defaultdict(list)
    events, cancels, retries = Counter(), Counter(), Counter()
    roster, shots = set(), Counter()
    reported, survivors, healthy = {}, {}, set()
    result = ended_at = None
    for row in lines:
        name, *a = row
        events[name] += 1
        if name == "kit":
            roster.add(a[0])
        elif name == "shot":
            shots[a[1]] += 1
        elif name == "unit":
            if float(a[7]) > 0:
                samples[int(a[1])].append(a)
            if a[0] == ended_at:
                reported[a[1]] = int(a[10])
                if float(a[7]) > 0:
                    healthy.add(a[1])
        elif name == "posture" and a[0] == ended_at:
            # Report() writes posture only for active fighters. Use it rather
            # than health rounded to one decimal at the elimination tick.
            survivors[a[1]] = next((v[5:] for v in a if v.startswith("team=")), None)
        elif name in ("end", "incomplete"):
            result = " ".join(row)
            ended_at = a[0]
        elif name == "evac_cancel":
            cancels[a[3]] += 1
        elif name == "evac_retry":
            retries[a[3]] += 1
        elif name.startswith("t=") and a[:1] == ["treatment"]:
            events["revived"] += 1
    if not samples:
        return None
    alive = Counter(survivors.values())
    snapshot = dict(complete=reported.keys() == roster and healthy <= survivors.keys() <= roster,
                    survivors=[alive["0"], alive["1"]],
                    shot_mismatches=sorted(who for who in reported.keys() | shots.keys()
                                           if reported.get(who) != shots[who]))
    live = still = road = reversals = 0
    longest_idle = longest_road = 0
    idle_at = road_at = None
    road_labels = Counter()
    def distance(a, b):
        return math.hypot(float(a[2])-float(b[2]),float(a[3])-float(b[3]))
    for who, rows in samples.items():
        pause = waiting = 0
        last_loop = -10
        for j, (before, cur) in enumerate(zip(rows, rows[1:]),1):
            if float(cur[0])-float(before[0]) > 1.2:
                pause = waiting = 0
                continue
            live += 1
            stopped = float(cur[11])-float(before[11]) <= .2
            label = cur[17]
            if stopped and cur[20] == "1":
                road_labels[label] += 1
            if stopped and cur[20] == "1" and label in FIGHT:
                road += 1
                waiting += 1
                if waiting > longest_road:
                    longest_road, road_at = waiting, (who, cur[0])
            else:
                waiting = 0
            if stopped and label in IDLE and cur[10] == before[10] and cur[22] == "0" and cur[19] == "0":
                pause += 1
                if pause > longest_idle:
                    longest_idle, idle_at = pause, (who, cur[0])
                if pause >= 5:
                    still += 5 if pause == 5 else 1
            else:
                pause = 0
            # Non-overlapping windows. Exclude peeking, rescue, reloading and fire.
            for n in (2,3,4,5):
                if j < n or j-n < last_loop:
                    continue
                first = rows[j-n]
                if (float(cur[0])-float(first[0]) > n+.2 or first[10] != cur[10] or
                    float(cur[11])-float(first[11]) < 4.75 or distance(cur,first) > 1.55):
                    continue
                if all(x[17] in IDLE | TRANSIT and x[19]=="0" for x in rows[j-n:j+1]):
                    reversals += 1
                    last_loop = j
                    break
    return dict(seed=int(lines[0][1]) if lines[0][0]=="Round" else None, smoke=smoke_metrics(lines),
                end_records=events["end"]+events["incomplete"], final_snapshot=snapshot, result=result,
                protection=cover_metrics(lines), spacing=spacing_metrics(lines), fire=fire_metrics(lines),
                active_seconds=live, idle_5s_seconds=still, road_stopped_seconds=road,
                returns=reversals, per_1000s=[round(1000*i/max(1,live),2) for i in (still,road,reversals)],
                longest_idle=[longest_idle,idle_at], longest_road=[longest_road,road_at],
                road_labels=road_labels, actions={k:events[k] for k in
                    ("relocate","drag","drop","aid_site","aid","revived")}, cancel=cancels,retry=retries)


def round_rows(path):
    rows = []
    with path.open(encoding="utf-8",errors="replace") as log:
        for line in log:
            _, sep, payload = line.partition("LogCombat: Display: ")
            if not sep:
                continue
            row = payload.split()
            if not row:
                continue
            if row[0] == "Round":
                if rows and rows[0][0] == "Round":
                    yield rows
                rows = []
            rows.append(row)
    if rows:
        yield rows


def rounds(path):
    for rows in round_rows(path):
        yield measure(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="fail on incomplete current-format battles or missing/failed movement and firing audits")
    parser.add_argument("logs",type=Path,nargs="+")
    args = parser.parse_args()
    failed = False
    for file in args.logs:
        count = 0
        for count, rows in enumerate(round_rows(file), 1):
            try:
                metrics = measure(rows)
            except (ValueError, KeyError, IndexError, OverflowError) as error:
                print(f"{file.name} round {count} malformed trace: {error}", file=sys.stderr)
                failed = True
                continue
            if metrics:
                print(json.dumps(dict(log=file.name,**metrics),ensure_ascii=False))
            if args.check:
                errors = check_round(metrics)
                if errors:
                    print(f"{file.name} round {count}", ", ".join(errors), file=sys.stderr)
                    failed = True
        if args.check and not count:
            print(f"{file.name} has no combat rounds", file=sys.stderr)
            failed = True
    raise SystemExit(int(failed))
