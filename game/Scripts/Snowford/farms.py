"""Harvest details and distant, non-colliding hills beyond the playable two kilometres."""
import cv2
import random
import numpy as np
from shapely import contains_xy,prepare,union_all
from geo import *
from buildings import INK
from surfaces import read, tone, pbr, noise, mix, fbm, smooth, clamp, u8, relief

def outskirts(l,s):
    # 1:1 edge samples, reduced density towards the horizon. Keeps the free camera out of a sky void.
    m=Mesh()
    r=np.random.default_rng(514)
    for k in range(4):
        u,v=np.meshgrid(np.linspace(-1000,1000,501),np.r_[0,2,6,np.arange(12,620,12),np.arange(640,1820,39),1940,2200,2500,2820,3200])
        xx=u*(1+v/1000);yy=-1000-v
        c,sn=round(cos(k*pi/2)),round(sin(k*pi/2))
        x=xx*c-yy*sn;y=xx*sn+yy*c
        z=s.z(x,y)
        # Fall off along the four corners to avoid a visible seam.
        far=43+13*np.sin(x*.008+y*.004)+12*np.sin(y*.009-x*.003)
        far+=11*np.cos(x*.027-.014*y)+7*np.sin(y*.036)
        far+=np.maximum(0,v-270)*(.124+.035*np.sin(y*.002+x*.005))
        z=z*(1-smooth(v/470))+far*smooth(v/470)
        shade=clamp(.86+np.cos(x*.014+y*.009)*.035+np.sin(y*.023)*.031+noise(x.shape,9,4,g=r)*.046)
        col=u8(np.float32((199,210,220))*shade[:,:,None])
        m.grid(np.dstack((x,y,z)),"Hills",np.stack((x,y),axis=2)/359,col,flip=True)
    pbr(l,'Hills',tone(read('snow_field_aerial'),(211,218,222),.93),rough=.98)
    m.save(l,"Horizon","Farmland",shadow=False)
    l.place("Horizon","12 Backdrop")
def crops(l,s):
    r=random.Random(637)
    g=np.random.default_rng(458)
    straw=read('withered_grass')
    pbr(l,'Hay',tone(straw,(159,133,86),1.06),read('withered_grass',norm=True),.86)
    m=Mesh()
    for j,(x,y,z) in enumerate([(-.724,0,.728),(.724,.04,.722),(0,0,1.976)]):
        m.tube((x,y-.734,z),(x,y+.734,z),.731,.731,'Hay',WHITE,14,True,1.)
        for u in (-.46,.46):
            m.tube((x,y+u-.024,z),(x,y+u+.024,z),.744,mat='Paint',c=(92,78,53),sides=14,closed=False)
        for i in range(9):
            a=(i-4.5)*.265;b=a+.265
            pt=lambda angle,t:(x+.756*sin(angle),y+t*.747,z+.776*cos(angle))
            m.face((pt(a,-1),pt(b,-1),pt(b,1),pt(a,1)),"Powder")
    m.save(l,'Rounds','Farmland',rt=True,df=.41,collision=True)
    # Hay bales have their own seed; the planting density cannot move them.
    clear=s.occupied.buffer(3.)
    prepare(clear)
    for poly,ang,kind in s.fields:
        if kind not in (1,2,4) or r.random()>.56:continue
        cx,cy=poly.centroid.coords[0]
        for j in range(r.randint(1,3)):
            p=cx+(j-1)*3.46*cos(ang),cy+(j-1)*3.46*sin(ang)
            if contains_xy(poly,*p) and not contains_xy(clear,*p):
                l.place('Rounds','13 Harvest/Hay',(*p,s.z(*p)-.088),degrees(ang),cull=610)
    for j in (0,1):
        m=Mesh()
        for x in (-1.46,1.46):
            m.box(x,0,.491,.142,.147,1.531,'Timber',cap=("Powder",WHITE))
        for h in (.401,1.04):
            m.box(0,0,h,2.92,.091,.162,'Timber',cap=('Paint',SNOW))
        if j==1:m.beam((-1.46,.074,.401),(1.46,.074,1.04),.064,.083,'Timber')
        m.save(l,f'SplitRail{j}','Farmland')
    from valley import interp,distance
    for line in s.fieldedges[::4]:
        length=distance(line)[-1]
        pts=interp(line,np.arange(.0,min(127.,length),2.92))
        for i,(a,b) in enumerate(zip(pts,pts[1:])):
            if r.random()<.06:continue
            p=(a+b)*.5
            yaw=degrees(atan2(*(b-a)[::-1]))
            z=s.z(*p)
            pitch=degrees(atan2(s.z(*b)-s.z(*a),2.92))
            l.instance(f'SplitRail{int(i%7==0)}','13 Harvest/Fencing',(*p,z),yaw,pitch=pitch,cull=456)

