"""Synchronized two-camera view of the village squads. Both sides use the same north-up projection."""
from __future__ import annotations

from bisect import bisect_right
from math import dist
import numpy as np
from PIL import Image, ImageDraw

if __package__:
    from .battle_film import (W,H,BLUE,RED,CREAM,INK,GOLD,MINT,WHITE,PAL,Camera,Cut,Overlay,
        Director,text,mmss,segmented,arrow,smoke_effect,grade_mask,interpolate,clamp)
    from .terrain import ORIGIN
else:
    from battle_film import (W,H,BLUE,RED,CREAM,INK,GOLD,MINT,WHITE,PAL,Camera,Cut,Overlay,
        Director,text,mmss,segmented,arrow,smoke_effect,grade_mask,interpolate,clamp)
    from terrain import ORIGIN


PANELS=("蓝2","红2")
# Tick ranges refer only to camera captions. None of the game logic reads them.
NOTES=[
    (0,"村口对攻","同一时刻的两个机位，省略中间的空地。左侧向东进攻，右侧向西进攻。"),
    (34,"两队接敌，各找掩体","石墙、岩堆和沙袋只能保护背向来火的一侧。"),
    (53,"两军都让 B 组先走","黄色虚线指向下一个掩体。上方 A 组留在原地射击。"),
    (71,"红军步兵倒地，推进中断","红二队派步兵 4 前往救援，蓝二队继续向东。"),
    (89,"蓝军换手，红军救护","蓝军 B 组到位后接替 A 组。红军步兵 4 接近伤员并向后拖带。"),
    (114,"红军安置伤员","红军救援者与伤员分开，正在返回掩体。"),
    (125,"蓝军的推进也被打断","步兵 2 在岩堆边倒下，步兵 4 奉命前往救援。"),
    (151,"红军从掩体间重新推进","右侧重型志愿兵继续向西。左侧步兵靠近伤员，其余队员掩护。"),
    (184,"红军 A 组跟进","红军重型志愿兵从岩堆后开火，掩护上方三人向下一排掩体移动。"),
    (218,"红军继续向西施压","下方 B 组开始移动，蓝军最后一名重型志愿兵接近沙袋。"),
    (228,"蓝军接到后撤命令","蓝二队组织度降至 53。上方 A 组留守掩护，B 组先向西撤。"),
    (248,"蓝军边打边退，红军跟进","蓝军 B 组退入后方掩体，红军 A 组借另一组的火力向西推进。"),
    (266,"蓝军从沙袋后回击","步兵 3 恢复射击，A 组两名可行动的队员开始脱离。"),
    (276,"红军也接到后撤命令","先完成眼前的短距离移动，再让已到位的 A 组掩护 B 组。"),
    (286,"红军撤退途中出现伤员","步兵 2 接到救援任务，其他队员继续射击或转入掩体。"),
    (320,"蓝军第二次换手","上方 A 组退到木垛和石墙后，下方 B 组继续向西。"),
    (348,"双方都出现新的伤情","村口仍在争夺。全场结果由三个战区的累计优势时间决定。")
]


class DualDirector(Director):
    def __init__(self,clip):
        self.c=clip
        self.wide=False
        self.edits=[Cut(0.,0,"split","","",""),Cut(90.,360,"end","","","")]
        self.times=[0.,90.]
        self.ticks=[0,360]
        self.duration=93.5
        self.byteam={}
        for key in PANELS:
            series=[]
            for frame in clip.frames:
                xs=[frame["units"][uid]["pos"][0]-ORIGIN[0] for uid in clip.squads[key]]
                series.append((min(xs)+max(xs))/2)
            kernel=np.hanning(21)
            self.byteam[key]=np.convolve(np.pad(series,(10,10),mode="edge"),kernel/kernel.sum(),"valid")

    def cam(self,key,tick):
        i=min(359,int(tick))
        a=self.byteam[key]
        cx=float(a[i]+(a[i+1]-a[i])*(tick-i))
        return Camera(cx,-1.5,294.,0.,54.,.4)

    def camera(self,cut,tick):
        return Camera(160,0,840,0,54,.4)


