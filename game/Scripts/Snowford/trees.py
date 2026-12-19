"""Winter tree geometry, frost cutouts, reed beds, hedges and stubble."""
import random
import cv2
from scipy.spatial import cKDTree
from shapely import Point, contains_xy, union_all, LineString, prepare
from geo import *
from valley import sample,side,interp,distance
from surfaces import u8

def silhouettes(l):
    r=random.Random(419)
    def surface(key,paint,n=1024):
        # Dilate colour into transparent texels to keep twig tips from getting dark fringes.
        im=np.zeros((n,n,4),'uint8')
        paint(im)
        rgb=im[:,:,:3].copy()
        pad=cv2.dilate(rgb,np.ones((5,5),'uint8'),iterations=2)
        im[:,:,:3]=np.where((im[:,:,3]>0)[:,:,None],rgb,pad)
        im[:5,:,3]=im[-5:,:,3]=0
        im[:,:4,3]=im[:,-4:,3]=0
        l.texture(key,im)
        l.mat(key,key,rough=.86,mask=True,two=True,glow={'TwigSpray':.32,'SpruceSpray':.14}[key])
    def line(im,p,q,c,w=1):
        cv2.line(im,(int(p[0]),int(p[1])),(int(q[0]),int(q[1])),(*c,255),max(1,int(w)),cv2.LINE_AA)
    def twig(im):
        def split(p,a,L,width,k):
            for t in range(6):
                a+=r.uniform(-.19,.19)
                q=p[0]+cos(a)*L/6,p[1]+sin(a)*L/6
                thick=(1-.59*t/6)*width
                line(im,p,q,(85,76,67),thick+2)
                if r.random()<.91:line(im,(p[0],p[1]-thick*.47),(q[0],q[1]-thick*.47),
                    r.choice([(221,224,218),(235,234,223),(192,189,181)]),max(2,thick*.61))
                if k>0 and t>=1 and r.random()<.73:
                    split(q,a+(-1)**t*r.uniform(.39,1.05),L*(1-.56*t/6)*r.uniform(.49,.79),max(2.4,width*.48),k-1)
                if not k and r.random()<.49:
                    line(im,q,(q[0]+r.uniform(-14,14),q[1]-r.uniform(6,19)),(173,169,145),r.randrange(2,6))
                p=q
        split((510,1023),-pi/2,792,19,3)
        split((508,923),-2.18,576,11,3)
        split((508,928),-1.09,495,13,3)
    def conifer(im):
        line(im,(512,1022),(508,44),(84,76,55),26)
        for j in range(23):
            for f in (1,-1):
                y=984-j*38+r.uniform(-8,8)
                length=r.uniform(.76,1.18)*(y/980)**.62*407
                base=(508,y);end=(508+f*length,y-r.uniform(.31,.87)*length)
                line(im,base,end,(46,60,48),14)
                snowy=r.uniform(.37,.91)
                for k in range(24):
                    x,v=lerp(base,end,k/24.)
                    tx=x+r.uniform(17,98)*f;ty=v-r.uniform(18,118)
                    line(im,(x,v),(tx,ty),(53,72,58),12)
                    for a in range(16):
                        pp=lerp((x,v),(tx,ty),r.random())
                        qq=(pp[0]+r.uniform(-12,28)*f,pp[1]-r.uniform(6,24))
                        line(im,pp,qq,r.choice([(69,84,64),(43,62,54),(57,68,57)]),r.uniform(2,6))
                    if r.random()<snowy:
                        line(im,(x-f*5,v-7),(tx-f*6,ty-2),r.choice([(195,206,204),(219,222,218),(152,159,161)]),r.uniform(8,24))
                if r.random()<.9:line(im,base,end,(228,233,233),r.uniform(11,28))
    surface("TwigSpray",twig)
    surface("SpruceSpray",conifer)

def spray(m,p,q,half,mat,tint=WHITE,roll=0):
    axis=unit(sub(q,p))
    v=unit(cross(axis,(0,0,1))) if abs(axis[2])<.9999 else (0.,1.,0.)
    extent=times(add(times(v,cos(roll)),times(cross(axis,v),sin(roll))),half)
    m.face([sub(p,extent),sub(q,extent),add(q,extent),add(p,extent)],mat,tint,
           uv=((0,.998),(0,.001),(1,.001),(1,.998)))
