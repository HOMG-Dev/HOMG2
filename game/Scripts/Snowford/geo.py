"""Offline mesh authoring. All distances in metres, +X east, +Y south, +Z up."""
from math import sin, cos, pi, radians, hypot, sqrt, atan2, degrees
import json
from pathlib import Path
from functools import lru_cache
from collections import defaultdict
import numpy as np
from scans import OUT, ROOT

WHITE=(255,255,255)
SNOW=(237,239,242)
DEFAULT_LIGHT=dict(elevation=23,bearing=218,sun=10.8,sky=2.18,ev=.69,fog=.0046)
def mul(a,f): return tuple(max(0,min(255,round(v*f))) for v in a)
def lerp(a,b,t): return tuple(x+(y-x)*t for x,y in zip(a,b))
def sub(a,b): return a[0]-b[0],a[1]-b[1],a[2]-b[2]
def add(a,b): return a[0]+b[0],a[1]+b[1],a[2]+b[2]
def times(a,s): return a[0]*s,a[1]*s,a[2]*s
def cross(a,b): return a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]
def length(v): return sqrt(v[0]**2+v[1]**2+v[2]**2)
def unit(v): return times(v,1/max(1e-9,length(v)))
def rz(a,x,y): return x*cos(a)-y*sin(a), y*cos(a)+x*sin(a)
def transform(pos,yaw=0,scale=1,pitch=0,roll=0):
    if np.isscalar(scale): scale=(scale,)*3
    return [*pos,yaw,*scale,pitch,roll]

def write_mesh(key,p,n,uv,colors,faces,macro=None):
    dt=np.dtype([('p','<f4',3),('n','<f4',3),('uv','<f4',2),('macro','<f4',2),('c','u1',4)])
    a=np.empty(len(p),dt)
    a['p']=p
    a['n']=n
    a['uv']=uv
    a['macro']=0 if macro is None else macro
    a['c'][:,:3]=colors
    a['c'][:,3]=255
    assert np.all(np.isfinite(a['p'])) and np.all(np.sum(a['n']**2,axis=1)>.95),key
    faces=np.asarray(faces,dtype='<u4')
    assert faces.shape[1]==4 and np.max(faces[:,:3])<len(p)
    with open(OUT/(key+'.mesh'),'wb') as f:
        a.tofile(f)
        faces.tofile(f)

