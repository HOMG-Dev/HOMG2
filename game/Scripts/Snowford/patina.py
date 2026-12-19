"""Last metre of detail. Painted signs, trampled snow, foundation drifts and kitchen gardens."""
from geo import *
from valley import side, distance, interp, lateral, curve
from surfaces import mix, read, fbm, smooth, pbr, tone, noise, u8
from PIL import Image, ImageFont, ImageDraw
from shapely import Point, LineString, contains_xy
from buildings import INK,IRON,CLOUD,F,OPTIONS
import random

def print_masks(l):
    g=np.random.default_rng(340)
    s=(1024,1024)
    y,x=np.mgrid[-512:512,-512:512].astype('f')
    v=fbm(s,69)
    asphalt=read('snow_03')
    stone=read('snow_01')
    snow=tone(mix(stone,asphalt,smooth(.55+v*.64)),(188,180,167),1.2)
    coverage=smooth((.926-np.abs(x/512)+v*.18)*3.9)
    pbr(l,"Footpath",np.dstack((snow,coverage*255)),read('snow_03',norm=True),.91,mask=True)
    # Each boot is built from an imprint, welt, segmented tread and an offset raised rim.
    im=Image.new('RGBA',(192,384),(188,173,151,0))
    d=ImageDraw.Draw(im)
    d.rounded_rectangle((23,12,169,242),61,fill=(214,211,205,255))
    d.rounded_rectangle((23,203,169,370),38,fill=(217,214,201,255))
    d.rounded_rectangle((35,23,164,239),54,fill=(130,125,119,255))
    d.rounded_rectangle((38,209,165,361),36,fill=(137,125,115,255))
    for k in (72,106,140,174,211,276,309):
        d.line([(56,k-18),(99,k+4),(148,k-18)],(169,160,146,255),12)
    img=np.array(im).astype('f')
    img[:,:,:3]+=g.normal(0,11,(*img.shape[:2],1))
    img[g.random(img.shape[:2])<.053,3]=0
    img=np.array(Image.fromarray(u8(img)).resize((128,256)))
    pbr(l,'Boot',img,rough=.95,mask=True)

def paths(l,s):
    rng=random.Random(584)
    print_masks(l)
    lane=Mesh();prints=Mesh()
    for j,(x,y,a,idx) in enumerate(s.homes):
        from props import local
        w,d=OPTIONS[idx][:2]
        home=local(x,y,a,0,d*.5+1.77)
        gate=local(x,y,a,0,d*.5+3.84)
        road=[LineString(t) for t in (s.county,*s.lanes)]
        near=min(road,key=Point(gate).distance)
        edge=near.interpolate(near.project(Point(gate)))
        dest=np.array(edge.coords[0])
        dist=Point(gate).distance(edge)
        if dist<3.15 or dist>17:continue
        stop=4.16 if near is road[0] else 2.57
        vector=np.array(gate)-dest
        end=gate-vector*max(.083,1.-stop/dist)
        if np.linalg.norm(end-home)<1.13: continue
        points=curve([home,gate,end],.247) if np.linalg.norm(end-gate)>.22 else curve([home,end],.255)
        if LineString(points).length>17:continue
        if any(LineString(points).intersects(t) for t in s.blocks):continue
        half=rng.uniform(.57,1.15)
        ox=np.linspace(-1,1,6)
        xy=points[:,None,:]+lateral(points)[:,None,:]*ox[None,:,None]*half
        heights=s.z(xy[:,:,0],xy[:,:,1])+.025
        uv=np.empty_like(xy)
        uv[:,:,0]=ox[None,:]*.5+.5;uv[:,:,1]=distance(points)[:,None]/2.4
        lane.grid(np.dstack([xy,heights]),'Footpath',uv,flip=True)
        for line in range(1 if rng.random()<.31 else 2):
            lo=rng.uniform(-.34,.23)
            steps=np.arange(.34,distance(points)[-1]-.19,rng.uniform(.51,.69))
            for i,t in enumerate(steps):
                p,q=interp(points,[t-.06,t+.06])
                fw=unit((*(q-p),0.))
                rt=cross((0,0,1),fw)
                xx,yy=(p+q)*.5+np.array(rt[:2])*(lo+.104*(-1)**i+rng.uniform(-.031,.031))
                z=s.z(xx,yy)+.039+line*.003
                rr=rng.uniform(.079,.094)
                pts=[add((xx,yy,z),add(times(rt,rr*dx),times(fw,rr*2.04*dy))) for dx,dy in ((-1,1),(1,1),(1,-1),(-1,-1))]
                prints.face(pts,'Boot',uv=((0,0),(1,0),(1,1),(0,1)))
        # Drifts collect on two sides of the building. The porch remains open.
        for f in (-1,1):
            p=np.array(local(x,y,a,f*w*.5,-d*.5))
            q=np.array(local(x,y,a,f*w*.5,d*.51))
            center=np.linspace(p,q,21)
            xy=center[:,None,:]+lateral(center)[:,None,:]*np.array([.094,-.14,-.47,-.884])[None,:,None]*f
            z=s.z(xy[:,:,0],xy[:,:,1])
            h=np.array([.32,.265,.113,-.09])[None,:]*(.86+.18*np.sin(np.linspace(0,9.3,len(center)))[:,None])
            lane.grid(np.dstack([xy,z+h]),'Powder',xy/3.21,flip=f<0)
    lane.save(l,'Trampled','Village',rt=False,shadow=False)
    prints.save(l,'Bootprints','Village',rt=False,shadow=False)
    l.place('Trampled','06 Enclosures/Snow',cull=410)
    l.place('Bootprints','06 Enclosures/Snow',cull=285)

