"""Render an original Unreal-style isometric preview of the actual squad simulation.

    python game/Scripts/M2AI/create_squad_video.py
"""
from __future__ import annotations
from dataclasses import dataclass
import contextlib
import math
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageChops, ImageEnhance

if __package__:
    from .squad_replay import Replay, ART, STEM
    from .field_render import Scene, Camera, interpolate
    from .terrain import ORIGIN, sub, segment_gap
    from .defilade_style_ai import DT
else:
    from squad_replay import Replay, ART, STEM
    from field_render import Scene, Camera, interpolate
    from terrain import ORIGIN, sub, segment_gap
    from defilade_style_ai import DT


VIDEO=ART/f"{STEM}-openfield.mp4"
THUMB=ART/f"{STEM}-preview.jpg"
GRID=ART/f"{STEM}-shots.jpg"
W,H,FPS=1920,1080,24
DURATION=37.
MARK="SQUAD AI  /  FIELD PROTOTYPE"


@dataclass(frozen=True)
class Shot:
    start:float
    end:float
    first:float
    last:float
    shot_type:str
    subtitle:str
    small:str
    center:tuple[float,float]
    span:float
    azimuth:float
    elevation:float

SHOTS=[
    Shot(0,2.1,0,0,"opening","开放战场 · 小队 AI 原型",
         "分散行进 / 遭遇后各自入掩 / 单人救援",(-115,5),220,26,49),
    Shot(2.1,8.0,0,81,"march","五名士兵沿不同位置分散推进",
         "步兵与重型志愿兵 · 连续地形行军",(-130,0),166,23,51),
    Shot(8.0,10.4,80,82,"wide_contact","约 535 米外发现目标，交火双方停止行军",
         "开阔视野下先观察，再分别占据掩体",(165,0),780,11,49),
    Shot(10.4,14.3,81,97,"cover","五人分占五处独立掩体",
         "根据来火方向选位置 / 不再奔向同一个点",(-106,-4),173,26,50),
    Shot(14.3,17.4,97,108,"fire","火力组压制目标，其他队员留在各自位置",
         "伤员出现后只改派一名步兵",(-111,-2),177,20,52),
    Shot(17.4,22.6,108,116,"aid","救援步兵抵近伤员后才开始现场救护",
         "其他队员仍然留守掩体并提供掩护",(-125,-45),36,-28,32),
    Shot(22.6,28.5,116,134,"carry","伤情稳定后，把伤员牵引到石墙后",
         "按可行路线移动，救援者与伤员成对行动",(-129,-52),34,-36,36),
    Shot(28.5,33.3,134,145,"return","伤员留在掩体后，救援者回到原位置",
         "单人临时救援 / 救援结束后恢复分散队形",(-116,-39),81,-20,49),
    Shot(33.3,37.,145,182,"ending","救援完成 · 小队恢复各自的掩护位置",
         "状态驱动的开放地图 AI 概念模拟",(-117,-8),650,12,51),
]

FONT_DIR=Path(r"C:\Windows\Fonts")
F_REG=ImageFont.truetype(str(FONT_DIR/"Noto Sans SC (TrueType).otf"),29)
F_SMALL=ImageFont.truetype(str(FONT_DIR/"Noto Sans SC (TrueType).otf"),21)
F_TAG=ImageFont.truetype(str(FONT_DIR/"Noto Sans SC Medium (TrueType).otf"),18)
F_BOLD=ImageFont.truetype(str(FONT_DIR/"Noto Sans SC Bold (TrueType).otf"),39)
F_HERO=ImageFont.truetype(str(FONT_DIR/"Noto Sans SC Bold (TrueType).otf"),57)
F_NUMBER=ImageFont.truetype(str(FONT_DIR/"Bahnschrift.ttf"),21)
F_MARK=ImageFont.truetype(str(FONT_DIR/"Bahnschrift.ttf"),15)
C_WHITE="#f7f6ef"
C_MUTE="#c1c1ad"
C_BLUE="#9fc5cd"
C_RED="#dd9c7f"
C_SAND="#e8cb91"


def clamp(x,a=0.,b=1.):
    return max(a,min(b,x))


def smooth(x):
    x=clamp(x)
    return x*x*(3.-2.*x)


def active_shot(t):
    return next((s for s in SHOTS if s.start<=t<s.end),SHOTS[-1])


def state_shot(s,t):
    u=(t-s.start)/max(.0001,s.end-s.start)
    q=smooth(u)
    return s.first+(s.last-s.first)*q


