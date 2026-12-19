"""Lots, farmyards, snow fences and street furniture."""
import random
from shapely import box, Point, LineString, union_all, contains_xy
from shapely.affinity import rotate, translate
from geo import *
from buildings import public, cottage, shed, OPTIONS, INK, CLOUD, IRON, OAK, turned
from valley import side, distance, interp, curve

def local(x,y,yaw,i,j):
    u,v=rz(radians(yaw),i,j)
    return x+u,y+v
def rect(x,y,yaw,w,d):
    return translate(rotate(box(-w*.5,-d*.5,w*.5,d*.5),yaw,origin=(0,0)),x,y)

def fences(l):
    for i in range(4):
        m=Mesh()
        if i==0:
            m.box(0,0,.515,2.45,.253,1.21,"Ashlar",scale=2.52,shade=True)
            m.box(0,0,1.159,2.45,.315,.079,"Sill",cap=("Powder",WHITE))
            m.box(1.161,0,.554,.266,.32,1.341,"Sill",cap=("Powder",WHITE))
        else:
            col=[WHITE,(104,130,142),(164,146,126),(105,125,103)][i]
            step=13 if i==1 else 11 if i==2 else 7
            for j in range(step):
                x=(j+.5)*2.45/step-1.225
                h=1.225+.037*cos(15*j) if i!=3 else .95
                m.box(x,0,h*.5-.015,2.45/step*(.83 if i!=3 else .49),.081,h,'Cladding',col,scale=2.,shade=True,cap=('Paint',SNOW))
            for z in (.315,.89 if i!=3 else .691):m.box(0,-.076,z,2.45,.08,.093,'Timber',(176,156,137))
            m.box(1.176,0,.618,.127,.135,1.452,'Timber',cap=('Paint',SNOW))
        m.save(l,'Fence'+str(i),'Props',df=.34,rt=True,collision=True)
    for i in (0,1):
        m=Mesh()
        col=IRON if i==0 else (74,99,90)
        for f in (-1,1):
            m.box(f*1.754,0,.654,.291,.322,1.645,'Sill',cap=('Paint',SNOW))
            k=len(m.p)
            for j in range(7):
                m.box(f*(j+.5)*.224,0,.69,.201,.078,1.246,'Cladding',col,cap=('Paint',SNOW))
            for z in (.193,1.162):m.box(f*.789,.062,z,1.582,.072,.072,c=IRON)
            m.beam((f*.12,.085,.219),(f*1.455,.085,1.154),.063,.063,'Zinc')
            turned(m,k,-f*1.43,-f*1.621,0)
        m.save(l,f'Gate{i}','Props',collision=True,rt=True,df=.4)

def fence(l,p,q,num,folder):
    dx=q[0]-p[0];dy=q[1]-p[1];length=hypot(dx,dy)
    n=max(1,round(length/2.45))
    for i in range(n):
        t=(i+.5)/n
        l.instance('Fence'+str(num),folder,(p[0]+t*dx,p[1]+t*dy,0),
                   degrees(atan2(dy,dx)),(length/n/2.45,1,1),390)

