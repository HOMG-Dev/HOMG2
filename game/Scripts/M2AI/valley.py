"""A continuous farm valley with walkable gaps and direction-dependent low cover."""
from __future__ import annotations

from functools import lru_cache
from heapq import heappop, heappush
from math import cos, dist, inf, sin, tau
from random import Random

if __package__:
    from .terrain import Battlefield, Obstacle, Pos, Shelter, point, segment_gap, CLEARANCE, ORIGIN
else:
    from terrain import Battlefield, Obstacle, Pos, Shelter, point, segment_gap, CLEARANCE, ORIGIN

# Positive X is east. The same geometry is passed to the renderer and simulation.
SIDES = {"蓝": 1, "红": -1}
MID = 160.
CENTERS = (110., 0., -110.)
FARMS = ("北坡", "村口", "南麦田")


def depth(team: str, p: Pos) -> float:
    """Signed progress relative to the farm road, measured in the team's direction."""
    return (p[0] - ORIGIN[0] - MID) * SIDES[team]


class Valley(Battlefield):
    """Local visibility graph for short cover-to-cover moves, using real metres."""
    width, height = 3200., 1440.
    def __init__(self, layout=71):
        self.tick = self.revision = 0
        self.rain = False
        self.smoke = []
        self.obstacles = []
        self.cover = {}
        self.tall = []
        self.layout = layout
        rng = Random(layout)
        # Hamlets and barns in the gaps between fields cast real sight shadows.
        for k,(x,y,w,h) in enumerate([
            (-198,144,13,16), (-192,125,10,7), (-93,177,19,10), (-68,184,8,10),
            (-145,57,14,8), (-108,53,11,11), (-22,58,12,9), (-34,54,8,7),
            (-157,-60,12,9),(-97,-56,12,8), (-42,-53,15,9),
            (-30,-175,13,10),(-62,-177,17,13),
            (65,59,14,8), (89,57,15,11), (78,49,8,6), (210,48,12,9),
            (240,57,13,7), (188,-52,14,10), (128,-65,13,11),
            (369,-52,16,10),(405,54,10,7),(353,53,12,10),(331,59,11,8),
            (424,171,11,14),(455,183,17,14),(508,64,14,10),(462,-166,15,9),
            (455,-56,16,9),(360,-174,10,17),(298,-194,17,14),(259,-176,9,7),
            (41,181,12,21), (143,200,16,9), (66,-190,12,12),
        ]):
            self.obstacles.append(Obstacle(f"农舍{k:02}",point(x,y),w,h))
        for team,sign in SIDES.items():
            # Irregular edges of old cropland. There is no path index, lane index
            # or unit assignment on a shelter. Agents query by position and bearing.
            for sector,y_base in enumerate(CENTERS):
                ridge = rng.uniform(-6,6)
                for j,d in enumerate((303.,256.,214.,171.,128.)):
                    bend = rng.uniform(-.17,.17)
                    slope = rng.uniform(-3,3)
                    for k in range(6):
                        y = y_base + 40. - k*16. + slope + rng.uniform(-1.3,1.3)
                        x = MID-sign*(d + bend*(y-y_base)+ridge+5.*sin(.056*y+j)+rng.uniform(-5.,5.))
                        kind = rng.choice(("石墙","岩堆","木垛","沙袋","石墙","沙袋"))
                        self.add_shelter(f"{team}{sector+1}.{j}{k}",x,y,sign,kind)
        # Scattered spare shelters give alternatives when occupied, damaged or exposed.
        for i,(x,y,face,kind) in enumerate([
            (-122,6,1,"木垛"),(-86,-20,1,"石墙"),(-33,22,1,"沙袋"),
            (4,-43,1,"岩堆"),(-21,76,1,"木垛"),(-78,-139,1,"石墙"),
            (423,-41,-1,"石墙"),(395,4,-1,"岩堆"),(362,-22,-1,"木垛"),
            (393,98,-1,"木垛"),(425,-128,-1,"沙袋"),(342,38,-1,"沙袋")]):
            p=point(x,y)
            if all(dist(p,c.pos)>13.5 for c in self.cover.values()):
                self.add_shelter(f"田埂{i}",x,y,face,kind)
        self._refresh()

    def add_shelter(self,key,x,y,sign,kind):
        w,h = {"沙袋":(.95,6.5),"岩堆":(2.6,5.),"石墙":(.7,9.),"木垛":(1.8,5.5)}[kind]
        stone = Obstacle(key,point(x+sign*(w/2+1.35),y),w,h,kind,False)
        self.obstacles.append(stone)
        self.cover[key] = Shelter(key,point(x,y),stone,3 if kind in ("沙袋","石墙") else 2)

    def _refresh(self):
        self.tall = [o for o in self.obstacles if o.tall]
        self.bounds = [(o.center[0]-o.w/2,o.center[0]+o.w/2,
                        o.center[1]-o.h/2,o.center[1]+o.h/2,o) for o in self.obstacles]
        self._sight.cache_clear()

    def remove(self,name):
        super().remove(name)
        self._refresh()

    @lru_cache(maxsize=100000)
    def _sight(self,a,b):
        low,high = sorted((a[1],b[1]))
        return not any(o.center[1]+o.h*.5>=low and o.center[1]-o.h*.5<=high
                       and o.intersects(a,b) for o in self.tall)

    def has_line_of_sight(self,a,b):
        return (self._sight(*((a,b) if a<b else (b,a))) and not any(
            segment_gap(s.center,a,b) <= s.radius for s in self.smoke))

    def nearby(self,a,b,pad):
        x0,x1 = sorted((a[0],b[0]))
        y0,y1 = sorted((a[1],b[1]))
        x0,x1,y0,y1 = x0-pad,x1+pad,y0-pad,y1+pad
        return [o for left,right,bottom,top,o in self.bounds
                if left<=x1 and right>=x0 and top>=y0 and bottom<=y1]

    def clear(self,a,b,margin=CLEARANCE):
        return self.inside(a) and self.inside(b) and not any(
            o.intersects(a,b,margin) for o in self.nearby(a,b,margin))

    def route(self,start,goal,avoid_threat=(),friends=(),spacing=0.):
        """Build a small temporary visibility graph and retry in a wider area.

        The search is continuous. A blocked edge is never turned into a direct
        step. Keep a circular buffer around each teammate and any known danger.
        """
        if not self.clear(start,start) or not self.clear(goal,goal):
            return []
        if dist(start,goal)<1e-6:
            return [start]
        occupied = [(p,spacing) for p in friends if segment_gap(p,start,goal)<spacing+32.]
        threats = [(p,min(215.,dist(p,start))-.001) for p in avoid_threat
                   if segment_gap(p,start,goal)<245.]
        buffers = occupied + threats
        if any(dist(goal,p)<r-1e-6 for p,r in buffers):
            return []
        if self.clear(start,goal) and all(segment_gap(p,start,goal)>=r-1e-6 for p,r in buffers):
            return [start,goal]

        for pad in (10.,31.):
            obs = self.nearby(start,goal,pad+1)
            def open_line(a,b):
                return not any(o.intersects(a,b,CLEARANCE) for o in obs) and all(
                    segment_gap(p,a,b)>=r-1e-6 for p,r in buffers)

            def valid(q):
                return (min(start[0],goal[0])-pad<=q[0]<=max(start[0],goal[0])+pad
                        and min(start[1],goal[1])-pad<=q[1]<=max(start[1],goal[1])+pad
                        and self.inside(q) and open_line(q,q))
            nodes=[goal]+[q for o in obs for q in o.corners(.78) if valid(q)]
            for p,r in occupied:
                for k in range(12):
                    angle = k*tau/12
                    q = (p[0]+(r+.63)*cos(angle),p[1]+(r+.63)*sin(angle))
                    if valid(q):
                        nodes.append(q)
            queue=[(dist(start,goal),0.,start)]
            parents={}
            best={start:0.}
            while queue:
                _,cost,a=heappop(queue)
                if cost>best[a]:
                    continue
                if a==goal:
                    path=[a]
                    while path[-1]!=start:
                        path.append(parents[path[-1]])
                    return path[::-1]
                for b in nodes:
                    nc=cost+dist(a,b)
                    if nc>=best.get(b,inf) or not open_line(a,b):
                        continue
                    best[b]=nc
                    parents[b]=a
                    heappush(queue,(nc+dist(b,goal),nc,b))
        return []
