"""Record once, then render the same battle and export inspectable evidence."""
from __future__ import annotations

from collections import Counter
import csv
from dataclasses import asdict
from itertools import combinations
import json
from math import dist
from statistics import median
from pathlib import Path
import argparse

if __package__:
    from .battle_ai import Battle, SEED, TICKS, DT, ADVANCE, RETREAT, WINDOW, other
    from .defilade_style_ai import SEPARATION, TOUCH, FRESH
    from .terrain import moving_gap, segment_gap
    from .valley import SIDES, depth
    from .squad_replay import ART, Replay, snapshot
else:
    from battle_ai import Battle, SEED, TICKS, DT, ADVANCE, RETREAT, WINDOW, other
    from defilade_style_ai import SEPARATION, TOUCH, FRESH
    from terrain import moving_gap, segment_gap
    from valley import SIDES, depth
    from squad_replay import ART, Replay, snapshot

STEM="valley-18v18"


def record(s):
    data=snapshot(s,include_squads=False)
    for name,q in s.squads.items():
        a=q.bound
        data["squads"][name]=dict(phase=q.phase,mission=q.mission,cohesion=q.cohesion,
            rescue=asdict(q.rescue) if q.rescue else None,group=a.group if a else "",
            mode=a.mode if a else "",bound=a.serial if a else None,waiting=q.waiting_for,
            reason=q.last_reason,contact=q.last_contact,known=q.last_known,
            cover_count=sum(s._at(m) for m in q.alive_members),ready=len(q.alive_members))
    data["control"]=list(s.control)
    data["score"]={k:v*DT for k,v in s.advantage.items()}
    data["lead"]={k:v.lead for k,v in s.commands.items()}
    for m in s.soldiers.values():
        u=data["units"][m.unit_id]
        u["stationed"]=s._at(m)
        u["last_fired"]=m.last_fired
        u["last_hit"]=m.last_hit
    return data