def layout(l,s):
    rng=random.Random(54)
    hall=public(l)
    homes=[cottage(l,i) for i in range(len(OPTIONS))]
    barns=[shed(l,i) for i in range(3)]
    fences(l)
    def building(proto,x,y,yaw,family,extra=1.0,manual=False):
        w,d,keys=proto
        shape=rect(x,y,yaw,w,d)
        if s.roadshape.intersects(shape.buffer(extra)) or any(shape.buffer(2.5).intersects(b) for b in s.blocks):
            if manual:print('Skipped conflicting lot',family,x,y)
            return None
        s.blocks.append(shape)
        label=f'{family} {len(s.blocks):03}'
        folder='05 Village/'+label
        for j,key in enumerate(keys):
            suffix=['Ground','First','Second'][j] if j<len(keys)-1 else 'Roof'
            tag={'First':'SF_Upper','Second':'SF_Third','Roof':'SF_Roof'}.get(suffix)
            l.place(key,folder,(x,y,s.z(x,y)-.009),yaw,label=f'{label} {suffix}',tag=tag)
        return shape
    building(hall,3,-18,0,'Town Hall',manual=True)
    s.paths.extend([(np.array([(3,-8),(3,-4)]),3.9),(np.array([(-18,-10),(23,-10)]),1.055)])
    # Individual lots nearest the green. The outer lanes are settled in a second pass.
    designs=[
        (-56,18,180,0),(-78,17,183,3),(-44,38,89,2),(-68,39,1,6),
        (-49,-17,1,1),(-70,-17,-4,9),(-49,-39,177,3),(-69,-39,179,4),
        (-15,-40,180,2),(6,-40,181,8),(24,-39,184,5),
        (53,-17,1,5),(76,-17,0,7),(54,-42,175,8),(76,-43,171,6),
        (56,17,181,2),(78,15,175,4),(61,38,-5,3),(107,21,-12,11),
        (112,-23,-6,3),(129,-44,-40,5),(112,-70,-9,9),
        (-110,-43,-64,8),(-116,-62,-70,2),(-145,-48,59,4),
        (-14,39,0,9),(7,40,-1,5),(25,39,-1,8),
        (-99,34,18,5),(-125,14,42,0),(-155,7,42,11),
        (-171,49,30,9),(-164,97,217,4),(-135,79,202,6),
        (-97,72,3,3),(-68,70,179,4),(-45,72,182,8),(-47,98,84,9),
        (-17,73,178,1),(5,73,183,4),(27,74,163,6),
        (-10,107,-36,2),(14,108,1,5),(41,107,0,8),
        (70,72,144,11),(89,87,141,8),(107,98,168,3),
        (105,65,168,2),(124,54,146,9),(147,37,51,6),(166,9,42,11),
        (-68,-74,-4,10),(-47,-71,-4,2),(-12,-71,1,9),(13,-71,1,7),
        (-8,-96,180,1),(14,-96,179,5),(30,-95,172,0),(65,-80,0,2),(87,-86,-4,3),
        (-55,-119,0,3),(-30,-133,0,4),(4,-134,4,11),(52,-130,2,0),
        (83,-120,9,2),(108,-108,20,6),(136,-100,15,4),
        (-97,-89,-35,3),(-121,-111,38,5),(-119,-148,58,0),
        (164,-72,-121,2),(195,-58,32,1),(211,-93,37,8),
        (170,-124,-105,6),(-182,-73,-17,3),(-198,-86,51,7)]
    for x,y,yaw,k in designs:
        if building(homes[k],x,y,yaw,'Homestead',1.94) is None:continue
        s.homes.append((x,y,yaw,k))
    occupied=[b.buffer(.6) for b in s.blocks]
    s.fence_lines=[]
    s.garden_trees=[]
    s.garden_props=[]
    for j,(x,y,yaw,k) in enumerate(s.homes):
        w,d,_=homes[k]
        def xy(u,v):return local(x,y,yaw,u,v)
        def spare(a,b,margin=.55):
            trial=LineString([a,b]).buffer(margin)
            return not s.roadshape.intersects(trial) and not any(trial.intersects(z) for z in occupied)
        # A front path to the nearest road with a slightly narrower pair of ruts on each approach.
        f0=xy(0,d/2+1.38)
        near=min((a.interpolate(a.project(Point(f0))) for a in map(LineString,[s.county]+s.lanes)),key=Point(f0).distance)
        s.paths.append((np.array([f0,xy(.1,d/2+2.98),near.coords[0]]),1.63))
        w2=w*.5+rng.uniform(1.74,3.09); f=d*.5+rng.uniform(3.45,4.36); b=-d*.5-rng.uniform(2.2,3.8)
        kind=rng.choice([0,0,1,2,2,3])
        if rng.random()>.12:
            folder='06 Enclosures'
            if spare(xy(-1.84,f),xy(1.84,f),.64):
                l.place('Gate'+str(kind%2),folder,(*xy(0,f),0),yaw,cull=325)
            spans=[((-w2,f),(-1.83,f)),((1.83,f),(w2,f)),((w2,f),(w2,b)),((-w2,b),(-w2,f)),((w2,b),(-w2,b))]
            for t,(a,c) in enumerate(spans):
                p,q=xy(*a),xy(*c)
                line=LineString([p,q])
                if not spare(p,q,.24) or any(line.distance(old)<.76 and line.intersection(old).is_empty for old in s.fence_lines): continue
                fence(l,p,q,kind,folder)
                s.fence_lines.append(line)
        for sign in (-1,1):
            if rng.random()<.74:
                u,v=xy(sign*(w*.5+.97),rng.uniform(b+.52,f-.44))
                s.garden_trees.append((u,v,rng.uniform(.61,1.01)))
            if rng.random()<.74:
                u,v=xy(sign*(w*.5-1.4),d*.5+.765)
                s.garden_props.append((u,v,yaw,rng.choice(('Cord','Cord','Crates','Tubs'))))
        if rng.random()<.82:
            for bx,by in [(rng.choice((-1,1))*rng.uniform(-4,4),-d/2-rng.uniform(5.6,8.3)),(w/2+6.86,-2),(-w/2-6.4,-3)]:
                entry=rng.randrange(3)
                u,v=xy(bx,by)
                a=yaw+rng.uniform(-6,6)
                trial=rect(u,v,a,*barns[entry][:2]).buffer(.9)
                if any(trial.intersects(t) for t in s.fence_lines):continue
                if any(trial.intersects(LineString(path)) for path,_ in s.paths):continue
                bld=building(barns[entry],u,v,a,'Outbuilding',1.28)
                if bld is not None:
                    occupied.append(bld.buffer(.71))
                    break
    s.occupied=union_all(occupied)
    print('Homes',len(s.homes),'total buildings',len(s.blocks),flush=True)

def build(l,s):
    layout(l,s)
    import farms
    farms.build(l,s)
    import props
    props.populate(l,s)
    import trees
    trees.populate(l,s)
    import patina
    patina.populate(l,s)
    import grass
    grass.populate(l,s)
