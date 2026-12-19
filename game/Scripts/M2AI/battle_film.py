"""Shot selection, legible spectator overlay and game effects for the 18 v 18 replay.

The camera edit is for the included sample only. Other seeds use the same data-driven
wide view. All shot, impact, smoke and movement cues read the recorded simulation.
"""
from __future__ import annotations

from bisect import bisect_right
from dataclasses import dataclass
from functools import lru_cache
from math import atan2, cos, dist, exp, hypot, pi, sin
from random import Random
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

if __package__:
    from .field_render import Camera, Scene, interpolate
    from .terrain import ORIGIN, point, sub, lerp
    from .battle_replay import SEED, DT, TICKS, BattleReplay
    from .valley import SIDES, CENTERS, FARMS
else:
    from field_render import Camera, Scene, interpolate
    from terrain import ORIGIN, point, sub, lerp
    from battle_replay import SEED, DT, TICKS, BattleReplay
    from valley import SIDES, CENTERS, FARMS

W,H=1920,1080
BLUE=(83,201,255)
RED=(255,116,88)
INK=(11,22,27)
WHITE=(247,249,241)
CREAM=(239,238,211)
GOLD=(255,211,110)
MINT=(135,234,192)
PAL={"蓝":BLUE,"红":RED,"":CREAM}
TAG={"蓝":"蓝军","红":"红军"}
LOC={"蓝1":"北坡   /   蓝一队","蓝2":"村口   /   蓝二队","蓝3":"南麦田   /   蓝三队",
     "红1":"北坡   /   红一队","红2":"村口   /   红二队","红3":"南麦田   /   红三队"}
ROOT=Path("C:/Windows/Fonts")

@lru_cache(None)
def face(size,bold=False,latin=False):
    if latin:
        candidates=["bahnschrift.ttf","arial.ttf"]
    else:
        candidates=(["Noto Sans SC Bold (TrueType).otf","msyhbd.ttc"] if bold else
                    ["Noto Sans SC Medium (TrueType).otf","msyh.ttc"])
    for f in candidates:
        if (ROOT/f).is_file():
            return ImageFont.truetype(str(ROOT/f),size)
    return ImageFont.truetype("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",size)

def text(d,pos,s,size=24,fill=WHITE,anchor="lm",bold=False,latin=False,shadow=0):
    d.text(pos,str(s),font=face(size,bold,latin),anchor=anchor,fill=fill,
           stroke_width=shadow,stroke_fill=(11,20,23,210))

def clamp(x,lo=0.,hi=1.):
    return max(lo,min(hi,x))

def ease(x):
    t=clamp(x)
    return t*t*(3.-2.*t)

def mmss(t):
    return f"{int(t//60):02d}:{int(t%60):02d}"

def glow_line(d,a,b,col,alpha,width=2):
    if alpha<=0:
        return
    d.line((a,b),(*col,int(58*alpha)),width=width+6)
    d.line((a,b),(*col,int(222*alpha)),width=width)
    d.line((a,b),(255,246,194,int(222*alpha)),width=1)

def diamond(d,x,y,r,col):
    d.polygon([(x,y-r),(x+r,y),(x,y+r),(x-r,y)],fill=col)

def segmented(d,a,b,col,on=8,off=6,w=2):
    n=dist(a,b)
    if n<1:
        return
    for i in range(0,round(n),on+off):
        d.line([lerp(a,b,i/n),lerp(a,b,min((i+on)/n,1.))],fill=col,width=w)

def disk(d,x,y,r,col):
    d.ellipse((x-r,y-r,x+r,y+r),fill=col)

def marker(d,p,r,col,heavy=False):
    x,y=p
    for rr,c in [(r+2,(*INK,228)),(r,col)]:
        if heavy:
            diamond(d,x,y,rr+1,c)
        else:
            disk(d,x,y,rr,c)
    if heavy and r>=6:
        d.line((x-3,y,x+3,y),fill=INK,width=2)

def arrow(d,a,b,col,size=9):
    x,y=b
    k=atan2(b[1]-a[1],b[0]-a[0])
    d.polygon([b,(x-size*cos(k-.49),y-size*sin(k-.49)),(x-size*cos(k+.49),y-size*sin(k+.49))],fill=col)


@dataclass(frozen=True)
class Cut:
    start: float
    tick: int
    view: str
    focus: str
    title: str
    note: str

