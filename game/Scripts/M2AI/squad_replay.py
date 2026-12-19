"""Record actual simulation state once for the video, inspection and tests."""
from __future__ import annotations

import argparse
import csv
from dataclasses import asdict
from itertools import combinations
import json
from math import dist
from pathlib import Path
from statistics import median

if __package__:
    from .defilade_style_ai import (DT, DEFAULT_SEED, DEFAULT_TICKS, SEPARATION, Simulator)
    from .terrain import moving_gap
else:
    from defilade_style_ai import (DT, DEFAULT_SEED, DEFAULT_TICKS, SEPARATION, Simulator)
    from terrain import moving_gap

ROOT = Path(__file__).resolve().parents[3]
ART = ROOT / "artifacts"
STEM = "squad-ai-v3"


def snapshot(s: Simulator, include_squads: bool = True) -> dict:
    return dict(
        tick=s.tick,
        units={k:dict(pos=m.pos,role=m.kind.value,group=m.fire_team,face=m.facing,cover=m.cover,
                      action=m.current_action,reason=m.reason,goal=m.destination,path=m.path.copy(),
                      walk=m.distance_walked,health=m.health,stamina=m.stamina,pressure=m.suppression,
                      ammo=m.ammo,down=m.downed,safe=m.secured,seen=sorted(m.seen))
               for k,m in s.soldiers.items()},
        squads={q.team:dict(phase=q.phase,group=q.moving_team,cohesion=q.cohesion,
                            rescue=asdict(q.rescue) if q.rescue else None,
                            intel={k:asdict(v) for k,v in q.intel.items()})
                for q in s.squads.values()} if include_squads else {},
        rain=s.world.rain,smoke=[asdict(c) for c in s.world.smoke],
        obstacles=[o.name for o in s.world.obstacles])


class Replay:
    def __init__(self, seed=DEFAULT_SEED, ticks=DEFAULT_TICKS, **kwargs):
        sim = Simulator(seed,**kwargs)
        self.seed = seed
        self.frames = [snapshot(sim)]
        for _ in range(ticks):
            sim.step()
            self.frames.append(snapshot(sim))
        self.world = sim.world
        self.events = sim.events
        self.ticks = ticks
        self.units = list(sim.soldiers.keys())
        self.blue = [k for k in self.units if k.startswith("蓝-")]
        self.red = [k for k in self.units if k.startswith("红-")]

    def matching(self, kind, team=None):
        return [e for e in self.events if e.kind==kind and (not team or e.actor.startswith(team))]

    def gap_rows(self):
        for past,now in zip(self.frames,self.frames[1:]):
            for a,b in combinations(self.units,2):
                x,y = past["units"][a]["pos"],past["units"][b]["pos"]
                u,v = now["units"][a]["pos"],now["units"][b]["pos"]
                role = "敌我" if a[0]!=b[0] else "队友"
                if role=="队友":
                    for f in (now,past):
                        job = f["squads"][a[0]]["rescue"]
                        if job and {job["helper"],job["casualty"]}=={a,b}:
                            role="救援配对"
                            break
                yield now["tick"],a,b,role,moving_gap(x,u,y,v)

    def metrics(self):
        gaps = list(self.gap_rows())
        contacts = self.matching("contact","蓝")
        first = contacts[0].tick if contacts else self.ticks+1
        shots = self.matching("fire")
        ranges = [dist(e.origin,e.position) for e in shots]
        march = [g for t,a,b,r,g in gaps if t<first and r=="队友" and a.startswith("蓝")]
        jobs = self.matching("assign","蓝")
        released = self.matching("release","蓝")
        drag = self.matching("drag","蓝")
        return dict(seed=self.seed,ticks=self.ticks,step_s=DT,
                    blue_march_min_m=min(march,default=None),
                    blue_march_median_nearest_m=median(
                        min(g for tick,a,b,r,g in gaps if t==tick and r=="队友" and a.startswith("蓝"))
                        for t in range(1,first)) if march else None,
                    regular_min_m=min((g for t,a,b,r,g in gaps if r=="队友"),default=None),
                    ordinary_pairs_below_limit=sum(r=="队友" and g<SEPARATION-1e-6 for t,a,b,r,g in gaps),
                    rescue_min_m=min((g for t,a,b,r,g in gaps if r=="救援配对"),default=None),
                    opposing_min_m=min((g for t,a,b,r,g in gaps if r=="敌我"),default=None),
                    shot_count=len(ranges),shot_min_m=min(ranges,default=None),
                    shot_max_m=max(ranges,default=None),shot_median_m=median(ranges) if ranges else None,
                    first_contact=first if contacts else None,
                    first_reservations={e.actor:e.target for e in self.matching("reserve","蓝")
                                        if e.tick==first},
                    blue_assignments=len(jobs),blue_releases=len(released),
                    blue_secured=len(self.matching("secured","蓝")),
                    blue_carry_distance_m=sum(dist(e.origin,e.position) for e in drag),
                    blue_aid_gaps_m=[dist(e.origin,e.position) for e in self.matching("aid_start","蓝")],
                    blue_covered_shots=[e.tick for e in self.matching("fire","蓝")
                                        if e.detail.startswith("掩护正在")])

    def export(self, folder=ART, stem=STEM):
        folder.mkdir(parents=True,exist_ok=True)
        def save_json(suffix, data, indent=None):
            (folder/f"{stem}-{suffix}.json").write_text(
                json.dumps(data,ensure_ascii=False,indent=indent,allow_nan=False),encoding="utf-8")
        save_json("metrics",self.metrics(),2)
        save_json("trace",dict(seed=self.seed,dt=DT,frames=self.frames,
                               events=[asdict(e) for e in self.events],
                               cover={k:asdict(v) for k,v in self.world.cover.items()},
                               objects=[asdict(o) for o in self.world.obstacles]))
        with (folder/f"{stem}-events.csv").open("w",encoding="utf-8-sig",newline="") as fp:
            rows=csv.writer(fp)
            rows.writerow(["步","模拟秒","事件","执行者","对象","起点 X","起点 Y","终点 X","终点 Y","距离 m","说明"])
            for e in self.events:
                a,b = e.origin,e.position
                rows.writerow([e.tick,e.tick*DT,e.kind,e.actor,e.target,*(a or ("","")),*(b or ("","")),
                               round(dist(a,b),3) if a and b else "",e.detail])


if __name__ == "__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--seed",type=int,default=DEFAULT_SEED)
    parser.add_argument("--ticks",type=int,default=DEFAULT_TICKS)
    args=parser.parse_args()
    clip=Replay(args.seed,args.ticks)
    clip.export(stem=STEM if (args.seed,args.ticks)==(DEFAULT_SEED,DEFAULT_TICKS)
                else f"{STEM}-{args.seed}-{args.ticks}")
    print(json.dumps(clip.metrics(),ensure_ascii=False,indent=2))
