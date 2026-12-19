"""Original low-poly art for the replay. Geometry is generated locally."""
from __future__ import annotations

from functools import lru_cache
from math import cos, sin, pi, sqrt
from random import Random
import numpy as np

if __package__:
    from .terrain import ORIGIN, sub, segment_gap
else:
    from terrain import ORIGIN, sub, segment_gap

TAU = pi * 2


@lru_cache(None)
def rgb(s):
    return tuple(int(s[i:i+2],16)/255 for i in (0,2,4))


def color(s,k=1.):
    return tuple(c*k for c in (rgb(s) if isinstance(s,str) else s))


def normalize(x):
    return x / np.maximum(1.e-8,np.linalg.norm(x,axis=-1,keepdims=True))


def _shape(p, f, smooth=False, face_colors=None):
    v=np.asarray(p,dtype='f')[np.array(f)]
    n=normalize(np.cross(v[:,1]-v[:,0],v[:,2]-v[:,0]))
    v=v.reshape(-1,3)
    if smooth:
        n=normalize(v)
    else:
        n=n.repeat(3,axis=0)
    return v,n,np.ones((len(v),1),'f') if face_colors is None else np.repeat(
        np.array(face_colors,'f'),3).reshape(-1,1)


@lru_cache(None)
def primitive(kind,n=8):
    if kind=="box":
        p=[(x*.5,y*.5,z*.5) for z in [-1,1] for y in [-1,1] for x in [-1,1]]
        f=[(0,2,3,1),(4,5,7,6),(0,1,5,4),(3,2,6,7),(2,0,4,6),(1,3,7,5)]
        return _shape(p,[t for a,b,c,d in f for t in [(a,b,c),(a,c,d)]])
    if kind=="roof":
        p=[(-.5,-.5,0),(.5,-.5,0),(.5,.5,0),(-.5,.5,0),(-.5,0,1),(.5,0,1)]
        return _shape(p,[(0,1,5),(0,5,4),(4,5,2),(4,2,3),(0,4,3),(1,2,5)])
    if kind in ("stone","leaf","round","ball"):
        g=(1+sqrt(5))/2
        p=np.array([(-1,g,0),(1,g,0),(-1,-g,0),(1,-g,0),(0,-1,g),(0,1,g),
                    (0,-1,-g),(0,1,-g),(g,0,-1),(g,0,1),(-g,0,-1),(-g,0,1)],'f')
        f=[(0,11,5),(0,5,1),(0,1,7),(0,7,10),(0,10,11),(1,5,9),(5,11,4),
           (11,10,2),(10,7,6),(7,1,8),(3,9,4),(3,4,2),(3,2,6),(3,6,8),(3,8,9),
           (4,9,5),(2,4,11),(6,2,10),(8,6,7),(9,8,1)]
        p=list(normalize(p)*.5)
        if kind in ('round','ball'):
            faces=[]
            for i,j,k in f:
                mids=[]
                for u,v in ((i,j),(j,k),(k,i)):
                    mids.append(len(p))
                    p.append(normalize(p[u]+p[v])*.5)
                a,b,c=mids
                faces.extend(((i,a,c),(j,b,a),(k,c,b),(a,b,c)))
            f=faces
        if kind in ("leaf","stone"):
            rng=Random(n+74)
            p=[q*rng.uniform(.78,1.2) for q in p]
            return _shape(p,f,False,[rng.uniform(.90,1.09) for _ in f])
        return _shape(p,f,kind=="round")
    if kind=="grass":
        return _shape([(-.5,0,0),(.5,0,0),(-.7,.5,1)],[(0,1,2)])
    if kind=="crown":
        p=[(cos(i*TAU/n)*.5,sin(i*TAU/n)*.5,-.5) for i in range(n)]+[(0,0,.5)]
        return _shape(p,[(i,(i+1)%n,n) for i in range(n)])
    if kind=="cyl":
        p=[(cos(i*TAU/n)*.5,sin(i*TAU/n)*.5,z) for z in (-.5,.5) for i in range(n)]
        f=[]
        for i in range(n):
            j=(i+1)%n
            f += [(i,j,j+n),(i,j+n,i+n)]
        for i in range(1,n-1):
            f += [(0,i+1,i),(n,n+i,n+i+1)]
        return _shape(p,f)
    raise ValueError(kind)


