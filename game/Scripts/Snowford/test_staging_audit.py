"""Small, independent traces for the staging audit."""

import tempfile
import unittest
from pathlib import Path

from export_motion import trim_after_finish
from staging_audit import (check_result_frames, exchange_review, feature_review, frames_for, handoff_review, match_combat,
                           match_live, outcome_review, pixel_review, retired_holds, shot_review, staging_review, verify_suite)
from staging_pairs import compare, readings
from staging_screening import MOTION, STORIES, check_modes, synchronized


def sample(frame=1, **fields):
    row = dict(engineframe=str(frame), t=str(frame / 30), dt=".033333", seq="1", plan_id="1", shadow="0",
               first="1", second="2", beat_id="1", visible="4", shared="0", via="0", to_s="0", passed="0",
               event="exchange", card="A04", near="1", valid="1", speed="0.", turn="0.", stop="world_anchor",
               cut="1" if frame == 1 else "0")
    return {**row, **fields}


class StagingAuditTest(unittest.TestCase):
    def test_pairs_exclude_unsettled_people_and_split_multiple_casualties(self):
        event = dict(t=21.1, source=8, fallen=[2, 4], seen=[2], payload="rpg")
        later = dict(event, t=28., fallen=[4], seen=[])
        battle = dict(closed=True, seed=17, layout=2, initial={}, kits={}, map="town", width=1280,
                      height=720, seconds=30, fps=30, finish=None)
        old = dict(name="old", mode={}, battle=battle, fallen=3, seen=1, results=[event, later], shadow=False, failures=[])
        new = dict(old, name="new", reference="old", baseline_mode={}, combat=dict(down=4), fallen=2,
                   results=[dict(event, seen=[4])])
        pair = compare(old, new)
        self.assertEqual((pair["common"], pair["unmatched"]), (2, 2))
        self.assertEqual([(row["person"], row["state"]) for row in pair["changes"]], [(2, "lost"), (4, "gained")])
        with self.assertRaises(ValueError):
            readings(dict(old, results=[event, later, later]))
        for change in (dict(reference="other"), dict(shadow=True), dict(combat=dict(down=2)),
                       dict(battle=dict(battle, layout=3)), dict(results=[dict(event, payload="frag")])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                compare(old, dict(new, **change))

    def test_finish_tail_uses_consecutive_camera_frames_not_repeated_battle_times(self):
        samples = [(index, sample(index, seq="2" if index >= 6 else "1", cut=str(int(index == 6)), t="8"), None)
                   for index in range(3, 16)]
        plans = [dict(seq="1", event="finish", cut="1", shadow="1"), dict(seq="2", event="finish", cut="1")]
        self.assertEqual(trim_after_finish(samples, plans, 10, .5), samples[:8])
        for invalid in (samples[:4], samples[4:], samples[:5] + samples[6:]):
            with self.assertRaises(ValueError):
                trim_after_finish(invalid, plans, 10, .5)
        for invalid in (plans[:1], plans * 2):
            with self.assertRaises(ValueError):
                trim_after_finish(samples, invalid, 10, .5)

    def test_four_way_screening_requires_distinct_modes(self):
        modes = [{key: str(int(key in enabled)) for key in STORIES | MOTION}
                 for enabled in (set(), STORIES, MOTION, STORIES | MOTION)]
        check_modes(modes)
        with self.assertRaises(ValueError):
            check_modes([modes[0], modes[2], modes[1], modes[3]])
        modes[3].pop("depth")
        with self.assertRaises(ValueError):
            check_modes(modes)

    def test_four_way_screening_never_shortens_or_reorders_the_recording(self):
        first = [(index, dict(t=str(index / 30.)), None) for index in range(6)]
        self.assertAlmostEqual(synchronized([first] * 4, 30)[1], .2)
        for replacement in (first[1:], first[::-1], first + first[-1:]):
            with self.assertRaises(ValueError):
                synchronized([first, replacement, first, first], 30)
        with self.assertRaises(ValueError):
            synchronized([first[::2]] * 4, 30)

    def test_registered_comparison_rejects_repeated_layouts_seeds_and_shadows(self):
        setup = dict(map="town", width=1280, height=720, fps=30, seconds=120)
        suite = dict(**setup, cases=[dict(layout=1, seeds=[199]), dict(layout=2, seeds=[204])])
        first = dict(name="first", reference="before", shadow=False, combat={"unit": 1936},
                     battle=dict(**setup, initial={str(unit): [0, unit, 0, 0] for unit in range(16)},
                                 kits={str(unit): [] for unit in range(16)}, layout=1, seed=199))
        second = dict(first, name="second", battle=dict(first["battle"], layout=2, seed=204,
                      initial={str(unit): [0, unit + 51, 0, 0] for unit in range(16)}))
        verify_suite([second, first], suite)
        with self.assertRaises(ValueError):
            verify_suite([second, first], dict(suite, comparison="v2-v1"))
        for invalid in ([], [first], [first, first], [first, second, second], [first, dict(second, shadow=True)],
                        [first, dict(second, reference=None)],
                        [first, dict(second, battle=dict(second["battle"], initial=first["battle"]["initial"]))],
                        [first, dict(second, battle=dict(second["battle"], fps=60))]):
            with self.assertRaises(ValueError):
                verify_suite(invalid, suite)

    def test_dust_lifting_must_reveal_both_actual_casualties_not_two_silhouettes(self):
        beat = sample(form="still", kind="consequence", choice="cut", natural="1", reveal="1")
        frames = [sample(frame, stage_sample=sample(frame, from_s=".8", to_s=".8", overlap=".8",
                                                     result_figures="6"), step=.05) for frame in range(1, 10)]
        self.assertTrue(staging_review([beat], frames)[0][0]["confirmed"])
        frames[3]["stage_sample"]["result_figures"] = "2"
        self.assertFalse(staging_review([beat], frames)[0][0]["confirmed"])

    def test_planned_second_subject_does_not_count_as_an_actual_reveal(self):
        beat = sample(form="arc", kind="divide", choice="cut", reveal="1")
        first = sample(stage_sample=sample(from_s=".3", body=".2"), step=.05)
        last = sample(2, stage_sample=sample(2, to_s=".2", overlap=".2", body=".7"), step=.05)
        stats, warnings, failures = staging_review([beat], [first, last])
        self.assertFalse(stats[0]["confirmed"])
        self.assertEqual(warnings[0]["kind"], "missed_reveal")
        self.assertFalse(failures)
        last["stage_sample"].update(to_s=".30", body=".15")
        stats, warnings, failures = staging_review([beat], [first, last])
        self.assertTrue(stats[0]["confirmed"])
        self.assertFalse(warnings)
        self.assertEqual(failures[0]["kind"], "trajectory_reversed")
        self.assertEqual(staging_review([], [first])[2][0]["kind"], "uncommitted_beat")

    def test_smoke_screen_must_persist_without_a_cut_or_readback_gap(self):
        rows = [dict(t=index * .05, seq=1, gap=False, cut=0, contrast=4., texture=.5, dt=.05)
                for index in range(7)]
        self.assertEqual(pixel_review(rows)["findings"][0]["kind"], "low_texture")
        rows[3]["gap"] = True
        self.assertFalse(pixel_review(rows)["findings"])
        rows[3].update(gap=False, cut=1)
        self.assertFalse(pixel_review(rows)["findings"])

    def test_a_rocket_wake_can_obscure_an_unrelated_hold(self):
        beat = sample(form="still", kind="none", choice="hold", cut="0")
        frame = sample(stage_sample=sample(wake_lens="1", visible="0", result_figures="0"), step=.05)
        self.assertFalse(staging_review([beat], [frame])[2])
        for field in ("visible", "result_figures"):
            frame["stage_sample"][field] = "2"
            self.assertEqual(staging_review([beat], [frame])[2][0]["kind"], "read_through_wake")
            frame["stage_sample"][field] = "0"

    def test_depth_tracks_the_original_cast_across_beats_not_cuts(self):
        route = dict(id="1", seq=1, t=.03, depth=True, field=12., first=1, second=2, form="slide")
        rows = [sample(index, step=.05, stage_sample=sample(index, fov="12", visible="6"))
                for index in range(1, 9)]
        rows[1]["stage_sample"].update(beat_id="2", first="4", second="5", visible="48")
        rows[-1].update(seq="2")
        self.assertFalse(feature_review({"depth": "1"}, [route], rows))
        self.assertEqual((route["pair_seconds"], route["pair_longest"]), (.3, .25))
        rows[4]["stage_sample"]["fov"] = "11"
        checks = feature_review({"depth": "0"}, [route], rows)
        self.assertEqual([row["kind"] for row in checks], ["disabled_form", "depth_field_changed"])

    def test_disabled_shots_and_unobserved_commits_are_failures(self):
        for form, feature in (("edge", "passage"), ("passage", "passage"), ("arc", "arc"), ("pan", "pan")):
            route = dict(id="2", seq=1, t=1., depth=False, form=form)
            self.assertEqual(feature_review({feature: "0"}, [route], [])[0]["feature"], feature)
        self.assertEqual(staging_review([sample()], [])[2][0]["kind"], "unsampled_beat")

    def test_only_a_zero_read_rest_replaced_in_the_same_frame_is_retired(self):
        resting = sample(choice="hold", cut="0", kind="none", now="4")
        recovery = sample(choice="cut", beat_id="2", plan_id="2", now="4")
        ended = sample(first="0.", second="0.", exit="safety")
        plans = [sample(event="rest"), sample(plan_id="2", recovery="1")]
        args = ([resting, recovery], [ended], [recovery], plans)
        self.assertEqual(retired_holds(*args)["1"]["replaced_by"], "2")
        for field, value in (("now", "4.1"), ("choice", "move"), ("cut", "1")):
            changed = dict(resting, **{field: value})
            self.assertFalse(retired_holds([changed, recovery], *args[1:]))
        ended["first"] = ".1"
        self.assertFalse(retired_holds(*args))

    def test_arrival_is_not_the_same_as_starting_together_or_unstacking(self):
        beat = sample(form="arc", kind="divide", choice="cut", reveal="1")
        first = sample(stage_sample=sample(from_s=".25", to_s="0", overlap="0"), step=.05)
        last = sample(2, stage_sample=sample(2, from_s=".55", to_s=".30", overlap=".30"), step=.05)
        for earlier, overlap, expected in (("0", "0", "arrival"), (".25", "0", "separated"),
                                           (".25", ".25", "together")):
            first["stage_sample"].update(to_s=earlier, overlap=overlap)
            route = staging_review([beat], [first, last])[0][0]
            self.assertTrue(route["confirmed"])
            self.assertEqual(route["presentation"], expected)

    def test_hidden_and_unbridged_handoffs_fail(self):
        for fields in (dict(visible="2", shared="1"), dict(visible="4"), dict(second="-1", via="1")):
            with self.subTest(fields=fields):
                _, _, faults = handoff_review([sample(passed="1", to_s=".30", **fields)])
                self.assertEqual(faults[0]["kind"], "unsupported_transfer")

    def test_direct_or_place_bridge_survives_until_handoff(self):
        for field in ("shared", "via"):
            records = [sample(**{field: "1"}), sample(2, passed="1", to_s=".30"), sample(3, passed="1")]
            self.assertEqual(handoff_review(records), (1, 1, []))

    def test_stable_beat_does_not_swap_cast(self):
        self.assertEqual(handoff_review([sample(), sample(2, first="2")])[2][0]["kind"], "cast_changed")

    def test_shadow_does_not_overwrite_live_sample(self):
        trace = {"camera": [sample()], "evidence": [sample(), sample(shadow="1", seq="3")],
                 "beat_sample": [sample(), sample(shadow="1", seq="3", first="6")]}
        self.assertEqual(next(frames_for(trace, False))["stage_sample"]["first"], "1")
        self.assertEqual(next(frames_for(trace, True))["stage_sample"]["first"], "6")

    def test_review_continues_when_combat_time_freezes(self):
        rows = [sample(frame, t="186.6833", event="finish", now=str(100 + frame / 30))
                for frame in range(1, 63)]
        trace = dict(camera=rows, evidence=rows)
        frames = list(frames_for(trace, False))
        self.assertAlmostEqual(frames[30]["playback"], 1.)
        self.assertEqual(frames[30]["t"], "186.6833")
        self.assertEqual(shot_review(frames, [], [])[0][0]["active"], 0.)
        rows[1].pop("now")
        rows[2]["dt"] = ".5"
        frames = list(frames_for(trace, False))
        self.assertAlmostEqual(frames[2]["playback"], .533333)
        self.assertEqual(frames[2]["step"], 0.)

    def test_a_misaligned_camera_or_plan_is_not_accepted(self):
        for key in ("seq", "plan_id", "engineframe"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                list(frames_for({"camera": [sample()], "evidence": [sample()],
                                 "beat_sample": [sample(**{key: "99"})]}, False))

    def test_result_is_per_casualty_and_uses_impact_proof(self):
        outcome = dict(source="2", event_uid="100", payload="rpg", fallen="96", affected="96",
                       observed_victims="64", ended="54.0")
        witness = dict(source="2", serial="109", t="54.000", fallen="96", affected="96")
        offer = dict(proof="109", kind="consequence", choice="cut", level="4", reject="settling")
        changes, pending, _, faults = outcome_review([outcome], [offer], [witness])
        self.assertFalse(pending or faults)
        self.assertEqual(changes[0]["seen"], [6])
        self.assertEqual(changes[0]["missed"], [5])
        self.assertEqual(changes[0]["reasons"], {"settling": 1})
        self.assertEqual(len(outcome_review([], [], [witness])[1]), 1)

    def test_claimed_fall_requires_continuous_readable_frames_of_that_person(self):
        event = dict(t=0., reported=1., fallen=[2, 5], seen=[2], id="101")
        rows = [sample(frame, step=1/30, stage_sample={"result_figures": "4"}) for frame in range(1, 13)]
        self.assertFalse(check_result_frames(rows, [event]))
        self.assertEqual(event["reads"][0]["first"], .4)
        self.assertIsNone(event["reads"][1]["first"])
        for change in ({"seq": "2"}, {"cut": "1"}, {"stage_sample": {"result_figures": "32"}}, {"step": 0.}):
            trial = [*rows[:6], dict(rows[6], **change), *rows[7:]]
            self.assertEqual(check_result_frames(trial, [event])[0]["kind"], "unsubstantiated_result")
        self.assertFalse(check_result_frames([sample(stage_sample={})], [event]))

    def test_only_a_current_confirmed_opponent_counts_as_a_visible_exchange(self):
        samples = [sample(frame, step=1/30, stage_sample={"visible": "1026"}) for frame in range(1, 31)]
        shot = dict(t="0", source="10", target="1", kind="0", sight="1", wall="0", serial="1")
        baseline = exchange_review(samples, [shot])
        self.assertAlmostEqual(baseline["dual"], 22/30, places=4)
        self.assertAlmostEqual(baseline["sustained"], 14/30, places=4)
        for replacement in (dict(sight="2"), dict(sight="3"), dict(wall="1"), dict(target="2"),
                            dict(kind="4", fallen="2")):
            result = exchange_review(samples, [shot, dict(shot, **replacement, t=".21", serial="2")])
            self.assertAlmostEqual(result["dual"], .2)
            self.assertEqual(result["sustained"], 0.)
        samples[6]["cut"] = "1"
        self.assertAlmostEqual(exchange_review(samples, [shot])["sustained"], 8/30, places=4)
        self.assertIsNone(exchange_review(samples, []))

    def test_impossible_read_and_cancelled_release_are_errors(self):
        bad = dict(source="1", event_uid="3", payload="frag", fallen="0", affected="4", observed_victims="8",
                   cancel="1", visible="1", t="1")
        self.assertEqual([row["kind"] for row in outcome_review([bad], [], [])[3]],
                         ["wrong_victim", "false_release"])

    def test_unplanned_actual_cut_or_unsupported_recovery_is_not_a_free_cut(self):
        frames = list(frames_for({"camera": [sample()], "evidence": [sample()]}, False))
        for plans, expected in (([], "unlogged_cut"), ([sample(recovery="1", safety_basis="lost", lost_before=".12")],
                                                         "unsupported_recovery")):
            self.assertEqual(shot_review(frames, plans, [])[2][0]["kind"], expected)

    def test_same_seed_without_same_clock_or_events_is_not_a_pair(self):
        with tempfile.TemporaryDirectory() as folder:
            before = Path(folder) / "before.log"
            after = Path(folder) / "after.log"
            text = "LogInit: Command Line: -benchmark -fps=30 -CombatSeed=2\nLogCombat: Display: unit 1.0 4 8\n"
            before.write_text(text, encoding="utf-8")
            for change in (text.replace("30", "60"), text.replace("4 8", "4 2"), text.replace("-benchmark", ""),
                           text.replace("Seed=2", "Seed=1"), text + "LogCombat: Display: t=1.1 down 7\n"):
                after.write_text(change, encoding="utf-8")
                with self.assertRaises(ValueError):
                    match_combat(after, before, 2.)
            after.write_text(text, encoding="utf-8")
            self.assertEqual(match_combat(after, before, 2.), {"unit": 1})

    def test_full_comparison_requires_final_events_coverage_and_the_same_layout(self):
        with tempfile.TemporaryDirectory() as folder:
            before = Path(folder) / "before.log"
            after = Path(folder) / "after.log"
            text = ("LogInit: Command Line: -benchmark -fps=30 -CombatSeed=5 -seconds=9 -SnowfordStageLayout=2\n"
                    "LogCombat: Display: unit 9.00 1 1.2 2.4 0. 0\nLogCombat: Display: t=9.0 rescue 0 -> 1\n"
                    "LogCombat: Display: fracture fragment fence\nLogExit: Exiting.\n")
            before.write_text(text, encoding="utf-8")
            after.write_text(text, encoding="utf-8")
            self.assertEqual(match_combat(after, before, 8.967), {"unit": 1, "rescue": 1})
            with self.assertRaises(ValueError):
                match_combat(after, before, 6.2)
            for change in ("Exiting.", "Layout=2", "fence", "rescue", "unit 9.00"):
                after.write_text(text.replace(change, "changed"), encoding="utf-8")
                with self.assertRaises(ValueError):
                    match_combat(after, before, 8.967)

    def test_shadow_cannot_change_the_actual_lens(self):
        with tempfile.TemporaryDirectory() as folder:
            reference = Path(folder) / "reference.log"
            fields = dict(t="1", seq="1", question_id="2", proof_id="3", near="4", secondary="5", event="fire",
                          card="A01", cut="0", pose_requested="(0,0,1)", pose_applied="(0,0,1)",
                          observed_victims="0", learned="1", credit="1.2", shadow="0")
            reference.write_text("SnowfordDirector evidence " + " ".join(f"{key}={value}" for key, value in fields.items()),
                                 encoding="utf-8")
            trace = {"evidence": [fields, dict(fields, shadow="1", near="7")]}
            self.assertEqual(match_live(trace, reference), 1)
            trace["camera"] = [dict(t="1", yaw="37")]
            with self.assertRaises(ValueError):
                match_live(trace, reference)
            trace.pop("camera")
            fields["pose_applied"] = "(1,2,3)"
            with self.assertRaises(ValueError):
                match_live(trace, reference)


if __name__ == "__main__":
    unittest.main()