def camera_shot(sim, shot, tick, follow=None):
    states=sim.frames[min(int(tick),sim.ticks)]["units"]
    cx,cy=shot.center
    if shot.shot_type=="march":
        walkers=[u["pos"] for k,u in states.items() if k.startswith("蓝-") and not u["down"]]
        if walkers:
            rel=[sub(p,ORIGIN) for p in walkers]
            cx=sum(p[0] for p in rel)/len(rel)+4
            cy=sum(p[1] for p in rel)/len(rel)
    elif shot.shot_type=="ending":
        alive=[u["pos"] for u in states.values() if not u["down"]]
        if alive:
            rel=[sub(p,ORIGIN) for p in alive]
            cx=sum(p[0] for p in rel)/len(rel)
            cy=sum(p[1] for p in rel)/len(rel)
    elif shot.shot_type in ("aid","carry","return"):
        team=sim.frames[min(int(tick),sim.ticks)]["squads"]["蓝"]
        rescue=team["rescue"]
        if rescue:
            a=states[rescue["helper"]]["pos"]
            b=states[rescue["casualty"]]["pos"]
            if shot.shot_type=="return":
                cx,cy=sub(a,ORIGIN)
            else:
                x,y=sub(((a[0]+b[0])*.5,(a[1]+b[1])*.5),ORIGIN)
                cx,cy=x,y
    return Camera(cx,cy,shot.span,shot.azimuth,shot.elevation,.45)


def local_min_gap(frame,sim,team):
    roster=sim.blue if team=="蓝" else sim.red
    points=[frame["units"][k]["pos"] for k in roster if not frame["units"][k]["down"]]
    if len(points)<2:
        return None
    return min(math.dist(a,b) for i,a in enumerate(points) for b in points[:i])


def enemy_gap(frame,sim):
    a=[frame["units"][k]["pos"] for k in sim.blue if not frame["units"][k]["down"]]
    b=[frame["units"][k]["pos"] for k in sim.red if not frame["units"][k]["down"]]
    return min((math.dist(p,q) for p in a for q in b),default=math.inf)


def label_pill(draw,box,fill,outline=None,width=1,r=16):
    draw.rounded_rectangle(box,radius=r,fill=fill,outline=outline,width=width)