def hamlets(l,s):
    # An original wind pump, open timber barn and galvanized grain bins.
    m=Mesh()
    for x in (-6.,-2.,2.,6.):
        for y in (-3.2,3.2):
            m.box(x,y,1.915,.272,.256,4.65,'Timber')
            m.beam((x,y,3.24),(x,y*.64,4.12),.137,.198,'Timber')
            m.beam((x,y,4.1),(x,0,6.18),.146,.273,'Timber')
        m.beam((x,-3.31,4.125),(x,3.31,4.125),.211,.276,'Timber')
    m.box(0,-3.201,1.87,12.2,.153,4.34,'Cladding',(145,103,81))
    for f in (-1,1):
        m.box(f*6.137,0,1.81,.149,6.37,4.4,'Timber')
        m.face([(6.206*f,-3.18*f,4),(6.206*f,3.18*f,4),(6.206*f,0,6.227)],'Cladding',(136,109,88))
        m.face([(-f*6.51,-3.77*f,3.975),(f*6.51,-3.77*f,3.975),(f*6.51,0,6.38),(-f*6.51,0,6.38)],
               'Oxide',uv=((0,1),(2,1),(2,0),(0,0)))
        m.box(0,f*3.746,3.966,13.01,.123,.175,'Timber',cap=("Powder",WHITE))
    m.box(0,0,-.2,12.62,7.19,.635,"Sill")
    m.save(l,'HayBarn','Farmland',rt=True,df=.96,collision=True)
    m=Mesh()
    for k in range(2):
        x=k*6.48
        m.tube((x,0,-.85),(x,0,.52),2.94,mat='Sill',sides=24)
        m.tube((x,0,.49),(x,0,8.34),2.66,mat='Zinc',sides=32)
        for i in range(17):
            z=.61+i*.477
            m.tube((x,0,z),(x,0,z+.049),2.7,mat="Iron",c=(113,119,117),sides=32,closed=False)
        m.tube((x,0,8.32),(x,0,9.735),2.866,.357,'Powder',WHITE,sides=32)
        m.tube((x,0,9.735),(x,0,10.31),.343,.315,'Zinc',sides=12)
        for f in (-1,1):m.box(x+f*.297,2.864,4.31,.039,.055,8.21,'Iron',INK)
        for i in range(24):m.box(x,2.85,.321+i*.343,.681,.047,.038,'Zinc')
    m.save(l,'GrainStore','Farmland',rt=True,df=1,collision=True)
    from valley import curve, ribbon
    from shapely import Point, LineString
    access=[]
    for x,y,yaw in [(-281.,121.,-34),(312,139,-7),(-83,324,-91),(722,-307,84),(-785,468,89),(66,-405,6)]:
        z=s.z(x,y)
        l.place("HayBarn","13 Harvest/Farmyards",(x,y,z-.09),yaw)
        for j in (-1,0,1):
            px,py=rz(radians(yaw),j*3.43,-.243)
            l.place("Rounds","13 Harvest/Farmyards",(x+px,y+py,z+.03),yaw)
        if x in (312,722,66):
            u,v=rz(radians(yaw),11.,.61)
            l.place("GrainStore","13 Harvest/Farmyards",(x+u,y+v,s.z(x+u,y+v)),yaw)
        from village import rect
        s.blocks.append(rect(x,y,yaw,14.4,8.8))
        if x in (312,722,66):
            s.blocks.append(rect(x+u+3.24,y+v,yaw,13.05,7.2))
        def xy(a,b):
            u,v=rz(radians(yaw),a,b)
            return x+u,y+v
        nearest=min([LineString(a) for a in [s.county]+s.tracks],key=Point(x,y).distance)
        dest=nearest.interpolate(nearest.project(Point(*xy(5.4,20)))).coords[0]
        lane=curve([xy(-.65,3.15),xy(.3,8.4),xy(4.87,16.47),dest],.92)
        label='Access'+str(len(access))
        rm=ribbon(s,lane,4.514,'Track',2)
        rm.save(l,label,'Farmland',collision=True,rt=True)
        l.place(label,'13 Harvest/Farmyards',tag='SF_Ground')
        access.append(LineString(lane).buffer(2.6))
        s.paths.append((lane,6.4))
        s.paths.append((np.array([xy(-6,5.78),xy(19.4,5.83)]),5.95))
        for j in range(6):
            p=xy(-12.2+j*2.92,-6.5)
            l.instance('SplitRail0','13 Harvest/Fencing',(*p,s.z(*p)),yaw,cull=433)
        for j in range(2):
            p=xy(-9.8,2.4+j*3.39)
            l.place('Rounds','13 Harvest/Farmyards',(*p,s.z(*p)-.09),yaw+84,cull=630)
        for j,kind in enumerate(('Crates','Tubs','Cord')):
            p=xy(5.6+j*1.82,4.35)
            l.place(kind,'13 Harvest/Farmyards',(*p,s.z(*p)),yaw+11*j,cull=425)
    s.occupied=union_all([s.occupied]+[b.buffer(.6) for b in s.blocks[-9:]])
    s.roadshape=s.roadshape.union(union_all(access))

def build(l,s):
    outskirts(l,s)
    hamlets(l,s)
    crops(l,s)
