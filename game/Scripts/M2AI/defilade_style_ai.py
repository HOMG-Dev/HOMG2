"""Original event-driven squad sandbox. Standard library only. Positions use metres.

    python game/Scripts/M2AI/defilade_style_ai.py --seed 6 --verbose

Simulator.step() makes one simultaneous decision for every unit, validates motion,
and resolves game events. See test_squad_ai.py for the behavioural invariants.
"""
from __future__ import annotations

import argparse
from dataclasses import asdict, dataclass, field
from enum import Enum
import json
from math import atan2, cos, dist, pi, sin
from pathlib import Path
from random import Random

if __package__:
    from .terrain import (Battlefield, Obstacle, Pos, Shelter, Smoke, add, advance,
                          length, moving_gap, point, segment_gap, sub)
else:
    from terrain import (Battlefield, Obstacle, Pos, Shelter, Smoke, add, advance,
                         length, moving_gap, point, segment_gap, sub)


DT = .5
DEFAULT_SEED = 6
DEFAULT_TICKS = 182
SEPARATION = 12.0
TOUCH = 1.45
CLOSE_COMBAT_METERS = 200.
FRESH = 3
MEMORY = 32
RADIO = 2
ARRIVED = .06


class UnitKind(str, Enum):
    INFANTRY = "步兵"
    HEAVY_VOLUNTEER = "重型志愿兵"


class Order(str, Enum):
    ADVANCE = "推进"
    DEFEND = "防守"


@dataclass(frozen=True)
class Contact:
    unit_id: str
    last_position: Pos
    last_seen_tick: int
    observer: str

    def age_band(self, now: int) -> str:
        age = now - self.last_seen_tick
        return "新鲜" if age <= FRESH else "过时" if age <= MEMORY else "陈旧"


@dataclass
class Soldier:
    unit_id: str
    kind: UnitKind
    team: str
    pos: Pos
    fire_team: str
    offset: Pos
    leader: bool = False
    health: int = 100
    stamina: float = 100.
    suppression: int = 0
    ammo: int = 24
    bleeding_stopped: bool = True
    downed: bool = False
    secured: bool = False
    current_action: str = "观察"
    reason: str = "等待命令"
    cover: str | None = None
    path: list[Pos] = field(default_factory=list)
    destination: Pos | None = None
    revision: int = -1
    cooldown: int = 0
    treatment: int = 0
    stuck: int = 0
    seen: dict[str, Contact] = field(default_factory=dict)
    last_hit: int = -1000
    last_incoming: Pos | None = None
    last_fired: int = -1000
    distance_walked: float = 0.
    facing: Pos = (1.,0.)

    @property
    def heavy(self) -> bool:
        return self.kind == UnitKind.HEAVY_VOLUNTEER

    @property
    def active(self) -> bool:
        return not self.downed and not self.secured

    @property
    def wounded(self) -> bool:
        return self.health < 100

    @property
    def needs_help(self) -> bool:
        return self.downed and not self.secured

    @property
    def weapon_range(self) -> float:
        return 730. if self.heavy else 555.


@dataclass
class Rescue:
    casualty: str
    helper: str
    shelter: str
    stage: str = "接近"
    progress: int = 0
    # Keep the exception for this pair only while the rescuer walks back out.
    exit_pos: Pos | None = None


@dataclass
class Squad:
    name: str
    team: str
    members: list[Soldier]
    order: Order
    objective: Pos
    rally_point: Pos
    cohesion: int = 100
    phase: str = "分散行进"
    intel: dict[str, Contact] = field(default_factory=dict)
    delayed_reports: list[tuple[int, Contact]] = field(default_factory=list)
    moving_team: str = "A"
    bound_age: int = 0
    rescue: Rescue | None = None
    command_route: list[Pos] = field(default_factory=list)
    last_contact: int = -1000
    last_known: Pos | None = None
    first_contact: int | None = None
    retreat: bool = False
    last_order: str = ""
    next_call: int = 0
    revision: int = -1
    concealment_available: bool = True

    @property
    def alive_members(self) -> list[Soldier]:
        return [m for m in self.members if m.active]

    @property
    def rescue_id(self) -> str | None:
        return self.rescue.casualty if self.rescue else None

    @property
    def rescue_mover_id(self) -> str | None:
        return self.rescue.helper if self.rescue else None