# Each cut starts where the previous one stops. Pacing changes preserve chronology.
EDIT=[
    Cut(0,0,"wide","","谷地交锋    18 对 18","双方各三队，每队四名步兵、两名重型志愿兵。"),
    Cut(5.5,34,"wide","","村口首先接敌","相距约 533 米。各队散开找掩体，红二队率先开火。"),
    Cut(9,46,"wall","蓝1","绕到石墙后方","重型志愿兵从墙后探身开火，随后伏低。"),
    Cut(13,56,"push","蓝1","B 组掩护，A 组先走","上方三人分头前进，虚线指向各自预留的掩体。"),
    Cut(20,96,"push","蓝1","A 组接替，B 组跟进","重型志愿兵在沙袋后回击。下方两人出发，一人留守。"),
    Cut(26,129,"red","红3","南麦田的红军反击","B 组依托石墙和岩堆射击，A 组向西移动。"),
    Cut(29.5,143,"redwall","红3","石墙后连续压制","重型志愿兵留在原位，为正在过田的三名队友掩护。"),
    Cut(34,155,"aidteam","红1","北坡有人倒下","红一队只派一名步兵救援。烟幕遮住部分来火方向。"),
    Cut(37,166,"aid","红1","救护后拖向岩堆","同伴抵近后先处理伤情，再绕到伤员身前拖带。"),
    Cut(43,189,"aidend","红1","伤员留在岩堆后","救援者途中也负伤，仍能行动，安置同伴后归队。"),
    Cut(46.5,204,"wide","","两翼推进，村口承压","红三队在南麦田占优，北坡的蓝一队继续向东。"),
    Cut(51,225,"pull","蓝2","村口的蓝二队接到撤退令","组织度降至 53 时指挥官下令后撤。A 组留守，B 组先退。"),
    Cut(58,261,"sand","蓝2","退到沙袋后，转身回击","这次回击让前方 A 组可以撤离。"),
    Cut(62,269,"pull","蓝2","B 组掩护，A 组脱离","上方两人撤往木垛和石墙。伤员仍留在原先的岩堆后。"),
    Cut(71,320,"redpull","红1","红一队也在交替后撤","上方 A 组留守开火，下方 B 组向东退入下一排掩体。"),
    Cut(75,338,"wide","","北坡重新陷入争夺","红军守住南麦田的优势。村口两队仍在交火。"),
    Cut(79.5,360,"end","","","")
]
DURATION=84.

class Director:
    def __init__(self,clip,wide=False):
        self.c=clip
        self.wide=wide
        self.duration=clip.ticks*DT+3. if wide else DURATION
        self.edits=EDIT if not wide else [
            Cut(0,0,"wide","","",""),
            Cut(clip.ticks*DT,clip.ticks,"end","","","")]
        self.times=[q.start for q in self.edits]
        self.ticks=[q.tick for q in self.edits]

    def at(self,s):
        k=max(0,bisect_right(self.times,s)-1)
        cut=self.edits[k]
        if k==len(self.edits)-1:
            return cut,float(cut.tick),0.
        nxt=self.edits[k+1]
        speed=(nxt.tick-cut.tick)/(nxt.start-cut.start)
        return cut,cut.tick+(s-cut.start)*speed,speed

    def seconds(self,tick):
        i=min(len(self.edits)-2,max(0,bisect_right(self.ticks,tick)-1))
        a,b=self.edits[i:i+2]
        return a.start+(tick-a.tick)*(b.start-a.start)/(b.tick-a.tick)

    def camera(self,cut,tick):
        kind=cut.view
        # Fixed, north-up wide shot. Tactical closeups use slow pans over the same map.
        if kind in ("wide","end"):
            return Camera(160,-4,918 if self.wide else 905,0,56,.3)
        if kind=="wall":
            s=ease((tick-46)/10)
            return Camera(-141.3,-3.6*s+134.45,17.5-6.2*s,-25+5*s,33-6*s,.70)
        if kind=="push":
            return Camera(-94+12*ease((tick-56)/73),105,163,10,42,.35)
        if kind=="red":
            return Camera(381-9*ease((tick-129)/14),-113,166,-9,43,.45)
        if kind=="redwall":
            s=ease((tick-143)/12)
            return Camera(411.3,-135.7,13.8-2.1*s,26-9*s,29,.74)
        if kind=="aidteam":
            return Camera(374,125,72,-11,51,.65)
        if kind in ("aid","aidend"):
            # Smooth neighbouring samples for the camera only. Actor motion
            # follows raw line segments including the change of direction.
            vals=[]
            for j in (-1.2,-.6,0.,.6,1.2):
                i=int(tick+j)
                f,g=self.c.frames[i:i+2]
                vals.append(sub(lerp(f["units"]["红1-步2"]["pos"],
                                     g["units"]["红1-步2"]["pos"],tick+j-i),ORIGIN))
            x=sum(a for a,b in vals)/5
            y=sum(b for a,b in vals)/5
            if kind=="aid":
                return Camera(x+1.1,y,11.5+3.3*ease((tick-172)/15),-11,30,.48)
            return Camera(381.3,118.8,21+7*ease((tick-189)/15),36,43,.45)
        if kind=="pull":
            return Camera(-89,0,178,6,45,.40)
        if kind=="sand":
            s=ease((tick-261)/8)
            return Camera(-93.2,-10.7+2*s,17.6-5.1*s,-28,31,.58)
        if kind=="redpull":
            return Camera(401,109,212,-7,47,.34)
        raise ValueError(kind)


