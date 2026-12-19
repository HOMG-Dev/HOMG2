"""Headless OpenGL renderer. Orthographic projection, depth-tested geometry and sun shadows."""
from __future__ import annotations

from dataclasses import dataclass
from math import atan2, cos, sin, pi, radians, floor, exp
from ctypes import c_void_p
import glfw
import numpy as np
from OpenGL.GL import (
    GL_ARRAY_BUFFER,GL_CLAMP_TO_EDGE,GL_COLOR_ATTACHMENT0,GL_COLOR_BUFFER_BIT,
    GL_COMPILE_STATUS,GL_DEPTH_ATTACHMENT,GL_DEPTH_BUFFER_BIT,GL_DEPTH_COMPONENT,GL_DEPTH_COMPONENT24,
    GL_DEPTH_TEST,GL_DRAW_FRAMEBUFFER,GL_DYNAMIC_DRAW,GL_FALSE,GL_FLOAT,GL_FRAGMENT_SHADER,
    GL_FRAMEBUFFER,GL_FRAMEBUFFER_COMPLETE,GL_LEQUAL,GL_LINEAR,GL_LINEAR_MIPMAP_LINEAR,
    GL_NEAREST,GL_NONE,GL_POLYGON_OFFSET_FILL,GL_R8,GL_READ_FRAMEBUFFER,GL_RED,
    GL_RENDERBUFFER,GL_REPEAT,GL_RGB,GL_RGB8,GL_STATIC_DRAW,GL_TEXTURE0,GL_TEXTURE1,
    GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE,
    GL_TEXTURE_MAG_FILTER,GL_TEXTURE_MIN_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,
    GL_TRIANGLES,GL_TRUE,GL_UNSIGNED_BYTE,GL_UNSIGNED_INT,GL_VERTEX_SHADER,GL_PACK_ALIGNMENT,
    glActiveTexture,glBindBuffer,glBindFramebuffer,glBindRenderbuffer,glBindTexture,glBindVertexArray,
    glBlitFramebuffer,glBufferData,glCheckFramebufferStatus,glClear,glClearColor,
    glDisable,glDrawArrays,glDrawBuffer,glEnable,glEnableVertexAttribArray,glFramebufferRenderbuffer,
    glFramebufferTexture2D,glGenBuffers,glGenFramebuffers,glGenRenderbuffers,glGenTextures,
    glGenVertexArrays,glGenerateMipmap,glGetUniformLocation,glPixelStorei,glPolygonOffset,
    glReadBuffer,glReadPixels,glRenderbufferStorage,glRenderbufferStorageMultisample,
    glTexImage2D,glTexParameteri,glUniform1f,glUniform1i,glUniform3f,glUniformMatrix4fv,
    glUseProgram,glVertexAttribPointer,glViewport)
from OpenGL.GL.shaders import compileProgram,compileShader
from PIL import Image
if __package__:
    from .field_mesh import Mesh, landscape, soldier
    from .terrain import ORIGIN, sub, lerp
    from .defilade_style_ai import DT
else:
    from field_mesh import Mesh, landscape, soldier
    from terrain import ORIGIN, sub, lerp
    from defilade_style_ai import DT

VERT = """#version 330 core
layout(location=0) in vec3 pos;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 tint;
layout(location=3) in float material;
out vec3 p;
out vec3 norm;
out vec3 pigment;
flat out int mat;
uniform mat4 vp;
void main(){
    mat=int(material+.5);
    p=pos;
    norm=normalize(normal);
    pigment=tint;
    gl_Position=vp*vec4(pos,1.);
}
"""

