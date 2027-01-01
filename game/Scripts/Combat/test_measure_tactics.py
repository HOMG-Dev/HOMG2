"""Offline checks for Snowford's per-round movement, fire and smoke audit."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import measure_tactics as tactics


# The two blue soldiers do not have consecutive IDs. One assists the other;
# the last red depot canister is still in flight at elimination.
TRACE = """Round 323 ready. 3 soldiers. HandGrip=1 Muzzle=1
smoke_stock 0 32
smoke_stock 1 32
kit 0 infantry 30 4 2 0
kit 1 infantry 30 4 2 0
kit 2 heavy 100 0 3 8
posture 0.03 0 squad=0 team=0
posture 0.03 1 squad=1 team=1
posture 0.03 2 squad=2 team=0
unit 0.03 0 -120.32 5.38 0.00 0 0 100.0 0.0 100.0 0 0.0 -1 0 0 0 0 准备 -1 0 0 0.00 0
unit 0.03 1 120.32 5.38 0.00 0 0 100.0 0.0 100.0 0 0.0 -1 0 0 0 0 准备 -1 0 0 0.00 0
unit 0.03 2 -119.32 5.38 0.00 0 0 100.0 0.0 100.0 0 0.0 -1 0 0 0 0 准备 -1 0 0 0.00 0
release 4.267 2 smoke crossing 0 2 -102.03 -3.26 2.85 crossing 0
screen_impact 7.117 0 owner=2 waiting=1 clear_m=7.450 between=1
cover_leg 9.533 0 length=12.05 bends=1 wait=5.50 shelter=1 rays=3 screened=1 pickup=0
smoke_issue 12.000 2 0 1 3 31
smoke_delivery 15.000 0 1 32
smoke_call 18.000 -3 1 1 31 100.00 5.40 2.520
shot 19.700 2 1 35.2 0 34.6 0 1 10 92 0 1 1 -6.9 14.1 28.0 18.7 0 1 79.20 27.60 0 0 0 0 3.07 protected_origin=1 offset_cm=125.0
shot 19.800 0 1 14.5 1 0.0 0 1 2 -1 0 0 1 18.1 -17.6 11.5 -17.4 1 0 11.50 -17.30 1 0 0 1 13.90 protected_origin=0 offset_cm=0.0
inventory_end 20.00 0 4 2 0
inventory_end 20.00 1 4 2 0
inventory_end 20.00 2 0 3 8
road_audit steps=32 stops=0 fighting=0 unscreened=0 entries=1 recoveries=0
exposure_audit legs=1 screened=1 transit=90 stopped=0 sightlines=50 gaps=0 no_shelter=0
end 20.00 winner=0 elimination remaining 2 0
posture 20.00 0 squad=0 team=0
posture 20.00 2 squad=2 team=0
unit 20.00 0 18.10 -17.60 0.00 0 0 100.0 0.0 100.0 1 138.5 -1 0 0 0 0 警戒 -1 0 0 0.00 0
unit 20.00 1 11.50 -17.40 0.00 0 0 0.0 0.0 100.0 0 110.1 -1 0 0 0 0 倒地 -1 0 0 0.00 0
unit 20.00 2 -6.90 14.10 0.00 0 0 100.0 0.0 100.0 1 115.5 -1 0 0 0 0 警戒 92 1 0 0.00 0"""


def read(trace):
    return tactics.measure([line.split() for line in trace.splitlines() if line])


class TacticsAuditTests(unittest.TestCase):
    def reject_changes(self, changes):
        for before, after, message in changes:
            with self.subTest(change=before, replacement=after):
                self.assertEqual(TRACE.count(before), 1)
                errors = tactics.check_round(read(TRACE.replace(before, after)))
                self.assertIn(message, "; ".join(errors))

    def test_valid_limits_and_last_canister_in_flight(self):
        result = read(TRACE)
        self.assertEqual(tactics.check_round(result), [])
        self.assertEqual(result["protection"]["room_shots"], 1)
        self.assertEqual(result["spacing"]["pair_3m"], 2)
        smoke = result["smoke"]
        self.assertEqual(smoke["remaining"], {"0": 32, "1": 31})
        self.assertEqual((smoke["assisted"], smoke["depot"], smoke["airborne"]), (1, 1, 1))
        self.assertEqual(smoke["in_flight"], [dict(owner=-3, recipient=1, released_s=18., fuse_deadline_s=20.52)])

    def test_early_depot_contact_and_rescue_pickup(self):
        # Depot impact can precede its fuse; the pickup itself need not be a post.
        trace = TRACE.replace("shelter=1", "shelter=0").replace("pickup=0", "pickup=1")
        trace = trace.replace("18.000 -3", "16.000 -3").replace(
            "shot 19.700", "screen_impact 18.400 1 owner=-3 clear_m=8.10 between=1\nshot 19.700")
        result = read(trace)
        self.assertEqual(tactics.check_round(result), [])
        self.assertEqual(result["protection"]["rescue"], 1)
        self.assertEqual(result["smoke"]["airborne"], 0)

    def test_result_and_audit_records(self):
        end = next(row for row in TRACE.splitlines() if row.startswith("end "))
        self.reject_changes([
            (end, "", "missing elimination result"),
            (end, "incomplete 20.00 remaining 1 1", "incomplete"),
            (end, end + "\n" + end, "one final result"),
            ("winner=0", "winner=1", "invalid survivors or winner"),
            ("remaining 2 0", "remaining 1 0", "survivors do not match"),
            ("unit 20.00 1", "unit 19.99 1", "missing final units"),
            ("posture 20.00 0", "posture 19.99 0", "survivors do not match"),
            ("1 138.5", "2 138.5", "shot totals do not match"),
            ("shot 19.700", "other 19.700", "shot totals do not match"),
            ("exposure_audit ", "other ", "one exposure_audit"),
            ("road_audit ", "other ", "one road_audit"),
            ("cover_leg ", "other ", "missing shots or cover legs"),
            ("legs=1", "legs=2", "legs does not match"),
            ("sightlines=50", "sightlines=91", "invalid exposure sample counts"),
            ("entries=1", "entries=33", "invalid road sample counts"),
        ])

    def test_transit_and_actual_discharge(self):
        self.reject_changes([
            (key + "=0", key + "=1", key + "=1")
            for key in ("stops", "fighting", "unscreened", "stopped", "gaps", "no_shelter")
        ] + [
            ("shelter=1", "shelter=0", "no_shelter=1"),
            ("rays=3 screened=1", "rays=3 screened=0", "uncovered=1"),
            ("rays=3 screened=1", "rays=0 screened=1", "invalid_screen=1"),
            ("0 0 0 0 3.07", "0 0 1 0 3.07", "moving_shots=1"),
            ("0 0 0 0 3.07", "0 1 0 0 3.07", "emergency_shots=1"),
            ("92 0 1 1", "92 1 1 1", "road_shots=1"),
            ("protected_origin=1", "protected_origin=0", "unprotected_outdoors=1"),
            ("14.5 1 0.0", "14.6 1 0.0", "invalid_room=1"),
            ("-1 0 0 1 18.1", "-1 0 0 0 18.1", "invalid_room=1"),
            ("offset_cm=125.0", "offset_cm=125.1", "too_far=1"),
            ("offset_cm=125.0", "offset_cm=nan", "too_far=1"),
        ])

    def test_smoke_edge_width_and_step_reconciliation(self):
        edge = "exposure_edge 9.567 0 at=1.20,1.10 observer=6.40,1.12 width_pct=60"
        leg = "pickup=0 width_pct=60"
        trace = TRACE.replace("pickup=0", leg + "\n" + edge).replace(
            "no_shelter=0", "no_shelter=0 edge_legs=1 edge_steps=1")
        result = read(trace)
        self.assertEqual(tactics.check_round(result), [])
        self.assertEqual(result["protection"]["six_tenths_steps"], 1)
        self.assertEqual(result["protection"]["six_tenths_legs"], 1)
        for old, new, message in [
            (leg, "pickup=0 width_pct=50", "invalid smoke width"),
            (leg, "pickup=0 width_pct=110", "invalid smoke width"),
            (leg, "pickup=0", "invalid smoke width"),
            (leg, "pickup=0 width_pct=100", "edge_legs"),
            ("rays=3 screened=1", "rays=0 screened=0", "invalid smoke width"),
            (edge, edge.replace("60", "40"), "invalid smoke width"),
            (edge, "", "edge_steps"),
            ("edge_legs=1", "", "edge_legs"),
            ("edge_steps=1", "edge_steps=2", "edge_steps"),
        ]:
            with self.subTest(change=old, replacement=new):
                self.assertIn(message, "; ".join(tactics.check_round(read(trace.replace(old, new)))))

    def test_inventory_and_flight_accounting(self):
        self.reject_changes([
            ("smoke_stock 1 32", "", "initial smoke stock"),
            ("kit 2 heavy 100 0 3 8", "kit 2 heavy 100 0 3 8\nkit 2 heavy 100 0 3 8", "invalid kit"),
            ("2 0 3 8", "2 0 2 8", "mismatched final smoke inventory"),
            ("0 1 3 31", "0 1 3 30", "issue at"),
            ("0 1 32", "0 2 33", "delivery at"),
            ("-3 1 1 31", "-2 1 1 31", "depot shot at"),
            ("crossing 0 2", "crossing 1 2", "cross-team"),
            ("clear_m=7.450", "clear_m=7.449", "misplaced=1"),
            ("clear_m=7.450", "clear_m=inf", "misplaced=1"),
            ("between=1", "between=0", "misplaced=1"),
            ("shot 19.700", "expired 19.69 -3\nshot 19.700", "depot screen expired"),
            ("screen_impact ", "other ", "missing screen impact"),
            ("owner=2", "owner=0", "unmatched screen impact"),
            ("7.117 0", "7.317 0", "invalid screen timing"),
            ("18.000 -3", "16.000 -3", "missing screen impact"),
        ])

    def test_personal_smoke_and_ordinary_smoke_use_different_ledgers(self):
        trace = TRACE.replace("smoke crossing 0", "smoke crossing 2").replace(
            "7.117 0 owner=2", "7.117 2 owner=2")
        trace = trace.replace("smoke_issue", "release 10.267 0 smoke advance 2 1 0 0 2.85 advance 0\nsmoke_issue")
        result = read(trace.replace("20.00 0 4 2 0", "20.00 0 4 1 0"))
        self.assertEqual(tactics.check_round(result), [])
        smoke = result["smoke"]
        self.assertEqual(smoke["own"], 1)
        self.assertEqual(smoke["thrown"], 2)
        self.assertEqual(smoke["airborne"], 1)

    def test_mixed_clusters_need_five_consecutive_friendly_samples(self):
        # A nearby enemy is not a fourth group member. Breaking the line of
        # snapshots resets the streak, even if the same soldiers reappear.
        rows = [f"posture 0 {i} squad={squad} team={team}".split()
                for i, (squad, team) in enumerate([(0, 0), (0, 0), (2, 0), (1, 1)])]
        for sec in [1, 2, 3, 4, 6, 7, 8, 9, 10, 11]:
            for i in range(4):
                rows.append(f"unit {sec} {i} {i} 0 0 0 0 100 0 100 0 0 -1 0 0 0 0 警戒 -1 0 0".split())
        stats = tactics.spacing_metrics(rows)
        self.assertEqual((stats["group_5s"], stats["mixed_5s"], stats["longest_group"]), (18, 18, 6))
        rows[2][3] = "squad=0"
        same_squad = tactics.spacing_metrics(rows)
        self.assertEqual((same_squad["group_5s"], same_squad.get("mixed_5s", 0)), (18, 0))

    def test_command_checks_each_round_and_empty_file(self):
        def log(trace):
            return "".join(f"[0]LogCombat: Display: {row}\n" for row in trace.splitlines())

        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "rounds.log"
            empty = path.with_name("empty.log")
            empty.write_text("LogExit: Exiting.", encoding="utf-8")
            path.write_text(log(TRACE.replace("gaps=0", "gaps=1"))
                            + log(TRACE.replace("bends=1", "bends=bad")) + log(TRACE), encoding="utf-8")
            run = subprocess.run([sys.executable, "-B", "-X", "utf8", tactics.__file__, "--check", path, empty],
                                 capture_output=True, encoding="utf-8")
        self.assertEqual(run.returncode, 1)
        self.assertEqual([json.loads(row)["seed"] for row in run.stdout.splitlines()], [323, 323])
        self.assertIn("rounds.log round 1 gaps=1", run.stderr)
        self.assertIn("rounds.log round 2 malformed", run.stderr)
        self.assertNotIn("round 3", run.stderr)
        self.assertIn("empty.log has no combat rounds", run.stderr)


if __name__ == "__main__":
    unittest.main()