def market(l,s):
    # Retain the local house footprint and passage. Hang the signs on the two outer lintels.
    im=Image.new('RGB',(1024,256),(34,69,69))
    d=ImageDraw.Draw(im)
    try:font=ImageFont.truetype('C:/Windows/Fonts/arialbd.ttf',139)
    except OSError:font=ImageFont.load_default(134)
    d.rectangle((14,14,1010,242),outline=(203,195,153),width=5)
    d.text((512,132),'ПРОДУКТЫ',font=font,fill=(246,229,188),anchor='mm')
    pbr(l,"Grocer",np.array(im),rough=.63)
    shop=Mesh()
    shop.box(0,6.632,3.351,3.506,.126,.856,'Iron',IRON,cap=('Powder',WHITE))
    shop.face([(1.702,6.707,2.969),(-1.702,6.707,2.969),(-1.702,6.707,3.729),(1.702,6.707,3.729)],'Grocer',
        uv=((0,1),(1,1),(1,0),(0,0)))
    for i in (-1,1):
        shop.box(i*1.185,6.581,3.166,.052,.055,1.058,'Iron',INK)
        shop.box(i*3.792,5.374,2.954,4.572,1.052,.144,'WornPaint',cap=('Powder',WHITE))
        for j in range(14):
            shop.box(i*3.792+(j-6.5)*.322,5.846,2.804,.322,.046,.222,'Paint',CLOUD if j%2 else (86,112,97))
        shop.box(i*3.791,5.419,.653,2.184,.935,1.006,'Cladding',(167,136,92))
        for j in range(3):
            x=i*3.792+(j-1)*.693
            shop.box(x,5.437,1.259,.66,.747,.221,'Timber')
            for u in range(4):
                for v in range(4):
                    c=((176,107,69),(143,139,86),(192,158,94))[j]
                    xx=x+(u-1.5)*.138;yy=5.449+(v-1.5)*.151
                    shop.tube((xx,yy,1.356),(xx,yy,1.475+.036*sin(v*8+u)),.073,.053,'Paint',c,6)
    shop.save(l,'ProduceStall','Village',df=.45,rt=True,collision=True)
    l.place('ProduceStall','05 Village/Homestead 013',(53,-17,s.z(53,-17)-.009),1,label="Village grocery")
    # Protect the display counters from garden clutter.
    l.data['actors']=[a for a in l.data['actors'] if not (a['mesh'] in ('Crates','Cord','Tubs') and
        45<a['transforms'][0][0]<61 and -13<a['transforms'][0][1]<-9)]
    for k in (0,1):
        m=Mesh()
        m.box(0,0,.742,1.24,.938,.702,'Timber')
        for i in (-1,1):m.box(i*.618,0,.786,.126,1.02,.886,'Cladding')
        m.box(0,0,1.279,1.472,1.122,.085,'WornPaint' if k else 'Zinc',cap=('Powder',WHITE))
        m.box(0,.471,.645,.353,.061,.283,c=(49,50,42))
        m.save(l,'Hutch'+str(k),'Village',rt=True,collision=True,df=.51)
    for j,(x,y,angle,i) in enumerate(s.homes):
        if j%4!=0:continue
        from props import local
        px,py=local(x,y,angle,OPTIONS[i][0]/2+1.174,-1.975)
        if contains_xy(s.roadshape,px,py):continue
        l.place('Hutch'+str((j//4)%2),'06 Enclosures/Farm stores',
                (px,py,s.z(px,py)),angle,cull=235)
def populate(l,s):
    paths(l,s)
    market(l,s)