FRAG = """#version 330 core
in vec3 p;
in vec3 norm;
in vec3 pigment;
flat in int mat;
out vec4 color;
uniform sampler2DShadow depthMap;
uniform sampler2D noiseTex;
uniform mat4 sunlight;
uniform vec3 sun;
uniform vec3 eye;
uniform float span;
uniform float clock;
uniform vec3 dust;
uniform bool campaign;

float n(vec2 q) {return texture(noiseTex,q/512.).r;}
float fbm(vec2 q) {
    return .55*n(q)+.255*n(q*2.31+5.)+.125*n(q*5.21)+.07*n(q*11.4+13.);
}
float band(float value,float edgeA,float edgeB) {
    float fw=max(.005,fwidth(value)*.58);
    return 1.-smoothstep(edgeA-fw,edgeB+fw,abs(value));
}
float rows(float value) {
    float a=smoothstep(.08,1.9,fwidth(value));
    return (1.-a)*cos(value);
}
vec3 ground(vec2 q) {
    float grain=n(q*20.)-.5;
    float micro=n(q*6.)-.5;
    float coarse=fbm(q*.153)-.5;
    float broad=fbm(q*.036)-.5;
    float patch=fbm(q*.65)-.5;
    float speckle=fbm(q*2.)-.5;
    float irregular=coarse*.74+.24*patch+.15*micro;
    vec2 uv=mat2(.985,.174,-.174,.985)*q;
    vec3 soil=vec3(.696,.567,.386);
    vec3 grass=vec3(.536,.548,.31);
    vec3 hay=vec3(.78,.664,.409);
    vec3 green=vec3(.38,.453,.236);
    float edge=smoothstep(.06,.36,broad+.45*patch+.6*coarse+.1);
    vec3 base=mix(vec3(.68,.628,.393),grass,edge);
    float wheat=band(uv.y+109.+broad*9.,39.,42.)*band(uv.x+57.,133.,139.);
    float farmA=band(uv.x-157.+broad*10.,77.,79.)*band(uv.y+35.,67.,70.);
    float farmB=band(uv.x-332.+broad*8.,93.,96.)*band(uv.y-83.,52.,55.);
    float farmC=band(uv.x+60.,118.,122.)*band(uv.y-118.+broad*6.,47.,49.);
    float farmD=band(uv.x-441.,86.,90.)*band(uv.y+122.+broad*5.,67.,69.);
    base=mix(base,hay+.058*rows(uv.x*6.+.25*patch),wheat);
    base=mix(base,green+.039*rows(uv.y*6.8+irregular)+.018*cos(uv.y*1.5),farmA);
    base=mix(base,vec3(.64,.54,.349)+.041*rows(uv.x*8.4+coarse),farmB);
    base=mix(base,vec3(.54,.568,.297)+.044*rows(uv.x*7.+patch),farmC);
    base=mix(base,vec3(.828,.684,.43)+.06*rows(uv.y*7.),farmD);
    float orchard=band(uv.x-95.,89.,91.)*band(uv.y-119.,37.,39.);
    base=mix(base,green*1.15+.064*rows(uv.y*5.),orchard);
    float crop=wheat+farmA+farmB+farmC+farmD+orchard;
    base+=crop*.034*rows(uv.y*1.1);
    float gravel=smoothstep(.07,.31,patch*.56+coarse*.38-broad+micro*.15);
    base=mix(base,soil,gravel*.77);
    float pathY=q.y-17.+sin(q.x*.02)*6.+2.*sin(q.x*.058);
    float pathX=q.x+111.+.285*q.y+1.8*sin(q.y*.089);
    float pathZ=q.y+.34*(q.x-240.)+sin(q.x*.042)*5.;
    float spur=band(pathX+irregular*.54,1.59,2.9);
    float main=band(pathY+irregular,2.8,5.6);
    float crossroad=band(pathZ+irregular,2.8,5.1)*smoothstep(-11.,50.,q.x);
    vec3 clay=vec3(.803,.696,.514)+.05*patch;
    base=mix(base,clay,clamp(main+spur*.75+crossroad,0.,1.));
    float track=band(abs(pathY+coarse*.36)-1.17,.16,.44)
              +band(abs(pathX+coarse*.25)-.97,.125,.357)*.76
              +band(abs(pathZ+coarse*.23)-1.09,.16,.39)*smoothstep(-11.,50.,q.x);
    base*=1.-track*(.103+patch*.16);
    base-=vec3(.088,.055,.049)*band(pathY+irregular,0.,.63)*(.42+coarse);
    float asphalt=band(q.x-301.+sin(q.y*.015)*33.,3.,3.29);
    float verge=band(q.x-301.+sin(q.y*.015)*33.+coarse,4.2,5.95);
    base=mix(base,clay*.9,verge);
    base=mix(base,vec3(.421,.396,.327),asphalt);
    base+=.085*grain+.061*micro+.097*speckle+.127*patch+.178*coarse+.139*broad;
    float clump=smoothstep(.07,.26,patch+.45*micro+coarse*.6-.1*grain);
    base*=1.-.149*clump*(1.-max(main,spur));
    if (campaign) {
        float hedgerow=max(band(uv.y-84.+coarse*3.,.74,2.3),band(uv.y+48.+coarse,1.1,2.3));
        float fallow=band(q.x+68.+broad*11.,76.,85.)*band(q.y-119.+coarse*10.,36.,42.);
        vec3 meadow=vec3(.425,.493,.289)+.14*coarse+.18*patch+.14*broad+.10*grain;
        base=mix(base,meadow+.023*rows(uv.x*4.5),.92*fallow);
        base=mix(base,vec3(.419,.456,.244)+.16*patch,.81*hedgerow*(1.-main));
        float narrow=q.y-107.+9.*sin(.03*q.x)+.038*q.x;
        float trail=band(abs(narrow+.36*irregular)-.95,.16,.53);
        float track2=band(narrow+irregular*.95,1.5,3.35);
        base=mix(base,clay*.87+irregular*.21,track2*.45+trail*.43);
        base=mix(base,meadow*1.07,.22*(1.-max(main,crossroad)));
        base+=vec3(.05,.059,.044)*broad+.05*coarse;
        base*=vec3(.90,.949,1.01);
    }
    return base;
}

float shade(vec3 N) {
    vec3 uv=(sunlight*vec4(p,1.)).xyz*.5+.5;
    if(any(greaterThan(abs(uv.xy-.5),vec2(.4995))))return 1.;
    float bias=.000017+.000043*(1.-max(dot(N,sun),0.));
    float r=1.15/float(textureSize(depthMap,0).x);
    float a=texture(depthMap,vec3(uv.xy+vec2(-.6,-.4)*r,uv.z-bias));
    float b=texture(depthMap,vec3(uv.xy+vec2(.4,-.6)*r,uv.z-bias));
    float c=texture(depthMap,vec3(uv.xy+vec2(.6,.4)*r,uv.z-bias));
    float d=texture(depthMap,vec3(uv.xy+vec2(-.4,.6)*r,uv.z-bias));
    return (a+b+c+d)*.25;
}
void main() {
    vec3 N=normalize(norm);
    if(!gl_FrontFacing && mat!=2)N*=-1.;
    vec3 albedo=pigment;
    if(mat==2) {
        albedo=ground(p.xy);
        N=normalize(N+vec3(n(p.xy*2.)-.5,n(p.xy*2.1)-.5,0.)*.175);
    } else if(mat==1) {
        vec2 coords=p.xy+vec2(.6,1.)*p.z;
        float grit=n(coords*14.)-.5;
        float coarse=fbm(coords*2.)-.5;
        albedo*=1.+.107*grit+.19*coarse;
        if(p.z<.29) albedo*=.77+p.z*.79;
    } else if(mat==3) {
        albedo*=1.+.15*(n(p.xy*5.)-.5);
    } else if(mat==5) {
        albedo*=1.+.18*(n((p.xy+p.z)*21.)-.5);
    }
    float sunAmount=max(0.,dot(N,sun));
    float visibility=shade(N);
    vec3 sky=mix(vec3(.49,.425,.37),vec3(.61,.665,.749),.5+.5*N.z);
    float cloud=smoothstep(.33,.74,fbm(p.xy*.0103+clock*.0014));
    vec3 direct=vec3(1.0,.903,.75)*(.84-.22*cloud)*(.22+.78*sunAmount);
    vec3 light=sky*.836+direct*visibility;
    vec3 col=albedo*light;
    if(mat==3)col*=.91+.10*max(0.,N.z);
    if(mat==5)col*=1.22;
    float sparkle=pow(max(0.,dot(reflect(-sun,N),eye)),22.);
    col+=.052*sparkle*visibility;
    if(mat==2 && dust.z>0.){
        float radius=length(p.xy-dust.xy);
        col*=1.-.24*exp(-radius*.28)*dust.z;
    }
    float mist=clamp((span-35.)*.00020,0.,.19);
    col=mix(col,vec3(.814,.815,.758),mist*.67);
    col=(col-.43)*1.083+.43;
    if(campaign) {
        col=mix(col,vec3(dot(col,vec3(.253,.644,.103))),.12);
        col+=vec3(-.015,.009,.036)*(1.-smoothstep(.08,.55,col.r));
        if(mat==5) col*=1.11;
    }
    color=vec4(col,1.);
}
"""

