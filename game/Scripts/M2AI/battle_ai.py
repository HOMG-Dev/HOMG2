"""Two independent game commanders, six squads and twelve fire teams.

No recorded movement is used as input. Fire events, contact reports, available
cover and casualties determine each successive bound. All distances are in m.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from math import dist
from statistics import mean, median
from typing import Optional

if __package__:
    from .defilade_style_ai import (ARRIVED, DT, FRESH, MEMORY, RADIO, SEPARATION,
                                   Contact, Intent, Order, Simulator, Soldier, Squad, UnitKind)
    from .terrain import ORIGIN, Pos, Shelter, add, advance, length, point, segment_gap
    from .valley import CENTERS, MID, SIDES, Valley, depth
else:
    from defilade_style_ai import (ARRIVED, DT, FRESH, MEMORY, RADIO, SEPARATION,
                                  Contact, Intent, Order, Simulator, Soldier, Squad, UnitKind)
    from terrain import ORIGIN, Pos, Shelter, add, advance, length, point, segment_gap
    from valley import CENTERS, MID, SIDES, Valley, depth

SEED = 18
TICKS = 360  # One three-minute round at 0.5 s per tick
WINDOW = 7          # Renewed by a real shot fired from a supported position
FIELD = 48.5        # Sector half-width, not a path or a grid
BOUND = 39.
GROUPS = ("A","B")
ADVANCE, RETREAT, HOLD = "推进", "后撤", "坚守"


def other(group: str) -> str:
    return "B" if group == "A" else "A"


@dataclass
class Maneuver:
    serial: int
    mode: str
    group: str
    began: int
    destinations: dict[str,str]
    starts: dict[str,Pos]
    support: str
    arrived: set[str] = field(default_factory=set)
    moved: set[str] = field(default_factory=set)
    overlap: list[tuple[int,str,str]] = field(default_factory=list)
    ended: int = 0
    result: str = "进行中"
    cover_tick: int = 0
    cover_shooter: str = ""
    peak: float = 0.


@dataclass
class PlatoonSquad(Squad):
    sector: int = 0
    mission: str = "接近"
    bound: Optional[Maneuver] = None
    pending: int = 0
    waiting_for: str = ""
    last_bound: int = -1
    fallback: float = -340.
    push_to: float = -155.
    stand_down: bool = False
    has_line: bool = False
    relievers: set[str] = field(default_factory=set)
    last_reason: str = ""
    last_shock: int = -100
    vacancies: dict[str,int] = field(default_factory=dict)

    @property
    def center_y(self):
        return CENTERS[self.sector]+ORIGIN[1]

    @property
    def sign(self):
        return SIDES[self.team]

    def fighters(self, group):
        return [u for u in self.alive_members if u.fire_team == group]


@dataclass
class Command:
    """A side only sees its own squads and their reports."""
    team: str
    priority: tuple[int,...]
    lead: str = ""
    def evaluate(self, sim):
        force = sim.forces[self.team]
        eligible = [q for q in force if q.first_contact is not None and
                    not q.retreat and not q.rescue and len(q.alive_members)>=4]
        chosen = min(eligible, key=lambda q:(q.cohesion<68, self.priority.index(q.sector),
                                            -q.cohesion),default=None)
        if chosen and chosen.name!=self.lead:
            self.lead=chosen.name
            sim.log("command",self.team+"指挥",self.lead,chosen.objective,
                    "调整主攻方向，邻队提供支援")
        for q in force:
            if q.first_contact is None:
                continue
            live=q.alive_members
            if not live:
                continue
            pos=mean(depth(q.team,m.pos) for m in live)
            # A common loss threshold applies to both sides. A badly depleted
            # section can fall back sooner even while the other two push.
            exhausted=sum(m.stamina<23 or m.suppression>=55 for m in live)
            if not q.retreat and (q.cohesion<=53 or len(live)<=4 or exhausted>=4):
                q.retreat=True
                q.fallback=max(-302.,min(-217.,pos-71.))
                q.last_reason=("组织度下降" if q.cohesion<=53 else
                               "可用兵力不足" if len(live)<=4 else "多人疲劳或受压")
                q.mission=RETREAT
                sim.log("withdraw",q.name,position=q.rally_point,
                        detail=f"{q.last_reason}，分组转移到后方掩体")
            if q.retreat:
                if q.stand_down:
                    q.mission=HOLD
                continue
            # One main effort and two local goals. The emphasis is moved to
            # a healthy neighbour while an injured squad recovers.
            target=-137. if q.name==self.lead else -166. if self.priority[1]==q.sector else -197.
            q.push_to=target
            if q.mission=="接近":
                q.mission=ADVANCE
            if q.mission==HOLD and pos<target-16:
                q.mission=ADVANCE
                sim.log("resume",q.name,position=q.objective,detail="接替友军推进")


class Battle(Simulator):
    def __init__(self,seed=SEED,*,layout=71,combat=True,environment=True,allow_support=True):
        self.layout=layout
        self.allow_support=allow_support
        self.forces={"蓝":[],"红":[]}
        self.unit_squad={}
        self.team_members={"蓝":[],"红":[]}
        self.commands={"蓝":Command("蓝",(1,0,2)), "红":Command("红",(2,1,0))}
        self.maneuvers=[]
        self.anchors={}
        self.cover_fire={}
        self.combat_log=[]
        self.held={side:0 for side in SIDES}
        self.advantage={side:0 for side in SIDES}
        self.control=["","",""]
        self.winner=""
        self.verdict=""
        super().__init__(seed,combat=combat,environment=environment)

    def _make_forces(self):
        self.world=Valley(self.layout)
        for team,sign in SIDES.items():
            for sector,y in enumerate(CENTERS):
                name=team+str(sector+1)
                # Offsets are independent of shelter coordinates and are only
                # used for the initial open march. Movement is never snapped.
                center=point(MID-sign*(325.+(7.,0.,4.)[sector]),y)
                lineup=(("步1","A",0,40),("重1","A",-9,24),("步2","A",-3,8),
                        ("步3","B",-5,-8),("重2","B",-13,-24),("步4","B",-2,-40))
                members=[]
                for label,group,xoff,yoff in lineup:
                    uid=name+"-"+label
                    kind=UnitKind.HEAVY_VOLUNTEER if label[0]=="重" else UnitKind.INFANTRY
                    off=(xoff*sign,yoff)
                    m=Soldier(uid,kind,team,add(center,off),group,off,leader=label=="步2")
                    m.ammo=45 if m.heavy else 23
                    m.stamina=95. if m.heavy else 100.
                    m.facing=(sign,0.)
                    members.append(m)
                    self.soldiers[uid]=m
                q=PlatoonSquad(name,team,members,Order.ADVANCE,
                               point(MID-128*sign,y),point(MID-304*sign,y),sector=sector,
                               phase="分散行进",moving_team="A" if (sector+sign)%2 else "B")
                self.squads[name]=q
                self.forces[team].append(q)
                self.team_members[team].extend(members)
                self.unit_squad.update({m.unit_id:q for m in members})
                self.anchors[name]=[c for c in self.world.cover.values()
                                    if abs(c.pos[1]-q.center_y)<FIELD and depth(team,c.pos)<0]

    def squad_of(self,unit):
        return self.unit_squad[unit.unit_id]

    def neighbors(self,sq):
        return self.team_members[sq.team]

    def _environment(self):
        # Smoke is requested by a rescue, no events are placed on the timeline.
        for s in list(self.world.smoke):
            if self.tick>=s.end:
                self.world.smoke.remove(s)
                self.log("smoke_clear",position=s.center,detail="烟幕消散")

    def _intel(self,q):
        super()._intel(q)
        if self.tick-q.last_contact>FRESH:
            return
        local=[c for m in q.alive_members for c in m.seen.values()]
        if local:
            focus=min(local,key=lambda c:abs(q.center_y-c.last_position[1]))
            q.last_known=tuple(round(x/18.)*18. for x in focus.last_position)

    def _threats(self,q):
        return [q.last_known] if q.last_known and self.tick-q.last_contact<=MEMORY else []

    def _target(self,q,m):
        # Direct observation or a still fresh report is mandatory. Check the
        # segment again after radio delay, including intervening smoke.
        reports={**q.intel,**m.seen}
        best=None
        for uid,c in reports.items():
            d=dist(m.pos,c.last_position)
            if self.tick-c.last_seen_tick>FRESH or d>m.weapon_range:
                continue
            if not self.world.has_line_of_sight(m.pos,c.last_position):
                continue
            bearing=abs(m.pos[1]-c.last_position[1])
            rank=(uid not in m.seen,bearing//25,d,uid)
            if best is None or rank<best[0]:
                best=(rank,c)
        return best[1] if best else None

    def _at(self,m:Soldier, threat:Pos|None=None) -> bool:
        c=self.world.cover.get(m.cover)
        return bool(c and dist(c.pos,m.pos)<ARRIVED and (threat is None or c.protects(m.pos,threat)))

    def _free(self,q,m,incoming,*,mode="",ignore="",evacuation=False):
        """Select by reachability, direction, relative depth and lateral displacement."""
        if not incoming:
            return None
        sign=q.sign
        taken={o.cover for o in self.neighbors(q) if o is not m and o.cover}
        friends=[o.pos for o in self.neighbors(q) if o is not m and o.unit_id!=ignore]
        saved=[self.world.cover[k].pos for k in taken if k in self.world.cover]
        if ignore:
            saved.append(self.soldiers[ignore].pos)
        ranked=[]
        for c in self.anchors[q.name]:
            if c.name not in self.world.cover or c.name in taken:
                continue
            distance=dist(m.pos,c.pos)
            forward=sign*(c.pos[0]-m.pos[0])
            lateral=abs(c.pos[1]-m.pos[1])
            if not c.protects(c.pos,incoming) or dist(c.pos,incoming)<225:
                continue
            if evacuation:
                if distance>72. or forward>2.:
                    continue
                key=(distance//6,-c.strength,distance)
            elif mode:
                delta=forward if mode==ADVANCE else -forward
                if delta<18 or delta>73 or lateral>26:
                    continue
                if mode==ADVANCE and depth(m.team,c.pos)>-119:
                    continue
                key=(int(lateral//10),abs(delta-BOUND)//13,-c.strength,distance)
            else:
                if distance>74:
                    continue
                key=(int(lateral//9),int(distance//9),-c.strength,distance)
            if any(dist(c.pos,p)<SEPARATION+1.0 for p in friends+saved):
                continue
            ranked.append((key,c.name,c))
        for _,_,c in sorted(ranked):
            path=self.world.route(m.pos,c.pos,self._threats(q),friends,SEPARATION)
            if path and length(path)<=max(32.,dist(m.pos,c.pos)*1.7+4):
                return c
        return None

    def _pick_cover(self,sq,u,incoming,*,evacuation=False,ignore=""):
        return self._free(sq,u,incoming,evacuation=evacuation,ignore=ignore)

    def _claim(self,q,m,c):
        m.cover=c.name
        m.path.clear()
        m.destination=None
        self.log("reserve",m.unit_id,c.name,c.pos,c.barrier.kind,m.pos)

    def _reserve(self,sq,u,threat):
        if u.cover in self.world.cover:
            c=self.world.cover[u.cover]
            if c.protects(c.pos,threat):
                return
        if self.tick<sq.vacancies.get(u.unit_id,0):
            return
        c=self._free(sq,u,threat)
        if c:
            self._claim(sq,u,c)
        else:
            u.cover=None
            sq.vacancies[u.unit_id]=self.tick+8
            self.log("no_cover",u.unit_id,position=u.pos,detail="可用掩体不足，伏低观察")

    def _phase(self,q,phase):
        if phase!=q.phase or not q.last_order:
            q.phase=q.last_order=phase
            self.log("order",q.name,detail=phase)

    def _supporter(self,q,group,after=-1,only=None):
        if not self.allow_support:
            return None
        team=[m for m in q.fighters(group)
              if m.unit_id!=q.rescue_mover_id and self._at(m)
              and (not only or m.unit_id in only)
              and m.suppression<55 and m.stamina>20 and m.bleeding_stopped
              and self.tick-m.last_fired<=WINDOW and m.last_fired>=after
              and self.cover_fire.get(m.unit_id)==(m.last_fired,m.cover)]
        return max(team,key=lambda m:m.last_fired,default=None)

    def _finish_bound(self,q,result):
        a=q.bound
        a.ended,a.result=self.tick,result
        self.log("bound_end",q.name,a.group,detail=f"{a.mode} · {result}")
        q.bound=None
        q.pending=self.tick+2
        if result=="到位":
            q.relievers=set(a.arrived)
            q.waiting_for=a.group
            q.last_bound=self.tick
            q.moving_team=other(a.group)
            self._phase(q,"等待接替")
        else:
            q.waiting_for=""
            q.relievers.clear()

    def _start_bound(self,q):
        group=q.moving_team
        support=self._supporter(q,other(group),q.last_bound if q.waiting_for else -1,
                                q.relievers if q.waiting_for else None)
        if not support:
            self._phase(q,"等待接替" if q.waiting_for else "等待掩护")
            # If the previous movers were disabled the commander can reorganize.
            # This starts a new exchange and is never counted as a handoff.
            if q.waiting_for and self.tick-q.last_bound>18:
                q.waiting_for=""
                q.relievers.clear()
                self.log("reform",q.name,detail="接替组失去射界或受压，重新组织")
            return
        movers=[m for m in q.fighters(group) if self._at(m) and m.bleeding_stopped
                and m.suppression<55 and m.stamina>=24]
        if not movers:
            return
        dest,starts={},{}
        for m in movers:
            allowed=(q.mission==ADVANCE and depth(q.team,m.pos)<q.push_to-14. or
                     q.mission==RETREAT and depth(q.team,m.pos)>q.fallback+12.)
            if not allowed:
                continue
            c=self._free(q,m,q.last_known,mode=q.mission)
            if c:
                self._claim(q,m,c)
                dest[m.unit_id]=c.name
                starts[m.unit_id]=m.pos
        if not dest:
            remaining=any((q.mission==ADVANCE and depth(q.team,m.pos)<q.push_to-14.
                          or q.mission==RETREAT and depth(q.team,m.pos)>q.fallback+12.)
                          for m in q.fighters(group))
            if remaining and len(movers)<len(q.fighters(group)):
                self._phase(q,"掩体内休整")
                return
            if any((q.mission==ADVANCE and depth(q.team,m.pos)<q.push_to-14.
                    or q.mission==RETREAT and depth(q.team,m.pos)>q.fallback+12.)
                   for m in q.fighters(other(group))):
                q.moving_team=other(group)
                q.waiting_for=""
                q.pending=self.tick+4
            else:
                if q.mission==RETREAT:
                    q.stand_down=True
                q.mission=HOLD
            return
        if q.waiting_for:
            self.log("handoff",q.name,q.waiting_for,position=support.pos,
                     detail=f"{support.unit_id} 在掩体开火，{group} 组可以移动")
            q.waiting_for=""
        a=Maneuver(len(self.maneuvers)+1,q.mission,group,self.tick,dest,starts,
                   other(group),cover_tick=support.last_fired,cover_shooter=support.unit_id)
        self.maneuvers.append((q.name,a))
        q.bound=a
        self._phase(q,"掩护前进" if a.mode==ADVANCE else "掩护撤退")
        self.log("bound_start",q.name,group,detail=f"{a.mode} · {support.unit_id} 提供掩护")


    def _command(self,q):
        if q.first_contact is None:
            self._phase(q,"分散行进")
            return
        self._dispatch(q)
        for m in q.alive_members:
            if m.unit_id!=q.rescue_mover_id:
                self._reserve(q,m,q.last_known)
        if q.rescue or (not q.retreat and any(m.needs_help for m in q.members)):
            if q.bound:
                self._finish_bound(q,"救援中断")
            self._phase(q,"掩护救援")
            return
        if q.bound:
            a=q.bound
            for uid,name in a.destinations.items():
                u=self.soldiers[uid]
                if u.active and self._at(u) and name==u.cover:
                    a.arrived.add(uid)
            if all(uid in a.arrived for uid in a.destinations):
                self._finish_bound(q,"到位")
            elif self.tick-a.began>94 or any(k not in self.world.cover for k in a.destinations.values()):
                self._finish_bound(q,"重新规划")
            else:
                return
        if q.mission==HOLD:
            self._phase(q,"后方重整" if q.retreat else "据守掩体")
            return
        if not all(self._at(m) for m in q.alive_members):
            self._phase(q,"转入掩体")
            return
        if not q.has_line:
            q.has_line=True
            q.pending=self.tick+5
            self.log("line_ready",q.name,detail="各自到达独立掩体")
        if self.tick>=q.pending:
            self._start_bound(q)

    def _plan(self,q,m,dest):
        while m.path and dist(m.pos,m.path[0])<ARRIVED:
            m.path.pop(0)
        if (m.destination!=dest or self.world.revision!=m.revision or not m.path or m.stuck>=2
                or not self.world.clear(m.pos,m.path[0])):
            pair={q.rescue_mover_id,q.rescue_id}
            friends=[u.pos for u in self.neighbors(q) if u is not m and {m.unit_id,u.unit_id}!=pair]
            m.destination,m.revision=dest,self.world.revision
            m.path=self.world.route(m.pos,dest,self._threats(q),friends,SEPARATION)[1:]
            if len(m.path)>1:
                self.log("detour",m.unit_id,position=m.path[0],detail="绕过障碍物或队友",origin=m.pos)
            if m.path:
                m.stuck=0
        return m.path

    def _choose_action(self,q,m):
        if not m.active:
            return Intent("已安置" if m.secured else "待救","退出作战")
        if m.unit_id==q.rescue_mover_id:
            return self._rescue_action(q,m,q.rescue)
        if q.first_contact is None:
            return Intent("分散行进","保持个人间隔",add(q.objective,m.offset))
        if not self._at(m):
            if not m.cover:
                return Intent("伏低","无空闲掩体")
            goal=self.world.cover[m.cover].pos
            if q.bound and m.unit_id in q.bound.destinations:
                # Once out in the open, complete this short move even if a
                # supporter has to reload. Never start a fresh move without one.
                if m.unit_id not in q.bound.moved and not self._supporter(q,q.bound.support):
                    return Intent("伏低","等待另一组重新建立掩护")
                return Intent("掩护前进" if q.bound.mode==ADVANCE else "掩护撤退",
                              f"{q.bound.support} 组据掩开火",goal)
            return Intent("转入掩体","选择来火背面的空位",goal)
        if not m.bleeding_stopped:
            return Intent("自行包扎","仍可行动，依托掩体处理轻伤")
        if m.suppression>=55 or m.stamina<=20:
            return Intent("伏低恢复","受压或体力不足，缩回掩体")
        if m.ammo < (3 if m.heavy else 1):
            return Intent("换弹","掩体后换弹")
        target=self._target(q,m) if self.combat and m.cooldown<=0 else None
        if not target or not self._at(m,target.last_position):
            return Intent("掩护观察","保持在掩体后，等待有效射界")
        reason="据掩射击"
        if q.rescue:
            reason="掩护救援"
        elif q.bound and q.bound.support==m.fire_team:
            reason="掩护前进" if q.bound.mode==ADVANCE else "掩护撤退"
        elif q.waiting_for==m.fire_team:
            reason="到位接替"
        return Intent("压制射击" if m.heavy else "射击",reason,shot=target)

    def _hit(self,target,source,outcome):
        before=self.squad_of(target).cohesion
        super()._hit(target,source,outcome)
        q=self.squad_of(target)
        if outcome=="near_miss":
            # Persistent incoming fire builds disruption. Nearby misses matter
            # even when no one has lost health.
            target.suppression=min(100,target.suppression+(8 if source.heavy else 4))
            if target.suppression>=55 and self.tick-q.last_shock>10:
                q.cohesion=max(0,before-2)
                q.last_shock=self.tick
            elif self.tick-q.last_shock>23:
                q.last_shock=self.tick
            else:
                q.cohesion=before
        if target.downed:
            target.cover=None

    def _resolve(self,shots):
        impacts=[]
        old_support={q.name:any(self._supporter(q,g) for g in GROUPS) for q in self.squads.values()}
        for m,c in shots:
            q=self.squad_of(m)
            assert self._at(m,c.last_position)
            assert 0<=self.tick-c.last_seen_tick<=FRESH
            if not self.world.has_line_of_sight(m.pos,c.last_position):
                continue
            m.ammo-=3 if m.heavy else 1
            m.stamina=max(0.,m.stamina-(2.55 if m.heavy else 1.3))
            m.facing=(c.last_position[0]-m.pos[0],c.last_position[1]-m.pos[1])
            m.last_fired=self.tick
            tempo=q.bound and q.bound.support==m.fire_team or q.waiting_for==m.fire_team
            m.cooldown=self.rng.randint(4,7) if m.heavy and tempo else self.rng.randint(7,12)
            self.cover_fire[m.unit_id]=(self.tick,m.cover)
            self.log("fire",m.unit_id,c.unit_id,c.last_position,m.reason,m.pos)
            v=self.soldiers[c.unit_id]
            protected=self.world.sheltered(v.pos,m.pos)
            supported=old_support[self.squad_of(v).name]
            r=self.rng.random()
            # Discrete prototype events. A moving unit under cover fire is
            # harder to hit than one exposed without support.
            if not v.active or dist(v.pos,c.last_position)>2.5:
                result="miss"
            elif protected:
                result="wound" if r<(.014 if protected.strength==3 else .024) else (
                       "near_miss" if r<(.51 if m.heavy else .34) else "miss")
            elif r<(.016 if supported else .055):
                result="critical"
            elif r<(.095 if supported else .17):
                result="wound"
            else:
                result="near_miss" if r<.63 else "miss"
            self.combat_log.append((self.tick,m.unit_id,c.unit_id,m.cover,c.last_seen_tick,result,
                                    dist(m.pos,c.last_position)))
            if result!="miss":
                impacts.append((v,m,result))
            else:
                self.log("shot_missed",m.unit_id,c.unit_id,c.last_position,origin=m.pos)
        for v,m,outcome in impacts:
            self._hit(v,m,outcome)

    def _objectives(self):
        # Neutral game referee. The AI never reads this information back.
        # A side controls a field only if it can hold a forward shelter with
        # a meaningful positional lead, with the other side pushed back.
        for k in range(3):
            status={}
            for side in SIDES:
                q=self.forces[side][k]
                current=q.alive_members
                status[side]=median(depth(side,u.pos) for u in current) if current else -360.
            owner=""
            for side,rival in (("蓝","红"),("红","蓝")):
                q=self.forces[side][k]
                if (not q.retreat and status[side]>=-207 and status[side]-status[rival]>=35.
                    and sum(self._at(u) for u in q.alive_members)>=3):
                    owner=side
            if owner!=self.control[k]:
                self.control[k]=owner
                self.log("sector",owner or "争夺",str(k+1),point(MID,CENTERS[k]))
            if owner:
                self.advantage[owner]+=1
        for side in SIDES:
            self.held[side]=self.held[side]+1 if self.control.count(side)>=2 else 0
            if not self.winner and self.held[side]>=20:
                self.winner=side
                self.verdict="连续十秒掌握至少两处战区"
                self.log("victory",side,detail=self.verdict)

    def end_round(self):
        """At the time limit compare accumulated sector-seconds, allowing a draw."""
        if not self.verdict:
            blue,red=self.advantage["蓝"],self.advantage["红"]
            self.winner="蓝" if blue>red else "红" if red>blue else "平"
            self.verdict="限时结束，比较各区累计优势时间"
            self.log("timeout",self.winner,detail=self.verdict)
        return self.winner

    def step(self):
        self.world.tick+=1
        begin=len(self.events)
        self._environment()
        for q in self.squads.values():
            self._intel(q)
        for cmd in self.commands.values():
            cmd.evaluate(self)
        for q in self.squads.values():
            self._command(q)
        intents={m.unit_id:self._choose_action(q,m) for q in self.squads.values() for m in q.members}
        for uid,m in self.soldiers.items():
            self._physical(m,intents[uid])
        for q in self.squads.values():
            self._move(q,intents)
        self._resolve([(m,intents[uid].shot) for uid,m in self.soldiers.items() if intents[uid].shot])
        self._objectives()
        batch=self.events[begin:]
        moved={e.actor for e in batch if e.kind=="move"}
        for q in self.squads.values():
            a=q.bound
            if not a:
                continue
            walkers=[uid for uid in a.starts if uid in moved]
            a.moved.update(walkers)
            for uid in walkers:
                a.peak=max(a.peak,dist(a.starts[uid],self.soldiers[uid].pos))
            if walkers:
                for e in batch:
                    if e.kind=="fire" and e.actor.startswith(q.name) and self.soldiers[e.actor].fire_team==a.support:
                        a.overlap.append((self.tick,e.actor,walkers[0]))
        return batch


if __name__=="__main__":
    import argparse
    parser=argparse.ArgumentParser(description="开放地图双向对战")
    parser.add_argument("--seed",type=int,default=SEED)
    parser.add_argument("--ticks",type=int,default=TICKS)
    args=parser.parse_args()
    battle=Battle(args.seed)
    for _ in range(args.ticks):
        for event in battle.step():
            if event.kind in {"command","contact","bound_start","handoff","bound_end","withdraw",
                              "assign","down","secured","release","cancel"}:
                print(f"{event.tick:03}   {event.actor} {event.target}  {event.kind}  {event.detail}")
        if battle.winner:
            break
    print("本局结果",battle.end_round(),battle.verdict, {s:v*DT for s,v in battle.advantage.items()})
    print("各队组织度", {q.name:q.cohesion for q in battle.squads.values()})
