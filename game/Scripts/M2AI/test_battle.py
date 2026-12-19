"""Run with python -m unittest discover -s game/Scripts/M2AI -p test_battle.py -v."""
from __future__ import annotations

import itertools
import math
import unittest

if __package__:
    from .battle_ai import Battle, ADVANCE, RETREAT, TICKS, SEED
    from .battle_replay import BattleReplay
    from .defilade_style_ai import Contact, FRESH, DT, SEPARATION
    from .squad_replay import Replay
    from .terrain import point, Smoke, moving_gap, lerp
    from .valley import Valley, depth
else:
    from battle_ai import Battle, ADVANCE, RETREAT, TICKS, SEED
    from battle_replay import BattleReplay
    from defilade_style_ai import Contact, FRESH, DT, SEPARATION
    from squad_replay import Replay
    from terrain import point, Smoke, moving_gap, lerp
    from valley import Valley, depth


class MatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.clip=BattleReplay()

    def test_primary_recording(self):
        c=self.clip
        metrics=c.verify(showcase=True)
        self.assertEqual(36,len(c.units))
        self.assertEqual(6,len(c.squads))
        for name,roster in c.squads.items():
            self.assertEqual(6,len(roster))
            for group in ('A','B'):
                members=[uid for uid in roster if c.frames[0]["units"][uid]["group"]==group]
                self.assertEqual(3,len(members))
                self.assertEqual(1,sum("重" in uid for uid in members))
        self.assertEqual(0,metrics["spacing_breaches"])
        self.assertGreater(metrics["minimum"]["friendly"]["m"],SEPARATION)
        self.assertGreater(metrics["minimum"]["opposing"]["m"],200)
        self.assertEqual(789,len(c.shots))
        self.assertEqual({"蓝":52.5,"红":90.5},c.frames[-1]["score"])
        self.assertEqual("红",c.winner)

    def test_both_sides_move_and_cover_each_other(self):
        for side in ("红","蓝"):
            for mode in (ADVANCE,RETREAT):
                moves=[a for name,a in self.clip.finished if a.mode==mode and name[0]==side]
                self.assertEqual({"A","B"},{a.group for a in moves})
                for a in moves:
                    self.assertGreater(len(a.overlap),0)
                    self.assertEqual(a.moved,a.arrived)
                    self.assertGreaterEqual(a.peak,18.)
        self.assertTrue(any(q=="蓝2" and a.mode==RETREAT and a.group=="A"
                            and a.cover_shooter=="蓝2-步3" and a.cover_tick==266
                            for q,a in self.clip.finished))

    def test_retreat_is_not_scheduled(self):
        c=self.clip
        issued=c.matching("withdraw","蓝2")[0].tick
        self.assertEqual(228,issued)
        self.assertEqual(53,c.frames[issued-1]["squads"]["蓝2"]["cohesion"])
        self.assertEqual("推进",c.frames[issued-1]["squads"]["蓝2"]["mission"])
        self.assertEqual("后撤",c.frames[issued]["squads"]["蓝2"]["mission"])
        peaceful=Battle(combat=False)
        for _ in range(TICKS):
            peaceful.step()
        self.assertFalse(any(e.kind in ("fire","down","withdraw","assign","bound_start")
                             for e in peaceful.events))
        self.assertTrue(all(sq.cohesion==100 for sq in peaceful.squads.values()))

    def test_no_support_control(self):
        c=BattleReplay(SEED,126,allow_support=False)
        self.assertTrue(c.matching("fire"))
        self.assertEqual(36,len(c.matching("in_cover")))
        self.assertEqual([],c.maneuvers)
        self.assertFalse(c.matching("handoff"))

    def test_rescue_starts_at_patient_and_release_is_separate(self):
        c=self.clip
        for e in c.matching("aid_start"):
            self.assertLessEqual(math.dist(e.origin,e.position),1.45)
            f=c.frames[e.tick]
            self.assertEqual(e.actor,f["squads"][c.unit_squad[e.actor]]["rescue"]["helper"])
            self.assertTrue(f["units"][e.target]["down"])
        for e in c.matching("drag"):
            self.assertLessEqual(math.dist(e.origin,e.position),1.45*DT+.0001)
        for e in c.matching("secured"):
            f=c.frames[e.tick]
            self.assertTrue(f["units"][e.target]["safe"])
            self.assertFalse(any(x.actor==e.target and x.tick>e.tick for x in c.matching("fire")))
        self.assertTrue(c.matching("cancel"))
        self.assertTrue(c.matching("stabilize"))

    def test_handoff_requires_an_arrival_shot(self):
        c=self.clip
        for e in c.matching("handoff"):
            preceding=next(a for k,a in reversed(c.finished) if k==e.actor and a.ended<e.tick)
            next_move=next(a for k,a in c.maneuvers if k==e.actor and a.began==e.tick)
            gun=next_move.cover_shooter
            self.assertEqual(preceding.group,next_move.support)
            self.assertIn(gun,preceding.arrived)
            shot=c.frames[next_move.cover_tick]["units"][gun]
            self.assertTrue(shot["stationed"])
            self.assertEqual(preceding.destinations[gun],shot["cover"])

    def test_incident_overrides_group_movement(self):
        state=self.clip.frames[96]["units"]
        self.assertEqual("伏低恢复",state["蓝1-步4"]["action"])
        self.assertTrue(state["蓝1-步4"]["stationed"])
        self.assertEqual("掩护前进",state["蓝1-重2"]["action"])
        self.assertEqual("掩护前进",state["蓝1-步3"]["action"])
        self.assertTrue(any(a.result=="救援中断" for k,a in self.clip.maneuvers))

    def test_alternate_seed_uses_same_rules(self):
        alt=BattleReplay(21)
        alt.verify()
        self.assertEqual("蓝",alt.winner)
        self.assertNotEqual(self.clip.matching("withdraw")[0].tick,alt.matching("withdraw")[0].tick)
        self.assertLess(alt.ticks,TICKS)

    def test_reproducible_and_legacy_scene(self):
        rerun=Battle()
        for _ in range(self.clip.ticks):
            rerun.step()
        rerun.end_round()
        self.assertEqual(self.clip.shots,rerun.combat_log)
        self.assertEqual(self.clip.events,rerun.events)
        old=Replay().metrics()
        self.assertEqual(51,old["shot_count"])
        self.assertEqual(1,old["blue_secured"])