DEPTH_VERT="""#version 330 core
layout(location=0) in vec3 pos;
uniform mat4 vp;
void main(){gl_Position=vp*vec4(pos,1.);}
"""
DEPTH_FRAG="""#version 330 core
void main(){}
"""


@dataclass
class Camera:
    x: float
    y: float
    span: float
    azimuth: float
    elevation: float
    height: float = .42

    def axes(self):
        t,e=radians(self.azimuth),radians(self.elevation)
        return np.array(((cos(t),sin(t),0.),(-sin(t)*sin(e),cos(t)*sin(e),cos(e)),
                         (sin(t)*cos(e),-cos(t)*cos(e),sin(e))),dtype='f')

    def matrix(self,aspect=16/9):
        v=np.eye(4,dtype='f')
        v[:3,:3]=self.axes()*np.array([[2/self.span],[2*aspect/self.span],[-1./1200.]])
        v[:3,3]=-v[:3,:3]@np.array((self.x,self.y,self.height))
        return v

    def project(self,pt,z=0.,w=1920,h=1080):
        x,y=sub(pt,ORIGIN)
        a,b=(x-self.x),(y-self.y)
        t,e=radians(self.azimuth),radians(self.elevation)
        k=w/self.span
        return w*.5+k*(a*cos(t)+b*sin(t)),h*.5-k*((-sin(t)*a+cos(t)*b)*sin(e)+(z-self.height)*cos(e))

    def __add__(self,other):
        return Camera(*(a+b for a,b in zip(vars(self).values(),vars(other).values())))

    def __mul__(self,t):
        return Camera(*(a*t for a in vars(self).values()))


