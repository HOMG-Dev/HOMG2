"""Find Snowford rehearsal material from positions alone, never from camera or event names."""

from argparse import ArgumentParser
from collections import Counter, defaultdict
from itertools import combinations
from math import dist, hypot
from pathlib import Path


ROSTERS = ((0, 1, 2, 3, 4, 5, 6, 14), (7, 8, 9, 10, 11, 12, 13, 15))


def samples(path):
    frames = defaultdict(dict)
    with path.open(encoding="utf-8", errors="replace") as source:
        for line in source:
            fields = line.partition("LogCombat: Display: unit ")[2]
            if not fields:
                continue
            second, person, east, north, height, _, _, health, *_ = fields.split()
            frame = frames[round(float(second))]
            actor = int(person)
            if actor in frame:
                raise ValueError(f"{path.name}: duplicate {person} at {second}")
            frame[actor] = (float(east), float(north), float(height)) if float(health) > 0 else None
    if not frames:
        raise ValueError(f"{path.name}: no unit positions")
    return frames


def difference(destination, origin):
    return tuple(after - before for after, before in zip(destination, origin))


def alignment(first, second):
    return sum(left * right for left, right in zip(first, second)) / (hypot(*first) * hypot(*second))


def early_cues(first, middle):
    start, current = dist(*first), dist(*middle)
    before = tuple(difference(finish, origin) for origin, finish in zip(first, middle))
    if max(start, current) <= 8 and min(hypot(*vector) for vector in before) >= 3 and alignment(*before) >= .75:
        yield "separate"
    if current <= 4 and start >= current + 2:
        yield "opposite"


def changes(points, cues):
    left, right = zip(*points)
    distances = [dist(first, second) for first, second in points]
    full = difference(left[4], left[0]), difference(right[4], right[0])
    after = sorted((dist(left[2], left[4]), dist(right[2], right[4])))
    if ("separate" in cues and after[0] <= 1 and after[1] >= 4
            and distances[4] >= distances[2] + 3):
        yield "separate", 4
    if ("opposite" in cues and min(hypot(*vector) for vector in full) >= 5
            and alignment(*full) <= -.70 and distances[4] >= distances[2] + 2):
        yield "opposite", 4
    if len(points) >= 7:
        for first, second in ((left, right), (right, left)):
            anchor = first[2]
            if (max(dist(anchor, first[index]) for index in (0, 1)) <= 1 and distances[2] >= 5
                    and min(dist(anchor, first[index]) for index in (5, 6)) >= 4
                    and max(dist(anchor, second[index]) for index in (5, 6)) <= 2):
                yield "replace", 6
                break


def opportunities(frames, forecast=None):
    last = {}
    for start in sorted(frames):
        for team in ROSTERS:
            for first, second in combinations(team, 2):
                positions = []
                for offset in range(7):
                    frame = frames.get(start + offset, {})
                    if not frame.get(first) or not frame.get(second):
                        break
                    positions.append((frame[first], frame[second]))
                if len(positions) < 3:
                    continue
                cues = tuple(early_cues(positions[0], positions[2]))
                complete = len(positions) >= 5
                outcomes = dict(changes(positions, cues)) if complete else {}
                if forecast is not None:
                    for kind in cues:
                        forecast[kind, "cues"] += 1
                        forecast[kind, "incomplete"] += not complete
                        forecast[kind, "matches"] += kind in outcomes
                for kind, length in outcomes.items():
                    key = kind, first, second
                    if start - last.get(key, -10) < 8:
                        continue
                    last[key] = start
                    yield kind, first, second, start, start + length


def check_variants(frames, base, name):
    swaps = dict(zip(ROSTERS[0] + ROSTERS[1], ROSTERS[1][::-1] + ROSTERS[0][::-1]))
    transforms = {
        "mirror": lambda east, north, height: (-east, north, height),
        "turn90": lambda east, north, height: (north, -east, height),
        "translation": lambda east, north, height: (east + 6.4, north - 5.1, height),
        "swap": lambda east, north, height: (east, north, height),
    }
    for variant, transform in transforms.items():
        mapping = swaps if variant == "swap" else {}
        altered = {
            moment: {mapping.get(actor, actor): transform(*point) if point else None
                     for actor, point in frame.items()} for moment, frame in frames.items()
        }
        expected = {(kind, *sorted((mapping.get(first, first), mapping.get(second, second))), start, end)
                    for kind, first, second, start, end in base}
        difference_set = set(opportunities(altered)) ^ expected
        if difference_set:
            raise ValueError(f"{name}: changed under {variant}: {difference_set}")
    for cutoff in (24, 63, 97):
        earlier = {moment: frame for moment, frame in frames.items() if moment <= cutoff}
        if set(opportunities(earlier)) != {window for window in base if window[-1] <= cutoff}:
            raise ValueError(f"{name}: prefix mismatch at {cutoff}")


def inspect(paths, check):
    totals = Counter()
    appearances = Counter()
    forecast = Counter()
    unique_pairs = set()
    for path in paths:
        seed = path.stem.split("Seed")[-1]
        frames = samples(path)
        seen = set()
        windows = list(opportunities(frames, forecast))
        if check:
            check_variants(frames, windows, path.name)
        for kind, first, second, start, finish in windows:
            separations = [dist(frames[moment][first], frames[moment][second])
                           for moment in range(start, finish + 1)]
            print(f"{seed:>4} {start:3}–{finish:<3} {kind:<9} {first:2} / {second:2} m:",
                  " ".join(f"{value:.2f}" for value in separations))
            totals[kind] += 1
            seen.add(kind)
            unique_pairs.add((seed, first, second))
        appearances.update(seen)
    print(f"{len(paths)} traces; {sum(totals.values())} matching windows; "
          f"{len(unique_pairs)} distinct (seed, pair) keys")
    for kind in ("separate", "opposite", "replace"):
        print(f"{kind}: {totals[kind]} windows in {appearances[kind]} traces")
    for kind in ("separate", "opposite"):
        print(f"{kind} raw: {forecast[kind, 'cues']} cues, {forecast[kind, 'incomplete']} incomplete, "
              f"{forecast[kind, 'matches']} matched at +2s")
    if check:
        print(f"PASS: {len(paths) * 4} spatial/identity variants, {len(paths) * 3} prefixes")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="?", type=Path, default=Path(__file__).resolve().parents[2] / "game/Saved/Logs")
    parser.add_argument("--suite", choices=("Slate", "FieldCheck"))
    parser.add_argument("--seed", type=int, help="inspect only this seed in the specified suite")
    parser.add_argument("--check", action="store_true", help="verify spatial, roster and time-prefix invariance")
    options = parser.parse_args()
    if options.seed is not None and not options.suite:
        parser.error("--seed requires --suite")
    suffix = str(options.seed) if options.seed is not None else "*"
    for suite in [options.suite] if options.suite else ["Slate", "FieldCheck"]:
        paths = sorted(options.logs.glob(f"LensCheck-{suite}-Seed{suffix}.log"))
        if not paths:
            parser.error(f"No matching {suite} traces under {options.logs}")
        print(suite)
        inspect(paths, options.check)