class Level:
    def __init__(self):
        OUT.mkdir(parents=True,exist_ok=True)
        self.data=dict(light=DEFAULT_LIGHT.copy(),meshes=[],actors=[],textures=[],materials=[],views=[])
        self.keys=set()
        self.mats={}
        self.textures=set()
        self.placed=defaultdict(list)
        self.views=self.data['views']
    def texture(self,key,img,normal=False):
        if key in self.textures: return
        self.textures.add(key)
        h,w=img.shape[:2]
        a=np.empty((h,w,4),np.uint8)
        a[:,:,:3]=np.clip(img[:,:,2::-1],0,255)
        a[:,:,3]=img[:,:,3] if img.shape[2]==4 else 255
        a.tofile(OUT/(key+'.bgra'))
        self.data['textures'].append(dict(key=key,normal=normal,w=w,h=h))
    def mat(self,key,color=None,normal=None,rough=.8,mask=False,two=False,instanced=False,macro=None,glow=None):
        d=dict(key=key,rough=rough,mask=mask,two=two,instanced=instanced)
        for k,v in dict(color=color,normal=normal,macro=macro,glow=glow).items():
            if v is not None: d[k]=v
        self.data["materials"].append(d)
        self.mats[key]=d
    def mesh(self,key,group,materials,p,n,uv,colors,faces,macro=None,collision=False,df=0,rt=False,nanite=False,shadow=True):
        assert key not in self.keys and len(p)>0 and len(faces)>0,key
        self.keys.add(key)
        write_mesh(key,p,n,uv,colors,faces,macro)
        self.data['meshes'].append(dict(key=key,group=group,materials=materials,nv=len(p),nt=len(faces),atlas=macro is not None,
            collision=collision,df=df,rt=rt,nanite=nanite,shadow=shadow))
    def place(self,key,folder,pos=(0,0,0),yaw=0,scale=1,label=None,tag=None,cull=0,pitch=0,roll=0):
        item=dict(mesh=key,label=label or key,folder=folder,transforms=[transform(pos,yaw,scale,pitch,roll)],instance=False,cull=cull)
        if tag: item['tag']=tag
        self.data["actors"].append(item)
    def instance(self,key,folder,pos,yaw=0,scale=1,cull=0,pitch=0,roll=0):
        self.placed[key,folder,cull].append(transform(pos,yaw,scale,pitch,roll))
    def view(self,i,name,focus,radius,yaw,angle,fov=40,storey=0,editor=None):
        self.views.append(dict(id=i,name=str(i)+"  "+name,focus=focus,radius=radius,yaw=yaw,angle=angle,
            fov=fov,storey=storey,editor=editor or round(radius*np.tan(np.radians(fov*.5))*1.2,3)))
    def finish(self):
        inst=set()
        for (key,folder,cull),ts in self.placed.items():
            self.data['actors'].append(dict(mesh=key,label=key+"  x"+str(len(ts)),folder=folder,
                transforms=ts,instance=True,cull=cull))
            inst.add(key)
        for d in self.data['meshes']:
            for m in d['materials']:
                assert m in self.mats,(m,d['key'])
                if d['key'] in inst:self.mats[m]['instanced']=True
        for a in self.data['actors']: assert a['mesh'] in self.keys,a['mesh']
        for m in self.mats.values():
            for k in ('color','normal','macro'):
                if k in m: assert m[k] in self.textures,m[k]
        text=json.dumps(self.data,separators=(',',':'),default=lambda a:a.item(),allow_nan=False)
        (OUT/'level.json').write_text(text)
        print({k:len(v) for k,v in self.data.items()},'tris',sum(m['nt'] for m in self.data['meshes']),
            'placements',sum(len(i['transforms']) for i in self.data['actors']),flush=True)

@lru_cache(None)
def circle(n): return [(cos(i*2*pi/n),sin(i*2*pi/n)) for i in range(n)]