def rotate(a):
    c,s=cos(a),sin(a)
    return ((c,-s,0),(s,c,0),(0,0,1))


def along(a,b):
    dx,dy,dz=b[0]-a[0],b[1]-a[1],b[2]-a[2]
    d=max(1.e-6,sqrt(dx*dx+dy*dy+dz*dz))
    x,y,z=dx/d,dy/d,dz/d
    h=sqrt(x*x+y*y)
    u,v=(-y/h,x/h) if h>1.e-6 else (1.,0.)
    return ((u,-z*v,x),(v,z*u,y),(0.,x*v-y*u,z)),d


class Mesh:
    """Store per-shape transforms and apply them in batches."""
    def __init__(self):
        self.batches={}

    def put(self,shape,p,scale,c,r=None,n=8,mat=0):
        rot=rotate(r or 0) if r is None or isinstance(r,(int,float,np.floating)) else r
        self.batches.setdefault((shape,n),[]).append(
            (*p,*scale,*(rgb(c) if isinstance(c,str) else c),*rot[0],*rot[1],*rot[2],mat))

    def box(self,p,d,c,r=0,mat=0):
        self.put("box",p,d,c,r,mat=mat)

    def rod(self,a,b,w,c,shape="cyl",n=7,mat=0):
        r,d=along(a,b)
        mid=((a[0]+b[0])*.5,(a[1]+b[1])*.5,(a[2]+b[2])*.5)
        self.put(shape,mid,(w,w,d),c,r,n,mat)

    def finish(self):
        chunks=[]
        for (k,n),items in self.batches.items():
            v,normals,contrast=primitive(k,n)
            tr=np.asarray(items,'f')
            count=len(items)
            buf=np.empty((count,len(v),10),'f')
            scale=tr[:,None,3:6]
            rotation=tr[:,9:18].reshape(-1,3,3).transpose(0,2,1)
            buf[:,:,:3]=(v*scale)@rotation+tr[:,None,:3]
            buf[:,:,3:6]=(normals/np.maximum(.0001,scale))@rotation
            buf[:,:,6:9]=tr[:,None,6:9]*contrast
            buf[:,:,9]=tr[:,18,None]
            chunks.append(buf.reshape(-1,10))
        return np.concatenate(chunks) if chunks else np.empty((0,10),'f')