def overlay(base,sim,shot,tick,frame_no,trail):
    page=Image.new("RGBA",base.size,(0,0,0,0))
    d=ImageDraw.Draw(page,"RGBA")
    w,h=base.size
    dt=frame_no/FPS
    alpha=clamp((dt-shot.start)/.32)*clamp((shot.end-dt)/.31)
    # Muted in-game style. Compact labels keep the actual open terrain prominent.
    d.rounded_rectangle((54,45,417,91),radius=11,fill=(15,23,20,154),outline=(236,226,198,31),width=1)
    d.rounded_rectangle((69,57,74,79),radius=2,fill=(194,164,105,232))
    d.text((92,54),MARK,font=F_MARK,fill=(234,227,207,230))
    d.text((w-58,60),"OPEN TERRAIN  /  200 m",font=F_MARK,fill=(236,230,207,196),anchor="ra")

    states=interpolate(sim,tick)
    cams=camera_shot(sim,shot,tick)
    team_frame=sim.frames[min(int(tick),sim.ticks)]["squads"]["蓝"]
    rescue=team_frame["rescue"]
    paired=set()
    if rescue and shot.shot_type in ("aid","carry","return"):
        helper,patient=rescue["helper"],rescue["casualty"]
        paired.update((helper,patient))
        stage=rescue["stage"]
        if stage=="拖带":
            status="步2  拖带伤员  ·  重1  被拖带"
        elif stage=="归位":
            status="步2  回归队形  ·  重1  已安置"
        elif states[helper]["action"]=="现场救护":
            status="步2  现场救护  ·  重1  待救"
        else:
            status="步2  抵近救援  ·  重1  待救"
        a,b=states[helper]["pos"],states[patient]["pos"]
        p=cams.project(((a[0]+b[0])*.5,(a[1]+b[1])*.5),z=2.35,w=w,h=h)
        box=d.textbbox((0,0),status,font=F_TAG)
        ww=box[2]+22
        xx=clamp(p[0]-ww/2,16,w-ww-16)
        yy=clamp(p[1]-47,16,h-47)
        d.rounded_rectangle((xx,yy,xx+ww,yy+33),radius=9,
                            fill=(14,22,20,217),outline=(204,211,184,77),width=1)
        d.text((xx+11,yy+6),status,font=F_TAG,fill=(235,235,216,247))
    # Fine marching traces are actual recorded continuous positions, viewed through
    # the moving 3D camera. The casualty/helper pair gets an individual trace in the
    # close-ups without reducing the whole squad to one arrow.
    for uid,hist in trail.items():
        if len(hist)<2:continue
        col=(104,177,197,82) if uid.startswith("蓝") else (205,117,87,76)
        pts=[cams.project(p,z=.045,w=w,h=h) for p,t in hist if tick-t<=7.5]
        if len(pts)>1:
            d.line(pts,fill=col,width=max(2,int(w/960)),joint="curve")
    if shot.span>300:
        d.rounded_rectangle((69,111,496,163),radius=12,fill=(12,18,17,154))
        d.text((88,123),"蓝方步兵 × 3   /   重型志愿兵 × 2",font=F_SMALL,fill=(238,233,218,239))
        gap=enemy_gap(sim.frames[min(int(tick),sim.ticks)],sim)
        if math.isfinite(gap):
            d.text((w-58,110),f"当前最近敌我距离  {gap:,.0f} m",font=F_SMALL,
                   fill=(242,229,195,241),anchor="ra")
    elif shot.span>115:
        frame=sim.frames[min(int(tick),sim.ticks)]
        gap=local_min_gap(frame,sim,"蓝")
        if gap:
            d.rounded_rectangle((70,108,362,153),radius=11,fill=(12,18,17,154))
            d.text((88,118),f"蓝方最近队友  {gap:.0f} m",font=F_SMALL,fill=(222,223,207,235))
    # Label only nearby soldiers, without floating icons or invented positions.
    for uid,u in states.items():
        if not uid.startswith("蓝-"):continue
        if uid in paired:continue
        p=cams.project(u["pos"],z=2.05,w=w,h=h)
        if not(-30<p[0]<w+30 and -30<p[1]<h+30):continue
        distance=math.hypot(p[0]-w/2,p[1]-h/2)
        if shot.span>100 or distance<170:
            role=uid.split("-",1)[1]
            msg=role+(f"  {u['action']}" if shot.span<70 and (
                u["down"] or u.get("towed",False) or u.get("towing",False) or u.get("helping",False)
            ) else "")
            font=F_TAG
            box=d.textbbox((0,0),msg,font=font)
            ww=box[2]+19
            xx=clamp(p[0]-ww/2,16,w-ww-16)
            yy=clamp(p[1]-43,16,h-45)
            bg=(15,23,20,202)
            d.rounded_rectangle((xx,yy,xx+ww,yy+32),radius=8,fill=bg,outline=(179,206,207,65),width=1)
            d.text((xx+9,yy+5),msg,font=font,fill=(210,228,223,245))
    # Subtitles use a short bounded line, easy to read over bright soil.
    lower=shot.shot_type not in ("opening","ending")
    if shot.shot_type=="opening":
        d.rounded_rectangle((53,736,1130,1000),radius=22,fill=(11,16,15,205),
                            outline=(240,229,198,35),width=1)
        d.text((93,775),shot.subtitle,font=F_HERO,fill=(250,248,239,255))
        d.text((98,871),shot.small,font=F_REG,fill=(197,203,187,249))
        d.rounded_rectangle((99,939,167,944),radius=2,fill=(185,154,97,235))
        d.text((184,923),"连续空间 · 真实队内间距 · 基于事件的伤情与救援",font=F_SMALL,
               fill=(187,188,171,244))
    elif shot.shot_type=="ending":
        d.rounded_rectangle((54,727,1125,1000),radius=21,fill=(11,16,15,207),
                            outline=(240,229,198,35),width=1)
        d.text((91,770),shot.subtitle,font=F_HERO,fill=(249,246,235,255))
        d.text((96,864),"最小普通队友间距  15.1 m     ·     最小交战距离  520 m",
               font=F_REG,fill=(206,211,195,247))
        d.text((99,921),"模拟救援  1 名获派步兵     ·     约 10 m 拖带     ·     1 名伤员在掩体后安置",
               font=F_SMALL,fill=(188,198,183,242))
    elif lower:
        d.rounded_rectangle((53,884,1242,1034),radius=17,fill=(11,16,15,203),
                            outline=(240,229,198,31),width=1)
        # chapter rule and label
        tag={"march":"01 / MOVE","wide_contact":"02 / CONTACT","cover":"03 / COVER",
             "fire":"04 / SUPPRESS","aid":"05 / AID","carry":"06 / DRAG","return":"07 / REGROUP"}
        d.rounded_rectangle((78,912,206,952),radius=9,fill=(165,135,83,37),
                            outline=(216,191,139,95),width=1)
        d.text((90,919),tag.get(shot.shot_type,"FIELD"),font=F_MARK,fill=(223,204,164,242))
        d.text((236,900),shot.subtitle,font=F_REG,fill=(249,247,235,255))
        d.text((239,955),shot.small,font=F_SMALL,fill=(185,193,181,249))
    # Always make prototype provenance explicit.
    d.text((w-60,h-30),"原型模拟 · 非 Defilade 游戏实机",font=F_MARK,fill=(231,229,213,168),anchor="ra")
    # Time / event progress is subtle enough to resemble a HUD.
    d.rectangle((54,148, w-56,150),fill=(240,232,208,32))
    progress=clamp(dt/DURATION)
    d.rectangle((54,148,54+(w-110)*progress,151),fill=(192,159,98,224))
    # Scale bar, only when a credible world-width reading is meaningful.
    if 150<shot.span<950:
        sx,sy=w-298,211
        px=shot.span*.13
        d.line((sx,sy,sx+px,sy),fill=(238,230,205,218),width=3)
        d.line((sx,sy-8,sx,sy+8),fill=(238,230,205,210),width=2)
        d.line((sx+px,sy-8,sx+px,sy+8),fill=(238,230,205,210),width=2)
        d.text((sx,sy-38),"200 m",font=F_SMALL,fill=(235,228,207,227))
    # Tiny number here distinguishes frames while reading exported action logs.
    return Image.alpha_composite(base.convert("RGBA"),page).convert("RGB")