class Mesh:
    def __init__(self):
        self.p=[];self.n=[];self.uv=[];self.c=[];self.f=[];self.mats={}
    def save(self,l,key,group="Village",**kwargs):
        l.mesh(key,group,list(self.mats),self.p,self.n,self.uv,self.c,self.f,**kwargs)
    def face(self,pts,mat="Paint",c=WHITE,scale=2.,uv=None,n=None,cs=None,offset=(0,0)):
        # Points in right-handed winding. Import flips index order for Unreal.
        s=len(self.p)
        if n is None:
            n=unit(cross(sub(pts[1],pts[0]),sub(pts[2],pts[0])))
            if length(n)<.9:return
        if uv is None:
            w=length(sub(pts[1],pts[0]))/scale
            h=length(sub(pts[-1],pts[0]))/scale
            u,v=offset
            uv=((u,v+h),(u+w,v+h),(u+w,v),(u,v)) if len(pts)==4 else ((u,v+h),(u+w,v+h),(u+w/2,v))
        m=self.mats.setdefault(mat,len(self.mats))
        self.p.extend(pts)
        self.n.extend([n]*len(pts))
        self.uv.extend(uv)
        self.c.extend(cs or [c]*len(pts))
        self.f.append((s,s+1,s+2,m))
        if len(pts)==4:self.f.append((s,s+2,s+3,m))
    def box(self,x,y,z,w,d,h,mat="Paint",c=WHITE,scale=2.,a=0.,cap=None,shade=False,offset=(0,0),bottom=True):
        """Centre coordinates. Positive local Y is the front facade. 'a' is a rotation in radians."""
        cs,sn=cos(a),sin(a)
        b=[(x+cs*i-sn*j,y+sn*i+cs*j,z-h*.5) for i,j in ((-w*.5,-d*.5),(w*.5,-d*.5),(w*.5,d*.5),(-w*.5,d*.5))]
        t=[(p[0],p[1],p[2]+h) for p in b]
        colors=[mul(c,.76),mul(c,.76),c,c] if shade else None
        for i in range(4):
            j=(i+1)%4
            self.face((b[i],b[j],t[j],t[i]),mat,c,scale,cs=colors,offset=offset)
        self.face(t,mat if cap is None else cap[0],c if cap is None else cap[1],scale,offset=offset)
        if bottom:self.face(b[::-1],mat,c,scale)
    def beam(self,p,q,w,h=None,mat="Paint",c=WHITE,scale=2.,cap=None):
        axis=unit(sub(q,p)); h=h or w
        if abs(axis[2])>.9999: v=(1.,0.,0.)
        else:v=unit(cross((0,0,1),axis))
        z=times(cross(axis,v),h*.5);v=times(v,w*.5)
        b=(sub(sub(p,v),z),sub(add(p,v),z),add(add(p,v),z),add(sub(p,v),z))
        t=[add(k,sub(q,p)) for k in b]
        for i in range(4):
            j=(i+1)%4
            cm,cc=(mat,c) if i!=2 or cap is None else cap
            self.face((b[j],t[j],t[i],b[i]),cm,cc,scale)
        self.face(t,mat,c,scale);self.face(b[::-1],mat,c,scale)
    def tube(self,p,q,r,r2=None,mat='Paint',c=WHITE,sides=7,closed=True,scale=2.,snow=0):
        delta=sub(q,p); l=length(delta)
        if l<.0001:return
        axis=times(delta,1/l)
        v=(1.,0.,0.) if abs(axis[2])>.9999 else unit(cross((0,0,1),axis))
        z=cross(axis,v)
        if r2 is None:r2=r
        ring=[add(times(v,x),times(z,y)) for x,y in circle(sides)]
        bot=[add(p,times(k,r)) for k in ring]
        top=[add(q,times(k,r2)) for k in ring]
        for i in range(sides):
            j=(i+1)%sides
            coat=snow and (ring[i][2]+ring[j][2])*.5>snow
            u=i*2*pi*r/(scale*sides);u2=(i+1)*2*pi*r/(scale*sides)
            self.face((bot[i],bot[j],top[j],top[i]),mat if not coat else "Paint",c if not coat else SNOW,
                uv=((u,l/scale),(u2,l/scale),(u2,0),(u,0)))
        if closed:
            for i in range(1,sides-1):
                self.face((bot[0],bot[i+1],bot[i]),mat,c)
                self.face((top[0],top[i],top[i+1]),mat,c)
    def grid(self,P,mat,uv,colors=WHITE,flip=False):
        """Regular row, column grid with smooth shading."""
        p=np.asarray(P,float)
        x=np.gradient(p,axis=1);y=np.gradient(p,axis=0)
        n=np.cross(x,y)
        if flip:n*=-1
        n/=np.maximum(.00001,np.linalg.norm(n,axis=2))[:,:,None]
        m=self.mats.setdefault(mat,len(self.mats))
        h,w=p.shape[:2]
        i=np.arange(h*w).reshape(h,w)[:-1,:-1].reshape(-1)+len(self.p)
        k=np.full_like(i,m)
        f=np.vstack((np.stack((i,i+1,i+w+1,k),1),np.stack((i,i+w+1,i+w,k),1)))
        if flip:f[:,[1,2]]=f[:,[2,1]]
        self.p.extend(p.reshape(-1,3).tolist())
        self.n.extend(n.reshape(-1,3).tolist())
        self.uv.extend(np.asarray(uv).reshape(-1,2).tolist())
        self.c.extend(np.broadcast_to(colors,p.shape).reshape(-1,3).tolist())
        self.f.extend(f.tolist())
