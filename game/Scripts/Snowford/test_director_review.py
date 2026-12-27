"""Regression tests for the offline director diagnostics. No engine process required."""
from pathlib import Path
import json
import re
import tempfile
import unittest

from analyze_director import analyze, camera_timing, director_cost, grenade_coverage, hold_motion, read_trace, visibility_summary
from check_director import report
from editorial_audit import LENS_V1_ENVELOPE, audit, narrative_review, photography_review


class DirectorLogTests(unittest.TestCase):
    def test_blind_comparison_captions_hide_version_names(self):
        from export_motion import caption

        class TextCollector:
            def __init__(self):
                self.values = []

            def text(self, position, value, **style):
                self.values.append(value)

        draw = TextCollector()
        camera = dict(shot="0", stage="0", speed="100", yawvel="-2.5", cut="0", t="8.4")
        for label in ("镜头 A", "镜头 B"):
            caption(draw, 0, 0, 640, label, camera, None, "#fff")
        headings = [value for value in draw.values if value.startswith("镜头")]
        self.assertEqual([value.split()[0:2] for value in headings], [["镜头", "A"], ["镜头", "B"]])
        self.assertFalse(any("快照" in value or "新版" in value for value in draw.values))

    def test_lens_review_profiles_match_the_design_table(self):
        spec = Path(__file__).resolve().parents[3] / "doc/snowford-lens/director-design-v1.json"
        profiles = json.loads(spec.read_text(encoding="utf-8"))["movement"]["profiles"]
        self.assertEqual(LENS_V1_ENVELOPE, {name: tuple(row[1:3]) for name, row in profiles.items()})

    def test_runtime_lens_tables_match_design(self):
        root = Path(__file__).resolve().parents[3]
        spec = json.loads((root / "doc/snowford-lens/director-design-v1.json").read_text(encoding="utf-8"))
        source = (root / "game/Source/HOMG2/Snowford/SnowfordLens.h").read_text(encoding="utf-8")

        def table(name):
            match = re.search(rf"\b{name}\s*\[\]\s*=\s*{{(.*?)}}\s*;", source, re.S)
            self.assertIsNotNone(match, name)
            entries = re.sub(r'TEXT\(("[^"]*")\)', r'\1', match[1].rstrip().rstrip(","))
            entries = re.sub(r'ESnowfordDirectorShot::(\w+)', r'"\1"', entries)
            return json.loads("[" + entries.replace("{", "[").replace("}", "]") + "]")

        self.assertEqual(table("Cards"), [row[:3] + row[4:8] + row[8] + row[9] for row in spec["cards"]])
        events = table("Events")
        self.assertEqual(events[:-1], [row[:3] + [row[3] or 0, row[4]] for row in spec["rank"]["rows"]])
        self.assertEqual(events[-1][:4], ["finish", 100, 1, 0])
        self.assertEqual([row[1:] for row in table("Timing")], list(spec["tempo"]["phases"].values()))
        moves = table("Limits")
        self.assertEqual({row[0]: row[2:] for row in moves[:-1]}, spec["movement"]["profiles"])
        self.assertEqual(moves[-1][0], "hold")
        self.assertFalse(any(moves[-1][2:]))

    def test_late_brake_uses_the_moving_profile_including_the_first_hold_frame(self):
        rows = [dict(t=str(index / 30), dt=".033333", engineframe=str(index), seq="1", cut="0",
                     motion="district", card="C01", shadow="0", valid="1", lost="0",
                     speed="2.5", accel="3.6", jerk="12")
                for index in range(6)]
        rows[3]["jerk"] = "15.25"
        rows[4]["accel"] = "4.29"
        rows[5].update(motion="hold", accel="3.8", speed="0")
        report = photography_review({"evidence": rows}, rows)
        self.assertEqual([peak["acceleration"] for peak in report["acceleration_peaks"]], [4.29, 3.8])
        self.assertEqual([peak["jerk"] for peak in report["jerk_peaks"]], [15.25])

    def test_photography_review_filters_shadow_and_breaks_on_missing_render_frames(self):
        row = dict(t="0", dt=".1", engineframe="1", seq="1", motion="hold", card="A01",
                   valid="1", lost=".2", cut="0", speed="-1", static_ref_flow="0",
                   rig_error="0", angle_error="0")
        shadow = dict(row, shadow="1")
        self.assertIsNone(photography_review({"evidence": [shadow]}, [row]))
        evidence = [dict(row, shadow="0"), dict(row, t=".2", engineframe="3", lost="0", shadow="0")]
        camera = [row, dict(row, t=".1", engineframe="2"),
                  dict(row, t=".2", engineframe="3", lost="0")]
        result = photography_review({"evidence": evidence}, camera)
        self.assertEqual(result["matched_frames"], 2)
        self.assertEqual(result["missing_frames"], 1)
        self.assertEqual(result["lost_actions"], [])

    def test_photography_review_distinguishes_safety_cut_exceptions(self):
        def frame(index, cut, recovery=0):
            at = str(index)
            return dict(t=at, dt="1", engineframe=str(index + 1), seq="1", motion="hold", card="A01",
                        valid="1", lost="0", cut=str(cut), speed="-1", static_ref_flow="0",
                        rig_error="0", angle_error="0", now=at, shadow="0", recovery=str(recovery))
        camera = [frame(0, 1), frame(1, 1, 1), frame(2, 1, 1), frame(3, 1, 1)]
        evidence = [dict(row, shadow="0") for row in camera]
        plans = [dict(t=row["t"], seq="1", cut=row["cut"], opening="1" if index == 0 else "0",
                      recovery=row["recovery"], event="safety", shadow="0")
                 for index, row in enumerate(camera)]
        unverified = photography_review({"evidence": evidence, "plan": plans}, camera)
        self.assertFalse(unverified["excess_cuts"][-1]["exception"])
        plans[-1]["safety_basis"] = "collision"
        allowed = photography_review({"evidence": evidence, "plan": plans}, camera)
        self.assertTrue(allowed["excess_cuts"][-1]["exception"])
        self.assertFalse(any(item["kind"] == "excess_cut" for item in allowed["findings"]))
        plans[-1]["recovery"] = "0"
        rejected = photography_review({"evidence": evidence, "plan": plans}, camera)
        self.assertFalse(rejected["excess_cuts"][-1]["exception"])
        self.assertTrue(any(item["kind"] == "excess_cut" for item in rejected["findings"]))
        plans[-1].update(recovery="1", safety_basis="lost", lost_before="0.1")
        early = photography_review({"evidence": evidence, "plan": plans}, camera)
        self.assertFalse(early["excess_cuts"][-1]["exception"])
        plans[-1]["lost_before"] = ".35"
        valid = photography_review({"evidence": evidence, "plan": plans}, camera)
        self.assertTrue(valid["excess_cuts"][-1]["exception"])

    def test_photography_rest_is_not_evidence_and_stopped_battle_time_is_not_a_pause(self):
        rows = [dict(t="20", dt=".05", engineframe=str(index), seq="1", now=str(22 + index/20),
                     cut="0", valid="1" if index < 2 else "0", shadow="0", lost="0" if index < 2 else ".2",
                     event="rest" if index < 2 else "finish", card="C01", motion="hold")
                for index in range(10)]
        result = photography_review({"evidence": rows}, rows)
        self.assertEqual(result["rest_seconds"], .1)
        self.assertEqual(result["active_proof_percent"], 0.)
        self.assertEqual(len(result["lost_actions"]), 1)
        self.assertEqual(result["lost_actions"][0]["t"], 20.)
        rows[6]["seq"] = "2"
        missing = [dict(row, seq="1") for row in rows]
        interrupted = photography_review({"evidence": rows}, missing)
        self.assertEqual(interrupted["missing_frames"], 1)
        self.assertEqual(interrupted["lost_actions"], [])

    def test_photography_detects_a_paused_move_without_crossing_a_cut_or_missing_frame(self):
        rows = [dict(t=str(index / 30), dt=".033333", engineframe=str(index), seq="1", cut="0",
                     motion="reveal", card="A01", shadow="0", valid="1", lost="0", accel=".7", speed=".71")
                for index in range(10)]
        rows[2].update(speed="0", accel="21.4", motion="hold", event="fragReady")
        rows[3].update(speed=".72", accel="21.7", event="released")
        rows[4].update(cut="1", accel="35.2")
        rows[5]["accel"] = "19"
        rows[8]["accel"] = "26"
        result = photography_review({"evidence": rows[:7] + rows[8:]}, rows)
        self.assertEqual(result["peak_acceleration"], 21.7)
        self.assertEqual([peak["event"] for peak in result["acceleration_peaks"]], ["fragReady", "released"])
        self.assertEqual(result["missing_frames"], 1)

    def test_photography_lost_boundary_counts_exactly_once_at_60_fps(self):
        rows = [dict(t=str(index / 60), dt="0.016666666666666666", engineframe=str(index), seq="2",
                     cut="0", valid="0", shadow="0", motion="hold", lost=".1")
                for index in range(24)]
        for count, expected in [(20, 0), (21, 1), (24, 1)]:
            result = photography_review({"evidence": rows}, rows[:count])
            self.assertEqual(len(result["lost_actions"]), expected)

    def test_photography_review_flags_outcomes_outside_the_fact_and_cancelled_release(self):
        row = dict(t="0", dt=".1", engineframe="1", seq="1", motion="hold", card="D01",
                   valid="1", lost="0", cut="0", speed="-1", static_ref_flow="0",
                   rig_error="0", angle_error="0", shadow="0")
        outcomes = [
            dict(t="1", shadow="0", observed_victims="2", affected="1", cancel="0",
                 visible="0", flight_cut="0"),
            dict(t="2", shadow="0", observed_victims="0", affected="0", cancel="1",
                 visible="1", flight_cut="0"),
        ]
        result = photography_review({"evidence": [row], "predicted_vs_observed": outcomes}, [row])
        self.assertCountEqual([finding["kind"] for finding in result["findings"]],
                              ["false_outcome", "false_release"])

    def test_new_damage_invalidates_new_readings_but_not_observed_history(self):
        rows = [dict(t=str(index / 30), dt=".03333", engineframe=str(index), seq="1", motion="hold",
                     shadow="0", cut="0", question_id="47", affected="12544", observed_victims="4096",
                     eligible_victims="8448", victim_frame="256") for index in range(3)]
        del rows[0]["eligible_victims"]
        rows[0]["victim_frame"] = "4096"
        self.assertEqual(photography_review({"evidence": rows}, rows)["findings"], [])
        for row in rows[1:]:
            row["victim_frame"] = "4096"
        findings = photography_review({"evidence": rows}, rows)["findings"]
        self.assertEqual([item["kind"] for item in findings], ["stale_outcome_frame"])
        self.assertAlmostEqual(findings[0]["t"], 1 / 30)
        rows[1]["eligible_victims"] = "1"
        findings = photography_review({"evidence": rows}, rows)["findings"]
        self.assertCountEqual([item["kind"] for item in findings], ["stale_outcome_frame", "false_outcome_frame"])

    def test_story_cuts_exclude_handoffs_gaps_and_wide_insertions(self):
        def frame(i, thread, shot="2", visible="1"):
            return dict(t=str(i/10), dt=".1", engineframe=str(i), shot=shot, thread=str(thread),
                        primary="0", secondary="3", cut="1", pvis=visible, svis="0")
        rows = [frame(1, 0, "0"), frame(2, 1), frame(3, 1), frame(4, 1, "0"),
                frame(5, 1), frame(6, 2), frame(12, 2), frame(13, 2, visible="0")]
        stats = narrative_review(rows)
        self.assertEqual(stats["thread_count"], 3)
        self.assertEqual(stats["context_seconds"], .2)
        self.assertEqual(stats["comparable_cuts"], 3)
        self.assertEqual(stats["same_thread_cuts"], 2)
        self.assertEqual(stats["same_thread_visible_bridges"], 1)
        self.assertEqual(stats["episodes"][0]["seconds"], .3)
        self.assertEqual(stats["episodes"][2]["cuts"], 1)
        for row in rows:
            row.pop("thread")
        legacy = narrative_review(rows)
        self.assertIsNone(legacy["same_thread_cut_rate_percent"])
        self.assertIsNone(legacy["same_thread_visible_bridges"])

    def log(self, *rows):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        path = Path(folder.name) / "Director test.log"
        path.write_text("\n".join("SnowfordDirector " + r for r in rows), encoding="utf-8")
        return path

    def test_follow_through_does_not_end_at_a_new_story_key(self):
        def frame(t, seq, phase, cut=0, comp=1):
            return (f"camera t={t} seq={seq} dt=0.1 phase={phase} shot=2 stage=0 "
                    f"actual=(0,0,0) vel=(0,0,0) comp={comp} cut={cut}")

        start = ["shot=2 seq=1 t=4.0 seconds=0.2",
                 frame(4, 1, "transition"), frame(4.1, 1, "transition"),
                 frame(4.2, 1, "hold"), "shot=3 seq=2 t=4.3 seconds=0 reason=windup_in_place"]
        tail = [frame(4.4, 2, "hold", cut=1), frame(4.5, 2, "hold")]
        for visible, cut, short in [(1, 0, False), (0, 0, True), (1, 1, True)]:
            p = self.log(*start, frame(4.3, 2, "hold", cut, visible), *tail)
            change = analyze(p)["transfers"][0]
            self.assertEqual(change["short_hold"], short)
            self.assertEqual(change["visible_hold_seconds"], .1 if short else .2)
        # A recording ending before the first hold completes is inconclusive.
        self.assertFalse(analyze(self.log(*start))["transfers"][0]["short_hold"])

    def test_hold_motion_measures_braking_in_both_axes_but_skips_a_cut_and_gaps(self):
        first = dict(t="1.0", dt="0.033333", stage="0", phase="hold", yawvel="5",
                     pitchvel="5", vel="(300,0,0)", speed="300")
        next_frame = dict(first, t="1.0333", yawvel="0", pitchvel="0",
                          vel="(0,200,0)", speed="200", runner="1", brake="133")
        result = hold_motion([first, next_frame])
        self.assertEqual(result["peak_change_m_s"], 3.606)
        self.assertEqual(result["peak_turn_deg_s"], 7.071)
        self.assertEqual(len(result["spikes"]), 1)
        self.assertEqual(result["brake_seconds"], .033)
        for other in (dict(next_frame, cut="1"), dict(next_frame, t="1.4"),
                      dict(next_frame, phase="transition")):
            self.assertEqual(hold_motion([first, other])["pairs"], 0)
        self.assertEqual(hold_motion([dict(first, cut="1"), next_frame])["pairs"], 0)
        self.assertFalse(hold_motion([dict(first, dt=".05"), dict(next_frame, dt=".05")])["spikes"])

    def test_smoke_delay_and_visible_falls_are_not_flight_or_empty_screen(self):
        default = dict(t="1", dt=".05")
        self.assertEqual(hold_motion([default])["falls"], 0)
        wait = dict(default, seq="2", smoke_wait="1", fallen="-1")
        down = dict(default, seq="3", fallen="0", comp="1")
        result = hold_motion([default, wait, wait, down, dict(down, comp="0"), dict(down, seq="4")])
        self.assertEqual(result["smoke_wait_seconds"], .1)
        self.assertEqual(result["falls"], 2)
        self.assertEqual(result["fall_visible_seconds"], .1)

    def test_timing_separates_frame_interval_and_director_cost(self):
        self.assertIsNone(camera_timing([], []))
        p = self.log("timings t=3 enabled=1 active=1 dt=0.01 tickms=0.4",
                     "timings t=4 enabled=1 active=1 dt=0.04 tickms=2.4")
        cost = director_cost(read_trace(p))
        self.assertEqual(cost["frames"]["rate_hz"], 40.)
        self.assertEqual(cost["frames"]["over_33ms"], 1)
        self.assertEqual(cost["mean_ms"], 1.4)
        self.assertEqual(cost["over_2ms"], 1)

    def test_incoming_grenade_is_not_a_release_and_visibility_is_per_grenade(self):
        def flight(key, bits):
            return [f"flight key={key} t=4.4 visible=0 payload=frag",
                    *(f"camera shot=3 stage=2 key={key} ordrocket=0 ordvis={int(c)}" for c in bits),
                    f"impact key={key} t=6.9 cut=0 lensvis=1 arrivalvis=0"]

        start = ["shot=3 stage=1 t=3 key=10 seconds=0",
                 "release_in_frame key=10 t=3.7 visible=1 payload=frag", *flight(10, "01111"),
                 "shot=3 stage=2 t=4.2 key=11 seconds=0 reason=incoming_same_sector"]
        stats = report(self.log(*start, *flight(11, "0011")))
        self.assertEqual(stats["visible_release_flight_impact"], 1)
        self.assertEqual(stats["flight_visible_later"], 2)
        self.assertEqual(stats["incoming_without_release"], 1)
        self.assertFalse(stats["grenade_flights"]["11"]["release_visible"])
        partial = report(self.log(*start, *flight(11, "0001")))
        self.assertEqual(partial["grenade_flights"]["11"]["samples"], 4)
        self.assertEqual(partial["grenade_flights"]["11"]["visible"], 1)
        self.assertTrue(partial["grenade_flights"]["11"]["impact_visible"])
        self.assertFalse(partial["grenade_flights"]["11"]["readable_chain"])
        self.assertEqual(partial["grenade_context_violations"], ["11"])

    def test_grenade_chain_can_be_read_from_the_thrower_without_tracking_the_projectile(self):
        result = report(self.log(
            "shot=3 stage=1 t=3 key=17 seconds=0",
            "release_in_frame key=17 t=3.7 visible=1 payload=frag",
            "flight key=17 t=3.8 visible=1 payload=frag",
            "camera shot=3 stage=2 t=3.8 dt=.1 key=17 ordrocket=0 ordvis=0 pvis=1 pfr=1 plos=1 landingvis=1 path=1 ground=1",
            "camera shot=3 stage=2 t=3.9 dt=.1 key=17 ordrocket=0 ordvis=0 pvis=1 pfr=1 plos=1 landingvis=1 path=1 ground=1",
            "impact key=17 t=6.9 cut=0 lensvis=1 arrivalvis=0",
            "shot=2 t=7 key=18 seconds=0"))
        grenade = result["grenade_flights"]["17"]
        self.assertEqual(result["grenade_visible_percent"], 0.0)
        self.assertEqual(grenade["visible_context_samples"], 2)
        self.assertTrue(grenade["readable_chain"])
        self.assertEqual(result["grenade_context_violations"], [])

    def test_grenade_readability_requires_continuous_safe_evidence(self):
        frame = dict(shot="3", stage="2", dt=".1", key="5", ordrocket="0", ordvis="0",
                     pvis="1", pfr="1", plos="1", landingvis="1", path="1", ground="1")
        self.assertTrue(grenade_coverage([frame, frame])["readable_flight"])
        for field, value in (("receiving", "1"), ("landingvis", "0"), ("ground", "0"),
                             ("key", "12"), ("cut", "1"), ("dt", ".05")):
            self.assertFalse(grenade_coverage([frame, {**frame, field: value}])["readable_flight"])
        receiver = dict(frame, receiving="1", svis="1", sfr="1", slos="1", pvis="0")
        self.assertTrue(grenade_coverage([receiver, receiver])["readable_flight"])

    def test_engine_composition_is_not_replaced_by_ball_or_missing_data(self):
        rows = [dict(shot="3", stage="2", phase="hold", dt=".1", key="3", ordvis="1", ordrocket="1",
                     t=str(frame / 10)) for frame in range(10)]
        rows[0]["comp"] = "0"
        rows[-1]["comp"] = "1"
        result = visibility_summary(rows)
        self.assertEqual(result["composition_visible_percent"], 50.)
        self.assertEqual(result["loss_episodes_over_0_38s"], [])

    def test_cut_uses_the_entering_plan_not_a_later_hold(self):
        result = audit(self.log(
            "shot=2 t=1.00 seq=1 transition=cut reason=opening seconds=0",
            "camera t=1.00 dt=.1 seq=1 engineframe=10 shot=2 phase=hold cut=1",
            "plan t=1.10 seq=2 shadow=0 plan_id=2 cut=1 reason=safety",
            "shot=2 t=1.10 seq=2 plan_id=2 transition=cut reason=safety seconds=0",
            "camera t=1.10 dt=.1 seq=2 engineframe=11 shot=2 phase=hold cut=1",
            "shot=2 t=1.20 seq=2 plan_id=3 transition=action-match reason=hold seconds=0",
            "camera t=1.20 dt=.1 seq=2 engineframe=12 shot=2 phase=hold cut=0"))
        self.assertEqual(result["edits"]["edits"][0]["reason"], "safety")

    def test_street_view_keeps_its_axis_when_reversing_roles_in_a_close_up(self):
        before = "shot=1 card=C01 primary=0 secondary=15 t=117.13 seconds=0 plan_id=77"
        after = ("shot=2 card=A01 primary=15 secondary=0 t=119.83 seconds=0 plan_id=78 "
                 "transition=cut axisflip=1")
        with self.assertRaisesRegex(ValueError, "crossed the established line"):
            report(self.log(before, after))
        report(self.log(before, after.replace("axisflip=1", "axisflip=0")))

    def test_all_angles_of_one_rocket_are_checked(self):
        rows = ["shot=3 stage=1 key=17 t=3.0 seconds=0",
                "flight key=17 t=3.5 payload=rpg visible=1 rocketfr=1 cut=1",
                "flight key=17 t=3.7 payload=rpg visible=1 rocketfr=1 cut=0",
                "shot=1 t=6 seconds=0"]
        stats = report(self.log(*rows))
        self.assertEqual(stats["rocket_launches"], 1)
        self.assertEqual(stats["rocket_flight_cuts"], 1)
        rows[1] = rows[1].replace("rocketfr=1", "rocketfr=0")
        with self.assertRaisesRegex(ValueError, "RPG flight"):
            report(self.log(*rows))

    def test_unused_arrival_angle_is_not_a_visible_impact(self):
        p = self.log("shot=3 stage=1 t=3 key=10 seconds=0",
                     "release_in_frame key=10 t=3.7 visible=1 payload=rpg",
                     "flight key=10 t=3.8 visible=1 rocketfr=1 payload=rpg",
                     "impact key=10 t=4.0 cut=0 lensvis=0 arrivalvis=1",
                     "shot=2 t=5 key=11 seconds=0")
        self.assertEqual(report(p)["visible_release_flight_impact"], 0)

    def test_rocket_entry_and_story_identity_are_required(self):
        start = ["shot=3 stage=1 t=3 key=10 seconds=0", "shot=3 stage=1 t=5 key=11 seconds=0"]
        with self.assertRaisesRegex(ValueError, "RPG flight"):
            report(self.log(*start, "flight key=11 t=5.8 visible=0 rocketfr=0 payload=rpg"))
        with self.assertRaisesRegex(ValueError, "predates"):
            report(self.log(*start, "impact key=11 t=3.8 cut=0 lensvis=1"))
        with self.assertRaisesRegex(ValueError, "reused"):
            report(self.log(*start, "shot=3 stage=1 t=6 key=10 seconds=0"))

    def test_editorial_audit_reports_cut_clumps_and_stagnant_holds(self):
        def frame(t, seq, cut=0):
            return (f"camera t={t:.1f} dt=0.1 seq={seq} phase=hold shot=2 stage=0 "
                    f"quick=0 speed=0 yawrate=0 pitchrate=0 yawvel=0 pitchvel=0 "
                    f"vel=(0,0,0) comp=1 focusvis=1 pvis=1 pfr=1 plos=1 "
                    f"svis=1 sfr=1 slos=1 cut={cut} primary=1 secondary=2")

        lines = [
            "shot=0 seq=1 t=0 seconds=0 transition=cut primary=-1 secondary=-1",
            frame(0, 1), frame(0.1, 1),
            "shot=2 seq=2 t=0.2 seconds=0 transition=cut primary=1 secondary=2 axisflip=1",
            frame(0.2, 2, 1), frame(0.3, 2), frame(0.4, 2),
            "shot=1 seq=3 t=0.5 seconds=0 transition=cut primary=1 secondary=2",
            frame(0.5, 3, 1), frame(0.6, 3),
            "shot=6 seq=4 t=0.7 seconds=0 transition=cut primary=1 secondary=2",
            frame(0.7, 4, 1), frame(0.8, 4),
        ]
        lines.extend(frame(.9 + index * .1, 4) for index in range(16))
        result = audit(self.log(*lines))
        self.assertGreaterEqual(len(result["edits"]["cut_clumps"]), 1)
        self.assertGreaterEqual(len(result["motion"]["stationary_runs"]), 1)
        self.assertTrue(any(item["kind"] == "cut_clump" for item in result["findings"]))
        self.assertEqual(len(result["edits"]["screen_axis_crossings"]), 1)
        self.assertTrue(any(item["kind"] == "screen_axis_crossing" for item in result["findings"]))


    def test_camera_cuts_inside_one_story_and_continuous_reframes(self):
        result = audit(self.log(
            "shot=2 seq=1 t=1 transition=cut",
            "camera t=1 dt=.25 seq=1 shot=2 cut=1 primary=7",
            "shot=2 seq=2 t=1.25 transition=truck reason=editorial_reframe",
            "camera t=1.25 dt=.25 seq=2 shot=2 cut=0 primary=7",
            "shot=3 seq=3 t=1.5 transition=action-match reason=windup_in_place",
            "camera t=1.5 dt=.25 seq=3 shot=3 stage=1 cut=0 primary=7",
            "camera t=1.75 dt=.25 seq=3 shot=3 stage=2 cut=1 primary=7",
            "camera t=2 dt=.25 seq=3 shot=3 stage=3 cut=1 primary=7"))
        edits = result["edits"]
        self.assertEqual(edits["hard_cut_count"], 2)
        self.assertEqual(edits["reframe_count"], 1)
        self.assertEqual(edits["reframe_cuts"], [])
        self.assertEqual([x["reason"] for x in edits["edits"]][-2:], ["flight_angle", "impact_angle"])
        self.assertEqual([x["duration"] for x in edits["takes"]], [.75, .25, .25])
        self.assertEqual(edits["median_edit_interval"], .5)

    def test_cut_visibility_ignores_hidden_links_and_requires_a_continuous_view(self):
        def frame(i, seq, actor, vis, cut=0, partner=7):
            return (f"camera t={i/10} dt=.1 engineframe={i} seq={seq} shot=2 stage=0 "
                    f"primary={actor} secondary={partner} cut={cut} pvis={vis} svis=0")
        r = audit(self.log(frame(1, 1, 2, 1),
                           frame(2, 2, 3, 0, 1), frame(3, 2, 3, 1),
                           frame(4, 2, 3, 0), frame(5, 2, 3, 0),
                           frame(6, 2, 3, 1), frame(7, 3, 3, 1),
                           frame(8, 4, 3, 1, 1), frame(9, 4, 3, 1),
                           frame(10, 5, 4, 0, 1), frame(11, 5, 4, 0),
                           frame(15, 5, 4, 1), frame(16, 5, 4, 1)))
        e = r["edits"]
        self.assertEqual(e["related_subject_edits"], 3)
        self.assertEqual(e["visible_bridges"], 1)
        self.assertEqual([x["duration"] for x in e["acquisition"]], [.4, 0., .2])
        self.assertEqual([x["acquired"] for x in e["delayed_acquisition"]], [True, False])
        self.assertEqual([x["t"] for x in r["findings"] if x["kind"] == "acquisition"], [.2, 1.])

    def test_rescue_axis_warning_is_kept_and_distinguished_from_crossfire(self):
        r = audit(self.log("camera t=1 dt=.1 seq=1 shot=4 primary=3 secondary=8",
                           "shot=4 t=1.1 seq=2 axisflip=1 transition=cut reason=rescue_recovery",
                           "camera t=1.1 dt=.1 seq=2 shot=4 primary=3 secondary=8 cut=1"))
        self.assertTrue(any("救援换位" in x["message"] for x in r["findings"]))

    def test_review_checks_vector_jumps_only_across_contiguous_frames(self):
        def frame(i, x, cut=0):
            return (f"camera t={i/30} dt=.033333 engineframe={i} cut={cut} phase=transition "
                    f"shot=2 seq=1 vel=({x},0,0) speed={abs(x)}")
        r = audit(self.log(frame(1, 0), frame(2, 400), frame(3, -400), frame(4, 0, 1),
                           frame(5, -450), frame(6, -450), frame(9, 500), frame(10, 0)))
        self.assertEqual([x["speed_change_cm_s"] for x in r["motion"]["speed_jumps"]], [800])
        self.assertEqual(len(r["motion"]["reversals"]), 1)

    def test_screen_edges_need_sustained_evidence_and_frame_time_weighting(self):
        def frame(i, x, dt, comp, cut=0):
            return (f"camera t={i*.2} dt={dt} engineframe={i} seq=1 shot=2 phase=hold "
                    f"primary=3 secondary=9 pfr=1 px={x} py=0 pvis=1 comp={comp} cut={cut}")
        result = audit(self.log(frame(0, .9, .1, 0), frame(1, -.9, .1, 1, 1),
                                frame(2, 0, .2, 1), frame(3, .82, .1, 1),
                                frame(4, .95, .3, 0)))
        comp = result["composition"]
        self.assertEqual(comp["composition_visible_percent"], 50.)
        self.assertEqual(comp["composition_losses"], [])
        self.assertEqual([x["peak_edge"] for x in comp["near_edges"]], [.95])
        self.assertEqual(len(result["edits"]["eye_jumps"]), 1)

    def test_quiet_action_and_lively_subject_do_not_share_a_stagnation_flag(self):
        def rows(action, move):
            return [f"camera t={i/10} dt=.1 seq=2 shot=2 phase=hold primary=1 action={action} "
                    f"speed=0 pvis=1 pfr=1 px={move*i} py=0" for i in range(26)]
        for action, move, count in [(19, 0., 1), (19, .02, 0), (6, 0., 0), (8, 0., 0)]:
            with self.subTest(action=action, move=move):
                r = audit(self.log(*rows(action, move)))["motion"]
                self.assertEqual(len(r["stationary_runs"]), 1)
                self.assertEqual(len(r["quiet_holds"]), count)

    def test_editorial_coverage_counts_keys_payloads_and_the_actual_impact_angle(self):
        r = audit(self.log(
            "release_in_frame t=1 key=4 payload=rpg visible=1",
            "flight t=1.2 key=4 payload=rpg visible=1",
            "camera t=1.2 dt=.1 seq=1 shot=3 stage=2 key=4 ordrocket=1 ordvis=1 rocket_fallback=1",
            "camera t=1.3 dt=.1 seq=1 shot=3 stage=2 key=4 ordrocket=1 ordvis=0 rocket_fallback=1",
            "impact t=1.4 key=4 cut=0 arrivalvis=1 lensvis=0",
            "flight t=2 key=8 payload=frag visible=0",
            "camera t=2 dt=.1 seq=2 shot=3 stage=2 key=8 ordrocket=0 ordvis=1",
            "impact t=2.1 key=8 lensvis=1 cut=0"))
        self.assertEqual(r["events"]["rpg"]["flight_events"], 1)
        self.assertEqual(r["events"]["rpg"]["fallback_events"], 1)
        self.assertEqual(r["events"]["rpg"]["visible_percent"], 50.)
        self.assertEqual(r["events"]["rpg"]["complete"], 0)
        self.assertEqual(r["events"]["frag"]["visible_flights"], 1)
        self.assertEqual(r["events"]["frag"]["complete"], 0)

    def test_flight_scale_uses_depth_and_excludes_unseen_and_missing_data(self):
        import math
        from editorial_audit import projected_diameter
        r = dict(shot="3", stage="2", ordrocket="1", ordvis="1", ordx="0", ordy="0",
                 orddist="7424", fov="90", aspect="2")
        self.assertAlmostEqual(projected_diameter(r), 1.)
        self.assertAlmostEqual(projected_diameter(dict(r, ordy=".8")), math.hypot(1., .4))
        self.assertAlmostEqual(projected_diameter(dict(r, ordrocket="0")), 4.1 / 5.8)
        for field, value in [("ordvis", "0"), ("orddist", "0"), ("ordx", "nan"),
                             ("ordrocket", ""), ("fov", "180"), ("stage", "3")]:
            self.assertIsNone(projected_diameter(dict(r, **{field: value})))

    def test_subpixel_flights_separate_keys_and_weight_visible_time(self):
        def camera(t, key, dist, dt=".1", vis=1):
            return (f"camera t={t} dt={dt} seq=2 shot=3 stage=2 primary=5 key={key} "
                    f"ordrocket=1 ordvis={vis} ordx=0 ordy=0 orddist={dist} fov=90")
        events = audit(self.log(camera(1., 7, 10000), camera(1.1, 8, 10000),
                                camera(1.2, 8, 10000), camera(1.25, 8, 4000, ".05"),
                                camera(1.35, 8, 10000, vis=0)))["events"]
        self.assertEqual(events["rpg"]["scale_samples"], 4)
        self.assertEqual(events["rpg"]["subpixel_percent"], 85.7)
        self.assertEqual([p["key"] for p in events["small_projectiles"]], ["8"])
        self.assertIsNone(events["frag"]["subpixel_percent"])

    def test_handoff_tracks_visible_landing_after_smoke_without_counting_a_second_flight(self):
        def frame(i, visible, x, cut=0, key=41):
            return (f"camera t={i/10} engineframe={i} dt=.1 seq=2 shot=3 stage=2 key={key} "
                    f"ordrocket=1 ordvis={visible} cut={cut} ordx={x} ordy=.2")
        r = audit(self.log(frame(1, 1, -.5), frame(2, 0, 9), frame(3, 1, .5, 1),
                           frame(4, 0, .3), frame(5, 0, .4), frame(6, 1, -.8, 1),
                           frame(7, 1, .9, 1, 42), frame(12, 1, -.9, 1, 42)))
        handoffs = r["events"]["handoffs"]
        self.assertEqual(r["events"]["rpg"]["flight_events"], 2)
        self.assertEqual([x["hidden_before_seconds"] for x in handoffs], [.1, .2])
        self.assertEqual([x["projectile_shift_widths"] for x in handoffs], [.5, None])
        self.assertEqual([x["t"] for x in r["findings"] if x["kind"] == "handoff_jump"], [.3])

    def test_handoff_distinguishes_launch_and_flight_and_converts_height_to_width(self):
        from editorial_audit import flight_handoffs
        f = dict(shot="3", stage="2", ordvis="1", ordx="0", ordy="-.5",
                 key="14", ordrocket="0", dt=".05", aspect="2", cut="1")
        result = flight_handoffs([dict(f, t="1", stage="1"), dict(f, t="1.05"),
                                  dict(f, t="1.10", ordy=".5"), dict(f, t="1.15", ordvis="0")])
        self.assertEqual([x["projectile_shift_widths"] for x in result], [.25, None])
        self.assertFalse(result[1]["entry_visible"])

    def test_handoff_preserves_unknown_visibility_and_bad_coordinates(self):
        from editorial_audit import flight_handoffs
        f = dict(shot="3", stage="2", key="44", dt=".1", ordx=".5", ordy="0")
        items = flight_handoffs([dict(f, t="1"), dict(f, t="1.1", cut="1", ordvis="1"),
                                 dict(f, t="1.2", cut="1", ordvis="1", ordx="9"),
                                 dict(f, t="1.3", cut="1")])
        self.assertIsNone(items[0]["hidden_before_seconds"])
        self.assertIsNone(items[-1]["entry_visible"])
        self.assertTrue(all(r["payload"] is None and r["projectile_shift_widths"] is None for r in items))

    def test_real_impact_scale_and_independent_visibility(self):
        rows = ["flight key=2 t=.5 payload=rpg visible=1", "flight key=2 t=.8 payload=rpg visible=1",
                "impact key=2 t=1 victim=5 cut=1 arrivalvis=1", "impact key=2 t=1 victim=5 cut=1 arrivalvis=1"]
        frames = [f"camera shot=3 stage=3 t={1+i*.1} dt=.1 seq=7 key=2 secondary=5 cut={int(i==0)} "
                  f"orddist=6000 fov=90 ordx=0 ordy=0 svis={int(i%2)} burstvis=1" for i in range(7)]
        out = audit(self.log(*rows, *frames))
        self.assertEqual(out["events"]["rpg"]["flight_events"], 1)
        self.assertEqual(len(out["events"]["impacts"]), 1)
        impact = out["events"]["distant_hits"][0]
        self.assertEqual(impact["scale_percent"], 1.5)
        self.assertTrue(impact["burst_visible"])
        self.assertEqual(impact["victim_visible_percent"], 50.)
        self.assertFalse(impact["victim_readable"])
        self.assertEqual(len(out["events"]["hidden_victims"]), 1)
        from editorial_audit import write_csv
        import csv
        target = self.log().with_suffix(".csv")
        write_csv(out, target)
        with target.open(encoding="utf-8-sig") as stream:
            actual = [r for r in csv.DictReader(stream) if r["kind"] == "impact"]
        self.assertEqual([(r["victim"], r["scale_percent"]) for r in actual], [("5", "1.5")])

    def test_impact_requires_a_readable_reaction_not_just_a_projected_target(self):
        start = "impact key=2 t=1 victim=5 cut=0 lensvis=1"
        frames = [f"camera shot=3 stage=3 t={1 + index / 10} dt=.1 key=2 secondary=5 svis=1 outcome_read=0"
                  for index in range(6)]
        def result(rows):
            return audit(self.log(start, *rows))["events"]["impacts"][0]
        self.assertEqual(result(frames)["victim_visible_percent"], 100.)
        self.assertIsNone(result(frames[:2])["victim_readable"])
        self.assertFalse(result(frames)["victim_readable"])
        frames[-1] = frames[-1].replace("outcome_read=0", "outcome_read=1")
        self.assertTrue(result(frames)["victim_readable"])

    def test_impact_does_not_credit_the_wrong_member_of_a_group(self):
        impact = "impact key=11 t=4 event_uid=479 victim=6 aimed=0 affected=96 cut=0 lensvis=1"
        frames = [f"camera shot=3 stage=3 t={4 + index / 10} dt=.1 engineframe={index} key=11 "
                  "seq=18 secondary=6 svis=1 outcome_read=1" for index in range(6)]
        samples = [f"evidence t={4 + index / 10} engineframe={index} seq=18 shadow=0 event_uid=479 "
                   "affected=96 observed_victims=32" for index in range(6)]
        report_row = ("predicted_vs_observed t=5.3 shadow=0 event_uid=479 payload=rpg source=15 "
                      "release=3.5 aimed=0 affected=96 observed_victims=32")
        def result(rows):
            return audit(self.log(impact, *frames, *rows, report_row))["events"]["impacts"][0]
        measured = result(samples)
        self.assertEqual((measured["aimed"], measured["affected_ids"], measured["observed_ids"]),
                         (0, [5, 6], [5]))
        self.assertFalse(measured["victim_readable"])
        self.assertIsNone(result(samples[:2])["victim_readable"])
        self.assertIsNone(result([item.replace("479", "480") for item in samples])["victim_readable"])
        self.assertIsNone(result([item.replace("shadow=0", "shadow=1") for item in samples])["victim_readable"])

    def test_short_impact_and_missing_projection_stay_unknown(self):
        start = "impact key=2 t=1 victim=5 cut=0 lensvis=1"
        f = "camera shot=3 stage=3 dt=.1 key=2 secondary=5 svis=1"
        def impact(*rows):
            return audit(self.log(start, *rows))["events"]["impacts"][0]
        a = impact(f+" t=1", f+" t=1.1 cut=1")
        self.assertIsNone(a["victim_readable"])
        self.assertIsNone(a["scale_percent"])
        self.assertIsNone(a["burst_visible"])
        self.assertTrue(impact(f+" t=1", f+" t=1.1")["victim_readable"])
        self.assertEqual(impact(f+" t=1.8")["observed_seconds"], 0.)

    def test_static_protagonist_retains_partner_motion_for_review(self):
        rows = [f"camera t={i/10} dt=.1 seq=2 shot=1 phase=hold primary=1 action=19 "
                f"single=0 secondary=2 speed=0 pvis=1 pfr=1 px=0 py=0 svis=1 sx={i*.02} sy=0"
                for i in range(26)]
        item = audit(self.log(*rows))["motion"]["quiet_holds"][0]
        self.assertEqual(item["partner_spread"], .5)
        rows[5] += " partner_fire=1"
        flags = audit(self.log(*rows))["findings"]
        self.assertTrue(any("同伴有开火" in x["message"] for x in flags))

    def test_exact_five_second_cut_boundary_uses_unrounded_clock(self):
        for fps in (15, 30, 60, 120):
            def window(last):
                cuts = (14, 14 + 2 * fps, last)
                frames = [f"camera t={index/fps:.4f} dt={1/fps:.6f} engineframe={index} "
                          f"seq=1 shot=1 phase=hold cut={int(index in cuts)}" for index in range(last + 1)]
                return audit(self.log(*frames))["edits"]["rapid_triplets"]
            self.assertEqual(window(14 + fps * 5), 0)
            self.assertEqual(window(13 + fps * 5), 1)

    def test_continuous_edge_and_manual_control_break(self):
        def frame(i, seq, cut=0, actor=3):
            return (f"camera t={i/10} dt=.1 engineframe={i} seq={seq} shot=2 phase=hold "
                    f"primary={actor} secondary=9 pfr=1 px=.87 py=0 pvis=1 comp=1 cut={cut}")
        r = audit(self.log(frame(1, 1), frame(2, 2), frame(3, 3, 1),
                           frame(4, 4, 1), frame(45, 5, 1), frame(46, 6, 1)))
        self.assertEqual(r["edits"]["segments"], 2)
        self.assertEqual(r["edits"]["hard_cut_count"], 3)
        self.assertEqual(len(r["edits"]["takes"]), 5)
        self.assertEqual(r["edits"]["rapid_triplets"], 0)
        self.assertEqual([s["duration"] for s in r["composition"]["near_edges"]], [.2])
        r = audit(self.log(frame(1, 1), frame(2, 2, 1), frame(3, 3, 1), frame(4, 4, 1)))
        self.assertEqual(r["edits"]["rapid_triplets"], 1)
        self.assertEqual(r["edits"]["unrelated_triplets"], 0)

    def test_review_of_missing_payloads(self):
        import io
        from contextlib import redirect_stdout
        from editorial_audit import print_report
        with redirect_stdout(io.StringIO()) as output:
            print_report(audit(self.log("camera t=0 dt=.1 seq=1 shot=0")))
        self.assertNotIn("None", output.getvalue())

    def test_launch_timeline_separates_simultaneous_shooters_and_payloads(self):
        from editorial_audit import event_review
        records = {"combat": [dict(t="4.267", primary=p, payload=k)
                              for p,k in (("1","rpg"), ("2","rpg"), ("1","frag"))] +
                             [dict(t="7.267", primary="1", payload="rpg")],
                   "release_in_frame": [dict(t="4.27", primary="1", payload="rpg", visible="1", key="600")],
                   "flight": [dict(t="4.30", key="600", visible="1", payload="rpg")],
                   "impact": [dict(t="4.65", key="600", lensvis="1", cut="0")]}
        shots = event_review(records, [dict(t="3.6", shot="4", stage="0")])["launches"]
        self.assertEqual([x["key"] for x in shots], ["600", None, None, None])
        self.assertEqual([x["impact_visible"] for x in shots], [True, False, False, False])
        self.assertEqual(shots[0]["context"], "救援")
        self.assertEqual(shots[-1]["context"], "没有准备期记录")

    def test_editorial_review_rejects_merged_rounds(self):
        with self.assertRaisesRegex(ValueError, "战斗时钟"):
            audit(self.log("camera t=12 dt=.1 seq=1", "camera t=1 dt=.1 seq=2"))

    def test_camera_proxy_is_independent_of_director_release_verdict(self):
        from editorial_audit import event_review
        frames = [dict(t=str(1 + index * .05), dt=".05", engineframe=str(index), seq="7",
                       shot="3", primary="0", key="80", stage="1", pvis="1") for index in range(8)]
        frames[6].update(stage="2", ordvis="1", ordrocket="1")
        frames[7].update(stage="3", burstvis="1")
        records = {"combat": [dict(t="1.3", primary="0", payload="rpg")],
                   "release_in_frame": [dict(t="1.3", primary="0", payload="rpg", visible="0", key="80")]}
        measured = event_review(records, frames)["rpg"]
        self.assertEqual((measured["visible_releases"], measured["complete"]), (0, 0))
        self.assertEqual((measured["camera_leads"], measured["camera_chains"]), (1, 1))
        for index, override in [(3, dict(cut="1")), (4, dict(engineframe="80")), (5, dict(primary="1")),
                                (5, dict(pvis="0")), (6, dict(key="81")), (6, dict(dt=".18")),
                                (6, dict(engineframe="81")), (7, dict(engineframe="20")), (7, dict(burstvis="0"))]:
            with self.subTest(index=index, override=override):
                changed = [row.copy() for row in frames]
                changed[index].update(override)
                self.assertEqual(event_review(records, changed)["rpg"]["camera_chains"], 0)

    def test_camera_proxy_allows_a_receiver_cut_but_not_a_recovered_burst(self):
        from editorial_audit import camera_chain
        frames = [dict(t=str(1 + index * .05), dt=".05", engineframe=str(index), seq="7",
                       primary="0", stage="1", pvis="1") for index in range(6)]
        frames.extend([dict(t="1.30", dt=".05", engineframe="6", seq="8", cut="1", stage="2", ordvis="1"),
                       dict(t="1.35", dt=".05", engineframe="7", seq="8", stage="3", burstvis="1")])
        self.assertTrue(camera_chain(frames, 0, 1.30)["camera_chain"])
        frames.append(dict(frames[-1], t="1.40", engineframe="8"))
        frames[-2]["burstvis"] = "0"
        self.assertFalse(camera_chain(frames, 0, 1.30)["camera_chain"])

    def test_missed_launch_links_only_its_real_non_shadow_proposals(self):
        from editorial_audit import event_review
        vote = dict(question_id="45", choice="cut", event="rpgReady", reject="credit", shadow="0")
        records = {"combat": [dict(t="15.2", primary="5", payload="rpg")],
                   "predicted_vs_observed": [dict(release="15.2", source="5", payload="rpg", event_uid="45", shadow="0")],
                   "proposal": [vote, dict(vote, shadow="1"), dict(vote, question_id="46"), dict(vote, choice="hold")]}
        launch = event_review(records, [])["launches"][0]
        self.assertEqual(launch["windup_cuts"], {"credit": 1})
        self.assertFalse(launch["camera_chain"])

    def test_release_links_to_same_engine_tick_without_retiming_the_event(self):
        from analyze_director import read_trace
        from editorial_audit import event_review
        path = self.log()
        path.write_text("\n".join([
            "[clock][  5]LogTemp: Display: SnowfordDirector camera t=43.100 engineframe=1005",
            "[clock][  5]LogTemp: Display: SnowfordDirector camera t=76.4333 engineframe=2005",
            "[clock][  5]LogCombat: Display: release 76.467 14 rpg",
            "[clock][  5]LogCombat: Display: release 76.467 3 frag",
            "[clock][  6]LogTemp: Display: SnowfordDirector camera t=76.4667 engineframe=2006",
            "LogCombat: Display: release 76.500 10 rpg"
        ]), encoding="utf-8")
        trace = read_trace(path)
        rows = event_review(trace, trace["camera"])["launches"]
        self.assertEqual([item["release_sample"] for item in rows], [1, 1, None])
        self.assertEqual(rows[0]["t"], 76.467)
        self.assertEqual(rows[0]["release_engineframe"], "2005")
        self.assertEqual(rows[0]["release_camera_t"], 76.4333)
        ambiguous = trace["camera"] + [dict(trace["camera"][1], engineframe="3005")]
        self.assertIsNone(event_review(trace, ambiguous)["launches"][0]["release_sample"])

    def test_html_report_is_offline_escaped_and_does_not_fetch_untrusted_urls(self):
        from editorial_audit import write_html
        src = self.log("shot=1 seq=1 reason=</script><x>",
                       "camera t=1 dt=.1 seq=1 sample=1 shot=1",
                       "motion_frame t=1 seq=1 sample=1 file=https://example.invalid/x.jpg")
        page = src.with_suffix(".html")
        write_html([audit(src)], page)
        text = page.read_text(encoding="utf8")
        self.assertNotIn("</script><x>", text)
        self.assertNotIn("example.invalid", text)
        self.assertIn('"image_count":0', text)


