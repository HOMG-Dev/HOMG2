"""Volumetric winter cereal, grass and reed geometry.

All LODs use opaque closed cross sections. Centre lines and colours are shared
between LODs so the field keeps its silhouette when the camera moves.
"""
from math import sin,cos,pi,sqrt,hypot,degrees,atan2
from dataclasses import dataclass
import random
import numpy as np
from shapely import contains_xy,prepare
from geo import OUT, add,sub,unit,lerp,cross,times,length,mul,circle,write_mesh

WHEAT = [(166,113,53),(188,143,78),(203,164,93),(170,133,69),(131,94,51),(193,164,124)]
RUSH = [(131,96,56),(122,104,75),(169,139,77),(177,125,71),(124,120,71),(172,141,74)]
OAT = [(155,132,85),(156,126,72),(178,129,59),(213,188,147),(135,107,73),(135,116,62)]
FROST=(228,225,216)
CROP_LEN=3.68
TWOPI=pi*2
MATERIAL='WinterFibre'

def vec(a,d,z=0):
    return cos(a)*d,sin(a)*d,z

def blend(a,b,s):
    return tuple(int(i+(j-i)*s) for i,j in zip(a,b))

def sections(pts,fracs):
    # Centre line interpolation in arc length, for side shoots and seed heads.
    dist=[0.]
    for a,b in zip(pts,pts[1:]):dist.append(dist[-1]+length(sub(b,a)))
    out=[]
    for t in fracs:
        d=dist[-1]*t
        k=1
        while k<len(dist)-1 and d>dist[k]:k+=1
        out.append(lerp(pts[k-1],pts[k],(d-dist[k-1])/max(1e-6,dist[k]-dist[k-1])))
    return out

@dataclass
class Shoot:
    pts:list
    radii:list
    color:tuple
    aspect:float
    phase:float
    bend:float
    kind:str
    rank:int
    keep:float
    turn:float
    rim:float