@lru_cache(None)
def mist_tile(seed,smoke):
    """A soft procedural dust or smoke plume, generated once per variant."""
    rng=np.random.default_rng(seed)
    n=192
    y,x=np.mgrid[-1:1:complex(0,n),-1:1:complex(0,n)]
    raw=np.zeros((n,n),'f')
    for scale,amp in [(5,.38),(10,.27),(19,.18),(35,.115),(68,.055)]:
        v=rng.random((scale,scale),dtype=np.float32)
        raw+=amp*np.array(Image.fromarray(v).resize((n,n),Image.Resampling.BICUBIC))
    radius=x*x+(y+.08)**2
    mask=np.clip(.93-radius+raw*.78-.39,0,1.15)
    alpha=np.clip(mask**1.35*(.41+1.29*raw),0,1)
    if smoke:
        tint=np.array([154.,153.,143.])+83.*(raw[:,:,None]-.38)-24.*y[:,:,None]
    else:
        tint=np.array([191.,161.,107.])+98.*(raw[:,:,None]-.5)-32.*y[:,:,None]
    return Image.fromarray(np.dstack((np.clip(tint,0,255),alpha*255)).astype("uint8"))


def puff(im,x,y,r,opacity,seed,smoke=False):
    if r<1.1 or opacity<.01 or x<-2*r or x>W+2*r or y<-2*r or y>H+2*r:
        return
    dim=int(min(r*2,1120))
    img=mist_tile(seed%13,smoke).resize((dim,dim),Image.Resampling.BILINEAR)
    img.putalpha(img.getchannel("A").point(lambda a:a*min(opacity,1.0)))
    im.paste(img,(round(x-dim/2),round(y-dim/2)),img)


def smoke_effect(base,cam,frame,tick):
    for sm in frame["smoke"]:
        cx,cy=cam.project(sm["center"])
        age=tick-sm["start"]
        remaining=sm["end"]-tick
        power=clamp(.25+age*.4)*clamp(remaining/6.)
        scale=W/cam.span
        r=sm["radius"]*scale
        if cx<-r*2 or cy<-r*2 or cx>W+r*2 or cy>H+r*2:
            continue
        rng=Random(sm["start"]+9)
        for j in range(14):
            angle=2.4*j+age*.02
            x=cx+r*cos(angle)*rng.uniform(.12,.82)
            y=cy+r*sin(angle)*rng.uniform(.15,.64)-r*(.25+.09*sin(age*.23+j))
            puff(base,x,y,r*rng.uniform(.43,.68)*(.9+.06*sin(.3*age+j)),.67*power,j+sm["start"],True)


@lru_cache(None)
def grade_mask():
    y,x=np.ogrid[-1:1:complex(0,H),-1:1:complex(0,W)]
    a=11+42*(x*x+y*y)**1.72/3.3+155*np.clip((abs(y)-.69)/.31,0,1)**1.47
    return Image.fromarray(a.clip(0,215).astype("uint8"))