def interpolate(clip,tick):
    ix=min(floor(tick),clip.ticks-1)
    f,g=clip.frames[ix:ix+2]
    a=tick-ix
    states={}
    for uid in clip.units:
        u,v=f["units"][uid],g["units"][uid]
        current=dict(u if a<1. else v)
        current["pos"]=lerp(u["pos"],v["pos"],a)
        current["moving"]=u["pos"]!=v["pos"]
        current["step"]=u["walk"]*(1.-a)+v["walk"]*a
        f1,f2=u["face"],v["face"]
        h1,h2=atan2(f1[1],f1[0]),atan2(f2[1],f2[0])
        current["heading"]=h1+((h2-h1+pi)%(2*pi)-pi)*min(1.,a*2.)
        if current["moving"] and not u["down"]:
            current["action"]=v["action"] if not v["down"] else u["action"]
        states[uid]=current
    sample=clip.frames[min(int(tick),clip.ticks)]
    for squad in sample["squads"].values():
        job=squad["rescue"]
        if not job:
            continue
        a,b=states[job["helper"]],states[job["casualty"]]
        if job["stage"] in ("救护","拖带"):
            dx,dy=sub(b["pos"],a["pos"])
            a["heading"]=atan2(dy,dx)
            b["heading"]=atan2(-dy,-dx)
            a["helping"]=True
            if job["stage"]=="拖带":
                b["towed"]=a["towing"]=True
    for ev in clip.matching("secured"):
        if tick>=ev.tick and states[ev.target]["safe"]:
            r=clip.frames[ev.tick]["units"]
            dx,dy=sub(r[ev.actor]["pos"],r[ev.target]["pos"])
            states[ev.target]["heading"]=atan2(dy,dx)
    return states


def program(vs,fs):
    return compileProgram(compileShader(vs,GL_VERTEX_SHADER),compileShader(fs,GL_FRAGMENT_SHADER),
                          validate=False)


class Buffer:
    def __init__(self,data=None):
        self.vao = glGenVertexArrays(1)
        self.vbo = glGenBuffers(1)
        glBindVertexArray(self.vao)
        glBindBuffer(GL_ARRAY_BUFFER,self.vbo)
        for i,offset in enumerate((0,12,24,36)):
            glEnableVertexAttribArray(i)
            glVertexAttribPointer(i,3 if i<3 else 1,GL_FLOAT,GL_FALSE,40,c_void_p(offset))
        if data is not None:
            self.fill(data,GL_STATIC_DRAW)

    def fill(self,data,kind=GL_DYNAMIC_DRAW):
        self.count=len(data)
        if self.count:
            glBindBuffer(GL_ARRAY_BUFFER,self.vbo)
            glBufferData(GL_ARRAY_BUFFER,data.nbytes,data,kind)

    def draw(self):
        if self.count:
            glBindVertexArray(self.vao)
            glDrawArrays(GL_TRIANGLES,0,self.count)