class Clump:
    def __init__(self,seed):
        self.r=random.Random(seed)
        self.parts=[]
        self.stems=0
        self.phase=0.
        self.bend=0.
    def root(self,rate):
        self.phase=self.r.uniform(0,TWOPI)
        self.bend=rate
        self.stems+=1
    def piece(self,p,rad,c,kind='culm',rank=3,aspect=1.,turn=0.,rim=.1):
        r=self.r
        self.parts.append(Shoot(p,rad,c,aspect,self.phase,self.bend,kind,rank,r.random(),turn,rim))

    def leaf(self,base,ang,reach,lift,width,col,rank=2,frost=0.,curl=.58):
        r=self.r
        pts=[];rad=[]
        sweep=r.uniform(-.44,.54);roll=r.uniform(-.85,.92)
        # Lower half hugs the stalk, then the blade twists and droops under the snow.
        for j,t in enumerate((0.,.14,.31,.52,.71,.866,1.)):
            off=reach*(.17*t+.83*t**1.5)
            p=add(base,vec(ang+sweep*t,off,lift*(t-curl*t**2.62)))
            pts.append(p)
            rad.append(width*(.45,.9,1.,.88,.62,.34,.042)[j])
        self.piece(pts,rad,blend(col,FROST,frost),'leaf',rank,.158,roll,.17)
        if frost>.34 and rank>=2:
            # Narrow crust on the upper bend rather than an opaque white tip.
            q=[add(p,(0,0,.0028)) for p in pts[2:6]]
            self.piece(q,[.00052,width*.69,width*.59,.00048],FROST,'rime',0,.43,roll,0.)
    def ear(self,bottom,ang,heft,wild=False):
        r=self.r
        main=unit(vec(ang,r.uniform(.19,.83),1.))
        stem=[add(bottom,add(times(main,heft*t),vec(ang,t*t*heft*.137,-t*t*heft*.136))) for t in (0,.26,.57,.82,1.)]
        c=r.choice(WHEAT)
        self.piece(stem,[.003,.008,.009,.006,.0012],c,'ear',2,.88,0,.33)
        for i in range(9 if wild else 13):
            u=r.uniform(.031,.073)+i/(9 if wild else 13)*.846
            origin=sections(stem,[u])[0]
            a=ang+i*2.394
            d=heft*r.uniform(.19,.34)*(1-.43*u)
            q=add(origin,add(vec(a,d*(.73 if wild else .36)),times(main,d)))
            husk=add(lerp(origin,q,.53),vec(a,.0027))
            color=mul(c,r.uniform(.82,1.135))
            self.piece([origin,husk,q],[.0018,.0038 if wild else .0057,.0009],color,'grain',1,.66,0,.18)
            tip=add(q,add(vec(a,r.uniform(.006,.027)),times(main,r.uniform(.022,.056))))
            self.piece([husk,q,tip],[.0016,.00103,.00021],mul(color,1.06),'awn',0)
    def oat(self,p,angle,size,col):
        r=self.r
        tip=add(p,vec(angle,size*.49,size*.86))
        self.piece([p,lerp(p,tip,.52),tip],[.0028,.0021,.0005],col,'ear',2)
        for k in range(6):
            a=angle+k*2.19
            start=lerp(p,tip,k*.141)
            high=add(start,vec(a,size*r.uniform(.121,.38),size*.29))
            end=add(high,vec(a,size*r.uniform(.044,.14),-size*r.uniform(.113,.251)))
            self.piece([start,high,end],[.00156,.00124,.00062],col,'awn',1)
            self.piece([end,add(end,vec(a,.004,-.014)), add(end,vec(a,.009,-.042))],
                       [.0026,.0053,.00057],mul(col,1.06),'grain',1,.65)
    def cereal(self,x,y,scale,lean,hero=False):
        r=self.r
        stand=r.randint(3,5)
        for i in range(stand):
            tall=i==0 and hero
            self.root(r.uniform(4.3,6.5) if tall else r.uniform(2.,3.6))
            a=lean+r.uniform(-.79,.79) if i<2 else r.random()*TWOPI
            h=r.uniform(.55,.829) if tall else r.uniform(.119,.369)
            h*=scale
            p=(x+r.uniform(-.035,.035),y+r.uniform(-.036,.036),0)
            w=r.uniform(.0035,.0059)
            off=r.uniform(.1,.55)*h
            if r.random()<.16 and not tall:off+=.124;h*=.5
            pts=[add(p,(0,0,-.174)),p,add(p,vec(a-.22,off*.21,h*.44)),add(p,vec(a,off*.62,h*.79)),add(p,vec(a,off,h))]
            color=mul(r.choice(WHEAT),r.uniform(.84,1.08))
            self.piece(pts,[w*1.29,w*1.15,w,w*.87,w*.78],color,'culm',3,.971,0,.071)
            if not tall:
                # Split ends and a rolled sheath just below the broken tip.
                if r.random()<.42:
                    self.piece([pts[-1],add(pts[-1],vec(a+.9,w*1.1,w*r.uniform(1.6,4.)))],
                               [w*.619,.00046],mul(color,1.17),'awn',0,.34)
            if r.random()<.56 or tall:
                start=pts[2]
                self.piece([add(start,(0,0,-.008)),start,add(start,(0,0,.007))],
                    [w,w*1.36,w*.9],mul(color,.79),'node',0)
                self.leaf(start,a+r.uniform(-2.27,2.25),r.uniform(.06,.175),r.uniform(.063,.166),
                          w*r.uniform(1.18,2.41),color,1,r.uniform(.04,.23),r.uniform(.61,1.49))
            if tall:
                self.leaf(pts[3],a+2.48,.153,.141,.0078,color,2,.14,.79)
                self.ear(pts[-1],a,r.uniform(.1,.16))
    def tussock(self,x,y,scale,wet=False):
        r=self.r
        for i in range(r.randint(19,28)):
            a=i*2.3999+r.uniform(-.28,.28)
            frac=r.uniform(.01,1.)**.67
            h=(.73-.394*frac)*scale*r.uniform(.77,1.23)
            if wet:h*=1.42
            w=r.uniform(.0052,.0131)*min(1.,scale)
            p=add((x,y,-.084),vec(a,.094*frac*scale))
            self.root(r.uniform(4.8,7.96))
            self.leaf(p,a,r.uniform(.17,.43)*scale*(.54+frac),h*1.4,w,r.choice(RUSH if wet else OAT),
                      3,r.uniform(0,.3) if r.random()>.18 else r.uniform(.36,.58),.17+frac*r.uniform(.43,1.07))
        for i in range(r.randint(4,9)):
            self.root(r.uniform(4.,7.72))
            a=r.random()*TWOPI
            base=add((x,y,0),vec(a,.092*scale))
            height=scale*r.uniform(.46,.996)*(1.39 if wet else 1.)
            lean=height*r.uniform(.059,.47)
            q=[add(base,vec(a-.303+t*.381,lean*t**1.63,height*t)) for t in (0,.28,.48,.72,.93,1.)]
            pts=[add(base,(0,0,-.095))]+q
            c=r.choice(RUSH if wet else OAT)
            w=r.uniform(.0039,.0064) if wet else r.uniform(.0021,.0038)
            self.piece(pts,[w*1.21,w*1.19,w,w*.93,w*.855,w*.71,w*.65],c,'culm',3)
            for j in (2,4):
                self.leaf(pts[j],a+pi*(j==2),scale*r.uniform(.071,.226),height*.32,w*2.26,c,1,r.uniform(0,.26),.78)
            if wet and i%2:
                top=q[-1]
                self.piece([add(top,vec(a,t*.046,t*.264)) for t in (0,.051,.212,.811,.923,1.)],
                    [.005,.015,.019,.018,.017,.0043],r.choice([(111,68,42),(148,102,65),(118,86,61)]),'ear',2)
            elif i%3==0:self.oat(q[-1],a,r.uniform(.13,.253),c)
            elif i%3==1:self.ear(q[-1],a,r.uniform(.077,.151),True)

    def patch(self,species):
        r=self.r
        if species=='Barley':
            # Three adjacent micro-rows, separated from the next set by the furrow.
            phase=r.random()*TWOPI
            leaning=r.uniform(-.55,.64)
            for j in range(-2,3):
                offset=r.uniform(-.22,.22)
                for k in range(19):
                    x=CROP_LEN*((k+r.random())/19.-.5)+offset
                    y=j*.273+r.uniform(-.083,.083)+.063*sin(x*3.8+phase)
                    height=1.+.193*sin(x*3+phase+j*.54)
                    if r.random()<.093:continue
                    self.cereal(x,y,height,leaning,r.random()<.067)
            for i in range(6):
                x=r.uniform(-1.55,1.55);y=r.uniform(-.59,.59)
                self.tussock(x,y,r.uniform(.31,.63))
        elif species in ('Sedge','Rush','Brome','Fescue'):
            wet=species=='Rush'
            scale={'Rush':1.06,'Sedge':.97,'Brome':1.13,'Fescue':.74}[species]
            self.tussock(.0,.0,scale,wet)
            for i in range(3 if species in ('Rush','Brome') else 2):
                x,y,_=vec(i*2.4+r.uniform(-.39,.39),r.uniform(.163,.329))
                self.tussock(x,y,scale*r.uniform(.47,.934),wet)
        elif species=='Briar':
            self.briar()
        if species!='Briar':
            self.thatch(species)
        return self

    def thatch(self,species):
        """Lodged culms, leaf litter and irregular snow collars on the soil line."""
        r=self.r
        self.root(0.)
        crop=species=='Barley'
        for j in range(68 if crop else 15):
            x,y=(r.uniform(-1.8,1.8),r.uniform(-.739,.739)) if crop else (r.uniform(-.28,.28),r.uniform(-.28,.28))
            angle=r.uniform(0,TWOPI)
            p=(x,y,-.085)
            reach=r.uniform(.093,.47) if crop else r.uniform(.12,.31)
            h=r.uniform(.029,.095)
            pts=[p,add(p,vec(angle,reach*.19,.095)),add(p,vec(angle-.11,reach*.43,.085+h)),
                 add(p,vec(angle+.08,reach*.834,.085+h*.6)),add(p,vec(angle+.18,reach,.006))]
            w=r.uniform(.003,.009)
            self.piece(pts,[w,w,w,w*.73,.0012],r.choice(WHEAT+OAT),'straw',1,.45,.397)
        for j in range(23 if crop else 6):
            x,y=(r.uniform(-1.8,1.8),r.uniform(-.69,.69)) if crop else (r.uniform(-.32,.32),r.uniform(-.32,.32))
            ang=r.uniform(0,TWOPI)
            p=(x,y,-.089)
            v=r.uniform(.044,.119)
            h=r.uniform(.107,.143)
            frost=j%4!=1
            pts=[p,add(p,vec(ang,v*.13,.061)),add(p,vec(ang,v*.24,h*.71)),add(p,vec(ang,v*.32,h*.987))]
            self.piece(pts,[v*.57,v,v*.815,v*.21],mul(FROST,r.uniform(.84,1.015)) if frost else (103,84,57),
                       'collar',1,r.uniform(.44,.98),r.uniform(-.3,.3),.078)
    def briar(self):
        # Low field boundary shrubs have actual twigs, hips and snow instead of crossed cards.
        r=self.r
        for i in range(10):
            a=i*2.4+r.uniform(-.34,.34)
            self.root(r.uniform(.8,2.03))
            h=r.uniform(.55,1.63)
            rr=r.uniform(.4,1.11)
            p=[vec(a+.24*t,rr*t**1.35,h*t-.09) for t in (0,.25,.55,.78,1.)]
            c=r.choice([(99,80,59),(116,84,64),(134,110,79)])
            self.piece(p,[.027,.022,.016,.012,.004],c,'culm',3)
            for j in range(2,5):
                for f in (-1,1):
                    b=a+f*r.uniform(.46,1.76)
                    target=add(p[j],vec(b,r.uniform(.18,.451),r.uniform(.039,.449)))
                    mid=add(lerp(p[j],target,.59),vec(b+pi*.5,.048,.019))
                    self.piece([p[j],mid,target],[.0101,.0068,.0024],c,'twig',2)
                    if r.random()<.41:
                        self.piece([add(k,(0,0,.008)) for k in (p[j],mid,target)],[.005,.016,.002],FROST,'rime',1)
                    for t in (.27,.68,.89):
                        origin=lerp(mid,target,t)
                        bud=add(origin,vec(b+2.4*t,r.uniform(.09,.2),r.uniform(.076,.27)))
                        self.piece([origin,bud],[.0038,.00093],c,'twig',2)
                        if r.random()<.21:
                            self.piece([add(bud,(0,0,u)) for u in (-.015,0,.019)],[.002,.012,.002],
                                       (142,59,37),'grain',1)