def deciduous(l,i):
    r=random.Random(10130+i)
    m=Mesh()
    big=i in (0,1)
    height=[13.9,12.5,16.31,10.98,13.47][i]
    spread=[5.95,5.17,3.24,4.36,3.75][i]
    color=[(149,137,125),(138,118,96),(255,251,244),(174,157,136),(225,217,198)][i]
    rad=[.358,.326,.189,.273,.213][i]
    bot=(0,0,-.281);branches=[]
    # Irregular trunk, root flare and a few exposed limbs.
    for k in range(8):
        a=r.random()*2*pi
        m.tube((cos(a)*rad*2.91,sin(a)*rad*2.91,-.063),(0,0,.63),rad*.39,rad*.574,'Bark',color,5,False)
    for k in range(14):
        t=k/14.
        top=add(bot,(r.uniform(-.182,.182),r.uniform(-.193,.193),height/14.))
        m.tube(bot,top,rad*(1.09-t)*(1.38 if k==0 else 1),rad*(1.09-t-1/14),'Bark',color,10 if k<5 else 7,False,1.42,.63)
        if k>=2:
            for j in range((2 if k%2==1 else 1) if big else 2):
                a=2.39*k+pi*j+r.uniform(-.49,.49)
                L=(1-.48*t)*spread*r.uniform(.61,1.18)
                lift=(height-bot[2])*r.uniform(.44,1.04)
                branches.append((lerp(bot,top,r.uniform(.1,.75)),a,L,lift,rad*(1-t*.73)*r.uniform(.32,.54)))
        bot=top
    for start,a,L,lift,radius in branches:
        p=start
        for k in range(5):
            a+=r.uniform(-.31,.29)
            q=add(p,(cos(a)*L*(.25-k*.024),sin(a)*L*(.25-k*.024),lift*r.uniform(.118,.25)))
            m.tube(p,q,radius*(1-.165*k),max(.013,radius*(.84-.165*k)),"Bark",color,6,False,1.2,.49)
            if k>0:
                for j in range(1 if k!=3 else 2):
                    ang=a+(-1)**(k+j)*r.uniform(.4,1.33)
                    length=r.uniform(.68,1.66)*(.65+.35*L/spread)
                    b=lerp(p,q,r.uniform(.3,.88))
                    z=r.uniform(-.049,1.26)
                    c=add(b,(cos(ang)*length,sin(ang)*length,z))
                    m.tube(b,c,max(.021,radius*.35),.013,'Bark',color,4,False,1.,.41)
                    h=r.uniform(1.09,2.24)
                    for sign in (1,-1):
                        yaw=ang+r.uniform(.14,.85)*sign
                        tip=add(c,(cos(yaw)*h,sin(yaw)*h,r.uniform(.64,1.95)))
                        spray(m,lerp(b,c,.55),tip,h*.61,"TwigSpray",mul(WHITE,r.uniform(.78,1.04)),r.uniform(-1.3,1.3))
                    if k==3:spray(m,b,add(c,(r.uniform(-.64,.64),r.uniform(-.64,.64),1.74)),1.14,"TwigSpray",WHITE,a)
            p=q
        spray(m,lerp(start,q,.89),add(q,(cos(a)*1.61,sin(a)*1.61,1.74)),1.27,"TwigSpray")
    m.save(l,"Birch"+str(i),"Groves")
def spruce(l,i):
    r=random.Random(321+i*23)
    m=Mesh()
    h=[12.41,16.12,9.4][i]
    w=[3.74,3.24,2.84][i]
    m.tube((0,0,-.26),(.14,-.08,h),.244,.047,'Bark',(137,122,109),sides=9)
    for ring in range(17):
        t=ring/17
        z=h*(.152+.833*t)
        L=(1.-t)**.76*w
        for j in range(8):
            a=pi*j*.25+ring*1.41+r.uniform(-.122,.14)
            p=(.14*t,-.08*t,z+r.uniform(-.14,.14))
            delta=L*r.uniform(.74,1.09)
            q=(p[0]+cos(a)*delta,p[1]+sin(a)*delta,p[2]-L*r.uniform(.17,.38)+.21*t)
            if t<.7:m.tube(p,q,.067*(1-t),.014,"Bark",(106,102,88),4,False,1.42,.57)
            spray(m,p,q,.46*L,"SpruceSpray",mul(WHITE,r.uniform(.68,1.07)),r.uniform(-.443,.44))
            for f in (-1,1):
                yaw=a+f*.71
                r0=lerp(p,q,.42)
                tip=add(r0,(cos(yaw)*delta*.525,sin(yaw)*delta*.525,-delta*.24+.155))
                spray(m,r0,tip,.336*L,'SpruceSpray',WHITE,-f*.82)
    m.save(l,'Spruce'+str(i),'Groves')