class BattleReplay(Replay):
    def __init__(self,seed=SEED,ticks=TICKS,**kwargs):
        if not 0<ticks<=5000:
            raise ValueError("ticks must be between 1 and 5000")
        s=Battle(seed,**kwargs)
        self.seed=seed
        self.frames=[record(s)]
        for _ in range(ticks):
            s.step()
            self.frames.append(record(s))
            if s.winner:
                break
        s.end_round()
        self.winner,self.verdict=s.winner,s.verdict
        self.world,self.events,self.ticks=s.world,s.events,s.tick
        self.maneuvers=s.maneuvers
        self.shots=s.combat_log
        self.units=list(s.soldiers)
        self.blue=[k for k in self.units if k.startswith("蓝")]
        self.red=[k for k in self.units if k.startswith("红")]
        self.squads={k:[m.unit_id for m in q.members] for k,q in s.squads.items()}
        self.unit_squad={k:q.name for k,q in s.unit_squad.items()}
        self._metrics=None

    def pairs(self):
        for past,now in zip(self.frames,self.frames[1:]):
            exceptions={frozenset((j["helper"],j["casualty"]))
                        for f in (past,now) for q in f["squads"].values() if (j:=q["rescue"])}
            for a,b in combinations(self.units,2):
                x,y=past["units"][a],past["units"][b]
                u,v=now["units"][a],now["units"][b]
                gap=moving_gap(x["pos"],u["pos"],y["pos"],v["pos"])
                if a[0]!=b[0]:
                    group="opposing"
                elif frozenset((a,b)) in exceptions:
                    group="rescue"
                elif x["down"] and y["down"]:
                    group="immobile"
                else:
                    group="friendly"
                yield now["tick"],a,b,group,gap

    @property
    def finished(self):
        return [(k,a) for k,a in self.maneuvers if a.result=="到位" and a.overlap]

    def metrics(self):
        if self._metrics is not None:
            return self._metrics
        gaps=Counter()
        small={}
        for t,a,b,r,g in self.pairs():
            if r not in small or small[r]["m"]>g:
                small[r]=dict(m=g,tick=t,a=a,b=b)
            if r=="friendly" and g<SEPARATION-1e-5:
                gaps[r]+=1
        shots=[r[-1] for r in self.shots]
        stats={}
        for side in SIDES:
            completed=[a for k,a in self.finished if k.startswith(side)]
            stats[side]=dict(shots=len(self.matching("fire",side)),
                advances=sum(a.mode==ADVANCE for a in completed),
                withdrawals=sum(a.mode==RETREAT for a in completed),
                handoffs=len(self.matching("handoff",side)),
                secured=len(self.matching("secured",side)),
                holding_seconds=self.frames[-1]["score"][side],
                able=sum(not u["down"] for uid,u in self.frames[-1]["units"].items()
                         if uid.startswith(side)))
        self._metrics=dict(seed=self.seed,layout=self.world.layout,ticks=self.ticks,dt=DT,
            units=len(self.units),side=stats,minimum=small,spacing_breaches=gaps["friendly"],
            first_contact=next((e.tick for e in self.events if e.kind=="contact"),None),
            shot_count=len(shots),min_shot=min(shots,default=None),
            median_shot=median(shots) if shots else None,max_shot=max(shots,default=None),
            reserve_count=len(self.matching("reserve")),cover_arrivals=len(self.matching("in_cover")),
            detours=len(self.matching("detour")),winner=self.winner,verdict=self.verdict,
            controlled=self.frames[-1]["control"],
            carry_m=sum(dist(e.origin,e.position) for e in self.matching("drag")),
            aid_gaps=[dist(e.origin,e.position) for e in self.matching("aid_start")])
        return self._metrics

    def verify(self,showcase=False):
        # Check physical movement and occupancy using the recorded world,
        # not the screen-space graphics or the labels in the movie.
        for i,f in enumerate(self.frames):
            taken={}
            for uid,u in f["units"].items():
                if u["cover"]:
                    assert u["cover"] not in taken,(i,uid,u["cover"],taken.get(u["cover"]))
                    taken[u["cover"]]=uid
                if not i:
                    continue
                prev=self.frames[i-1]["units"][uid]
                assert self.world.clear(prev["pos"],u["pos"]),(i,uid,"wall")
                limit=1.45 if prev["down"] else 3.6
                assert dist(u["pos"],prev["pos"])<=limit*DT+1e-4,(i,uid,"jump")
            if i:
                for name,group in f["squads"].items():
                    assert group["cohesion"]<=self.frames[i-1]["squads"][name]["cohesion"]
        by_tick={(e.tick,e.actor):e for e in self.matching("fire")}
        for tick,uid,target,slot,seen,outcome,d in self.shots:
            fire=by_tick[tick,uid]
            assert 0<=tick-seen<=FRESH
            assert self.world.cover[slot].protects(fire.origin,fire.position)
            assert self.world._sight(fire.origin,fire.position)
            for smoke in self.frames[tick]["smoke"]:
                assert segment_gap(smoke["center"],fire.origin,fire.position)>smoke["radius"]
            assert abs(dist(fire.origin,fire.position)-d)<1e-5
        for name,a in self.maneuvers:
            assert 0<=a.began-a.cover_tick<=WINDOW
            assert (a.cover_tick,a.cover_shooter) in by_tick
            assert a.support==other(a.group)
            start=self.frames[a.began-1]["units"]
            assert self.unit_squad[a.cover_shooter]==name
            assert start[a.cover_shooter]["group"]==a.support
            assert start[a.cover_shooter]["stationed"]
            assert all(start[uid]["stationed"] and start[uid]["group"]==a.group for uid in a.starts)
            for tick,gun,walker in a.overlap:
                frame=self.frames[tick]["units"]
                assert (tick,gun) in by_tick
                assert frame[gun]["group"]==a.support and frame[walker]["group"]==a.group
                assert frame[walker]["pos"]!=self.frames[tick-1]["units"][walker]["pos"]
            if a.result=="到位":
                assert set(a.destinations)==a.moved==a.arrived
                for uid,slot in a.destinations.items():
                    dest=self.frames[a.ended-1]["units"][uid]["pos"]
                    assert dist(dest,self.world.cover[slot].pos)<.07
                    step=depth(name[0],dest)-depth(name[0],a.starts[uid])
                    assert (step if a.mode==ADVANCE else -step)>=17.9
        for e in self.matching("handoff"):
            following=next(a for k,a in self.maneuvers if k==e.actor and a.began==e.tick)
            preceding=next(a for k,a in reversed(self.maneuvers)
                           if k==e.actor and a.began<e.tick and a.result=="到位")
            assert following.cover_shooter in preceding.arrived
            assert following.cover_tick>=preceding.ended
        for t in self.matching("assign"):
            before=self.frames[t.tick-1]["units"]
            assert before[t.target]["down"] and not before[t.target]["safe"]
            assert before[t.actor]["role"]=="步兵" and not before[t.actor]["down"]
        m=self.metrics()
        assert not m["spacing_breaches"],m["minimum"]
        assert all(d<=TOUCH for d in m["aid_gaps"])
        if showcase:
            assert m["min_shot"]>200 and m["minimum"]["opposing"]["m"]>200
            assert m["ticks"]==TICKS and self.seed==SEED
            assert all(m["side"][s]["withdrawals"]>=2 and m["side"][s]["advances"]>=2
                       for s in SIDES)
            assert all(a.overlap for _,a in self.maneuvers if a.result=="到位")
            assert m["carry_m"]>0
        return m

    def export(self,folder=ART,stem=STEM):
        folder=Path(folder)
        folder.mkdir(parents=True,exist_ok=True)
        (folder/f"{stem}-metrics.json").write_text(
            json.dumps(self.metrics(),ensure_ascii=False,indent=2),encoding="utf8")
        def default(v):
            if isinstance(v,set):
                return sorted(v)
            raise TypeError(type(v))
        trace=dict(dt=DT,seed=self.seed,frames=self.frames,events=[asdict(e) for e in self.events],
                   maneuvers=[(q,asdict(a)) for q,a in self.maneuvers],
                   cover={k:asdict(c) for k,c in self.world.cover.items()},
                   objects=[asdict(o) for o in self.world.obstacles])
        (folder/f"{stem}-trace.json").write_text(
            json.dumps(trace,ensure_ascii=False,default=default,separators=(",",":")),encoding="utf8")
        with (folder/f"{stem}-bounds.csv").open("w",encoding="utf-8-sig",newline="") as fp:
            rows=csv.writer(fp)
            rows.writerow(["编号","小队","方向","机动组","掩护组","起始秒","结束秒","机动人数",
                           "到位人数","同一步内掩护开火次数","出发前掩护者","出发前开火秒","最远位移 m","结果"])
            for q,a in self.maneuvers:
                rows.writerow([a.serial,q,a.mode,a.group,a.support,a.began*DT,a.ended*DT if a.ended else "",
                              len(a.moved),len(a.arrived),len(a.overlap),a.cover_shooter,
                              a.cover_tick*DT,round(a.peak,2),a.result])
        with (folder/f"{stem}-events.csv").open("w",encoding="utf-8-sig",newline="") as fp:
            rows=csv.writer(fp)
            rows.writerow(["模拟步","秒","事件","执行者","对象","起点 X","起点 Y","终点 X","终点 Y","距离 m","原因"])
            for e in self.events:
                a,b=e.origin,e.position
                rows.writerow([e.tick,e.tick*DT,e.kind,e.actor,e.target,*(a or ("","")),*(b or ("","")),
                               round(dist(a,b),3) if a and b else "",e.detail])


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--seed",type=int,default=SEED)
    parser.add_argument("--ticks",type=int,default=TICKS)
    parser.add_argument("--layout",type=int,default=71)
    parser.add_argument("--no-support",action="store_true")
    args=parser.parse_args()
    demo=(args.seed,args.ticks,args.layout,args.no_support)==(SEED,TICKS,71,False)
    clip=BattleReplay(args.seed,args.ticks,layout=args.layout,allow_support=not args.no_support)
    print(json.dumps(clip.verify(demo),ensure_ascii=False,indent=2))
    clip.export(stem=STEM if demo else f"{STEM}-{args.seed}-{args.layout}-{args.ticks}-support{int(not args.no_support)}")