class Solid:
    """Sweep closed rings along a centre line. A blade has a folded diamond section."""
    def __init__(self):
        self.p=[];self.n=[];self.uv=[];self.c=[];self.f=[];self.wind=[]
    def sweep(self,part,lod,species):
        if part.rank<lod:return
        grain=part.kind=='grain'
        flat=part.kind=='leaf'
        low=lod>=2
        if lod==1 and grain and part.keep>.52:return
        if low and part.kind=='leaf' and part.keep>(.64 if lod==2 else .23):return
        if lod==3 and part.keep>(.28 if species=='Barley' else .65):return
        if low and species=='Barley' and part.kind=='culm' and part.keep>.67:return
        n=3 if low else 4 if lod==1 else 4 if flat else (9 if part.kind=='collar' else 6 if part.kind in ('culm','ear','grain') else 4)
        shape=circle(n)
        q=part.pts
        count=len(q)
        rings=list(range(count))
        if lod==1 and count>4:rings=[0,count//3,(count*2)//3,count-1]
        if lod==2 and count>3:rings=[0,count//2,count-1]
        if lod==3:rings=[0,count-1] if not flat else [0,count//2,count-1]
        stretch=(1.,1.12,1.74,3.)[lod]
        # At low LOD slightly widen retained blades in lieu of a translucent sheet.
        if not flat and low:stretch*=1.28
        base=len(self.p)
        last=None
        for j,k in enumerate(rings):
            t=k/(count-1)
            here=q[k]
            w=part.radii[k]*stretch
            if low and part.kind=='ear':w=max(.0048*stretch,w)
            axis=unit(sub(q[min(count-1,k+1)],q[max(0,k-1)]))
            if last is None:
                delta=sub(q[-1],q[0])
                v=unit((-delta[1],delta[0],0.)) if hypot(delta[0],delta[1])>1e-6 else (1.,0.,0.)
                last=unit(cross(cross(axis,v),axis))
            vx=unit(cross(cross(axis,last),axis))
            vy=cross(axis,vx)
            last=vx
            rotation=part.turn*(t-.35)
            width=add(times(vx,cos(rotation)),times(vy,sin(rotation)))
            fold=cross(axis,width)
            a=part.aspect if not low else max(.331,part.aspect)
            hz=max(0.,here[2])
            shadow=(.49+.49*min(1.,hz*5.7)) if part.kind not in ('rime','collar') else 1.
            stain=(.79+.255*t) if part.kind in ('leaf','culm') else 1.
            flex=min(9.5,part.bend*hz**1.42)
            for corner,(x,y) in enumerate(shape):
                delta=add(times(width,x*w),times(fold,y*w*a))
                self.p.append(add(here,delta))
                normal=unit(add(times(width,x*(.524 if flat else 1.)),times(fold,y)))
                up=(.27+2.1*t) if part.kind=='collar' else (.34 if low else .238)
                self.n.append(unit(add(normal,(0,0,up))))
                self.uv.append((.081*corner+part.phase*.67, .07*part.phase+t*.93))
                self.wind.append((flex,part.phase))
                color=mul(part.color,shadow*stain*(1.+part.rim*(.36*x+.47*y)))
                self.c.append(color)
            b=len(self.p)-n
            if j>0:
                for i in range(n):
                    k1=b+i;k2=b+(i+1)%n
                    self.f.append((k1-n,k2-n,k2,0))
                    self.f.append((k1-n,k2,k1,0))
        b=len(self.p)-n
        for i in range(1,n-1):
            self.f.append((base,base+i+1,base+i,0))
            self.f.append((b,b+i,b+i+1,0))

def create(l):
    from surfaces import noise,relief
    g=np.random.default_rng(678)
    # Longitudinal veins and brittle fibres. All channels are opaque.
    shape=(512,512)
    veins=noise(shape,2.,118,g=g)*.61+noise(shape,7.,247,g=g)*.43+noise(shape,1.,12.,g=g)*.22
    worn=np.maximum(noise(shape,10,20,g=g)-.83,0)
    intensity=238+veins*16-worn*34+g.normal(0,5,shape)
    l.texture('StrawVein',np.dstack([intensity]*3))
    l.texture('StrawVeinN',relief(veins-.75*worn,.226),True)
    l.mat(MATERIAL,'StrawVein','StrawVeinN',rough=.788,instanced=True)
    l.mats[MATERIAL]['wind']=True
    for typ,(species,variants) in enumerate(VARIANTS.items()):
        tris=[]
        for i in range(variants):
            key=f'{species}_{i:02}'
            plant=Clump(8419+typ*119+i*31).patch(species)
            limits={'Barley':(.495,.184,.076),'Briar':(.296,.118,.052)}.get(species,(.284,.092,.041))
            parts=[]
            for lod in range(4):
                m=Solid()
                for part in plant.parts:m.sweep(part,lod,species)
                if lod==0:
                    l.mesh(key,'HarvestGrass',[MATERIAL],m.p,m.n,m.uv,m.c,m.f,macro=m.wind,shadow=False)
                    parts.append(len(m.f))
                    l.data['meshes'][-1].update(lods=[],shoots=plant.stems)
                else:
                    name=key+f'_D{lod}'
                    write_mesh(name,m.p,m.n,m.uv,m.c,m.f,m.wind)
                    l.data['meshes'][-1]['lods'].append(dict(key=name,screen=limits[lod-1],nv=len(m.p),nt=len(m.f)))
                    parts.append(len(m.f))
            tris.append(parts)
        print(species,variants,'variants, mean faces per LOD',np.mean(tris,axis=0).astype(int),flush=True)
    # No translucency or alpha-tested blades at any screen size.
VARIANTS={'Barley':7,'Sedge':3,'Rush':3,'Brome':4,'Fescue':4,'Briar':2}

def populate_existing(l,s):
    """Turn ecology samples into botanically distinct stands using their terrain slopes."""
    g=np.random.default_rng(8179)
    old=list(l.placed)
    for name,folder,cull in old:
        if not name.startswith(('Reeds','Thorn')):continue
        ts=np.asarray(l.placed.pop((name,folder,cull)))
        label=folder.split('/')[-1]
        if name.startswith('Thorn'):species="Briar"
        elif name=='Reeds2':species="Rush"
        elif label in ('Reed','Verge'):species='Sedge'
        elif label=='Stubble' or label=='Thicket' and name=='Reeds1':species='Brome'
        else:species='Fescue' if name=='Reeds0' else 'Sedge'
        x,y,z,yaw,sx,sy,sz,_,_=ts.T
        if label=='Planters':
            for point in ts:
                l.placed[('Briar_00',folder,cull)].append(point.tolist())
            continue
        if species=='Briar':
            factor=.97
        elif species=='Rush':
            factor=.94
        else:factor=1.02
        sow(l,s,g,species,folder,x,y,np.radians(yaw),sx*factor,sy*factor,sz*factor,
            min(cull,235 if species!='Briar' else 314))

def root_offset(s,x,y,ca,sa,sx,sy,sz,cp,sp,cr,sr,u,v,h):
    """Highest allowed pivot at a root probe, using UE's pitch/roll convention."""
    fx=u*sx*cp+v*sy*sr*sp-h*sz*cr*sp
    fy=v*sy*cr+h*sz*sr
    fz=u*sx*sp-v*sy*cp*sr+h*sz*cr*cp
    return s.z(x+fx*ca-fy*sa,y+fx*sa+fy*ca)-fz

def sow(l,s,g,species,folder,x,y,a,sx,sy,sz,cull):
    if not len(x):return
    # Local X and Y derivatives must follow the instance rotation. UE roll has a negative sign.
    ca,sa=np.cos(a),np.sin(a)
    half=1.38 if species=='Barley' else .33
    dx,dy=half*ca*sx,half*sa*sx
    ex,ey=-.39*sa*sy,.39*ca*sy
    z=s.z(x,y)
    zx=s.z(x+dx,y+dy); bx=s.z(x-dx,y-dy)
    zy=s.z(x+ex,y+ey); by=s.z(x-ex,y-ey)
    p=np.arctan2(zx-bx,2*half*sx)
    r=-np.arctan2((zy-by)*np.cos(p),.78*sy)
    if species=='Barley':
        # A straight swath can straddle multiple terrain triangles. Take its lowest contact,
        # not just the centre height. Leave a small allowance for height quantisation.
        z=np.minimum(z,(zx+bx)*.5+.026)
        cs=np.cos(p),np.sin(p),np.cos(r),np.sin(r)
        for u in (-2.08,-2.,-1.,0.,1.,2.,2.08):
            for v in (-.73,-.67,0.,.67,.73):
                z=np.minimum(z,root_offset(s,x,y,ca,sa,sx,sy,sz,*cs,u,v,-.129))
        burial=.011
    else:burial=.015
    tf=np.column_stack((x,y,z-burial,np.degrees(a),sx,sy,sz,np.degrees(p),np.degrees(r)))
    indices=g.integers(0,VARIANTS[species],len(x))
    for i in range(VARIANTS[species]):
        t=tf[indices==i]
        if len(t):l.placed[(f'{species}_{i:02}',folder,cull)].extend(np.round(t,5).tolist())

def field_parameters(s):
    # Shared by the ground atlas and crop geometry.
    g=np.random.default_rng(8830)
    band=np.zeros((len(s.fields)+1,8),'f')
    for i,(p,t,kind) in enumerate(s.fields):
        band[i+1]=[cos(t),sin(t),g.uniform(1.68,2.63),g.uniform(7,13),[.06,.16,.3,.09,.46][kind],g.uniform(0,23),
                  g.uniform(.15,1),g.uniform(.048,.13)]
    return band,g

def seed_fields(l,s):
    from valley import distance,interp
    g=np.random.default_rng(32741)
    fallow=np.random.default_rng(7962)
    specs,_=field_parameters(s)
    free=s.occupied.buffer(1.35).union(s.roadshape.buffer(1.84))
    prepare(free)
    harvested=0
    for idx,(poly,ang,kind) in enumerate(s.fields):
        # Convert field vertices to coordinates along and perpendicular to the rows.
        ca,sa,spacing,tractor,_,phase,_,_=map(float,specs[idx+1])
        co=np.array(poly.exterior.coords)
        u=co[:,0]*ca+co[:,1]*sa
        v=co[:,0]*sa-co[:,1]*ca
        v0,v1=np.floor(v.min()/spacing)*spacing,v.max()+.01
        edge=poly.buffer(-.46)
        if edge.is_empty:continue
        prepare(edge)
        swath=np.arange(v0,v1,spacing)
        if kind in (1,2,4):
            harvested+=1
            # Continuous drilled strips with uneven missing or flattened areas after harvest.
            U,V=np.meshgrid(np.arange(u.min()-CROP_LEN,u.max()+CROP_LEN,CROP_LEN),swath)
            U+=g.uniform(-CROP_LEN*.5,CROP_LEN*.5,(len(swath),1))
            U+=g.normal(0,.064,U.shape)
            V+=.079*np.sin(.16*U+idx)+g.normal(0,.045,V.shape)
            X=ca*U+sa*V;Y=sa*U-ca*V
            m=contains_xy(edge,X,Y)&~contains_xy(free,X,Y)
            # Wheel ruts follow exactly the same projection as the snow, also in oblique fields.
            d=np.abs(np.abs((V+phase)%tractor-1.55)-.85)
            t=np.clip((d-.14)/.34,0.,1.)
            patch=np.sin(.129*X+.12*Y+idx)+.72*np.sin(.17*Y-.046*X)+.48*np.sin(.294*V+.36*U)
            crowd={1:.76,2:.92,4:1.05}[kind]
            m&=(g.random(U.shape)<crowd+patch*.154)&(d>.123)
            x=X[m];y=Y[m];size=len(x)
            yaw=ang+g.normal(0,.019,size)+pi*g.integers(0,2,size)
            compress=.48+.52*t[m]
            s0={1:.79,2:.91,4:1.04}[kind]
            heights=np.clip((s0+.183*patch[m]+g.normal(0,.14,size))*compress,.33,1.37)
            sow(l,s,g,'Barley','13 Harvest/Drilled straw',x,y,yaw,g.uniform(.94,1.09,size),
                np.clip(spacing/2.1*g.uniform(.84,1.12,size),.72,1.29),heights,195)
            # Isolated volunteer grasses fill breaks in the furrows without covering wheel ruts.
            breaks=m & (g.random(U.shape)<.23) & (d>.452)
            x=X[breaks]+g.normal(0,.42,breaks.sum())
            y=Y[breaks]+g.normal(0,.42,breaks.sum())
            safe=~contains_xy(free,x,y)
            x=x[safe];y=y[safe];n=len(x)
            sc=g.uniform(.42,.879,n)
            sow(l,s,g,'Fescue','13 Harvest/Self seeded',x,y,g.uniform(0,TWOPI,n),sc,sc,sc,138)
        elif kind==3:
            # The previous season's weed islands persist in fallow fields, mostly along
            # lower patches. A separate random sequence leaves other parcels untouched.
            lowx,lowy,highx,highy=poly.bounds
            count=round((highx-lowx)*(highy-lowy)/206.)
            px=fallow.uniform(lowx,highx,count)
            py=fallow.uniform(lowy,highy,count)
            marks=np.sin(px*.18+py*.083+idx)+np.cos(.212*py-.061*px)
            repeats=fallow.integers(4,13,count)
            ix=np.repeat(np.arange(count),repeats)
            spread=fallow.uniform(.59,2.1,count)
            along=fallow.normal(0,1,len(ix))*spread[ix]
            across=fallow.normal(0,.38,len(ix))*spread[ix]
            x=px[ix]+ca*along-sa*across
            y=py[ix]+sa*along+ca*across
            hit=contains_xy(edge,x,y)&~contains_xy(free,x,y)&(marks[ix]>-.54)
            wav=.21*np.cos(.38*x+.22*y)+.13*np.sin(.18*y)
            tall=marks[ix]>.89
            for family,mask in [('Fescue',hit&~tall),('Brome',hit&tall)]:
                n=int(mask.sum())
                sc=np.clip(fallow.uniform(.443,1.12,n)+wav[mask],.39,1.28)
                sow(l,s,fallow,family,'13 Harvest/Fallow',x[mask],y[mask],fallow.uniform(0,TWOPI,n),
                    sc,sc,sc*fallow.uniform(.72,1.17,n),174)
        # Field margins are irregular hedgerows or remnants of unmown grass.
        margin=interp(co,np.arange(.25,distance(co)[-1],1.29))
        arc=np.arange(len(margin))
        m=(np.sin(arc*.187+idx)+np.cos(arc*.061)+.54*g.normal(size=len(arc))>-.25)
        verge=np.repeat(margin[m],2,axis=0)+g.normal(0,.457,(2*m.sum(),2))
        x,y=verge.T
        m=~contains_xy(free,x,y)&(abs(x)<998)&(abs(y)<998)
        x=x[m];y=y[m];n=len(x)
        sc=g.uniform(.43,1.03,n)
        sow(l,s,g,'Brome','13 Harvest/Unmown margins',x,y,g.uniform(0,TWOPI,n),sc,sc,sc*g.uniform(.73,1.16,n),185)
    print('Stubble fields',harvested,'of',len(s.fields),flush=True)

def populate(l,s):
    create(l)
    populate_existing(l,s)
    seed_fields(l,s)