def barrier(m,o,rng):
    x,y=sub(o.center,ORIGIN)
    w,h=o.w,o.h
    if o.kind=="石墙":
        # Individual staggered blocks with larger coping stones.
        for j in range(5):
            count=9+(j%2)
            for i in range(count):
                yy=y-h*.5+(i+.5)*h/count
                c=rng.choice(["9d8f76","b6a588","b5a990","92876c","a89983"])
                m.box((x+rng.uniform(-.024,.024),yy,j*.232+.117),
                      (w+rng.uniform(-.045,.04),h/count-.024,.227),c,rng.uniform(-.03,.03),1)
        for i in range(9):
            m.box((x,y-h/2+i+.5,1.23),(.78,.983,.14),rng.choice(["cbb998","bcaf94"]),mat=1)
        for _ in range(32):
            m.put("stone",(x+rng.choice([-.39,.41]),y+rng.uniform(-4.5,4.5),.05),
                  (rng.uniform(.08,.24),.25,rng.uniform(.11,.3)),"a69579",rng.random()*6)
    elif o.kind=="沙袋":
        for j in range(5):
            count=8+(j%2)
            for i in range(count):
                yy=y-h/2+(i+.5)*h/count
                c=color(rng.choice(["a89064","a69368","93845b","99855b"]),rng.uniform(.9,1.05))
                m.put("ball",(x+rng.uniform(-.055,.055),yy,.153+j*.203),
                      (w,h/count*1.23,.32),c,rng.uniform(-.13,.13),mat=1)
        for a in (-1,1):
            m.rod((x,y+h*.4*a,0),(x,y+h*.4*a,1.22),.13,"6f593b")
    elif o.kind=="木垛":
        for j in range(5):
            for i in range(6-j):
                xx=x+(.5*j+i-2.5)*.295
                z=.15+j*.243
                hh=h/2-rng.random()*.32
                m.rod((xx,y-hh,z),(xx,y+hh,z),.296,rng.choice(["64462d","755135","805938"]),n=9)
                for a in (-1,1):
                    m.rod((xx,y+a*hh,z),(xx,y+a*(hh+.014),z),.26,"ce9d62",n=9)
        for side in (-1,1):
            for a in (-1,1):
                m.rod((x+.91*side,y+1.78*a,0),(x+.91*side,y+1.78*a,1.18),.1,"594738")
    elif o.kind=="岩堆":
        for _ in range(11):
            m.put("stone",(x+rng.uniform(-.55,.55),y+rng.uniform(-1.85,1.85),rng.uniform(.12,.51)),
                  (rng.uniform(1.15,2.3),rng.uniform(1.35,2.15),rng.uniform(1.2,2.55)),
                  rng.choice(["868375","766e5d","968c74"]),rng.random()*6,rng.randrange(6))
    elif o.kind=="rubble":
        for _ in range(128):
            m.put("stone",(x+rng.uniform(-2.65,2.65),y+rng.uniform(-4.17,4.17),rng.uniform(.09,.64)),
                  (rng.uniform(.55,1.4),rng.uniform(.65,1.8),rng.uniform(.5,1.35)),
                  rng.choice(["877763","796b57","ab9376","968a77"]),rng.random()*6,rng.randrange(6))
        for _ in range(6):
            m.box((x+rng.uniform(-2,2),y+rng.uniform(-1.6,1.6),1.12),
                  (.21,rng.uniform(3.2,6.1),.19),"715039",rng.uniform(-.66,.66))
    else:
        wall=rng.choice(["e2cfac","cdb690","e0c99e","cebb9e"])
        roof=rng.choice(["96553a","9b5940","7a5642","8a503e","736459"])
        z=rng.choice([3.6,4.25,5.9])
        m.box((x,y,z/2),(w,h,z),wall,mat=1)
        m.box((x,y,.35),(w+.07,h+.07,.70),"94826a",mat=1)
        m.box((x,y,z-.1),(w+.3,h+.3,.27),"6b4c35")
        ridge=h*.225
        m.put("roof",(x,y,z),(w+.76,h+.7,ridge),roof,mat=1)
        for i in range(int((w+.75)/.25)):
            xx=x-w/2-.32+i*.25
            for sign in (-1,1):
                m.rod((xx,y,z+ridge),(xx,y+sign*(h/2+.35),z+.01),
                      .074,color(roof,rng.uniform(.94,1.19)),n=5)
        m.rod((x-w*.5-.4,y,z+ridge),(x+w*.5+.4,y,z+ridge),.25,color(roof,1.12))
        for i in range(2):
            xx=x+.26*w
            m.box((xx,y+1,z+ridge*.8+i*1.3),(.87,.84,1.4) if i==0 else (1.,1.,.2),
                  wall if not i else "6f5440",mat=1)
        for side in (-1,1):
            yy=y+side*(h*.5+.026)
            for j in range(1,int(w/2.4)):
                xx=x-w/2+j*2.4
                if j==2:
                    m.box((xx,yy,1.22),(1.57,.10,2.44),"59432b")
                else:
                    m.box((xx,yy,1.91),(1.28,.10,1.52),"574b37")
                    m.box((xx,yy+side*.04,1.91),(1.08,.06,1.31),"303d39")
                    m.box((xx,yy,1.13),(1.50,.26,.15),"b5ab8b")
                    m.box((xx,yy+side*.08,1.92),(.056,.08,1.37),wall)
            for j in range(1,int(h/2.8)):
                m.box((x+side*(w/2+.025),y-h/2+j*2.8,1.85),(.07,1.25,1.42),"324041")
            for j in range(1,int(w/1.6)):
                m.box((x-w/2+j*1.6,yy,z-.18),(.14,.63,.13),"55402e")


