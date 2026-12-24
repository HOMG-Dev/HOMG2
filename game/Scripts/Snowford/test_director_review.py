"""Regression tests for the offline director diagnostics. No engine process required."""
from pathlib import Path
import tempfile
import unittest

from analyze_director import analyze, camera_timing, director_cost, hold_motion, read_trace
from check_director import report


class DirectorLogTests(unittest.TestCase):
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
        with self.assertRaisesRegex(ValueError, "less than half"):
            report(self.log(*start, *flight(11, "0001")))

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


class FrameTests(unittest.TestCase):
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