class GeometryTests(unittest.TestCase):
    def test_directional_cover_and_obstacle_detour(self):
        w=Valley()
        c=w.cover["蓝2.12"]
        self.assertTrue(c.protects(c.pos,point(430,0)))
        self.assertFalse(c.protects(c.pos,point(-220,0)))
        end=point(-78,7)
        path=w.route(c.pos,end)
        self.assertGreater(len(path),2)
        self.assertTrue(all(w.clear(a,b) for a,b in zip(path,path[1:])))
        self.assertFalse(w.clear(c.pos,end))
        self.assertFalse(w.route(c.pos,c.barrier.center))

    def test_hidden_enemy_and_old_report_do_not_trigger_fire(self):
        s=Battle()
        q=s.squads["蓝2"]
        u=q.members[0]
        p=point(395,40)
        u.pos=point(-93,40)
        q.intel["红2-步1"]=Contact("红2-步1",p,0,"蓝2-步2")
        s.world.tick=1
        self.assertIsNotNone(s._target(q,u))
        s.world.smoke.append(Smoke(lerp(u.pos,p,.5),1,20,13.))
        self.assertIsNone(s._target(q,u))
        s.world.smoke.clear()
        s.world.tick=FRESH+1
        self.assertIsNone(s._target(q,u))
        q.intel.clear()
        self.assertIsNone(s._target(q,u))

    def test_removed_cover_is_reselected(self):
        s=Battle()
        for _ in range(48):
            s.step()
        u=s.soldiers["蓝1-步2"]
        before=u.cover
        self.assertIsNotNone(before)
        s.world.remove(before)
        s.step()
        self.assertNotEqual(before,u.cover)
        self.assertIn(u.cover,s.world.cover)
        self.assertEqual(len([m for m in s.soldiers.values() if m.cover==u.cover]),1)

    def test_swept_displacement_includes_crossings(self):
        self.assertEqual(0.,moving_gap((1.,1.),(9.,9.),(9.,1.),(1.,9.)))


if __name__=="__main__":
    unittest.main()