def ground_cover(l):
    r=random.Random(4321)
    # Snow-capped stones with facets from independent radial profiles.
    for i in range(3):
        m=Mesh()
        low=[(cos(a)*r.uniform(.66,1.12),sin(a)*r.uniform(.64,.89),-.46) for a in np.linspace(0,2*pi,11)[:-1]]
        for k,(scale,z) in enumerate(((1.19,.18),(.76,.55),(.43,.679),(.09,.741))):
            high=[(cos(a)*scale*r.uniform(.81,1.21),sin(a)*.724*scale*r.uniform(.76,1.22),z+r.uniform(-.076,.084)) for a in np.linspace(0,2*pi,11)[:-1]]
            for j in range(10):
                f=(j+1)%10
                m.face((low[j],low[f],high[f],high[j]),"Powder" if k>1 else "Stone",WHITE if k>1 else (141,136,127))
            low=high
        for j in range(1,9):m.face((low[0],low[j],low[j+1]),"Powder")
        m.save(l,f'Boulder{i}','Groves')


def populate(l,s):
    silhouettes(l)
    for i in range(5):deciduous(l,i)
    for i in range(3):spruce(l,i)
    ground_cover(l)
    g=np.random.default_rng(592)
    r=random.Random(172)
    paths=union_all([LineString(a).buffer(w/2+.39) for a,w in s.paths])
    village=s.occupied.buffer(2.74).union(paths).union(s.roadshape.buffer(.5))
    prepare(village)
    blockers=s.occupied.union(paths).union(s.roadshape.buffer(-.45))
    prepare(blockers)
    bins=defaultdict(list)
    group='07 Tree belts/'
    def plant(x,y,scale,pine=False,zone='Village',deliberate=False,variant=None):
        if abs(x)>996 or abs(y)>996:return
        if not deliberate and (contains_xy(village,x,y) or (abs(x)<27 and -13<y<34)):return
        if deliberate and contains_xy(blockers,x,y):return
        ix=int(x//6);iy=int(y//6)
        if any((x-u)**2+(y-v)**2<((scale+b)*2.72)**2 for a in range(ix-2,ix+3) for j in range(iy-2,iy+3) for u,v,b in bins[a,j]):return
        z=s.z(x,y)
        if z<s.water+.71:return
        bins[ix,iy].append((x,y,scale))
        key=variant or (('Spruce'+str(r.randrange(3))) if pine else ('Birch'+str(r.randrange(5))))
        l.instance(key,group+zone,(x,y,z-.093),r.uniform(0,360),(scale,scale,scale*r.uniform(.88,1.09)),0,pitch=r.uniform(-2,2),roll=r.uniform(-2,2))
        s.grove.append((x,y,scale*(3.1 if pine else 3.9)))
    for x,y,k,h in [
        (-17,15,1,.88),(18,18,3,.97),(-16,27,2,1.02),(16,27,0,.85),(-8,32,3,.81),
        (24,7,2,.84),(-24,10,1,.72),(-22,-11,1,.86),(24,-12,4,.97),(27,-26,2,.96),(-21,-26,0,.92),
        (-55,27,2,.85),(-45,25,1,.81),(-73,29,2,.92),(-82,34,4,1.02),(-95,27,0,.87),
        (-41,-6,4,.92),(49,7,3,.77),(69,8,4,.96),(-3,-29,1,.81),(48,-9,2,.65)]:
        plant(x,y,h,deliberate=True,variant='Birch'+str(k))
    for x,y,k in [(306,153,.68),(300,142,.89),(304,129,.63),(322,127,.87),
                  (337,143,.92),(340,145,.78),(315,177,.77),(340,124,.92)]:
        plant(x,y,k,deliberate=True,variant=r.choice(('Birch1','Birch2','Birch3')))
    for x,y,k in s.garden_trees:
        plant(x,y,k*.84,False,deliberate=False,variant=r.choice(('Birch2','Birch4')))
    for x,y in g.uniform(-212,212,(1320,2)):
        if x*x+y*y<213**2 and (abs(x)>27 or abs(y)>35):
            if np.hypot(x,y)<106 and r.random()<.52:continue
            plant(x,y,r.uniform(.53,1.05),r.random()<.16)
    for i,(x,y) in enumerate(s.river[::3]):
        sign=1 if i%2 else -1
        off=side(s.river[(i*3)-1:(i*3)+2],sign*r.uniform(21,44)) if i and i*3<len(s.river)-1 else None
        if off is not None and r.random()<.73:
            plant(*off[1],r.uniform(.72,1.18),r.random()<.13,'Along creek')
    for line in (s.county,)+tuple(s.tracks):
        for sign in (-1,1):
            ismain=line is s.county
            band=side(line,sign*g.uniform(8 if ismain else 5,13 if ismain else 9,len(line)))
            for x,y in band[::17 if ismain else 7]:
                if r.random()>.39:continue
                if abs(x)<177 and abs(y)<175:continue
                plant(x,y,r.uniform(.58,1.08),r.random()<.18,'Roads')
    for x,y,radius,count in [
        (-762,95,68,183),(-559,344,33,74),(-370,407,34,79),(-339,481,45,78),
        (-332,43,77,189),(-318,-442,84,198),(-218,188,48,84),(-95,-202,49,79),
        (222,21,42,76),(296,-189,59,119),(461,-374,48,98),(865,-482,94,172),
        (-215,-884,98,186),(103,541,55,119),(215,701,78,112),
        (552,510,98,213),(943,653,78,162),(-476,891,58,78),(-853,-701,58,109)]:
        shape=g.uniform(.36,.92);a=r.random()*pi
        for dx,dy in g.normal(size=(count,2))*radius*.64:
            ox,oy=rz(a,dx,dy*shape)
            plant(x+ox,y+oy,r.uniform(.57,1.19),r.random()<.7,'Copses')
    edgepts=[]
    for edge in s.fieldedges:
        ll=distance(edge)[-1]
        xy=interp(edge,np.arange(0,ll,4.3))
        edgepts.append(xy)
        if r.random()<.47:
            begin=r.randrange(0,len(xy)//2)
            for x,y in xy[begin:begin+25:3]:
                plant(x+r.uniform(-1,1),y+r.uniform(-1,1),r.uniform(.64,.98),False,'Windbreaks')
    # Ground cover is batched by species. Reject road, path and building footprints in bulk.
    def scatter(xy,category,scale):
        xy=np.asarray(xy,float).reshape(-1,2)
        xy=xy[(np.abs(xy)<999).all(axis=1)]
        xy=xy[~contains_xy(blockers,*xy.T)]
        if category!='Stones':
            xy=xy[~((abs(xy[:,0])<15)&(xy[:,1]>6)&(xy[:,1]<32))]
        xyz=np.column_stack((xy,s.z(*xy.T)))
        for x,y,z in xyz:
            if z<s.water-.32:continue
            t=r.uniform(*scale)
            if category=='Stones':
                k='Boulder'+str(r.randrange(3))
                l.instance(k,'08 Undergrowth/Bank', (x,y,z-.097),r.random()*360.,(t,t*r.uniform(.71,1.3),t*r.uniform(.58,1.1)),535)
            elif category=='Hedge':
                l.instance('Thorn'+str(r.randrange(2)),'08 Undergrowth/Thorn',(x,y,z-.09),r.random()*360,t,456)
            else:
                v=(2 if category=='Reed' and r.random()<.45 else (1 if r.random()<.42 else 0))
                l.instance('Reeds'+str(v),'08 Undergrowth/'+category,(x,y,z-.025),r.random()*360,(t,t,t*r.uniform(.64,1.16)),339 if v else 228)
    for sign in (-1,1):
        bank=side(s.river,sign*(sample(s.rwidth,*s.river.T)+2.96))
        xy=np.repeat(bank,3,axis=0)+g.normal(0,2.1,(len(bank)*3,2))
        scatter(xy,'Reed',(.58,1.72))
        scatter(xy[::8],'Stones',(.32,1.51))
        scatter(xy[::14],'Hedge',(.58,1.43))
        belt=side(s.county,sign*6.42)
        scatter(belt+g.normal(0,.934,belt.shape),'Verge',(.38,.91))
    grove=np.array(s.grove)[:,:2]
    scatter(np.repeat(grove,3,axis=0)+g.normal(0,2.29,(len(grove)*3,2)),'Thicket',(.61,1.4))
    scatter(grove[::3]+g.normal(0,2.3,grove[::3].shape),'Hedge',(.6,1.39))
    around=[]
    for a in s.fence_lines:
        pts=interp(np.asarray(a.coords),np.arange(.22,a.length,.74))
        around.extend(pts+g.normal(0,.32,pts.shape))
    scatter(around,'Garden',(.28,.84))
    scatter(around[::16],'Hedge',(.48,1.01))
    # Herbaceous cover around hedges, tree pits, narrow roadside drainage and the grain yard.
    clusters=[]
    for x0,y0,rad in s.grove:
        if abs(x0)<235 and abs(y0)<230:
            clusters.extend(g.normal(size=(19,2))*[.97,.74]+[x0,y0])
    for center in ((-59,13),(-52,12),(-46,23),(-18,9),(17,-13),(25,-14),(18,14),(-12,24),
                   (-19,-7),(-86,8),(304,141),(323,143),(335,139),(317,133)):
        clusters.extend(g.normal(size=(72,2))*[1.95,1.22]+center)
    scatter(clusters,'Garden',(.31,.96))
    scatter(clusters[::19],'Hedge',(.28,.76))
    pts=np.vstack(edgepts)
    scatter(pts+g.normal(0,.561,pts.shape),'Stubble',(.53,1.21))
    scatter(pts[::13]+g.normal(0,.73,pts[::13].shape),'Hedge',(.41,1.39))
    print('Winter trees',len(s.grove),'placements',sum(map(len,l.placed.values())),flush=True)