class Overlay:
    def __init__(self,clip,director):
        self.c=clip
        self.director=director
        self.fires=clip.matching("fire")
        self.firetimes=[e.tick for e in self.fires]
        self.injuries={(e.tick,e.actor,e.target):e.kind for e in clip.events
                       if e.kind in ("wound","near_miss","down","shot_missed")}
        self.missions={a.serial:a for k,a in clip.maneuvers}
        self.metrics=clip.metrics()
        self.black=Image.new("RGB",(W,H),(5,13,17))

    def effects(self,im,d,cam,tick,speed,cut,states):
        zoom=W/cam.span
        far=cam.span>450
        close=cam.span<50
        # A short stylised trail follows the recorded aim direction. Its display
        # time is for readability and never affects game outcomes.
        start=bisect_right(self.firetimes,tick-7)
        stop=bisect_right(self.firetimes,tick+.0001)
        for j in range(start,stop):
            e=self.fires[j]
            age=(tick-e.tick)/max(.5,speed)
            if age<0 or age>1.35:
                continue
            a=e.origin
            b=e.position
            col=PAL[e.actor[0]]
            heavy="重" in e.actor
            x,y=sub(b,a)
            n=hypot(x,y)
            dx,dy=x/n,y/n
            q=1.39 if heavy else 1.17
            src=cam.project((a[0]+q*dx+.12*dy,a[1]+q*dy-.12*dx),1.392)
            end=cam.project(b,.8)
            sx,sy=src
            ex,ey=end
            muzzle=-90<sx<W+90 and -90<sy<H+90
            impact=-90<ex<W+90 and -90<ey<H+90
            if not far and not (muzzle or impact):
                continue
            if close and not (muzzle or impact):
                continue
            if close:
                # A weapon is rendered at correct scale close up. Align all
                # bursts with the moving barrel instead of the unit's feet.
                heading=states[e.actor]["heading"]
                if muzzle:
                    dx,dy=cos(heading),sin(heading)
                    src=cam.project((a[0]+q*dx+.12*dy,a[1]+q*dy-.12*dx),1.395)
                    sx,sy=src
            bursts=(0.,.098,.196) if heavy and not far else (0.,)
            for burst in bursts:
                t=age-burst
                if t<0:
                    continue
                if muzzle and t<.108:
                    size=max(6.,zoom*.257)*(1-t/.135)
                    for rad,tint in ((1.7,(255,169,41,42)),(.91,(255,193,59,127)),
                                     (.51,(255,228,132,221)),(.21,(255,255,219,255))):
                        disk(d,sx,sy,size*rad,tint)
                    if close:
                        angle=atan2(ey-sy,ex-sx)
                        for ray in (-.21,-.056,.075,.26):
                            z=angle+ray
                            extent=size*(3.8-abs(ray)*8.)
                            glow_line(d,(sx,sy),(sx+extent*cos(z),sy+extent*sin(z)),GOLD,.88,4)
                if t<(.52 if far else .36):
                    # Keep the long-range flash legible without filling the entire
                    # map with straight lines at maximum fire rate.
                    if far:
                        k=t/.52
                        head=lerp(src,end,min(1.,.035+k*1.10))
                        tail=lerp(src,end,max(0.,k*1.10-.105))
                        if t<.25:
                            d.line([src,end],fill=(*col,int(94*(1-t/.25))),width=2)
                        glow_line(d,tail,head,col,min(1.,(1.-k)*4.),3)
                    elif not close:
                        k=t/.36
                        startpt=src if muzzle else lerp(end,src,.20)
                        endpt=end if impact else lerp(src,end,.22)
                        head=lerp(startpt,endpt,min(1.,k*1.4))
                        tail=lerp(startpt,endpt,max(0.,k*1.4-.32))
                        glow_line(d,tail,head,col,min(1.,(1.-k)*3.),3)
                    elif muzzle and t<.10:
                        head=lerp(src,end,.011*(.25+8*t))
                        glow_line(d,src,head,(255,189,99),max(0,1-t*9),3)
            if muzzle and not far and .062<age<.84:
                r=zoom*(.16+.75*age)
                puff(im,sx+dx*r*.6,sy-r*.62,r,.55*(1-age/.85),j,True)
            impact_age=age-(.44 if far else .185 if not close else .055)
            if impact and 0<impact_age<.75:
                result=self.injuries.get((e.tick,e.actor,e.target),"shot_missed")
                spread=1. if result=="shot_missed" else .53
                ox,oy=cos(j*4.113)*spread,sin(j*3.41)*spread
                px,py=cam.project((b[0]+ox,b[1]+oy),.18+impact_age*.67)
                radius=max(6.,zoom*(.51+impact_age*1.55))
                puff(im,px,py,radius,.96*(1.-impact_age/.75),j)
                if impact_age<.21:
                    for i in range(5):
                        angle=pi+.61*i
                        z=radius*(.44+.44*sin(i+j)**2)
                        disk(d,px+z*cos(angle),py+z*sin(angle),max(1.25,zoom*.024),(105,83,55,197))

    def full_map(self,d,cam,tick,frame,states):
        # Red and blue labels stay outside the formations. The markers themselves
        # project the simulated positions exactly, never snapped to display slots.
        for name,roster in self.c.squads.items():
            col=PAL[name[0]]
            q=frame["squads"][name]
            pts=[cam.project(states[uid]["pos"]) for uid in roster if not states[uid]["down"]]
            if not pts:
                continue
            xs,ys=zip(*pts)
            midy=sum(ys)/len(ys)
            blue=name[0]=="蓝"
            all_x=[cam.project(states[uid]["pos"])[0] for uid in roster]
            x=min(all_x)-27 if blue else max(all_x)+27
            x=clamp(x,208 if blue else 70,W-208 if not blue else W-70)
            left=x-164 if blue else x
            cy=clamp(midy,168,H-160)
            near=min(pts,key=lambda p:dist(p,(x,cy)))
            d.line([(x,cy),near],fill=(*col,174),width=2)
            d.rounded_rectangle((left,cy-36,left+164,cy+36),radius=7,fill=(*INK,222))
            d.rounded_rectangle((left+8,cy-25,left+45,cy+21),radius=4,fill=col)
            text(d,(left+26,cy-1),f"0{name[1]}",21,INK,"mm",latin=True)
            text(d,(left+56,cy-10),q["phase"],19,WHITE,bold=True)
            text(d,(left+56,cy+16),f"{q['ready']} 人可战",16,(206,224,226))
            for uid in roster:
                u=states[uid]
                pt=cam.project(u["pos"],.85)
                x0,y0=pt
                if u["down"]:
                    self.cross(d,x0,y0,7,MINT if u["safe"] else GOLD)
                    continue
                if u["moving"]:
                    trail=[cam.project(f["units"][uid]["pos"],.2) for f in
                           self.c.frames[max(0,int(tick)-6):int(tick)+1]]
                    if len(trail):
                        d.line(trail+[pt],fill=(*INK,145),width=5)
                        d.line(trail+[pt],fill=(*col,233),width=2)
                elif 0<=tick-u["last_fired"]<1.9:
                    d.ellipse((x0-11,y0-11,x0+11,y0+11),outline=(255,228,141,210),width=2)
                marker(d,pt,6,col,"重" in uid)
        for i,sector in enumerate(FARMS):
            col=PAL[frame["control"][i]]
            px,py=cam.project(point(160,CENTERS[i]))
            tag=sector+("   "+frame["control"][i]+"方占优" if frame["control"][i] else "")
            size=face(19,True).getlength(tag)
            d.rounded_rectangle((px-size/2-14,py-56,px+size/2+14,py-23),radius=5,fill=(*INK,174))
            text(d,(px,py-40),tag,19,col,"mm",True)

    @staticmethod
    def cross(d,x,y,r,col):
        for w,c in [(8,INK),(4,col)]:
            d.line((x-r,y,x+r,y),fill=c,width=w)
            d.line((x,y-r,x,y+r),fill=c,width=w)

    def detail(self,d,cam,tick,frame,states,cut):
        k=cut.focus
        q=frame["squads"][k]
        col=PAL[k[0]]
        job=q["rescue"]
        motion=self.missions.get(q["bound"])
        # Cue every reserved destination only for the current moving element.
        for uid in self.c.squads[k]:
            u=states[uid]
            active=motion and uid in motion.destinations
            helper=job and uid==job["helper"]
            if active or helper:
                goal=u["goal"]
                if active:
                    goal=self.c.world.cover[motion.destinations[uid]].pos
                if goal and dist(u["pos"],goal)>1.:
                    pts=[u["pos"]]+(u["path"] if u["path"] else [goal])
                    tint=GOLD if active else MINT
                    coords=[cam.project(p,.035) for p in pts]
                    for a,b in zip(coords,coords[1:]):
                        segmented(d,a,b,(*INK,174),10,6,5)
                        segmented(d,a,b,(*tint,235),10,6,3)
                    gx,gy=cam.project(goal)
                    if -14<gx<W+14 and -14<gy<H+14:
                        d.ellipse((gx-12,gy-6,gx+12,gy+6),outline=tint,width=3)
                        if len(coords)>1:
                            arrow(d,coords[-2],coords[-1],tint,13)
        for uid in self.c.squads[k]:
            u=states[uid]
            x,y=cam.project(u["pos"],.01)
            if not (8<x<W-8 and 45<y<H-62):
                continue
            if cut.view=="aidteam" and job and uid==job["helper"] and dist(
                    u["pos"],states[job["casualty"]]["pos"])<6.:
                continue
            heavy="重" in uid
            mover=motion and uid in motion.destinations
            if u["down"]:
                tint=MINT if u["safe"] else GOLD
                msg="已安置" if u["safe"] else "需救援"
                if job and uid==job["casualty"] and dist(
                        u["pos"],states[job["helper"]]["pos"])<6.:
                    msg="救援中"
                self.cross(d,x,y-19,8,tint)
            elif job and job["helper"]==uid:
                msg="救援"
                tint=MINT
            else:
                tint=GOLD if mover and not u["stationed"] else col
                msg=f"{u['group']}  "+("重" if heavy else "步")
                if u["action"] in ("伏低恢复","自行包扎","换弹"):
                    msg=u["group"]+"  "+{"伏低恢复":"伏低","自行包扎":"包扎","换弹":"换弹"}[u["action"]]
            # Ground ring and short stem make the actor and marker separate.
            d.ellipse((x-13,y-6,x+13,y+6),outline=(*INK,205),width=5)
            d.ellipse((x-13,y-6,x+13,y+6),outline=(*tint,238),width=3)
            if 0<=tick-u["last_fired"]<=1.25:
                d.ellipse((x-20,y-10,x+20,y+10),outline=(255,242,159,212),width=3)
            laby=y-57
            width=face(19,True).getlength(msg)+28
            left=x-width/2
            d.line((x,y-26,x,y-39),fill=(*tint,210),width=2)
            d.rounded_rectangle((left,laby-16,left+width,laby+16),radius=5,fill=(*INK,225))
            d.rectangle((left+1,laby-11,left+4,laby+11),fill=tint)
            text(d,(x+2,laby),msg,19,WHITE,"mm",True)
        # A fixed history of actual support fire and destination arrivals.
        if motion:
            count=sum(t<=tick for t,g,w in motion.overlap)
            arrived=sum(states[n]["stationed"] and states[n]["cover"]==slot
                        for n,slot in motion.destinations.items())
            self.badge(d,132,[(GOLD,f"{motion.group} 组"+("前进" if motion.mode=="推进" else "后撤"),
                                f"{arrived}/{len(motion.destinations)} 到位"),
                               (col,f"{motion.support} 组掩护",f"开火 {count} 次" if count else "已就位")])
        elif q["waiting"]:
            self.badge(d,132,[(col,q["waiting"]+" 组到位","等待回击")])
        elif q["rescue"]:
            self.badge(d,132,[(MINT,"救援员",q["rescue"]["helper"].split("-")[-1])])

    @staticmethod
    def badge(d,y,items):
        for i,(col,msg,val) in enumerate(items):
            top=y+48*i
            d.rounded_rectangle((46,top,329,top+41),radius=6,fill=(*INK,220))
            d.rectangle((46,top+6,50,top+35),fill=col)
            text(d,(65,top+20),msg,21,col,bold=True)
            text(d,(309,top+20),val,21,WHITE,"rm")


    def _header(self,d,cam,tick,frame,cut,speed):
        k=cut.focus
        # Two contrasting force crests, with a single common game clock.
        d.rounded_rectangle((594,27,1326,102),radius=10,fill=(9,19,24,226))
        for side,left,edge in [("蓝",594,1),("红",1035,-1)]:
            roster=self.c.blue if side=="蓝" else self.c.red
            active=sum(not states["down"] for uid,states in frame["units"].items() if uid in roster)
            col=PAL[side]
            rect=(left+7,33,left+284,96)
            d.rounded_rectangle(rect,radius=6,fill=(*((22,74,99) if side=="蓝" else (107,49,39)),248))
            txt=TAG[side]
            text(d,(left+28 if edge==1 else left+263,64),txt,26,WHITE,"lm" if edge==1 else "rm",True)
            text(d,(left+139 if edge==1 else left+152,64),f"{active:02d}",31,col,"mm",latin=True)
            text(d,(left+175 if edge==1 else left+116,64),"可战",19,WHITE,"lm" if edge==1 else "rm")
            x=left+241 if edge==1 else left+50
            for j in range(3):
                d.line((x+edge*j*8,55,x+edge*j*8+edge*5,64,x+edge*j*8,73),fill=(*col,200),width=3)
        text(d,(960,56),mmss(tick*DT),32,WHITE,"mm",latin=True)
        rate=f"{speed*DT:.1f}×" if speed else "终场"
        text(d,(960,85),rate,16,(189,210,216),"mm",not speed)
        # A discrete counter for the time spent controlling each field.
        if not k:
            for x,s in [(46,"蓝"),(W-46,"红")]:
                edge="lm" if s=="蓝" else "rm"
                text(d,(x,61),f"累计优势   {frame['score'][s]:.1f} 秒",24,PAL[s],edge,True,shadow=2)
        else:
            text(d,(46,64),LOC[k],29,PAL[k[0]],bold=True,shadow=2)
            sq=frame["squads"][k]
            text(d,(W-46,56),f"组织度  {sq['cohesion']:02d}    /    据掩  {sq['cover_count']} 人",23,
                 WHITE,"rm",True,shadow=2)
            d.rounded_rectangle((W-309,82,W-47,88),radius=2,fill=(21,29,29,216))
            if sq["cohesion"]>0:
                d.rounded_rectangle((W-309,82,W-309+2.62*sq["cohesion"],88),radius=2,
                                    fill=GOLD if sq["cohesion"]<=53 else PAL[k[0]])

    def _story(self,d,cam,tick,frame,s,cut):
        # A scale in the camera's horizontal ground plane. One metre always
        # projects to W / span pixels along that axis, independent of elevation.
        scale=100 if cam.span>500 else 20 if cam.span>145 else 10 if cam.span>55 else 2 if cam.span>15 else 1
        px=round(W*scale/cam.span)
        x1=W-51
        x0=x1-px
        for w,col in [(6,(*INK,210)),(2,WHITE)]:
            d.line((x0,981,x0,991,x1,991,x1,981),fill=col,width=w)
            d.line(((x0+x1)//2,985,(x0+x1)//2,991),fill=col,width=w)
        text(d,((x0+x1)//2,962),f"{scale} m",21,WHITE,"mm",latin=True,shadow=2)
        text(d,(W-47,1034),"AI 对战模拟    /    俯视观战",18,CREAM,"rm",shadow=2)
        if self.director.wide:
            if tick<(self.metrics["first_contact"] or self.c.ticks+1):
                title="占领更多战区，积累优势时间"
                note="蓝方从西向东，红方从东向西。上方是北坡，下方是南麦田。"
            else:
                title=f"两军最近距离   {self.nearest:.0f} 米"
                note="圆点为步兵，菱形为重型志愿兵。十字表示待救或已安置。"
            focus=""
        else:
            title=cut.title
            note=cut.note
            focus=cut.focus
        if cut.view in ("push","pull","red","redpull"):
            if cut.view=="pull" and 225<=tick<228:
                title="村口的蓝二队持续受压"
                note="小队在等待最后一名重型志愿兵到位。"
            if cut.view=="push" and 56<=tick<58:
                title="B 组就位，A 组准备出发"
        if cut.view=="wide" and not self.director.wide and tick>=34:
            text(d,(W/2,135),f"两军最近   {self.nearest:.0f} 米",21,CREAM,"mm",True,shadow=2)
        if cut.view=="end":
            return
        tint=PAL[focus[0]] if focus else GOLD
        d.rounded_rectangle((42,917,940,1042),radius=8,fill=(9,19,24,215))
        d.rectangle((43,937,48,1021),fill=tint)
        text(d,(76,954),title,33,WHITE,bold=True)
        text(d,(77,1004),note,23,(210,222,215))
        if cam.span>500:
            if tick>=34 or self.director.wide:
                marker(d,(1010,1005),7,BLUE)
                text(d,(1030,1004),"步兵",20,WHITE,shadow=2)
                marker(d,(1130,1005),7,BLUE,True)
                text(d,(1152,1004),"重型志愿兵",20,WHITE,shadow=2)
                self.cross(d,1319,1005,8,GOLD)
                text(d,(1339,1004),"待救",20,WHITE,shadow=2)
                self.cross(d,1442,1005,8,MINT)
                text(d,(1462,1004),"已安置",20,WHITE,shadow=2)
        elif cam.span>65:
            text(d,(992,1005),"步   步兵       重   重型志愿兵",21,WHITE,shadow=2)
        d.rectangle((0,H-5,W,H-1),fill=(*INK,185))
        d.rectangle((0,H-5,W*s/self.director.duration,H-1),fill=(*tint,245))

    def _end(self,d):
        good=self.metrics
        winner=good["winner"]
        tint=PAL.get(winner,CREAM)
        d.rectangle((0,0,W,H),fill=(5,12,18,110))
        d.rounded_rectangle((457,184,1463,886),radius=16,fill=(10,23,29,245))
        d.rectangle((516,234,523,257),fill=tint)
        text(d,(542,246),"谷地交锋    /    战斗结束",23,CREAM,bold=True)
        text(d,(1404,246),mmss(good["ticks"]*DT),27,CREAM,"rm",latin=True)
        title=TAG[winner]+"获胜" if winner in SIDES else "双方战平"
        text(d,(960,334),title,65,tint,"mm",True)
        text(d,(960,404),self.c.verdict,25,WHITE,"mm")
        d.line((522,456,1398,456),fill=(74,86,87),width=2)
        for x,side in [(650,"蓝"),(1270,"红")]:
            stats=good["side"][side]
            text(d,(x,504),TAG[side],29,PAL[side],"mm",True)
            for i,v in enumerate([f"{stats['holding_seconds']:.1f} 秒",str(stats["advances"]),
                                  str(stats["withdrawals"]),str(stats["secured"])]):
                text(d,(x,567+61*i),v,29,WHITE,"mm",True)
        for i,label in enumerate(["累计优势","掩护前进 / 段","掩护撤退 / 段","安置伤员 / 人"]):
            text(d,(960,567+61*i),label,24,(182,206,208),"mm")
        d.line((522,802,1398,802),fill=(74,86,87),width=2)
        if good["shot_count"]:
            text(d,(960,843),f"本局开火距离  {good['min_shot']:.0f} 至 {good['max_shot']:.0f} 米"
                            f"      /      中位数  {good['median_shot']:.0f} 米",22,CREAM,"mm")

    def draw(self,scene,s):
        cut,tick,speed=self.director.at(s)
        cam=self.director.camera(cut,tick)
        frame=self.c.frames[int(tick)]
        states=interpolate(self.c,tick)
        base=scene.draw(cam,tick,states)
        if cam.span>450:
            self.nearest=min(dist(states[a]["pos"],states[b]["pos"]) for a in self.c.blue
                             for b in self.c.red if not states[a]["down"] and not states[b]["down"])
        page=Image.new("RGBA",(W,H))
        d=ImageDraw.Draw(page)
        smoke_effect(base,cam,frame,tick)
        if cut.view!="end":
            self.effects(base,d,cam,tick,speed,cut,states)
        base.paste(self.black,(0,0),grade_mask())
        if cut.view=="end":
            self._end(d)
        else:
            if cam.span>450:
                self.full_map(d,cam,tick,frame,states)
            elif cam.span>58:
                self.detail(d,cam,tick,frame,states,cut)
            else:
                if cut.view in ("wall","redwall","sand"):
                    uid={"wall":"蓝1-重1","redwall":"红3-重2","sand":"蓝2-步3"}[cut.view]
                    u=states[uid]
                    material=self.c.world.cover[u["cover"]].barrier.kind
                    self.badge(d,130,[(PAL[uid[0]],"重型志愿兵" if "重" in uid else "步兵",material)])
                elif cut.view in ("aid","aidend") and frame["squads"][cut.focus]["rescue"]:
                    job=frame["squads"][cut.focus]["rescue"]
                    self.badge(d,130,[(MINT,"救援员  "+job["helper"].split("-")[1],job["stage"])])
            self._header(d,cam,tick,frame,cut,speed)
            self._story(d,cam,tick,frame,s,cut)
        base.paste(page,(0,0),page)
        return base