def target(w,h,samples):
    fbo=glGenFramebuffers(1)
    glBindFramebuffer(GL_FRAMEBUFFER,fbo)
    for kind,dtype in [(GL_COLOR_ATTACHMENT0,GL_RGB8),(GL_DEPTH_ATTACHMENT,GL_DEPTH_COMPONENT24)]:
        rb=glGenRenderbuffers(1)
        glBindRenderbuffer(GL_RENDERBUFFER,rb)
        if samples>1:
            glRenderbufferStorageMultisample(GL_RENDERBUFFER,samples,dtype,w,h)
        else:
            glRenderbufferStorage(GL_RENDERBUFFER,dtype,w,h)
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,kind,GL_RENDERBUFFER,rb)
    if glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE:
        raise RuntimeError("Unavailable off-screen colour buffer")
    return fbo


def texture(depth=False,size=4096):
    tex=glGenTextures(1)
    glBindTexture(GL_TEXTURE_2D,tex)
    for axis in (GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T):
        glTexParameteri(GL_TEXTURE_2D,axis,GL_CLAMP_TO_EDGE if depth else GL_REPEAT)
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR)
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR if depth else GL_LINEAR_MIPMAP_LINEAR)
    if depth:
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,size,size,0,GL_DEPTH_COMPONENT,
                     GL_UNSIGNED_INT,None)
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE)
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL)
    else:
        noise=np.random.default_rng(550).integers(0,256,(512,512),dtype=np.uint8)
        glTexImage2D(GL_TEXTURE_2D,0,GL_R8,512,512,0,GL_RED,GL_UNSIGNED_BYTE,noise)
        glGenerateMipmap(GL_TEXTURE_2D)
    return tex