class FrameTests(unittest.TestCase):
    def test_partial_viewport_is_not_scored_as_low_motion(self):
        import numpy as np
        from review_motion import verify_viewport
        image = np.zeros((180, 320), dtype=np.uint8)
        verify_viewport(image, "fade")
        image[:90, :160] = 90
        with self.assertRaisesRegex(ValueError, "Partial viewport"):
            verify_viewport(image, "partial")
        image[60:120, :] = 100
        verify_viewport(image, "letterbox")

    def test_displaced_cuts_are_marked_without_reassigning_samples(self):
        from review_motion import check_cut_alignment
        rows = [dict(cut=int(i == 2), image_change=x)
                for i,x in enumerate([.01, .02, .04, .25, .01])]
        check_cut_alignment(rows)
        self.assertEqual(rows[2]["cut_offset"], 1)
        self.assertTrue(rows[2]["cut"])
        rows[2]["image_change"] = .2
        check_cut_alignment(rows)
        self.assertEqual(rows[2]["cut_offset"], 0)
        rows[1]["image_change"] = None
        check_cut_alignment(rows)
        self.assertIsNone(rows[2]["cut_offset"])

    def test_sweep_never_bridges_an_edit_or_missing_tracks(self):
        from review_motion import mark_faults
        rows = [dict(phase="hold", dt=1/30, stage=0, flow=1., turn=0., gap=False, cut=False)
                for _ in range(19)]
        rows[4]["cut"] = True
        rows[9]["gap"] = True
        rows[13].update(flow=None, turn=8.)
        mark_faults(rows)
        self.assertEqual([i for i, row in enumerate(rows) if row["sweep"]], [14])
        self.assertEqual([i for i, row in enumerate(rows) if row["spike"]], [13])

    def test_video_uses_battle_time_and_rejects_repeated_times(self):
        from export_motion import aligned
        a = [(0, dict(t="4.0", seq="1"), "old1"), (1, dict(t="5.0", seq="2"), "old2")]
        b = [(7, dict(t="5.0", seq="9"), "new2")]
        self.assertEqual(aligned(b, a), [(a[1], b[0])])
        with self.assertRaisesRegex(ValueError, "Repeated"):
            aligned(b, a+a)
        with self.assertRaisesRegex(ValueError, "No matching"):
            aligned(b, a[:1])

    def test_live_take_uses_wall_time_including_stalls_and_paused_battle_time(self):
        from export_motion import live_timeline
        trace = {"clock": [{"mode": "realtime"}],
                 "live_end": [{"wall": ".59", "frames": "4"}],
                 "live_frame": [dict(frame=str(index), t="42", wall=stamp)
                                for index, stamp in enumerate((".0001", ".05", ".10", ".45"))]}
        self.assertEqual(live_timeline(trace, 10), (.59, [0, 2, 2, 2, 2, 3]))
        trace["live_frame"][2]["wall"] = ".05"
        with self.assertRaisesRegex(ValueError, "Invalid real-time frame"):
            live_timeline(trace, 10)
        trace["live_frame"].pop()
        with self.assertRaisesRegex(ValueError, "Missing real-time frames"):
            live_timeline(trace)
        trace["clock"][0]["mode"] = "fixed"
        with self.assertRaisesRegex(ValueError, "real-time director take"):
            live_timeline(trace)

    def test_same_seed_cannot_hide_different_combat(self):
        from export_motion import verify_combat
        with tempfile.TemporaryDirectory() as folder:
            a, b = (Path(folder) / name for name in ("A.log", "B.log"))
            prefix = "LogCombat: Display: "
            initial = prefix + "kit 14 infantry 4\n" + prefix + "unit 0.03 14 9.3\n"
            a.write_text(initial + prefix + "shot 1.50 14 5\n", encoding="utf-8")
            b.write_text(initial + prefix + "shot 1.50 14 6\n", encoding="utf-8")
            self.assertEqual(verify_combat(a, b, 1.5), {"kit": 1, "unit": 1})
            with self.assertRaisesRegex(ValueError, "shot"):
                verify_combat(a, b, 2.)
            b.write_text("no trace", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "No unit"):
                verify_combat(a, b, 2.)

    def test_blind_replay_does_not_bridge_a_missing_time_window(self):
        from export_motion import common_windows
        pairs = [((i, {}, "old"), (j, dict(t=str(t)), "new"))
                 for i, j, t in [(2, 0, 1.), (3, 1, 1.5), (5, 2, 2.5), (6, 3, 9.)]]
        self.assertEqual(common_windows(pairs, 2),
                         [[0., 1., 2.], [1., 2.5, 3.], [1.5, 9., 9.5]])

    def test_unpaired_frame_is_never_assigned_to_the_next_shot(self):
        from review_motion import pair_frames
        row = dict(t="4.0", seq="3")
        with self.assertRaisesRegex(ValueError, "Unpaired"):
            list(pair_frames({"camera": [row], "motion_frame": [dict(row, seq="4", file="x.png")]}))

    def test_async_viewport_frames_pair_by_sample_and_return_in_camera_order(self):
        from review_motion import pair_frames
        camera_a = dict(t="4.1000", seq="3", sample="17", engineframe="805")
        camera_b = dict(t="4.1333", seq="3", sample="18", engineframe="806")
        frames = [
            dict(t="4.133300", seq="3", sample="18", engineframe="806", file="second.jpg"),
            dict(t="4.100000", seq="3", sample="17", engineframe="805", file="first.jpg"),
        ]
        pairs = list(pair_frames({"camera": [camera_a, camera_b], "motion_frame": frames}))
        self.assertEqual([index for index, _, _ in pairs], [0, 1])
        self.assertEqual([path.name for _, _, path in pairs], ["first.jpg", "second.jpg"])

    def test_async_viewport_pair_rejects_payload_metadata_mismatch(self):
        from review_motion import pair_frames
        camera = dict(t="4.1000", seq="3", sample="17", engineframe="805")
        frame = dict(t="4.100000", seq="3", sample="17", engineframe="804", file="frame.jpg")
        with self.assertRaisesRegex(ValueError, "mismatched engineframe"):
            list(pair_frames({"camera": [camera], "motion_frame": [frame]}))
        frame["engineframe"] = "805"
        frame["t"] = "4.1002"
        with self.assertRaisesRegex(ValueError, "mismatched battle time"):
            list(pair_frames({"camera": [camera], "motion_frame": [frame]}))

    def test_async_viewport_pair_rejects_duplicate_and_missing_samples(self):
        from review_motion import pair_frames
        camera = dict(t="4.1000", seq="3", sample="17", engineframe="805")
        frame = dict(t="4.100000", seq="3", sample="17", engineframe="805", file="frame.jpg")
        with self.assertRaisesRegex(ValueError, "Duplicate viewport sample"):
            list(pair_frames({"camera": [camera], "motion_frame": [frame, frame.copy()]}))
        with self.assertRaisesRegex(ValueError, "Duplicate camera sample"):
            list(pair_frames({"camera": [camera, camera.copy()], "motion_frame": [frame]}))
        with self.assertRaisesRegex(ValueError, "Unpaired viewport sample"):
            list(pair_frames({"camera": [], "motion_frame": [frame]}))

    def test_legacy_synchronous_viewport_logs_still_pair_by_exact_fields(self):
        from review_motion import pair_frames
        camera = [dict(t="4.0", seq="3"), dict(t="4.0", seq="3"), dict(t="4.1", seq="4")]
        frames = [dict(t="4.0", seq="3", file="old_a.png"),
                  dict(t="4.0", seq="3", file="old_b.png")]
        pairs = list(pair_frames({"camera": camera, "motion_frame": frames}))
        self.assertEqual([index for index, _, _ in pairs], [0, 1])
        self.assertEqual([path.name for _, _, path in pairs], ["old_a.png", "old_b.png"])


if __name__ == "__main__":
    unittest.main()