def landscape(clip):
    """Static batches, with the collapsed gate kept separate until its event."""
    rng = Random(936)
    multi=hasattr(clip,"maneuvers")
    m=Mesh()
    m.box((150,0,-1.5),(1900,1440,3),"ffffff",mat=2)
    dynamic = Mesh()
    for o in clip.world.obstacles:
        barrier(dynamic if o.kind=="rubble" else m,o,rng)
    # Ornamental ground cover does not obstruct. Keep solid trunks off the recorded
    # paths. A dry agricultural landscape, with poplars and low oak clusters.
    tracks=[(sub(e.origin,ORIGIN),sub(e.position,ORIGIN)) for e in clip.events if e.kind in ('move','drag')]
    tracks.extend((sub(v["pos"],ORIGIN),sub(v["pos"],ORIGIN)) for v in clip.frames[0]["units"].values())
    paths={}
    if multi:
        for a,b in tracks:
            paths.setdefault((int(a[0]//12),int(a[1]//12)),[]).append((a,b))
    def on_track(x,y,r):
        i,j=int(x//12),int(y//12)
        return any(segment_gap((x,y),a,b)<r for u in range(i-1,i+2) for v in range(j-1,j+2)
                   for a,b in paths.get((u,v),()))
    trees=[]
    def clear(x,y,r):
        if any(abs(x-ox)<r+o.w/2 and abs(y-oy)<r+o.h/2 for o in clip.world.obstacles
               for ox,oy in [sub(o.center,ORIGIN)]):
            return False
        if multi:
            return not on_track(x,y,r)
        if (x < 60 or x>395) and abs(y)<80 and any(segment_gap((x,y),a,b)<r for a,b in tracks):
            return False
        return True
    def tree(x,y,h,slender=False):
        if not clear(x,y,max(4.,h*.74) if multi else 3.) or any((a-x)**2+(b-y)**2<10 for a,b in trees[-55:]):
            return
        trees.append((x,y))
        m.rod((x,y,-.3),(x+.25,y,h*.76),.048*h,"5d5039",n=6)
        z=h*.65
        tone=rng.choice(["707535","798343","546033","65743f","5d6e38","827a3b","596334"])
        for i in range(5 if slender else 8):
            angle=i*2.4
            a=rng.uniform(.04,.12) if slender else rng.uniform(.07,.235)
            px=x+h*a*cos(angle)
            py=y+h*a*sin(angle)
            pz=z+h*rng.uniform(-.15,.16)
            w=h*(rng.uniform(.14,.23) if slender else rng.uniform(.29,.48))
            if i%2==0:
                m.rod((x,y,z*.55),(px,py,pz),.02*h,"645239",n=5)
            col=color(tone,.65+.46*pz/h)
            m.put("leaf",(px,py,pz),(w,w*.96,w*(2.35 if slender else .93)),
                  col,angle,rng.randint(1,8),3)
            if not slender:
                m.put("leaf",(px+w*.29,py-w*.15,pz+w*.18),(w*.65,w*.68,w*.64),
                      color(col,1.09),angle,rng.randrange(7),3)
    for x,y in [(-206,-65),(-203,9),(-194,59),(-179,-27),(-176,51),(-159,-63),
                (-145,48),(-92,48),(-65,-58),(-45,23),(-30,-8),(-20,49),(-76,40),
                (-81,-52),(-72,-26),(-48,-39),(-145,-43),(-125,68),(40,-38),
                (152,55),(158,72),(243,70),(269,-30),(359,-58),(375,44),
                (446,54),(417,62),(412,-39),(473,-63),(520,-27),(520,82)]:
        tree(x,y,rng.uniform(5,10),rng.random()<.22)
    for x0,y0,r0,n in [(-250,-112,54,70),(-150,100,32,46),(-64,-110,46,65),(-194,93,36,22),
                     (49,-130,59,54),(100,146,78,79),(276,150,63,65),(445,-119,58,48),
                     (540,133,65,71),(314,-215,80,90),(-86,-227,84,89),(224,-100,27,22),
                     (-276,216,150,70),(-255,-17,25,43),(615,-50,150,84)]:
        for i in range(n):
            a=rng.random()*TAU
            r=r0*sqrt(rng.random())
            tree(x0+r*cos(a),y0+r*sin(a),rng.uniform(4.6,11.6),rng.random()<.15)
    for offset,y0,size in [(-206,-84,18),(36,95,20),(140,-88,14),(320,67,19),(464,111,18)]:
        for i in range(size):
            tree(offset+i*6,y0-i*1.1+rng.uniform(-1.5,1.5),rng.uniform(6.,11.),True)
    if multi:
        for x,y in [(-198,96),(-87,54),(-41,64),(0,-63),(-97,-56),(57,144),
                    (102,-110),(137,41),(205,60),(346,44),(420,-61),(353,-104),
                    (468,121),(495,33),(487,-100),(401,-176),(475,-170),(-158,-170)]:
            for _ in range(12):
                tree(x+rng.gauss(0,12),y+rng.gauss(0,8),rng.uniform(5,10),rng.random()<.48)
        for x,y0 in [(-174,180),(-64,-177),(335,181),(499,-172)]:
            for i in range(27):
                tree(x+i*6.,y0+6.*sin(.33*i)+rng.gauss(0,2.),rng.uniform(7.,12.),True)
    for _ in range(1150 if multi else 515):
        if rng.random()<.48:
            x,y=rng.uniform(-241,10),rng.uniform(-110,101)
        else:
            x,y=rng.uniform(-265,575),rng.uniform(-260,260)
        if not clear(x,y,2.3) or abs(y-17+sin(x*.02)*6)<3:
            continue
        c=rng.choice(["88864b","7a7f41","858d49","5e6c39","92874e"])
        for _ in range(rng.randint(2,6)):
            w=rng.uniform(.5,1.95)
            m.put("leaf",(x+rng.uniform(-2,2),y+rng.uniform(-1,1),w*.20),
                  (w*1.14,w,w*.65),color(c,rng.uniform(.8,1.12)),rng.uniform(0,6.28),rng.randint(1,6),3)
    for i in range(56):
        x,y=rng.uniform(56,416),rng.choice([rng.uniform(-230,-53),rng.uniform(82,193)])
        if multi and not clear(x,y,2.):
            continue
        m.rod((x-.82,y,.83),(x+.82,y,.83),1.65,"bd9452",n=14)
        for sign in (-1,1):
            m.rod((x+sign*.819,y,.83),(x+sign*.85,y,.83),1.52,"b38b4e",n=14)
    for x0,y0,x1,y1 in [(-225,-75,-143,-62),(-68,58,3,44),(11,45,88,38),
                         (-172,65,-150,49),(-78,-48,-48,-62),(147,51,245,39),
                         (250,39,358,55),(193,-72,392,-122),(470,-60,532,-47)]:
        n=int(sqrt((x1-x0)**2+(y1-y0)**2)/3.)
        for i in range(n):
            x,y=x0+(x1-x0)*i/n,y0+(y1-y0)*i/n
            if multi and not clear(x,y,4.):
                continue
            m.box((x,y,.72),(.19,.19,1.44),"6a5131")
            if rng.random()>.07:
                for z in (.48,1.05):
                    m.rod((x,y,z),(x+(x1-x0)/n,y+(y1-y0)/n,z),.115,"99764d","box")
    fine=Mesh()
    if multi:
        # Field edges buffer the manufactured walls with irregular stone piles,
        # broken stumps, dry reed fans and a weedy bank. All remain decorative.
        border=Random(9417)
        for spot in clip.world.cover.values():
            x,y=sub(spot.barrier.center,ORIGIN)
            warm=border.choice(["83804c","777943","726d38","8e924f","747d3c"])
            for side in (-1,1):
                count=border.randrange(1,8)
                for j in range(count):
                    px=x+border.uniform(-.85,.85)+.23*j
                    py=y+side*(spot.barrier.h/2+.41+j*.61)
                    if on_track(px,py,1.2):
                        continue
                    size=border.uniform(.68,1.71)
                    if border.random()<.63:
                        m.put("leaf",(px,py,.22*size),(size*1.17,size,.79*size),
                              color(warm,border.uniform(.78,1.07)),border.random()*TAU,border.randint(0,7),3)
                    else:
                        m.put("stone",(px,py,.14*size),(size*.8,size*.92,.59*size),
                              border.choice(["a59b77","8f866c","8f805e"]),border.random()*6,3)
                for j in range(30):
                    a=border.random()*TAU
                    px=x+border.uniform(-.92,.92)
                    py=y+side*border.uniform(0,spot.barrier.h/2+.56)
                    s=border.uniform(.15,.46)
                    for _ in range(4):
                        fine.put("grass",(px+border.uniform(-.15,.15),py+border.uniform(-.15,.15),.012),
                                 (.058,.102,s),color(warm,border.uniform(.7,1.34)),border.random()*TAU,mat=4)
        for _ in range(12000):
            x,y=rng.choice((rng.uniform(-176,60),rng.uniform(256,499))),rng.uniform(-170,176)
            c=rng.choice(["98954a","ab9d66","737d39","928948","758344","ab8856"])
            for _ in range(rng.randint(4,9)):
                scale=rng.uniform(.095,.46)
                fine.put("grass",(x+rng.gauss(0,.32),y+rng.gauss(0,.31),.012),
                         (scale*.23,scale*.45,scale*.67),color(c,rng.uniform(.88,1.16)),
                         rng.random()*TAU,mat=4)
        for obj in clip.world.cover.values():
            x,y=sub(obj.pos,ORIGIN)
            for _ in range(30):
                a=rng.random()*TAU
                r=rng.uniform(.5,6.)
                w=rng.uniform(.05,.28)
                fine.put("stone",(x+r*cos(a),y+r*sin(a),.015),(w*1.2,w,w*.58),
                         rng.choice(["836e53","bea57a","8e855e","a49875"]),a,rng.randrange(6))
    for _ in range(2800):
        x,y=rng.uniform(-202,-46),rng.uniform(-98,63)
        for _ in range(rng.randint(2,5)):
            w=rng.uniform(.025,.21)
            fine.put("stone",(x+rng.gauss(0,1),y+rng.gauss(0,.8),.012),
                     (w*1.25,w,w*.64),rng.choice(["807457","c6b582","908563","b8aa84"]),
                     rng.random()*TAU,rng.randint(1,4))
    for _ in range(4600):
        x,y=rng.uniform(-206,-46),rng.uniform(-93,64)
        if abs(y-17+sin(x*.02)*6)<3.:
            continue
        c=rng.choice(["888346","b39c5e","8b8646","b3a461","948c46","79793f"])
        s=rng.uniform(.07,.40)
        for k in range(rng.randint(4,11)):
            scale=rng.uniform(.5,1.15)*s
            fine.put("grass",(x+rng.gauss(0,.26),y+rng.gauss(0,.23),.009),
                     (scale*.34,scale*.51,min(.235,scale*.43)),color(c,rng.uniform(.87,1.16)),
                     rng.random()*TAU,mat=4)
    return m.finish(),dynamic.finish(),fine.finish()


def soldier(m, pos, heading, heavy, blue, action, moving, stride, seconds, *,
            detailed=True, patient=False, dragging=False, aid=False, fire=False, down_age=5.,
            battle=False, raised=0.):
    """FK torso and separate jointed limbs. The casualty follows the tow path."""
    x,y=pos
    c,s=cos(heading),sin(heading)
    skin="bd8968"
    coat="464e3b" if blue else "79624a"
    pants="42483b" if blue else "705c48"
    edges="747659" if blue else "a18b63"
    vest="303c32" if blue else "564334"
    boot="2d2a23"
    glove="463b2d"
    gun="222726"
    tape="597783" if blue else "a37258"
    if battle:
        tape="499bd6" if blue else "dc603e"
        pants="394436" if blue else "705039"
        coat="424e3c" if blue else "885d40"
    pack="5b6049" if blue else "766044"
    smooth="round" if detailed else "stone"
    def P(a,b,z):
        return (x+a*c-b*s,y+a*s+b*c,z)
    def obj(kind,local,scale,col,angle=0):
        m.put(kind,P(*local),scale,col,heading+angle,mat=5)
    def box(local,scale,col,angle=0):
        obj("box",local,scale,col,angle)
    def bone(a,b,r,col,shape="cyl"):
        m.rod(P(*a),P(*b),r,col,shape,n=8 if detailed else 5,mat=5)
    def torso(pelvis,neck):
        bone(pelvis,neck,.385 if heavy else .345,coat,"round")
        bottom=tuple(.79*a+.21*b for a,b in zip(pelvis,neck))
        top=tuple(.23*a+.77*b for a,b in zip(pelvis,neck))
        bone(bottom,top,.408 if heavy else .39,vest,"box")
        if detailed:
            for sign in (-1,1):
                bone((bottom[0]+.172,.148*sign,bottom[2]),(top[0]+.16,.148*sign,top[2]),
                     .047,pack,"box")
            for j in (-1,0,1):
                box((bottom[0]+.212,j*.113,bottom[2]+.069),(.075,.099,.188),edges)
                box((bottom[0]+.217,j*.113,bottom[2]+.112),(.077,.11,.038),vest)
            box((bottom[0],0,bottom[2]-.085),(.32,.442,.084),boot)
        midx=(bottom[0]+top[0])*.5
        midz=(bottom[2]+top[2])*.5
        bx=midx-(.285 if heavy else .246)
        box((bx,0,midz+.044),(.265 if heavy else .157,.385,.52 if heavy else .36),pack)
        if detailed:
            for k in (-.136,.136):
                box((bx-.012,k,midz+.06),(.28 if heavy else .166,.044,.51 if heavy else .392),vest)
            box((bx-.13,0,midz),(.069,.245,.204),coat)
            box((bx-.175,0,midz+.036),(.016,.22,.079),tape)
            if heavy:
                bone((bx,0,midz+.31),(bx,-.001,midz+.41),.14,edges)
                bone((bx,-.16,midz+.21),(bx-.04,-.16,midz+.69),.009,gun)
    def head(fwd,lat,z):
        obj(smooth,(fwd,lat,z),(.26,.25,.315),skin)
        obj(smooth,(fwd-.012,lat,z+.079),(.355,.34,.279),coat)
        obj("cyl",(fwd-.004,lat,z+.05),(.346,.348,.066),tape)
        obj(smooth,(fwd+.027,lat,z+.039),(.399,.35,.064),vest)
        if detailed:
            box((fwd+.115,lat,z-.011),(.063,.246,.069),"282e28")
            box((fwd+.126,lat,z-.009),(.051,.209,.046),"38474b")
            box((fwd+.117,lat,z-.074),(.061,.068,.059),skin)
            for sign in (-1,1):
                box((fwd-.022,lat+.15*sign,z-.014),(.106,.06,.156),vest)
                box((fwd-.018,lat+.18*sign,z-.01),(.055,.018,.09),edges)
            box((fwd+.142,lat,z+.104),(.049,.083,.074),gun)
    if patient:
        # Forward points from the patient to the helper. Keep the shoulders
        # within reach, and the legs trailing the body along the ground.
        collapse=max(0.,1.-down_age/.46)
        lift=collapse*1.08
        bx=.02
        bone((-.31,0,.18+lift*.52),(.32,0,.22+lift),.36,vest,"box")
        box((-.04,0,.145+lift*.66),(.55,.44,.265),coat)
        box((.155,0,.302+lift*.73),(.335,.39,.122),pack)
        box((.155,0,.364+lift*.73),(.075,.29,.02),tape)
        for d in (-1,1):
            sway=sin(seconds*8+d)*.037 if dragging else 0
            knee=(-.559,.12*d+sway,.16+(d+1)*.067+lift*.31)
            ankle=(-.96,.161*d+sway,.11)
            bone((-.213,d*.103,.19+lift*.55),knee,.168,pants)
            bone(knee,ankle,.143,pants)
            box((-.969,d*.159+sway,.127),(.239,.143,.164),boot)
            elbow=(.092,d*.307,.142+lift*.65)
            bone((.228,d*.194,.245+lift*.79),elbow,.138,coat)
            bone(elbow,(.351 if dragging else -.116,d*.287,.258+lift*.64),.111,coat)
            obj(smooth,(.36 if dragging else -.143,d*.29,.259+lift*.64),(.126,.117,.127),glove)
        head(.429,0,.226+lift)
        if not dragging:
            bone((-.411,.369,.111),(.339,.39,.128),.088,gun,"box")
            bone((.306,.39,.128),(.667,.401,.129),.04,gun)
        return
    cycle=stride*TAU/(1.64 if not dragging else 1.15)
    walking=moving and not aid
    kneel=aid or action in ("自行包扎","伏低","伏低恢复","完成安置")
    crouched=not moving and action in ("掩护观察","观察","射击","压制射击","警戒")
    hip_z=.50 if kneel else .69 if dragging else .71 if crouched else .904
    if battle and crouched:
        hip_z=.63+.29*raised
    if walking:
        hip_z+=.037*sin(2*cycle+.6)
    else:
        hip_z+=.006*cos(seconds*3)
    lean=.23 if aid or dragging else .15 if walking or crouched else .066
    shoulder_z=hip_z+(.428 if aid or dragging else .515)
    torso((0,0,hip_z),(lean,0,shoulder_z+.047))
    head(lean+.073,0,shoulder_z+.209)
    for j,sign in enumerate((-1,1)):
        phase=cycle+pi*j
        hip=(0.,.116*sign,hip_z)
        swing=sin(phase)
        if kneel:
            ankle=(.31 if j else -.405,sign*.14,.095)
            knee=(.321 if j else .033,sign*.14,.481 if j else .121)
        else:
            stride_x=.31 if not dragging else -.205
            step=stride_x*swing if walking else (-.146 if j else .15)
            lift=max(0,cos(phase))*(.203 if not dragging else .087) if walking else 0.
            ankle=(step,sign*.147,.116+lift)
            dx,dz=ankle[0],ankle[2]-hip_z
            d=max(.1,sqrt(dx*dx+dz*dz))
            rise=sqrt(max(.002,.438**2-(d*.5)**2))
            knee=(dx*.5-dz/d*rise,sign*.143,hip_z+dz*.5+dx/d*rise)
        bone(hip,knee,.181,pants)
        bone(knee,ankle,.149,pants)
        obj(smooth,(knee[0]+.044,knee[1],knee[2]),(.157,.178,.185),vest)
        box((ankle[0]+.053,ankle[1],ankle[2]-.021),(.273,.157,.151),boot)
        if detailed:
            box((ankle[0]+.053,ankle[1],ankle[2]-.083),(.29,.158,.047),"232520")
            box((hip[0]-.02,sign*.217,hip_z-.092),(.166,.09,.196),pack)
        shoulder=(lean,.202*sign,shoulder_z)
        if aid or dragging:
            pulse=.037*sin(seconds*7) if aid else .01
            elbow=(lean+.161,sign*.295,shoulder_z-.294)
            hand=(.58,sign*.176,.39+pulse if aid else .535)
        elif action=="自行包扎":
            elbow=(lean+.054,.327*sign,shoulder_z-.273)
            hand=(lean+.297,.034*sign,shoulder_z-.228+.024*sin(seconds*9))
        else:
            elbow=(lean+(.046 if not j else .201),.298*sign,shoulder_z-.263)
            hand=(lean+(.278 if not j else .543),-.095,shoulder_z-(.119 if not j else .074))
        bone(shoulder,elbow,.149,coat)
        bone(shoulder,tuple(.57*a+.43*b for a,b in zip(shoulder,elbow)),.164,tape)
        bone(elbow,hand,.123,coat)
        obj(smooth,hand,(.151,.137,.135),glove)
    if not (aid or dragging or action=="自行包扎"):
        z=shoulder_z-.034
        end=1.21 if heavy else 1.002
        box((lean+.125,-.124,z),(.305,.086,.118),"333732")
        box((lean+.47,-.124,z),(.431,.112,.129),gun)
        box((lean+.416,-.124,z-.134),(.131,.091,.184),vest)
        bone((lean+.55,-.124,z),(lean+end,-.124,z),.052 if heavy else .043,gun)
        bone((lean+.36,-.124,z+.115),(lean+.59,-.124,z+.115),.063,gun)
        if heavy:
            box((lean+.447,-.23,z-.114),(.24,.216,.22),pack)
        if fire and not battle:
            obj("ball",(lean+end+.12,-.124,z),(.53,.244,.236),"ffbf41")
    elif detailed:
        bone((-.21,-.25,hip_z-.14),(-.306,-.227,shoulder_z+.261),.065,gun,"box")
