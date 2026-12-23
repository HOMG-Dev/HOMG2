"""Verify the two projectile surface fixtures and rendered combat using opt-in UE logs."""
import argparse
from pathlib import Path
import re

ROUND = re.compile(
    r"gun_fx ([\d.]+) id=(\d+) heavy=(\d) start=([-\d,]+) end=([-\d,]+) "
    r"surface=(\d) hit=(\d) block=(\d) travel=([\d.]+)"
)


def read(path):
    log = path.read_text(encoding="utf8", errors="replace")
    for bad in ("Fatal error:", "Ensure condition failed", "LogCombat: Error:", "Failed to compile Material",
                "LogShaderCompilers: Error:", "LogAutomationController: Error:"):
        if bad in log:
            raise ValueError((path, bad))
    if "LogExit: Exiting." not in log or "-CombatFXTrace" not in log:
        raise ValueError(f"Incomplete capture or missing -CombatFXTrace in {path}")
    events = ROUND.findall(log)
    if not events or len(events) != log.count("Display: gun_fx "):
        raise ValueError(f"Missing or malformed gun events in {path}")
    for at, unit, heavy, start, end, kind, hit, block, duration in events:
        if (int(kind) > 6 or not .015 <= float(duration) <= .286 or
                (hit == "1" and kind != "0") or (block == "1" and kind == "0")):
            raise ValueError((path, at, unit, "unexpected contact or flight duration"))
    return log, events


def fixture(path, view, expected):
    log, events = read(path)
    if f"Projectile clip {view} complete" not in log or log.count("Deployment passed: gun effect contact") != 7:
        raise ValueError(f"View {view} did not finish its seven checks")
    pattern = [(int(e[5]), int(e[6]), int(e[7])) for e in events]
    if pattern != [(expected, 0, 1)] * 5 + [(0, 0, 0), (0, 1, 0)]:
        raise ValueError((path, "wrong contact types", pattern))
    if len({event[4] for event in events[:5]}) != 5:
        raise ValueError(f"Repeated impact points in {path}")
    print(f"View {view} passed: five contacts, clear sky and body hit")


def battle(path):
    log, events = read(path)
    # The capture may fast-forward through older shots before the first
    # presented frame. Only compare the contiguous interval after that.
    sequence = log[log.index("Display: gun_fx "):]
    shots = [line.split("Display: shot ")[1].split() for line in sequence.splitlines() if "Display: shot " in line]
    if "Film out " not in log or len(shots) != len(events):
        raise ValueError((path, "rendered shots vs events", len(shots), len(events)))
    for shot, event in zip(shots, events):
        if abs(float(shot[0])-float(event[0])) > .0006 or (shot[1], shot[4], shot[18]) != (event[1], event[6], event[7]):
            raise ValueError((path, "shot mismatch", shot, event))
        if event[7] == "1":
            xy = [int(x) for x in event[4].split(",")[:2]]
            if any(abs(x-100*float(y)) > 1.1 for x, y in zip(xy, shot[19:21])):
                raise ValueError((path, "tracer extended past cover", shot, event))
    print(f"{path.name} passed: {len(shots)} rendered shots, one visual event per shot")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("snow", type=Path)
    parser.add_argument("paving", type=Path)
    parser.add_argument("combat", type=Path, nargs="+")
    args = parser.parse_args()
    fixture(args.snow, 25, 1)
    fixture(args.paving, 26, 2)
    for capture in args.combat:
        battle(capture)