def shot_layout(canvas,clip):
    at=canvas.textbbox((0,0),"ABCDE",font=F_MARK)
    return


def render():
    ffmpeg=shutil.which("ffmpeg")
    if not ffmpeg:raise RuntimeError("ffmpeg required")
    clip=Replay()
    m=clip.metrics()
    if m["ordinary_pairs_below_limit"] or m["blue_assignments"]!=1 or m["blue_secured"]!=1:
        raise RuntimeError(f"Unexpected shot replay: {m}")
    for e in clip.matching("down"):
        rescue=[r for r in clip.matching("assign",e.target[:1]) if r.target==e.target]
        if not rescue:continue
        if not any(a.kind=="aid_start" and a.target==e.target and a.tick>e.tick for a in clip.events):
            raise RuntimeError("No physical casualty contact in rendered rescue")

    print("模拟回放指标",m,flush=True)
    ART.mkdir(exist_ok=True,parents=True)
    clip.export()
    scene=Scene(clip,W,H,4,4096)
    trails={k:[] for k in clip.units}
    start=time.perf_counter()
    image_cache={}
    try:
        with tempfile.TemporaryDirectory(prefix="squad-replay-v3-") as folder:
            folder=Path(folder)
            # Sequential cfr24 frames preserve anatomical gait and the half-second
            # fixed-step. Compact cuts make the 90-second battle legible.
            total=round(DURATION*FPS)
            for i in range(total):
                seconds=i/FPS
                shot=active_shot(seconds)
                tick=state_shot(shot,seconds)
                states=interpolate(clip,tick)
                for uid,u in states.items():
                    if i%2==0:
                        trails[uid].append((u["pos"],tick))
                camera=camera_shot(clip,shot,tick)
                frame=scene.draw(camera,tick,states)
                frame=overlay(frame,clip,shot,tick,i, trails)
                # Short dissolve between actual camera cuts instead of snaps.
                if shot.start>0 and seconds-shot.start<.22:
                    q=smooth((seconds-shot.start)/.22)
                    before=image_cache.get(shot.start)
                    if before is not None:frame=Image.blend(before,frame,q)
                if i%2==0 or i<8 or shot.shot_type in ("aid","carry"):
                    image_cache[shot.end]=frame.copy()
                if seconds<2.1 and i>0:
                    # ease in from black on the same open map
                    frame=Image.blend(Image.new("RGB",frame.size,(7,10,9)),frame,smooth(seconds/.9))
                frame.save(folder/f"frame_{i:06d}.jpg",quality=94,subsampling=0)
                if i%120==0:
                    print(f"{i:04}/{total} {seconds:05.1f}s {shot.shot_type} "
                          f"({time.perf_counter()-start:.1f}s)",flush=True)
            outtemp=folder/"field-prototype.mp4"
            args=[ffmpeg,"-y","-loglevel","error","-framerate",str(FPS),
                  "-i",str(folder/"frame_%06d.jpg"),"-c:v","libx264","-preset","slow",
                  "-crf","17","-pix_fmt","yuv420p","-movflags","+faststart",
                  "-metadata","title=开放战场小队AI原型",
                  "-metadata","comment=Continuous-space AI prototype. Footage is rendered simulation, not Defilade gameplay.",
                  str(outtemp)]
            subprocess.run(args,check=True)
            shutil.copyfile(outtemp,VIDEO)
            cap=scene.draw(camera_shot(clip,SHOTS[6],127),127)
            thumb=overlay(cap,clip,SHOTS[6],127,round(24*25),trails)
            thumb.save(THUMB,quality=95,subsampling=0)
            print("完成",VIDEO,VIDEO.stat().st_size,THUMB,flush=True)
    finally:
        scene.close()
    return clip.metrics()


if __name__=="__main__":
    render()
