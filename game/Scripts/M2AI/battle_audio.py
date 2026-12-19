"""Synthesize a stereo field ambience and per-event game audio. No downloaded assets."""
from __future__ import annotations

import math
from random import Random
from pathlib import Path
import wave
import numpy as np
from scipy.signal import butter,sosfilt

RATE=44100


def noise(rng,n,lo,hi):
    raw=rng.standard_normal(n,dtype=np.float32)
    s=sosfilt(butter(2,[lo,hi],btype="bandpass",fs=RATE,output="sos"),raw)
    return (s/max(.001,np.std(s))).astype("f")


def sound_bank():
    rng=np.random.default_rng(178)
    bank={}
    for variant in range(8):
        for name in ("heavy","light","far","soil","step"):
            t=np.arange(int(RATE*(1.1 if name not in ("step","soil") else .3)),dtype="f")/RATE
            def band(lo,hi,d):
                return noise(rng,len(t),lo,hi)*np.exp(-t/d)
            if name=="step":
                x=band(93,330,.042)*.42+band(560,4000,.043)*.22
            elif name=="soil":
                x=band(190,500,.036)*.51+band(1500,6100,.014)*.7+band(380,2800,.095)*.24
            else:
                far=name=="far"
                low=64 if name=="heavy" else 94
                x=(.54*band(low,190,.105)+.67*band(190,1200,.048)+
                   (.14 if far else .69)*band(1650,6500,.019)+.53*band(115,570,.2 if far else .148))
                x+=.78*np.sin(math.tau*((low+rng.uniform(-8,8))*t+2.3*(1-np.exp(-45*t))))*np.exp(-t/.076)
                for delay,level in [(.093,.17),(.182,.081),(.279,.062)]:
                    i=int(delay*RATE*rng.uniform(.85,1.19))
                    x[i:]+=level*x[:-i]
            x*=np.minimum(1,t*(80 if name=="far" else 1900))
            bank[name,variant]=(x/np.max(abs(x))).astype("f")
    return bank


def soundtrack(c,director,path:Path):
    rng=np.random.default_rng(871)
    r=Random(372)
    bank=sound_bank()
    n=round(director.duration*RATE)
    mix=np.zeros((n,2),dtype="f")
    # Deterministic wind. Generate in the time domain with two independent beds.
    for ch in range(2):
        mix[:,ch]=noise(rng,n,85,560)*.011+noise(rng,n,1100,3900)*.0025
        mix[:,ch]*=np.interp(np.linspace(0,90,n),np.arange(91),rng.uniform(.42,1,91))
    def clip(t,x,level,pan=0.):
        i=round(t*RATE)
        if i>=n or i<0:
            return
        pan=min(.85,max(-.85,pan))
        arr=x[:n-i]
        mix[i:i+len(arr),0]+=arr*level*math.sqrt((1-pan)*.5)
        mix[i:i+len(arr),1]+=arr*level*math.sqrt((1+pan)*.5)
    def tone(t,hz,length,level):
        ts=np.arange(round(length*RATE),dtype="f")/RATE
        sig=np.sin(math.tau*hz*ts)*np.exp(-ts*3.7/length)*np.minimum(1,ts*500)
        clip(t,sig,level)
    for e in c.matching("fire"):
        t=director.seconds(e.tick)
        cut,tick,_=director.at(t)
        if cut.view=="split" and e.actor[1]!="2":
            continue
        cam=director.camera(cut,tick)
        x,y=cam.project(e.origin)
        ex,ey=cam.project(e.position)
        screen=0<x<1920 and 0<y<1080
        close=cam.span<50 and screen
        heavy="重" in e.actor
        front=screen and not director.wide and cam.span<400
        amp=.75 if close else .43 if front else .185 if screen else .058
        kind="heavy" if heavy else "light"
        if not front:
            kind="far"
        if cut.view=="split":
            front=True
            amp=.39
            kind="heavy" if heavy else "light"
        t+=0 if close else r.random()*.108
        for k in range(3 if heavy else 1):
            clip(t+.098*k,bank[kind,r.randrange(8)],amp*r.uniform(.7,1.08),(x-960)/950)
        if 0<ex<1920 and 0<ey<1080:
            impact=.44 if cam.span>450 else .185 if cam.span>=50 else .055
            clip(t+impact,bank["soil",r.randrange(8)],.083 if cam.span>400 else .23,(ex-960)/1000)
    for event in c.events:
        if event.kind not in ("handoff","assign","withdraw","secured","contact"):
            continue
        t=director.seconds(event.tick)
        shot,_,_=director.at(t)
        if shot.view=="split" and event.actor[1:2]!="2":
            continue
        if not director.wide and shot.focus and not event.actor.startswith(shot.focus):
            continue
        if event.kind=="contact" and event.actor!="蓝2-步1":
            continue
        hz={"contact":726,"withdraw":388,"assign":515,"secured":705,"handoff":619}[event.kind]
        tone(t,hz,.127,.046)
        tone(t+.11,hz*(.77 if event.kind=="withdraw" else 1.25),.112,.039)
    for cut in director.edits:
        if cut.view in ("aid","wall","sand","aidend"):
            end=director.times[director.edits.index(cut)+1]
            t=cut.start
            while t<end:
                _,tick,_=director.at(t)
                if any(c.frames[int(tick)]["units"][uid]["action"] in (
                        "转入掩体","掩护撤退","前往救援","拖带伤员","返回掩体")
                       for uid in c.squads[cut.focus]):
                    clip(t,bank["step",r.randrange(8)],r.uniform(.077,.132),r.uniform(-.3,.3))
                t+=r.uniform(.21,.37)
    end=director.seconds(c.ticks)
    for i,f in enumerate((146.83,220.,293.66,369.99)):
        tone(end+i*.14,f,1.6,.09 if i<3 else .054)
    mix[:RATE//2]*=np.linspace(0,1,RATE//2)[:,None]
    mix[-RATE:]*=np.linspace(1,0,RATE)[:,None]
    np.tanh(mix*1.92,out=mix)
    mix*=.91
    with wave.open(str(path),"wb") as fp:
        fp.setparams((2,2,RATE,n,"NONE","not compressed"))
        fp.writeframes((mix*32767).astype("<i2").tobytes())
