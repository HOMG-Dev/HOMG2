"""Continuous 2D gameplay geometry, in metres. The 3D renderer uses these same objects."""
from __future__ import annotations

from dataclasses import dataclass
from heapq import heappop, heappush
from math import dist, hypot, inf
from typing import Iterable

Pos = tuple[float, float]
ORIGIN = (1200., 720.)
EPS = 1e-6
CLEARANCE = 0.50


def point(x: float, y: float) -> Pos:
    return x + ORIGIN[0], y + ORIGIN[1]


def add(a: Pos, b: Pos) -> Pos:
    return a[0] + b[0], a[1] + b[1]


def sub(a: Pos, b: Pos) -> Pos:
    return a[0] - b[0], a[1] - b[1]


def lerp(a: Pos, b: Pos, t: float) -> Pos:
    return a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t


def advance(a: Pos, b: Pos, meters: float) -> Pos:
    d = dist(a, b)
    return b if d <= meters else lerp(a, b, meters / d)


def segment_gap(p: Pos, a: Pos, b: Pos) -> float:
    """Closest approach to p anywhere along a segment, including both endpoints."""
    x, y = b[0]-a[0], b[1]-a[1]
    t = ((p[0]-a[0])*x + (p[1]-a[1])*y) / max(EPS, x*x+y*y)
    return dist(p, lerp(a, b, min(1., max(0., t))))


def moving_gap(a: Pos, end_a: Pos, b: Pos, end_b: Pos) -> float:
    # Relative motion catches crossings even between two simulation snapshots.
    return segment_gap((0., 0.), sub(a,b), sub(end_a,end_b))


def length(path: list[Pos]) -> float:
    return sum(dist(a,b) for a,b in zip(path,path[1:])) if path else inf


@dataclass(frozen=True)
class Obstacle:
    name: str
    center: Pos
    w: float
    h: float
    kind: str = "house"
    tall: bool = True

    def corners(self, margin: float = 0.) -> tuple[Pos, ...]:
        x, y = self.center
        a, b = self.w/2 + margin, self.h/2 + margin
        return ((x-a,y-b),(x+a,y-b),(x+a,y+b),(x-a,y+b))

    def intersects(self, a: Pos, b: Pos, margin: float = 0.) -> bool:
        """Exact segment vs. axis-aligned box, including grazing a corner."""
        lo, hi = 0., 1.
        for i, size in enumerate((self.w, self.h)):
            half, delta = size * .5 + margin, b[i] - a[i]
            local = a[i] - self.center[i]
            if abs(delta) < EPS:
                if abs(local) > half:
                    return False
                continue
            t0, t1 = (-half-local)/delta, (half-local)/delta
            if delta < 0:
                t0, t1 = t1, t0
            lo, hi = max(lo,t0), min(hi,t1)
            if hi < lo:
                return False
        return True


@dataclass(frozen=True)
class Shelter:
    name: str
    pos: Pos                     # A usable position on one side of the object.
    barrier: Obstacle
    strength: int

    def protects(self, pos: Pos, incoming: Pos) -> bool:
        return dist(pos, self.pos) <= 1.65 and self.barrier.intersects(pos, incoming)


@dataclass(frozen=True)
class Smoke:
    center: Pos
    start: int
    end: int
    radius: float


