"""Compare single-round, hands-off Snowford runs with -CombatTrace enabled."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re

from analyze_director import grenade_coverage


def report(path):
    shots = []
    preparations = {}
    story_violations = []
    releases = Counter()
    sampled_duration = Counter()
    visible = Counter()
    filmed = set()
    flights = set()
    flight_entries = set()
    incoming = set()
    rocket_flight = set()
    impacts = set()
    flight_cuts = Counter()
    projectile_framing = Counter()
    projectile_samples = Counter()
    visible_projectile_samples = Counter()
    grenade_samples = Counter()
    visible_grenade_samples = Counter()
    grenade_rows = defaultdict(list)
    projectile_phase_violations = []
    grenade_handoff_spikes = []
    previous_projectile_phase = None
    impact_motion_spikes = []
    impact_cuts = 0
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "LogCombat: Display: release " in line:
            payload = line.split("Display: release ", 1)[1].split()[2]
            if payload in ("rpg", "frag"):
                releases[payload] += 1
        if "SnowfordDirector " not in line:
            continue
        record = line.split("SnowfordDirector ", 1)[1]
        row = dict(re.findall(r"(\w+)=([^ ]+)", record))
        key = row.get("key")
        if record.startswith("shot="):
            shots.append(row)
            if row.get("plan_id") and row.get("transition") == "cut" and row.get("axisflip") == "1":
                raise ValueError(f"{path}: director crossed the established line at {row.get('t')}s")
            if row.get("reason") == "incoming_same_sector" and key:
                incoming.add(key)
            if row.get("shot") == "3" and row.get("stage") == "1" and key:
                at = float(row["t"])
                if key in preparations:
                    story_violations.append(
                        f"key {key} reused at {at:.2f}s (first shot at {preparations[key]:.2f}s)")
                preparations[key] = at
        elif record.startswith("flight "):
            if row.get("visible", "1") == "1" and key:
                flight_entries.add(key)
                flights.add(key)
            if key:
                # An approach can start a second angle for the same rocket.
                # A later good entry cannot erase an earlier failure.
                projectile_framing[key] = min(projectile_framing.get(key, 1), int(row.get("rocketfr") == "1"))
                if row.get("payload") == "rpg":
                    rocket_flight.add(key)
                    flight_cuts[key] += int(row.get("cut") == "1")
        elif record.startswith("release_in_frame ") and row["visible"] == "1":
            visible[row["payload"]] += 1
            if key:
                filmed.add(key)
        elif record.startswith("impact "):
            if ((row.get("cut") == "1" and row.get("arrivalvis") == "1") or
                    (row.get("cut") != "1" and row.get("lensvis") == "1") or
                    row.get("visible") == "1"):
                impacts.add(key)
            impact_cuts += int(row.get("cut") == "1")
        elif record.startswith("camera "):
            phase = row.get("phase", "")
            if "dt" in row:
                sampled_duration["travel" if phase == "transition" else row["shot"]] += float(row["dt"])
            if phase in ("projectile_handoff", "projectile_reframe", "flight_sector", "flight_shoulder"):
                speed = float(row.get("speed", "0"))
                yawrate = float(row.get("yawrate", "0"))
                pitchrate = float(row.get("pitchrate", "0"))
                fixed_lane = phase in ("flight_sector", "flight_shoulder")
                if ((fixed_lane and (speed > 600.0 or yawrate > 18.0 or pitchrate > 15.0)) or
                        speed > 6000.0 or yawrate > 105.0 or pitchrate > 85.0):
                    projectile_phase_violations.append({
                        "phase": phase, "key": key,
                        "t": float(row.get("t", "0")),
                        "speed_cm_s": round(speed),
                        "yaw_deg_s": round(yawrate, 1),
                        "pitch_deg_s": round(pitchrate, 1),
                    })
            if phase == "grenade_follow" and previous_projectile_phase in (
                    "projectile_handoff", "projectile_reframe"):
                speed = float(row.get("speed", "0"))
                if speed > 3500.0:
                    grenade_handoff_spikes.append({
                        "key": key, "t": float(row.get("t", "0")),
                        "speed_cm_s": round(speed),
                    })
            previous_projectile_phase = phase
            if row.get("ordrocket") == "1" and key:
                projectile_samples[key] += 1
                if row.get("ordvis") == "1":
                    visible_projectile_samples[key] += 1
                    flights.add(key)
            if row.get("shot") == "3" and row.get("stage") == "2" and \
                    row.get("ordrocket") == "0" and key:
                grenade_samples[key] += 1
                if row.get("ordvis") == "1":
                    visible_grenade_samples[key] += 1
                    # A projectile can enter the receiving angle later. This
                    # does not credit a release recorded in another shot.
                    flights.add(key)
                grenade_rows[key].append(row)
            if row.get("shot") == "3" and row.get("stage") == "3":
                speed = float(row.get("speed", "0"))
                yawrate = float(row.get("yawrate", "0"))
                if speed > 2500.0 or yawrate > 45.0:
                    impact_motion_spikes.append({
                        "key": key, "t": float(row.get("t", "0")),
                        "speed_cm_s": round(speed), "yaw_deg_s": round(yawrate, 1),
                    })
        event = record.split(" ", 1)[0]
        if event in ("release_in_frame", "flight", "impact") and key in preparations:
            at = float(row["t"])
            prepared = preparations[key]
            # Trace times round to hundredths of a second.
            if at < prepared - .01:
                story_violations.append(
                    f"{event} at {at:.2f}s predates its preparation shot at {prepared:.2f}s (key {key})")

    if len(shots) < 2:
        raise ValueError(f"{path}: expected a complete unattended director run")
    duration = Counter()
    for current, following in zip(shots, shots[1:]):
        interval = float(following["t"]) - float(current["t"])
        if interval < 0:
            raise ValueError(f"{path}: battle restarted, use a single round")
        travel = min(float(current["seconds"]), interval)
        duration["travel"] += travel
        duration[current["shot"]] += interval - travel
    if sum(sampled_duration.values()) > 0:
        duration = sampled_duration
    total = sum(duration.values())
    if total <= 0:
        raise ValueError(f"{path}: no elapsed battle time")
    if story_violations:
        raise ValueError(f"{path}: ordnance story identity mismatch: {'; '.join(story_violations)}")
    first = next((float(s["t"]) for s in shots if s["shot"] in ("1", "2", "6")), None)
    # Each segment has exactly one second shot if it reached two or more.
    quick = Counter(s.get("quick") for s in shots)
    flight_sample_count = sum(projectile_samples.values())
    visible_flight_sample_count = sum(visible_projectile_samples.values())
    coverage = {key: grenade_coverage(rows) for key, rows in grenade_rows.items()}
    result = dict(
        measured_seconds=round(total, 2),
        travel_seconds=round(duration["travel"], 2),
        first_detail_at=first,
        detail_percent=round(100 * (duration["1"] + duration["2"] + duration["6"]) / total, 1),
        shoulder_shots=sum(s["shot"] == "6" for s in shots),
        two_or_more_quick_shots=quick["2"],
        three_quick_shots=quick["3"],
        combat_releases=releases or None,
        visible_releases=visible,
        preparation_shots=len(preparations),
        flight_visible_on_entry=len(flight_entries),
        flight_visible_later=len(flights - flight_entries),
        incoming_without_release=len(incoming - filmed),
        grenade_flights={key: dict(samples=count, visible=visible_grenade_samples[key],
                                   release_visible=key in filmed, entered_visible=key in flight_entries,
                                   impact_visible=key in impacts,
                                   readable_chain=key in filmed and key in impacts and
                                       coverage[key]["readable_flight"], **coverage[key])
                         for key, count in grenade_samples.items()},
        visible_release_flight_impact=len(filmed & flights & impacts) if any(
            "key" in s for s in shots) else None,
        visible_impact_cuts=impact_cuts,
        rocket_launches=len(rocket_flight),
        rocket_flight_cuts=sum(flight_cuts.values()),
        rocket_projectile_samples=flight_sample_count,
        rocket_visible_samples=visible_flight_sample_count,
        rocket_visible_percent=round(100*visible_flight_sample_count/max(1,flight_sample_count),1)
            if flight_sample_count else None,
        grenade_flight_samples=sum(grenade_samples.values()),
        grenade_visible_samples=sum(visible_grenade_samples.values()),
        grenade_visible_percent=round(100*sum(visible_grenade_samples.values())/
            max(1,sum(grenade_samples.values())),1) if grenade_samples else None,
        impact_motion_spikes=impact_motion_spikes,
        projectile_phase_violations=projectile_phase_violations,
        grenade_handoff_spikes=grenade_handoff_spikes,
        grenade_context_violations=[
            key for key, facts in coverage.items()
            if not facts["readable_flight"]
        ],
    )
    failed = [key for key in rocket_flight if not projectile_framing[key]]
    if failed:
        raise ValueError(f"{path}: RPG flight camera did not enter a visible projectile composition for keys {failed}")
    # A very short rocket flight can finish before the 0.25 s camera sampler
    # emits its first row. The transition record itself still carries the
    # visible projectile decision. Require sampled visibility when samples
    # exist, while keeping short-range, physically valid impacts in the report.
    unseen = [key for key in rocket_flight
              if projectile_samples[key] and not visible_projectile_samples[key]]
    if unseen:
        raise ValueError(f"{path}: the RPG was never visible in its flight camera for keys {unseen}")
    if impact_motion_spikes:
        raise ValueError(f"{path}: impact camera jumped during the follow-through: {impact_motion_spikes}")
    if projectile_phase_violations:
        raise ValueError(f"{path}: projectile transition exceeded the comfort envelope: {projectile_phase_violations}")
    if grenade_handoff_spikes:
        raise ValueError(f"{path}: grenade follow had a handoff catch-up spike: {grenade_handoff_spikes}")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", type=Path, nargs="+")
    args = parser.parse_args()
    print(json.dumps({str(p): report(p) for p in args.logs}, indent=2))