class DualOverlay(Overlay):
    def __init__(self,c,director):
        super().__init__(c,director)
        self.times=[x[0] for x in NOTES]
        self.shots={q:[e for e in c.matching("fire",q)] for q in PANELS}

    def labels(self,d,cam,tick,key,frame,states):
        ids=self.c.squads[key]
        q=frame["squads"][key]
        col=PAL[key[0]]
        moving=self.missions.get(q["bound"])
        job=q["rescue"]
        selected=set(moving.destinations if moving else ())
        for uid in ids:
            m=states[uid]
            actor=uid in selected
            if not (actor or m["moving"]) or m["action"]=="分散行进":
                continue
            goal=m["goal"]
            if actor:
                goal=self.c.world.cover[moving.destinations[uid]].pos
            if goal and dist(m["pos"],goal)>1.4:
                tint=MINT if job and job["helper"]==uid else GOLD
                upcoming=list(m["path"])
                if not upcoming or dist(upcoming[-1],goal)>.15:
                    upcoming=[goal]
                route=[cam.project(p,.05) for p in [m["pos"]]+upcoming]
                for a,b in zip(route,route[1:]):
                    segmented(d,a,b,(*INK,182),8,5,4)
                    segmented(d,a,b,(*tint,245),8,5,2)
                arrow(d,route[-2],route[-1],tint,12)
                x,y=cam.project(goal)
                d.ellipse((x-9,y-5,x+9,y+5),outline=tint,width=2)
        paired=job and dist(states[job["helper"]]["pos"],states[job["casualty"]]["pos"])<7.
        labels=[]
        for uid in ids:
            m=states[uid]
            x,y=cam.project(m["pos"],.01)
            if m["down"]:
                self.cross(d,x,y-14,8,MINT if m["safe"] else GOLD)
            if paired and uid==job["casualty"]:
                continue
            if m["down"]:
                tint=MINT if m["safe"] else GOLD
                verb="已安置" if m["safe"] else "待救"
            elif job and uid==job["helper"]:
                tint=MINT
                verb={"救护":"救护","接近":"救援","拖带":"拖带","归位":"归位"}[job["stage"]]
            elif m["moving"]:
                tint=GOLD
                verb={"掩护撤退":"后撤","掩护前进":"前进","转入掩体":"入掩","分散行进":"行进",
                      "返回掩体":"返回"}.get(m["action"],"转移")
            else:
                tint=col
                verb={"伏低恢复":"伏低","自行包扎":"包扎","换弹":"换弹","压制射击":"压制",
                      "射击":"射击","等待通路":"等待"}.get(m["action"],"据守" if m["stationed"] else "观察")
            if 0<=tick-m["last_fired"]<1.5 and not m["down"] and not m["moving"]:
                tint=(255,229,150)
                verb="压制" if "重" in uid else "射击"
                d.ellipse((x-20,y-10,x+20,y+10),outline=GOLD,width=2)
            d.ellipse((x-11,y-6,x+11,y+6),outline=INK,width=4)
            d.ellipse((x-11,y-6,x+11,y+6),outline=tint,width=2)
            role=f'{m["group"]} {uid[-2:]}'
            full=role+"   "+verb
            if paired and uid==job["helper"]:
                full=uid[-2:]+"  "+verb+"  "+job["casualty"][-2:]
            half=69
            tx=clamp(x,480+half+10,1440-half-10)
            ty=y-48
            # Keep labels separate during a rescue without offsetting the
            # actual marker. The two cameras share identical projection scale.
            blocked=[cam.project(states[j]["pos"],.01) for j in ids]
            candidates=[(clamp(x+dx,480+half+10,1440-half-10),y+dy)
                        for dy in (-48,-30,33,-83,74) for dx in (0,-142,142,-225,225)]
            valid=[(px,py) for px,py in candidates if 135<py<860 and
                   not any(abs(px-u)<2*half+4 and abs(py-v)<35 for u,v in labels)
                   and not any(abs(px-u)<half+8 and abs(py-v)<26 for u,v in blocked)]
            if valid:
                tx,ty=valid[0]
            labels.append((tx,ty))
            d.line((x,y-14 if ty<y else y+8,tx,ty+15 if ty<y else ty-15),fill=(*tint,212),width=2)
            d.rounded_rectangle((tx-half,ty-16,tx+half,ty+16),radius=6,fill=(*INK,228))
            d.rectangle((tx-half,ty-10,tx-half+4,ty+10),fill=tint)
            text(d,(tx+2,ty),full,19,WHITE,"mm",True)

    def draw(self,scene,s):
        cut,tick,rate=self.director.at(s)
        f=self.c.frames[int(tick)]
        units=interpolate(self.c,tick)
        base=Image.new("RGB",(W,H),INK)
        for i,key in enumerate(PANELS):
            cam=self.director.cam(key,tick)
            im=scene.draw(cam,tick,units)
            overlay=Image.new("RGBA",(W,H))
            d=ImageDraw.Draw(overlay)
            smoke_effect(im,cam,f,tick)
            self.effects(im,d,cam,tick,rate,cut,units)
            self.labels(d,cam,tick,key,f,units)
            im.paste(self.black,(0,0),grade_mask())
            im.paste(overlay,(0,0),overlay)
            base.paste(im.crop((480,0,1440,H)),(i*960,0))
        top=Image.new("RGBA",(W,H))
        d=ImageDraw.Draw(top)
        d.line((960,0,960,H),fill=INK,width=9)
        # A compact hit cue at the split ties each shooter's actual fire event
        # to the opposite target without drawing a fictitious path across the gap.
        for i,key in enumerate(PANELS):
            recent=[e for e in self.shots[key] if 0<=tick-e.tick<4 and e.target[1]=="2"]
            if recent:
                e=recent[-1]
                src=e.actor.split("-")[1]
                dst=e.target.split("-")[1]
                label=f"蓝 {src}   →   红 {dst}" if not i else f"蓝 {dst}   ←   红 {src}"
                xx=481 if not i else 1439
                d.rounded_rectangle((xx-147,886,xx+147,932),radius=7,fill=(*INK,224))
                text(d,(xx,908),label+"    "+str(round(dist(e.origin,e.position)))+" m",
                     21,PAL[key[0]],"mm",True)
        d.rectangle((0,0,W,111),fill=(8,19,23,239))
        d.rectangle((0,955,W,H),fill=(8,19,23,239))
        for i,key in enumerate(PANELS):
            q=f["squads"][key]
            col=PAL[key[0]]
            x=43 if i==0 else W-43
            side="lm" if i==0 else "rm"
            direction=1 if not i else -1
            heading="蓝二队" if not i else "红二队"
            text(d,(x,39),heading,32,col,side,True)
            status=q["phase"]
            a=self.missions.get(q["bound"])
            if a:
                status=f"{a.group} 组{a.mode}   ·   {a.support} 组掩护"
            if q["rescue"]:
                status="救援  /  "+q["rescue"]["stage"]
            text(d,(x+direction*149,39),status,26,WHITE,side,True)
            text(d,(x,82),f"组织度  {q['cohesion']:02}     可战  {q['ready']} 人     据掩  {q['cover_count']} 人",
                 22,(209,224,219),side)
            a,b=(0,957) if not i else (963,W)
            d.rectangle((a,109,b,113),fill=col)
            recent=sum(0<=tick-e.tick<10 for e in self.shots[key])
            text(d,(x+direction*583,60),f"近 5 秒开火  {recent} 次",21,col,side)
        text(d,(960,36),mmss(tick*.5),33,WHITE,"mm",latin=True)
        separation=min((dist(units[a]["pos"],units[b]["pos"]) for a in self.c.squads[PANELS[0]]
                        for b in self.c.squads[PANELS[1]] if not units[a]["down"] and not units[b]["down"]),
                       default=None)
        text(d,(960,80),f"两队最近  {separation:.0f} m" if separation else "脱离接触",23,GOLD,"mm",True)
        _,title,note=NOTES[bisect_right(self.times,tick)-1]
        text(d,(45,992),title,31,WHITE,bold=True)
        text(d,(46,1040),note,23,(197,214,218))
        text(d,(W-48,991),"村口   /   同步分屏   /   2×",24,CREAM,"rm",True)
        text(d,(W-48,1036),"两侧上北下南    ·    中间省略开阔地",20,(197,214,218),"rm")
        d.rectangle((0,H-5,W*s/self.director.duration,H-1),fill=GOLD)
        if cut.view=="end":
            self._end(d)
        base.paste(top,(0,0),top)
        return base