@dataclass(frozen=True)
class Event:
    tick: int
    kind: str
    actor: str = ""
    target: str = ""
    position: Pos | None = None
    detail: str = ""
    origin: Pos | None = None


@dataclass(frozen=True)
class Intent:
    action: str
    reason: str
    dest: Pos | None = None
    shot: Contact | None = None


class Simulator:
    def __init__(self, seed: int = DEFAULT_SEED, verbose: bool = False, *,
                 environment: bool = True, combat: bool = True):
        self.seed, self.rng, self.verbose = seed, Random(seed), verbose
        self.environment, self.combat = environment, combat
        self.world = Battlefield()
        self.events: list[Event] = []
        self.soldiers: dict[str, Soldier] = {}
        self.squads: dict[str, Squad] = {}
        self._make_forces()

    @property
    def tick(self) -> int:
        return self.world.tick

    def squad_of(self, unit: Soldier) -> Squad:
        """The single-squad scene keys by side. Larger scenes map each soldier separately."""
        return self.squads[unit.team+"方"]

    def neighbors(self, sq: Squad) -> list[Soldier]:
        return sq.members

    def _make_forces(self) -> None:
        for team, start, order, goal, home, sign in (
            ("蓝",point(-155,1),Order.ADVANCE,point(119,1),point(-189,1),1),
            ("红",point(458,4),Order.DEFEND,point(458,4),point(552,4),-1)
        ):
            members = []
            for label, group, depth, lateral in (
                ("步1","A",0,0), ("步2","B",-12,-21), ("步3","B",-10,22),
                ("重1","A",-24,-42), ("重2","A",-21,43)
            ):
                off = (sign*depth,lateral*sign)
                kind = UnitKind.INFANTRY if label[0] == "步" else UnitKind.HEAVY_VOLUNTEER
                uid = f"{team}-{label}"
                u = Soldier(uid,kind,team,add(start,off),group,off,label == "步1")
                u.facing = (sign,0.)
                if u.heavy:
                    u.stamina, u.ammo = 88., 36
                members.append(u)
                self.soldiers[uid] = u
            self.squads[team+"方"] = Squad(team+"方",team,members,order,goal,home,
                                           phase="分散行进" if sign>0 else "警戒")

    def log(self, kind: str, actor: str = "", target: str = "", position: Pos | None = None,
            detail: str = "", origin: Pos | None = None) -> None:
        self.events.append(Event(self.tick,kind,actor,target,position,detail,origin))

    def _environment(self) -> None:
        if not self.environment:
            return
        w = self.world
        if self.tick == 16:
            at = point(-94,-20)
            w.obstacles.append(Obstacle("倒塌的门楼",at,6.,9.,"rubble"))
            w.revision += 1
            self.log("environment",position=at,detail="门楼坍塌，重新检查通路")
        for s in list(w.smoke):
            if self.tick >= s.end:
                w.smoke.remove(s)
                self.log("smoke_clear",position=s.center,detail="烟幕散去，重新搜索")
        if self.tick == 195:
            w.rain = True
            self.log("rain",detail="降雨，观察距离缩短，移动消耗上升")

    def _intel(self, sq: Squad) -> None:
        # Observation is the only decision-input layer permitted to read enemy truth.
        # The fire resolver uses truth separately to test whether a shot actually hit.
        t = self.tick
        for time, report in sq.delayed_reports:
            if time != t:
                continue
            old = sq.intel.get(report.unit_id)
            if not old or t-old.last_seen_tick > FRESH:
                self.log("intel_shared",report.observer,report.unit_id,report.last_position,"通报送达")
            sq.intel[report.unit_id] = report
        sq.delayed_reports = [(d,c) for d,c in sq.delayed_reports if d>t]
        sq.intel = {k:c for k,c in sq.intel.items() if t-c.last_seen_tick<=MEMORY}
        reports: dict[str,Contact] = {}
        for u in sq.members:
            u.seen.clear()
            if not u.active:
                continue
            for v in self.soldiers.values():
                if v.team == sq.team or not v.active:
                    continue
                sight = 535. if not self.world.rain else 492.
                if t-sq.last_contact <= MEMORY:
                    sight += 62.  # Sustain observation after the first sighting.
                if v.last_fired >= t-4:
                    sight += 48.
                if u.suppression >= 55:
                    sight -= 62.
                if dist(u.pos,v.pos)>sight or not self.world.has_line_of_sight(u.pos,v.pos):
                    continue
                report = Contact(v.unit_id,v.pos,t,u.unit_id)
                u.seen[v.unit_id] = report
                reports.setdefault(v.unit_id,report)
        sq.delayed_reports.extend((t+RADIO,c) for c in reports.values())
        if reports:
            first = next(iter(reports.values()))
            if t-sq.last_contact > FRESH:
                self.log("contact",first.observer,first.unit_id,first.last_position,
                         "目视接敌，停止行军",self.soldiers[first.observer].pos)
            if sq.first_contact is None:
                sq.first_contact = t
            # A shout alerts nearby squadmates to danger immediately. Precise shared
            # aiming information only arrives on the radio after RADIO ticks.
            sq.last_contact = t
            sq.last_known = (round(first.last_position[0]/25)*25., round(first.last_position[1]/25)*25.)
        elif t-sq.last_contact == FRESH+1:
            self.log("lost",sq.name,detail="目标脱离视线，停止射击并观察")

    def _target(self, sq: Squad, u: Soldier) -> Contact | None:
        known = {**sq.intel,**u.seen}
        valid = [c for c in known.values() if self.tick-c.last_seen_tick<=FRESH
                 and dist(c.last_position,u.pos)<=u.weapon_range
                 and self.world.has_line_of_sight(u.pos,c.last_position)]
        # Spread fire among observed positions, preferring local sightings.
        return min(valid,key=lambda c:(c.unit_id not in u.seen,
                                      abs(u.pos[1]-c.last_position[1]),
                                      dist(u.pos,c.last_position)),default=None)

    def _threats(self, sq: Squad) -> list[Pos]:
        points = [c.last_position for c in sq.intel.values() if self.tick-c.last_seen_tick<=MEMORY]
        if sq.last_known and self.tick-sq.last_contact<=MEMORY:
            points.append(sq.last_known)
        return points

    def _pick_cover(self, sq: Squad, u: Soldier, incoming: Pos, *, evacuation: bool = False,
                    ignore: str = "") -> Shelter | None:
        reserved = {m.cover for m in sq.members if m is not u}
        if sq.rescue and sq.rescue.casualty != u.unit_id:
            reserved.add(sq.rescue.shelter)
        others = [m.pos for m in sq.members if m is not u and m.unit_id != ignore]
        candidates = []
        for c in self.world.cover.values():
            travel = dist(u.pos,c.pos)
            if travel > 90 or c.name in reserved or not c.protects(c.pos,incoming):
                continue
            if any(dist(c.pos,p)<SEPARATION+1.6 for p in others):
                continue
            if ignore and dist(c.pos,self.soldiers[ignore].pos) < SEPARATION+1.6:
                continue
            if dist(c.pos,incoming) < CLOSE_COMBAT_METERS+15:
                continue
            if evacuation and dist(c.pos,incoming)+1.5 < dist(u.pos,incoming):
                continue
            # Lexicographic priorities. No global weighted action score.
            candidates.append((travel//4, -c.strength, travel, c.name, c))
        for *_, c in sorted(candidates):
            route = self.world.route(u.pos,c.pos,[incoming],others,SEPARATION)
            if route and length(route) <= 110:
                return c
        return None

    def _reserve(self, sq: Squad, u: Soldier, threat: Pos) -> None:
        c = self.world.cover.get(u.cover)
        if c and c.protects(c.pos,threat):
            return
        u.cover = None
        c = self._pick_cover(sq,u,threat)
        if c:
            u.cover = c.name
            self.log("reserve",u.unit_id,c.name,c.pos,c.barrier.kind,u.pos)
        else:
            self.log("no_cover",u.unit_id,position=u.pos,detail="无可达空位，伏低待机")


    def _dispatch(self, sq: Squad) -> None:
        job = sq.rescue
        if job:
            helper = self.soldiers[job.helper]
            patient = self.soldiers[job.casualty]
            if job.stage == "归位" and (not helper.active or dist(helper.pos,patient.pos)>=SEPARATION):
                self.log("release",job.helper,job.casualty,helper.pos,"恢复分散间距")
                sq.rescue = None
            elif not helper.active or (job.stage != "归位" and not patient.needs_help):
                self.log("cancel",job.helper,job.casualty,helper.pos,"救援条件变化，撤销指派")
                sq.rescue = None
            elif job.stage != "归位" and job.shelter not in self.world.cover:
                replacement = self._pick_cover(sq,patient,sq.last_known or sq.objective,
                                               evacuation=True,ignore=job.helper)
                if replacement:
                    job.shelter = replacement.name
                    patient.cover = replacement.name
                    self.log("reroute",job.helper,job.casualty,replacement.pos,"改选安置点")
                return
            else:
                return
        waiting = [m for m in sq.members if m.needs_help]
        if not waiting or self.tick < sq.next_call:
            return
        for patient in sorted(waiting,key=lambda m:(m.health,m.unit_id)):
            helpers = []
            for m in sq.alive_members:
                if m.heavy or m.wounded or m.suppression>=55 or m.stamina<28:
                    continue
                others = [o.pos for o in self.neighbors(sq) if o is not patient and o is not m]
                approach = self.world.route(m.pos,patient.pos,self._threats(sq),others,SEPARATION)
                if approach:
                    helpers.append((length(approach),m.unit_id,m))
            for _,_,m in sorted(helpers):
                incoming = patient.last_incoming or sq.last_known or sq.objective
                safe = self.world.sheltered(patient.pos,incoming)
                if safe is None:
                    safe = self._pick_cover(sq,patient,incoming,evacuation=True,ignore=m.unit_id)
                if not safe:
                    continue
                patient.cover = safe.name
                sq.rescue = Rescue(patient.unit_id,m.unit_id,safe.name,exit_pos=m.pos)
                self.log("assign",m.unit_id,patient.unit_id,patient.pos,
                         f"仅派一名步兵，预留{safe.name}",m.pos)
                if self.environment and sq.concealment_available and sq.last_known:
                    center = advance(patient.pos,sq.last_known,22.)
                    self.world.smoke.append(Smoke(center,self.tick,self.tick+36,14.))
                    sq.concealment_available = False
                    self.log("smoke",sq.name,patient.unit_id,center,"烟幕遮蔽伤员附近的视线")
                return
        sq.next_call = self.tick+4
        self.log("queued",sq.name,waiting[0].unit_id,detail="暂无可用人手或安置点，伤员留在队列")

    def _command(self, sq: Squad) -> None:
        self._dispatch(sq)
        alert = self.tick-sq.last_contact <= MEMORY
        if sq.cohesion <= 32 or len(sq.alive_members)<=2:
            sq.retreat = True
        # The commander sets the mission, the squad reserves positions, each unit
        # independently navigates to its own position. A rescue diverts one helper.
        if sq.rescue:
            phase = "恢复队形" if sq.rescue.stage == "归位" else "掩护救援"
        elif sq.retreat:
            phase = "分散撤离"
        elif alert:
            phase = "各自入掩" if any(m.cover not in self.world.cover
                     or dist(m.pos,self.world.cover[m.cover].pos) > ARRIVED
                     for m in sq.alive_members) else "据掩交战"
            if self.tick-sq.last_contact>FRESH:
                phase = "隐蔽观察"
        else:
            phase = "分散行进" if sq.order == Order.ADVANCE else "警戒"
        if phase != sq.last_order:
            sq.last_order = sq.phase = phase
            self.log("order",sq.name,position=sq.rally_point if sq.retreat else sq.objective,detail=phase)
        goal = sq.rally_point if sq.retreat else sq.objective
        if sq.revision != self.world.revision or not sq.command_route or sq.command_route[-1]!=goal:
            sq.revision = self.world.revision
            lead = next((m for m in sq.alive_members if m.unit_id != sq.rescue_mover_id),None)
            if lead:
                sq.command_route = self.world.route(lead.pos,goal,self._threats(sq))
                self.log("route_change",sq.name,position=goal,detail="检查指挥路线",origin=lead.pos)
        if phase == "分散行进":
            sq.bound_age += 1
            if sq.bound_age > 9:
                sq.bound_age = 1
                sq.moving_team = "A" if sq.moving_team=="B" else "B"
                self.log("team_swap",sq.name,detail=sq.moving_team)
        if not sq.retreat or sq.rescue:
            for m in sq.alive_members:
                if m.unit_id == sq.rescue_mover_id:
                    continue
                if alert or sq.rescue:
                    self._reserve(sq,m,m.last_incoming or sq.last_known or goal)
                else:
                    m.cover = None

    def _rescue_action(self, sq: Squad, m: Soldier, job: Rescue) -> Intent:
        p = self.soldiers[job.casualty]
        if job.stage == "归位":
            if m.cover in self.world.cover:
                return Intent("返回掩体","伤员已安置，返回原掩体",self.world.cover[m.cover].pos)
            return Intent("恢复间距","离开安置点",job.exit_pos)
        if job.shelter not in self.world.cover:
            return Intent("伏低","等候新的安置点")
        spot = self.world.cover[job.shelter]
        if job.stage == "接近":
            if dist(m.pos,p.pos)>TOUCH or not self.world.clear(m.pos,p.pos):
                return Intent("前往救援","唯一获派的步兵接近伤员",p.pos)
            job.stage, job.progress = "救护",0
            self.log("aid_start",m.unit_id,p.unit_id,p.pos,"接触伤员",m.pos)
        if job.stage == "救护":
            job.progress += 1
            if job.progress >= 7:
                p.bleeding_stopped = True
                if dist(p.pos,spot.pos) <= 1.65:
                    self._secure(sq,m,p)
                else:
                    job.stage = "拖带"
                    self.log("drag_start",m.unit_id,p.unit_id,spot.pos,"开始转移",p.pos)
            return Intent("现场救护","先稳定伤情")
        if dist(p.pos,spot.pos) <= .12:
            self._secure(sq,m,p)
            return Intent("完成安置","伤员留在掩体")
        return Intent("拖带伤员","沿连续可行路径撤到空掩体",spot.pos)

    def _secure(self, sq: Squad, helper: Soldier, patient: Soldier) -> None:
        patient.secured, patient.bleeding_stopped = True,True
        patient.current_action, patient.reason = "已安置","停止参战"
        sq.rescue.stage = "归位"
        self.log("secured",helper.unit_id,patient.unit_id,patient.pos,
                 sq.rescue.shelter,helper.pos)

    def _choose_action(self, sq: Squad, m: Soldier) -> Intent:
        if not m.active:
            return Intent("已安置" if m.secured else "待救","失去行动能力")
        if sq.rescue and m.unit_id == sq.rescue.helper:
            return self._rescue_action(sq,m,sq.rescue)
        threats = self._threats(sq)
        if any(dist(p,m.pos)<CLOSE_COMBAT_METERS+10 for p in threats):
            return Intent("拉开距离","已知威胁靠近，退往各自的集结位置",add(sq.rally_point,m.offset))
        if sq.retreat and not sq.rescue:
            return Intent("分散撤离","组织度或人数不足",add(sq.rally_point,m.offset))
        c = self.world.cover.get(m.cover)
        if c and dist(m.pos,c.pos)>ARRIVED:
            return Intent("转入掩体","接敌后优先占用独立掩体",c.pos)
        if not m.bleeding_stopped:
            return Intent("自行包扎","仍能行动，自己处理轻伤")
        if m.suppression>=55 or m.stamina<=20:
            return Intent("伏低恢复","压制过高或体力不足")
        if m.ammo < (3 if m.heavy else 1):
            return Intent("换弹","当前弹药不足")
        if c or sq.rescue or self.tick-sq.last_contact<=MEMORY:
            if not c:
                return Intent("伏低","无可用掩体，避免挤向已占位置")
            target = self._target(sq,m)
            if not self.combat or not target or m.cooldown>0:
                return Intent("掩护观察","保持掩体，等待清晰目标或射击窗口")
            return Intent("压制射击" if m.heavy else "射击",
                          "掩护正在施救的队友" if sq.rescue else "占领掩体后对新鲜情报开火",shot=target)
        if sq.order == Order.DEFEND:
            return Intent("警戒","观察分配的方向")
        dest = add(sq.objective,m.offset)
        if m.fire_team != sq.moving_team:
            return Intent("交替观察","另一组行进，保持原有间距")
        return Intent("分散行进","按个人队形位置行进",dest)

    def _plan(self, sq: Squad, m: Soldier, dest: Pos) -> list[Pos]:
        """Cache the route until the destination, geometry or next segment changes."""
        others = [o.pos for o in sq.members if o is not m and
                  not ({m.unit_id,o.unit_id}=={sq.rescue_mover_id,sq.rescue_id})]
        threats = self._threats(sq)
        while m.path and dist(m.pos,m.path[0])<ARRIVED:
            m.path.pop(0)
        if (m.destination!=dest or self.world.revision!=m.revision or not m.path or m.stuck>=2
            or not self.world.clear(m.pos,m.path[0])
            or any(segment_gap(p,m.pos,m.path[0]) < min(205.,dist(p,m.pos))-.001 for p in threats)):
            reroute = m.revision >= 0 and self.world.revision != m.revision
            m.destination, m.revision = dest, self.world.revision
            m.path = self.world.route(m.pos,dest,threats,others,SEPARATION)[1:]
            if reroute or len(m.path)>1:
                self.log("detour",m.unit_id,position=m.path[0] if m.path else None,
                         detail="绕开障碍或队友",origin=m.pos)
            m.stuck = 0
        return m.path

    def _pivot(self, m: Soldier, p: Soldier, toward: Pos) -> Pos:
        """Walk a short arc around the patient, without stepping through them."""
        dx,dy = sub(m.pos,p.pos)
        tx,ty = sub(toward,p.pos)
        a,goal = atan2(dy,dx),atan2(ty,tx)
        diff = (goal-a+pi)%(2*pi)-pi
        arcs = sorted((diff,diff-2*pi if diff>0 else diff+2*pi),key=abs)
        for arc in arcs:
            n = 1+int(abs(arc)/1.)
            for radius in (1.04,.86):
                pts = [m.pos]+[add(p.pos,(radius*cos(a+arc*i/n),radius*sin(a+arc*i/n)))
                               for i in range(1,n+1)]
                if all(self.world.clear(prev,q) and self.world.clear(p.pos,q,0.)
                       for prev,q in zip(pts,pts[1:])):
                    return pts[1]
        return m.pos

    def _next(self, sq: Squad, m: Soldier, intent: Intent) -> tuple[Pos,Pos|None]:
        """Calculate the pair together while towing. No change of position on pickup."""
        if intent.dest is None or dist(m.pos,intent.dest)<ARRIVED and intent.action!="拖带伤员":
            return m.pos,None
        if intent.action=="拖带伤员":
            p = self.soldiers[sq.rescue_id]
            path = self._plan(sq,p,intent.dest)
            if not path:
                return m.pos,p.pos
            tow = advance(p.pos,path[0],1.45*DT)
            # The helper pulls from next to the casualty. Approach the offset with
            # a bounded stride. Follow the patient around corners without snapping.
            d = dist(p.pos,path[0]) or 1.
            offset = ((path[0][0]-p.pos[0])*.95/d,(path[0][1]-p.pos[1])*.95/d)
            next_m = advance(m.pos,add(tow,offset),2.8*DT)
            if (not self.world.clear(m.pos,next_m) or not self.world.clear(next_m,tow,0.)
                or moving_gap(m.pos,next_m,p.pos,tow)<.74 or dist(next_m,tow)>TOUCH):
                return self._pivot(m,p,path[0]),p.pos
            return next_m,tow
        path = self._plan(sq,m,intent.dest)
        if not path:
            return m.pos,None
        speed = 3.0 if m.heavy else 3.6
        if self.world.rain:
            speed *= .88
        if m.wounded or m.stamina<25:
            speed *= .75
        if m.suppression>=55:
            speed *= .8
        if intent.action=="前往救援" and len(path)==1:
            return advance(m.pos,path[0],min(speed*DT,max(0.,dist(m.pos,path[0])-.98))),None
        proposed = advance(m.pos,path[0],speed*DT)
        if sq.rescue_mover_id==m.unit_id and sq.rescue.stage=="归位":
            p = self.soldiers[sq.rescue_id]
            if segment_gap(p.pos,m.pos,proposed)<.72:
                return self._pivot(m,p,path[0]),None
        return proposed,None


    def _move(self, sq: Squad, intents: dict[str,Intent]) -> None:
        # Reserve swept segments, not just endpoints. An earlier mover even respects
        # a later mover's current position, so yielding cannot create collisions.
        old = {m.unit_id:m.pos for m in self.neighbors(sq)}
        final = old.copy()
        pair = {sq.rescue_mover_id,sq.rescue_id}
        for m in sorted(sq.alive_members,key=lambda m:m.unit_id!=sq.rescue_mover_id):
            uid = m.unit_id
            intent = intents[uid]
            if intent.dest is None:
                m.path.clear()
                m.destination = None
                continue
            new,patient_pos = self._next(sq,m,intent)
            moves = {uid:new}
            if patient_pos is not None:
                moves[sq.rescue_id] = patient_pos
            valid = True
            for a,b in moves.items():
                if not self.world.clear(old[a],b):
                    valid = False
                    break
                for other,pos in old.items():
                    if other==a or {a,other}==pair:
                        continue
                    gap = moving_gap(old[a],b,pos,final[other])
                    if gap < min(SEPARATION,dist(old[a],pos))-.00001:
                        valid = False
                        break
            if not valid or (dist(new,old[uid])<1e-7 and patient_pos is None):
                if dist(m.pos,intent.dest)>ARRIVED:
                    m.stuck += 1
                    m.current_action = "等待通路"
                continue
            final.update(moves)
            m.stuck = 0
            if patient_pos is not None:
                p = self.soldiers[sq.rescue_id]
                p.current_action,p.reason = "被拖带","正在转移至安置点"
                if dist(patient_pos,old[p.unit_id])>1e-6:
                    self.log("drag",uid,p.unit_id,patient_pos,"拖带中的一步",old[p.unit_id])
        for m in sq.members:
            uid = m.unit_id
            d = dist(old[uid],final[uid])
            if d<=1e-7:
                continue
            m.pos = final[uid]
            m.facing = sub(m.pos,old[uid])
            if not m.active:
                continue
            m.distance_walked += d
            effort = .59 if m.current_action=="拖带伤员" else .22 if m.heavy else .14
            m.stamina = max(0.,m.stamina-d*effort*(1.35 if self.world.rain else 1.))
            self.log("move",uid,position=m.pos,origin=old[uid],detail=m.current_action)
            if m.cover and m.cover in self.world.cover and dist(m.pos,self.world.cover[m.cover].pos)<=ARRIVED:
                self.log("in_cover",uid,m.cover,m.pos,self.world.cover[m.cover].barrier.kind)

    def _physical(self, m: Soldier, intent: Intent) -> None:
        m.current_action, m.reason = intent.action,intent.reason
        if not m.active:
            return
        if intent.action == "自行包扎":
            m.treatment += 1
            if m.treatment>=6:
                m.treatment = 0
                m.bleeding_stopped = True
                self.log("stabilize",m.unit_id,position=m.pos,detail="轻伤自行处理完毕")
        elif intent.action == "换弹":
            m.ammo = 36 if m.heavy else 24
            m.cooldown = 6
            self.log("reload",m.unit_id,position=m.pos)
        elif intent.action == "伏低恢复":
            m.suppression = max(0,m.suppression-8)
            m.stamina = min(100.,m.stamina+3.)
        elif intent.dest is None and not intent.shot and intent.action!="现场救护":
            m.stamina = min(100.,m.stamina+.20)
        if m.last_hit+3 < self.tick:
            m.suppression = max(0,m.suppression-2)
        if not intent.dest and intent.action!="现场救护":
            sq = self.squad_of(m)
            if sq.last_known and self.tick-sq.last_contact <= MEMORY:
                m.facing = sub(sq.last_known,m.pos)
        m.cooldown = max(0,m.cooldown-1)

    def _hit(self, target: Soldier, source: Soldier, outcome: str) -> None:
        if not target.active:
            return
        sq = self.squad_of(target)
        target.last_hit = self.tick
        # A near miss reveals a rough direction, never a new precise firing target.
        sq.last_contact = self.tick
        sq.last_known = (round(source.pos[0]/40)*40.,round(source.pos[1]/40)*40.)
        target.last_incoming = sq.last_known
        target.suppression = min(100,target.suppression+(27 if source.heavy else 19))
        target.stamina = max(0.,target.stamina-3.)
        if outcome == "near_miss":
            sq.cohesion = max(0,sq.cohesion-1)
            self.log("near_miss",source.unit_id,target.unit_id,target.pos,"近失压制",source.pos)
            return
        target.health = max(1,target.health-(74 if outcome=="critical" else 34))
        target.bleeding_stopped,target.treatment = False,0
        target.downed = target.health<=35
        sq.cohesion = max(0,sq.cohesion-(16 if target.downed else 6))
        if target.downed:
            target.current_action,target.reason = "待救","重伤，无法自行转移"
            target.path.clear()
            target.cover = None
            self.log("down",source.unit_id,target.unit_id,target.pos,"无法自行行动，发出求助",source.pos)
        else:
            self.log("wound",source.unit_id,target.unit_id,target.pos,"可行动，先自行处理",source.pos)

    def _resolve(self, shots: list[tuple[Soldier,Contact]]) -> None:
        # Commit all shots against the same snapshot. Neither side has initiative
        # just because its dictionary entries come first.
        impacts = []
        for m,c in shots:
            target = self.soldiers[c.unit_id]
            m.ammo -= 3 if m.heavy else 1
            m.cooldown = self.rng.randint(8,14) if m.heavy else self.rng.randint(10,18)
            m.stamina = max(0.,m.stamina-(4 if m.heavy else 2))
            m.facing = sub(c.last_position,m.pos)
            m.last_fired = self.tick
            self.log("fire",m.unit_id,c.unit_id,c.last_position,m.reason,m.pos)
            # No ballistic model: draw one abstract game event. Only impact
            # resolution may query the real position of a target after it moves.
            if not target.active or dist(c.last_position,target.pos)>2.4:
                self.log("shot_missed",m.unit_id,c.unit_id,c.last_position,"报告位置已空",m.pos)
                continue
            protected = self.world.sheltered(target.pos,m.pos)
            r = self.rng.random()
            if protected:
                critical, wound = 0.,.023 if protected.strength==3 else .045
            elif sum(a.active and self.tick-a.last_fired<=10 and a is not target
                     for a in self.squad_of(target).members) >= 2:
                # The game gives covering fire a concrete effect during an exposed move.
                critical, wound = .035,.12
            else:
                critical, wound = .23,.40
            if r<critical:
                outcome="critical"
            elif r<wound:
                outcome="wound"
            elif r<(.56 if m.heavy else .44):
                outcome="near_miss"
            else:
                self.log("shot_missed",m.unit_id,c.unit_id,c.last_position,"未命中",m.pos)
                continue
            impacts.append((target,m,outcome))
        for target,source,outcome in impacts:
            self._hit(target,source,outcome)

    def step(self) -> list[Event]:
        self.world.tick += 1
        initial = len(self.events)
        self._environment()
        for sq in self.squads.values():
            self._intel(sq)
            self._command(sq)
        intents = {m.unit_id:self._choose_action(sq,m) for sq in self.squads.values() for m in sq.members}
        for m in self.soldiers.values():
            self._physical(m,intents[m.unit_id])
        for sq in self.squads.values():
            self._move(sq,intents)
        self._resolve([(m,intents[uid].shot) for uid,m in self.soldiers.items() if intents[uid].shot])
        if self.verbose:
            for m in self.soldiers.values():
                print(f"{self.tick:03} {m.unit_id} {m.current_action}  {m.reason}  "
                      f"生命{m.health} 体力{m.stamina:.0f} 压制{m.suppression} 弹药{m.ammo}")
        return self.events[initial:]

    def run(self, ticks: int = DEFAULT_TICKS) -> None:
        for _ in range(ticks):
            for e in self.step():
                if self.verbose or e.kind in {"order","assign","down","wound","aid_start","drag_start",
                                               "secured","release","contact","environment","smoke","smoke_clear"}:
                    print(f"{e.tick*DT:5.1f}s  {e.kind:12s} {e.actor} {e.target}  {e.detail}")
        for sq in self.squads.values():
            print(f"{sq.name} {sq.phase} 组织度{sq.cohesion}  已安置{sum(m.secured for m in sq.members)}人")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="分散行进、独立入掩和按需救援")
    parser.add_argument("--seed",type=int,default=DEFAULT_SEED)
    parser.add_argument("--ticks",type=int,default=DEFAULT_TICKS)
    parser.add_argument("--verbose",action="store_true")
    parser.add_argument("--events",type=Path,help="可选的 UTF-8 事件文件")
    args = parser.parse_args()
    sim = Simulator(args.seed,args.verbose)
    sim.run(args.ticks)
    if args.events:
        args.events.write_text(json.dumps([asdict(e) for e in sim.events],ensure_ascii=False),encoding="utf8")