class Scene:
    def __init__(self,clip,w=1920,h=1080,samples=4,size=4096):
        self.clip=clip
        self.multi=hasattr(clip,"maneuvers")
        self.w,self.h,self.size=w,h,size
        if not glfw.init():
            raise RuntimeError("An OpenGL 3.3 context is required to render the replay")
        glfw.window_hint(glfw.VISIBLE,glfw.FALSE)
        glfw.window_hint(glfw.CONTEXT_VERSION_MAJOR,3)
        glfw.window_hint(glfw.CONTEXT_VERSION_MINOR,3)
        self.win=glfw.create_window(32,32,"replay-offscreen",None,None)
        if not self.win:
            raise RuntimeError("No OpenGL 3.3 driver")
        glfw.make_context_current(self.win)
        self.depth=program(DEPTH_VERT,DEPTH_FRAG)
        self.prog=program(VERT,FRAG)
        self.canvas=target(w,h,samples)
        self.out=target(w,h,1)
        self.shadow=glGenFramebuffers(1)
        glBindFramebuffer(GL_FRAMEBUFFER,self.shadow)
        self.tex=texture(True,size)
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,self.tex,0)
        glDrawBuffer(GL_NONE)
        glReadBuffer(GL_NONE)
        if glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE:
            raise RuntimeError("Unavailable depth map")
        self.noise=texture()
        glEnable(GL_DEPTH_TEST)
        glPixelStorei(GL_PACK_ALIGNMENT,1)
        self.static,self.rubble,self.grass=map(Buffer,landscape(clip))
        self.people=Buffer()
        self.down={e.target:e.tick for e in clip.matching("down")}
        self.shots=clip.matching("fire")
        self.shot_ticks={uid:[e.tick for e in self.shots if e.actor==uid] for uid in clip.units}
        self.where={name:glGetUniformLocation(self.prog,name) for name in
                    ["vp","sunlight","sun","eye","span","clock","depthMap","noiseTex","dust"]}
        self.depth_loc=glGetUniformLocation(self.depth,"vp")

    def close(self):
        glfw.destroy_window(self.win)
        glfw.terminate()

    def draw(self,camera,tick,units=None):
        t=tick*DT
        if units is None:
            units=interpolate(self.clip,tick)
        actors=Mesh()
        for uid,u in units.items():
            xx,yy=camera.project(u["pos"])
            if not (-220<xx<2140 and -220<yy<1300):
                continue
            fire_time=min((abs(tick-k) for k in self.shot_ticks[uid]),default=1000.)
            soldier(actors,sub(u["pos"],ORIGIN),u["heading"],"重" in uid,uid.startswith("蓝"),
                    u["action"],u["moving"],u["step"],t,detailed=camera.span<65,
                    patient=u["down"],dragging=u.get("towing",False) or u.get("towed",False),
                    aid=u.get("helping",False) and not u.get("towing"),
                    fire=any(0<=tick-k<.22 for k in self.shot_ticks[uid]),
                    down_age=t-self.down.get(uid,-9999)*DT,
                    battle=self.multi,raised=max(0.,min(1.,2.3-fire_time*1.45)))
        self.people.fill(actors.finish())
        glViewport(0,0,self.size,self.size)
        glUseProgram(self.depth)
        glBindFramebuffer(GL_FRAMEBUFFER,self.shadow)
        glClear(GL_DEPTH_BUFFER_BIT)
        glEnable(GL_POLYGON_OFFSET_FILL)
        glPolygonOffset(1.5,1.5)
        # Fix the shadow camera between cuts to keep distant shadows stable.
        if self.multi:
            # Anchor light space in world coordinates for the two fronts.
            if camera.span>450:
                light=Camera(160,0,1250,-126,38,0)
            else:
                step=80 if camera.span<50 else 245
                light=Camera(round(camera.x/step)*step,round(camera.y/step)*step,
                             169 if step==80 else 600,-126,38,0)
        elif camera.span<50:
            light=Camera(-120,-43,106,-126,42,0)
        elif camera.span<242:
            light=Camera(-118,-5,305,-126,42,0)
        else:
            light=Camera(176,0,1240,-126,42,0)
        light_vp=light.matrix(1.)
        glUniformMatrix4fv(self.depth_loc,1,GL_TRUE,light_vp)
        has_rubble="倒塌的门楼" in self.clip.frames[int(tick)]["obstacles"]
        self.static.draw()
        if has_rubble:
            self.rubble.draw()
        self.people.draw()
        glDisable(GL_POLYGON_OFFSET_FILL)
        glBindFramebuffer(GL_FRAMEBUFFER,self.canvas)
        glViewport(0,0,self.w,self.h)
        glClearColor(.53,.59,.45,1.)
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT)
        glUseProgram(self.prog)
        loc=self.where
        glUniformMatrix4fv(loc["vp"],1,GL_TRUE,camera.matrix(self.w/self.h))
        glUniformMatrix4fv(loc["sunlight"],1,GL_TRUE,light_vp)
        glUniform3f(loc["sun"],*light.axes()[2])
        glUniform3f(loc["eye"],*camera.axes()[2])
        glUniform1f(loc["clock"],t)
        if "campaign" not in loc:
            loc["campaign"]=glGetUniformLocation(self.prog,"campaign")
        glUniform1i(loc["campaign"],int(self.multi))
        glUniform1f(loc["span"],camera.span)
        glUniform3f(loc["dust"],-94,-20,float(has_rubble))
        glActiveTexture(GL_TEXTURE0)
        glBindTexture(GL_TEXTURE_2D,self.tex)
        glUniform1i(loc["depthMap"],0)
        glActiveTexture(GL_TEXTURE1)
        glBindTexture(GL_TEXTURE_2D,self.noise)
        glUniform1i(loc["noiseTex"],1)
        self.static.draw()
        if has_rubble:
            self.rubble.draw()
        if camera.span<242:
            self.grass.draw()
        self.people.draw()
        glBindFramebuffer(GL_READ_FRAMEBUFFER,self.canvas)
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,self.out)
        glBlitFramebuffer(0,0,self.w,self.h,0,0,self.w,self.h,GL_COLOR_BUFFER_BIT,GL_NEAREST)
        glBindFramebuffer(GL_READ_FRAMEBUFFER,self.out)
        raw=glReadPixels(0,0,self.w,self.h,GL_RGB,GL_UNSIGNED_BYTE)
        return Image.frombytes("RGB",(self.w,self.h),raw,"raw","RGB",0,-1)
