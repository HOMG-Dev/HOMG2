"""Verify the first run and self-dressing animation on Snowford seed 323."""
import argparse
from collections import defaultdict, namedtuple
import json
import math
from pathlib import Path
import statistics

Pose = namedtuple("Pose", "time id x y stride crouch hip lx ly lz rx ry rz yaw progress gun roll wrap gap hands width")


def turning_contacts(data, fps):
    """Look across both squads for planted feet while the body changes heading."""
    slips = []
    for poses in data.values():
        for side in ("l", "r"):
            planted = []
            for a, b in zip(poses, poses[1:]):
                running = b.stride > .96 and math.hypot(b.x - a.x, b.y - a.y) * fps > 330
                if running and getattr(b, side + "z") < 2:
                    planted.append((getattr(b, side + "x"), getattr(b, side + "y"), b.yaw))
                    continue
                if len(planted) >= max(3, int(fps * .05)):
                    rotation = abs((planted[-1][2] - planted[0][2] + 180) % 360 - 180)
                    if rotation > 5:
                        slips.append(max(math.dist(planted[0][:2], pos[:2]) for pos in planted))
                planted = []
    assert len(slips) >= 10 and max(slips) < 4, slips
    return slips


def check(log, fps):
    data = defaultdict(list)
    text = log.read_text(encoding="utf8", errors="replace")
    assert "LogExit: Exiting." in text and "LogCombat: Error:" not in text
    for line in text.splitlines():
        if "LogCombat: Display: pose " in line:
            pose = Pose(*map(float, line.split("Display: pose ")[1].split()))
            assert all(map(math.isfinite, pose)), pose
            data[int(pose.id)].append(pose)
    assert len(data) == 14
    # The first blue rifleman runs straight across open ground in this window.
    run = [p for p in data[0] if 1.7 <= p.time < 3.9]
    assert abs(len(run) - fps * 2.2) <= 2
    assert all(p.stride > .98 and p.crouch < .02 for p in run)
    assert statistics.median(p.hip for p in run) > 84
    speed = [fps * math.hypot(a.x-b.x, a.y-b.y) for a, b in zip(run, run[1:])]
    assert min(speed) > 480 and max(speed) < 570, (min(speed), max(speed))
    # One value per complete stance. The ball can pivot as the heel rolls.
    slips = []
    for side in ("l", "r"):
        planted = []
        for p in run:
            if getattr(p, side+"z") < 2:
                planted.append((getattr(p, side+"x"), getattr(p, side+"y")))
            else:
                if len(planted) >= 3:
                    slips.append(max(math.dist(planted[0], q) for q in planted))
                planted = []
    assert len(slips) >= 5 and max(slips) < 3, slips
    # This unit treats its own injury behind a wall. The hand follows the
    # forearm while the cloth grows, then the weapon is reattached.
    treatment = [p for p in data[7] if .29 < p.progress < .72]
    assert len(treatment) >= fps and all(not p.gun and p.roll and p.wrap for p in treatment)
    assert all(5 < p.gap < 11 for p in treatment)
    assert treatment[0].width < .4 and treatment[-1].width > .9
    # The roll moves around the arm, so both hands should stay close
    # throughout the wrap and separate again when the rifle is raised.
    assert all(p.hands < 18 for p in treatment)
    assert treatment[0].hands - treatment[-1].hands > 3
    after = [p for p in data[7] if 9.55 < p.time < 9.95]
    assert after and all(p.gun and not p.roll and p.wrap and p.width == 1 and p.hands > 25 for p in after)
    turns = turning_contacts(data, fps)
    return dict(fps=fps, contacts=len(slips), turn_contacts=len(turns),
                max_turn_slip_cm=round(max(turns), 3),
                median_slip_cm=round(statistics.median(slips), 2), max_slip_cm=round(max(slips), 2),
                median_hip_cm=round(statistics.median(p.hip for p in run), 2),
                dressing_frames=len(treatment), grip_restored=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    parser.add_argument("--prefix", default="stance")
    args = parser.parse_args()
    folder = args.folder
    checks = [check(folder / f"{args.prefix}{fps}.log", fps) for fps in (30, 60, 120)]
    (folder / "animation.json").write_text(json.dumps(checks, indent=2), encoding="utf8")
    print(*checks, sep="\n")