class Battlefield:
    width, height = 3200., 1440.
    distance = staticmethod(dist)
    advance = staticmethod(advance)

    def __init__(self) -> None:
        self.tick = 0
        self.smoke: list[Smoke] = []
        self.rain = False
        self.obstacles: list[Obstacle] = []
        self.cover: dict[str, Shelter] = {}
        self.revision = 0
        # The patrol approaches through a farm. Buildings block sight, low objects
        # block movement and protect only someone standing on the appropriate side.
        for k, (x,y,w,h) in enumerate([
            (-84, -35, 12, 10), (-122, 53, 9, 12), (-66, 66, 16, 10),
            (-9, -65, 12, 20), (14, -75, 17, 10), (74, 65, 13, 8),
            (193, 79, 14, 10), (202, 64, 9, 9), (227, 83, 22, 14),
            (272, -75, 20, 14), (301, -82, 13, 19), (258, -62, 9, 6),
            (399, -70, 10, 10), (490, 65, 10, 19), (527, 42, 12, 8)
        ]):
            self.obstacles.append(Obstacle(f"农舍{k+1}", point(x,y), w,h))
        # Locations describe objects in the level. No soldier is given an object ID.
        for side, facing, locations in [
            ("西",1,[(-61,-43,"岩堆"),(-48,-14,"石墙"),(-24,7,"沙袋"),
                    (-45,43,"石墙"),(-72,18,"木垛"),(-16,-34,"沙袋"),
                    (-12,31,"岩堆"),(-94,5,"石墙"),(-106,37,"沙袋"),
                    (-101,-23,"木垛"),(13,-3,"岩堆"),(29,26,"木垛"),
                    (-134,12,"沙袋"),(-131,-55,"石墙"),(-140,-5,"木垛"),
                    (-144,31,"岩堆"),(-24,54,"石墙")]),
            ("东",-1,[(467,-43,"石墙"),(454,-15,"沙袋"),(470,6,"岩堆"),
                    (448,36,"木垛"),(488,24,"石墙"),(492,-29,"木垛"),
                    (500,0,"沙袋"),(516,33,"岩堆"),(427,-31,"石墙"),
                    (420,14,"岩堆"),(437,57,"沙袋")])]:
            for i, (x,y,kind) in enumerate(locations):
                name = f"{side}{i+1:02d}"
                w,h = {"沙袋":(.95,6.5),"岩堆":(2.6,5.),"石墙":(.7,9.),"木垛":(1.8,5.5)}[kind]
                barrier = Obstacle(name, point(x+facing*(1.24+w/2), y), w, h, kind, False)
                self.obstacles.append(barrier)
                self.cover[name] = Shelter(name,point(x,y),barrier,3 if kind in ("沙袋","石墙") else 2)
        self._graph_key = None
        self._graph: dict[Pos,list[Pos]] = {}

    def inside(self, p: Pos) -> bool:
        return 0 <= p[0] <= self.width and 0 <= p[1] <= self.height

    def clear(self, a: Pos, b: Pos, margin: float = CLEARANCE) -> bool:
        return self.inside(a) and self.inside(b) and not any(
            o.intersects(a, b, margin) for o in self.obstacles)

    def has_line_of_sight(self, a: Pos, b: Pos) -> bool:
        return not any(o.tall and o.intersects(a,b) for o in self.obstacles) and not any(
            segment_gap(s.center,a,b) <= s.radius for s in self.smoke)

    def sheltered(self, p: Pos, threat: Pos) -> Shelter | None:
        return next((c for c in self.cover.values() if c.protects(p,threat)),None)

    def remove(self, name: str) -> None:
        self.obstacles[:] = [o for o in self.obstacles if o.name != name]
        self.cover.pop(name,None)
        self.revision += 1

    def _build_graph(self) -> None:
        key = tuple(self.obstacles)
        if self._graph_key == key:
            return
        self._graph_key = key
        # Nodes are navigation aids only. Start, finish, and motion remain continuous.
        nodes = [p for obj in self.obstacles for p in obj.corners(CLEARANCE+.25)
                 if self.clear(p,p)]
        self._graph = {p:[] for p in nodes}
        for i, a in enumerate(nodes):
            for b in nodes[:i]:
                if self.clear(a,b):
                    self._graph[a].append(b)
                    self._graph[b].append(a)

    def route(self, start: Pos, goal: Pos, avoid_threat: Iterable[Pos] = (),
              friends: Iterable[Pos] = (), spacing: float = 0.) -> list[Pos]:
        """A* over obstacle corners and optional temporary detours around friends.
        An empty result means unreachable. Never jump directly through an obstacle.
        """
        threats, occupied = tuple(avoid_threat), tuple(friends)

        def allowed(a: Pos, b: Pos) -> bool:
            return (all(segment_gap(p,a,b) >= spacing-EPS for p in occupied)
                    and all(segment_gap(p,a,b) >= min(205.,dist(start,p))-.001 for p in threats))

        if not self.clear(start,start) or not self.clear(goal,goal):
            return []
        if dist(start,goal) < EPS:
            return [start]
        if self.clear(start,goal) and allowed(start,goal):
            return [start,goal]
        if any(dist(goal,p)<spacing-EPS for p in occupied):
            return []
        self._build_graph()
        extra = [goal]
        for p in occupied:
            for offset in ((1,1),(1,-1),(-1,-1),(-1,1)):
                q = add(p,(offset[0]*(spacing+.5),offset[1]*(spacing+.5)))
                if self.clear(q,q) and allowed(q,q):
                    extra.append(q)
        queue = [(dist(start,goal),0.,start)]
        previous: dict[Pos,Pos] = {}
        best = {start:0.}
        while queue:
            _,cost,a = heappop(queue)
            if cost > best[a]:
                continue
            if a == goal:
                path = [a]
                while path[-1] != start:
                    path.append(previous[path[-1]])
                return path[::-1]
            for b in [*self._graph.get(a,self._graph.keys()), *extra]:
                if a == b:
                    continue
                nc = cost + dist(a,b)
                if nc >= best.get(b,inf) or not allowed(a,b):
                    continue
                if (a not in self._graph or b in extra) and not self.clear(a,b):
                    continue
                previous[b], best[b] = a,nc
                heappush(queue,(nc+dist(b,goal),nc,b))
        return []
