"""Terrain, the creek and the rural road network. +Y is down on the sketch."""
import random
import cv2
from scipy.interpolate import CubicSpline
from scipy.spatial import cKDTree
from scipy.ndimage import map_coordinates
from shapely import Polygon, LineString, Point, box, union_all, get_parts
from shapely.affinity import rotate, translate
from geo import *
from surfaces import noise,fbm,smooth,u8,clamp

def curve(points,step=1.5):
    a=np.array(points,'f')
    s=np.r_[0.,np.cumsum(np.linalg.norm(np.diff(a,axis=0),axis=1))]
    return CubicSpline(s,a,bc_type='natural')(np.linspace(0,s[-1],int(s[-1]/step)+1))
def distance(a):
    return np.r_[0,np.cumsum(np.linalg.norm(np.diff(a,axis=0),axis=1))]
def lateral(a):
    v=np.gradient(a,axis=0)
    v=v/np.linalg.norm(v,axis=1,keepdims=True)
    return np.stack([-v[:,1],v[:,0]],1)
def side(a,t):
    return a+lateral(a)*np.asarray(t).reshape(-1,1)
def interp(a,t):
    s=distance(a)
    return np.stack([np.interp(t,s,a[:,j]) for j in (0,1)],axis=-1)
def pix(points,w,span):
    return np.round((np.asarray(points)/span+.5)*w).astype(np.int32)
def mask_dist(lines,w=2001,span=2000):
    canvas=np.ones((w,w),'uint8')
    for path in lines:cv2.polylines(canvas,[pix(path,w-1,span)],False,0,1)
    return cv2.distanceTransform(canvas,cv2.DIST_L2,5)*(span/(w-1))
def sample(a,x,y):
    x,y=np.broadcast_arrays(np.array(x,dtype='f'),np.array(y,dtype='f'))
    return map_coordinates(a,[(y.ravel()+1000),(x.ravel()+1000)],order=1,mode='nearest').reshape(x.shape)

class Site:
    def __init__(self):
        self.river=curve([(-1030,-854),(-926,-826),(-845,-772),(-770,-626),(-708,-477),
            (-624,-296),(-563,-153),(-546,-10),(-517,111),(-473,250),(-441,340),(-396,448),
            (-334,544),(-236,586),(-80,591),(48,598),(164,648),(293,748),(394,886),(476,1035)],1.9)
        self.county=curve([(-1010,771),(-898,677),(-759,681),(-647,648),(-550,556),(-483,435),
            (-431,350),(-345,215),(-277,157),(-209,120),(-146,37),(-112,9),(-80,0),
            (-37,0),(2,0),(44,0),(92,0),(128,-8),(165,-32),(227,-136),(277,-269),
            (347,-378),(439,-455),(465,-560),(404,-660),(337,-758),(341,-865),(412,-925),
            (530,-905),(723,-908),(814,-894),(898,-825),(1010,-763)],1.35)
        # Straighten the high street across the central green.
        self.county[:,1]*=smooth((abs(self.county[:,0])-70)/27)
        j=LineString(self.river).intersection(LineString(self.county))
        self.bridge=np.array(j.coords[0])
        self.crossing=LineString(self.county).project(j)
        self.lanes=[
            curve([(-99,4),(-88,-32),(-83,-67),(-62,-98),(-12,-115),(65,-110),(122,-87),(156,-39),(153,-21)]),
            curve([(-31,0),(-31,-29),(-33,-66),(-26,-95),(-17,-114)]),
            curve([(37,0),(37,-33),(39,-63),(53,-94),(58,-112)]),
            curve([(-85,-56),(-36,-53),(-3,-54),(37,-54),(91,-64),(143,-65)]),
            curve([(-31,0),(-31,32),(-30,67),(-23,103),(12,136),(34,174)]),
            curve([(37,0),(37,31),(43,60),(72,97),(120,136),(171,151)]),
            curve([(-141,30),(-107,52),(-66,54),(-31,55),(5,55),(40,55),(97,47),(134,24),(164,-31)]),
            curve([(-117,49),(-97,90),(-65,121),(-23,133),(11,135),(60,128),(96,118)]),
            curve([(-91,-20),(-139,-22),(-168,-44),(-193,-102),(-233,-157)]),
            curve([(94,0),(93,-31),(93,-65),(108,-97)]),
            curve([(-84,-42),(-120,-78),(-136,-119),(-141,-168)]),
        ]
        self.tracks=[
            curve([(-232,-157),(-325,-254),(-377,-410),(-400,-663),(-490,-830),(-497,-1003)],3.2),
            curve([(-141,-166),(-144,-260),(-93,-341),(53,-380),(254,-350),(324,-344)],2.8),
            curve([(-850,673),(-818,450),(-850,292),(-875,130),(-882,-39),(-836,-293)],3),
            curve([(34,173),(-11,275),(-31,411),(-23,522)],3),
            curve([(170,151),(265,184),(477,136),(640,99),(868,134),(1004,190)],3),
            curve([(356,165),(338,313),(395,479),(470,640),(627,742),(892,790)],3),
            curve([(278,-273),(482,-188),(691,-209),(1010,-269)],3),
            curve([(-276,155),(-246,304),(-168,417),(-83,443),(-32,433)],3.2),
            curve([(706,-908),(705,-705),(674,-489),(692,-209),(653,30),(642,101)],3.1),
            curve([(-647,649),(-639,798),(-686,1006)],3.2),
            curve([(-168,-125),(-268,-79),(-372,5),(-419,146)],3.1),
        ]
        self.paths=[]; self.plot_objects=[]; self.homes=[]; self.blocks=[]
        self.grove=[];self.fieldedges=[];self.understory=[];self.footprints=[]
        self.roadshape=union_all([LineString(self.county).buffer(5.9)]+
            [LineString(a).buffer(3.55) for a in self.lanes]+[LineString(a).buffer(2.55) for a in self.tracks])
        self.wet=LineString(self.river).buffer(24)
        self.terrain()
        self.farms()
        self.nearwater=cKDTree(self.river)
        self.nearmain=cKDTree(self.county)
        self.nearlanes=cKDTree(np.concatenate(self.lanes))
        self.neartracks=cKDTree(np.concatenate(self.tracks))
    def terrain(self):
        shape=(2001,2001)
        g=np.random.default_rng(117)
        y,x=np.mgrid[-1000:1001,-1000:1001].astype('f')
        d=mask_dist([self.river])
        self.rwidth=18+2.5*np.sin(x*.018+y*.009)+1.75*np.cos(y*.037)+noise(shape,26,g=g)*1.15
        self.bank=d-self.rwidth
        cut=mask_dist([self.county])
        flat=smooth((np.hypot(x,y)-198)/216)
        rolling=(np.sin(x/203+y/470)*3.8 + np.sin(y/106-x/534)*3.2 + noise(shape,266,g=g)*5.3
            + noise(shape,90,g=g)*.84 + 6.4 + 12*clamp((abs(y)-780)/220))
        hills=(np.maximum(rolling,-.35)*flat)*smooth((d-45)/227)
        hills+=flat*noise(shape,48,g=g)*.27*smooth((d-40)/60)
        hills*=smooth((np.hypot(x-self.bridge[0],y-self.bridge[1])-43)/35)
        hummock=noise(shape,17,g=g)*.16+noise(shape,5,g=g)*.084+noise(shape,2,g=g)*.024
        road_clear=smooth((cut-5.3)/5.4)
        base=hills+hummock*road_clear*(.08+flat*.92)
        self.bed=base-6.1*(1-smooth((self.bank+10)/23))
        self.bed+=noise(shape,4,g=g)*.23*clamp(1-abs(self.bank)/14)
        self.bed+=np.sin(y*.015+x*.04)*.012*road_clear
        self.surface=base
        self.water=-3.45
        self.height=self.bed.copy()
    def z(self,x,y):
        # Interpolate the same NW-SE triangles written by terrain(), including on steep banks.
        if np.isscalar(x) and np.isscalar(y):
            u=min(1000.,max(0.,500.+x*.5));v=min(1000.,max(0.,500.+y*.5))
            i=min(int(u),999);j=min(int(v),999)
        else:
            u=np.clip(500.+x*.5,0,1000);v=np.clip(500.+y*.5,0,1000)
            i=np.minimum(u.astype(int),999);j=np.minimum(v.astype(int),999)
        a=u-i;b=v-j
        grid=self.height[::2,::2]
        h=(grid[j,i]*(1-np.maximum(a,b))+grid[j+1,i+1]*np.minimum(a,b)
           +grid[j,i+1]*np.maximum(a-b,0)+grid[j+1,i]*np.maximum(b-a,0))
        return float(h) if np.isscalar(h) else h
    def farms(self):
        r=random.Random(437)
        boundary=box(-1000,-1000,1000,1000)
        open_area=boundary.difference(union_all([self.wet.buffer(16),self.roadshape.buffer(5),
            Point(0,0).buffer(200,quad_segs=20)]))
        divisions=[
            ([(-1010,-1010),(123,-1010),(41,-303),(-241,-108),(-602,43),(-1010,-30)],-8),
            ([(123,-1010),(1010,-1010),(1010,-178),(285,-183),(41,-303)],10),
            ([(41,-303),(285,-183),(1010,-178),(1010,462),(481,512),(49,306),(-75,-86)],-13),
            ([(-1010,-30),(-602,43),(-241,-108),(41,-303),(-75,-86),(49,306),(-32,610),(-486,399),(-1010,580)],18),
            ([(-1010,580),(-486,399),(-32,610),(49,306),(481,512),(1010,462),(1010,1010),(-1010,1010)],-7)]
        self.fields=[]
        for bounds,ang in divisions:
            poly=Polygon(bounds).buffer(-4).intersection(open_area)
            y=-1460
            while y<1400:
                h=r.uniform(110,263); x=-1500+r.uniform(0,145)
                while x<1420:
                    w=r.uniform(129,318)
                    patch=rotate(box(x+4,y+3,x+w-3,y+h-3),ang,origin=(0,0))
                    for geom in get_parts(patch.intersection(poly).buffer(-4).buffer(4)):
                        if geom.geom_type!="Polygon" or geom.area<3800 or r.random()<.074: continue
                        kind=r.choice([0,0,1,2,3,3,4])
                        self.fields.append((geom,radians(ang+r.choice([0,0,0,90])),kind))
                        if r.random()<.39:self.fieldedges.append(np.asarray(geom.exterior.coords))
                    x+=w
                y+=h
        print(len(self.fields),'cultivated parcels, crossing', self.bridge,flush=True)

def terrain(l,s):
    # 64 welded tiles. The inner four share a denser 12 cm colour map.
    for j in range(8):
        for i in range(8):
            ox,oy=i*250-1000,j*250-1000
            center=(i in (3,4) and j in (3,4))
            k=125
            yy,xx=np.mgrid[0:k+1,0:k+1].astype('f')*2
            x=xx+ox;y=yy+oy
            z=s.z(x,y)
            dx=s.z(x+1,y)-s.z(x-1,y);dy=s.z(x,y+1)-s.z(x,y-1)
            n=np.stack((-dx,-dy,np.full_like(z,2)),2)
            n/=np.linalg.norm(n,axis=-1,keepdims=True)
            p=np.stack((xx,yy,z),2).reshape(-1,3)
            uv=np.stack((x,y),2).reshape(-1,2)
            ids=np.arange((k+1)**2).reshape(k+1,k+1)[:-1,:-1].flatten()
            m=np.zeros_like(ids)
            faces=np.vstack([np.stack([ids,ids+1,ids+k+2,m],1),np.stack([ids,ids+k+2,ids+k+1,m],1)])
            key=f'Valley_{j}{i}'
            l.mesh(key,'Land',['Snowpack' if center else 'Pasture'],p,n.reshape(-1,3),uv/5.33,
                   WHITE,faces,macro=uv/(500. if center else 2000.)+.5,collision=True,rt=True,shadow=True)
            l.place(key,'02 Land/Surface',(ox,oy,0),tag='SF_Ground')
    print('4 km2 ground ready',flush=True)

def ground_atlas(l,s,center=False):
    """Bake tracks, harvested fields, drifts and shadowing at parcel scale, in small tiles."""
    from grass import field_parameters
    band,g=field_parameters(s)
    span=500 if center else 2000
    w=4096 if not center else 2048
    mpp=span/w
    fields=np.zeros((w,w),'uint16')
    edge=np.zeros((w,w),'uint8')
    prints=np.zeros((w,w),'uint8')
    shelter=np.zeros((w,w),'uint8')
    for i,(p,_,_) in enumerate(s.fields):
        pts=pix(p.exterior.coords,w,span)
        cv2.fillPoly(fields,[pts],i+1)
        for hole in p.interiors:cv2.fillPoly(fields,[pix(hole.coords,w,span)],0)
        cv2.polylines(edge,[pts],True,195,max(1,round(1.55/mpp)))
    for line in [s.county]+s.lanes+s.tracks:
        width=13 if line is s.county else 7.4 if any(line is a for a in s.lanes) else 5.6
        cv2.polylines(prints,[pix(line,w,span)],False,156,round(width/mpp))
    for a,b in s.paths:
        cv2.polylines(prints,[pix(a,w,span)],False,218,round(b/mpp),cv2.LINE_AA)
    for x,y,r in s.grove:
        cv2.circle(shelter,tuple(pix([x,y],w,span)),max(1,round(r/mpp)),133,-1)
        cv2.circle(prints,tuple(pix([x,y],w,span)),max(1,round(r*.31/mpp)),198,-1)
    for poly in s.blocks:
        cv2.fillPoly(shelter,[pix(poly.exterior.coords,w,span)],255)
    edge=cv2.GaussianBlur(edge,(0,0),.8/mpp)
    prints=cv2.GaussianBlur(prints,(0,0),.44/mpp)
    shelter=cv2.GaussianBlur(shelter,(0,0),1.18/mpp)
    size=(2048,2048)
    clouds=fbm(size,round(2048*55/span))
    streak=fbm(size,round(2048*12/span))
    result=np.empty((w,w,3),'uint8')
    for a in range(0,w,256):
        part=slice(a,a+256)
        idx=fields[part]; planted=idx>0
        y,x=np.mgrid[a:a+256,:w].astype('f')*mpp-span*.5
        detail=g.standard_normal(y.shape,dtype='f')
        haze=cv2.remap(clouds,((x/span+.5)*2048),((y/span+.5)*2048),cv2.INTER_LINEAR)
        grit=cv2.remap(streak,((x/span+.5)*2048),((y/span+.5)*2048),cv2.INTER_LINEAR)
        dry=clamp((haze+grit*.56+.35*detail-.57)*.85)
        banks=sample(s.bank,x,y)
        d=clamp((9-abs(banks-4))*.15)
        footprint=prints[part]/255.
        shade=shelter[part]/255.
        furrow=x*band[idx,1]-y*band[idx,0]+grit*.15
        groove=abs(np.sin(furrow*np.pi/np.maximum(.1,band[idx,2])))
        tractor=abs(((furrow+band[idx,5])%np.maximum(.1,band[idx,3]))-1.55)
        tire=clamp(1-abs(tractor-.85)*2.85)
        rows=(1-groove)*band[idx,6]*.44+tire*.36
        tilled=clamp(.087+band[idx,4]+(haze*.11+grit*.113+detail*.07)+rows)
        blend=np.where(planted,tilled,.085+.43*dry+grit*.09+haze*.05)
        blend=clamp(blend+edge[part]/640.+d*.43+footprint*.47+shade*.35)
        # Thaw patches reveal warm soil along worn paths, field boundaries and tree bases.
        thaw=smooth((blend-.42+grit*.17+haze*.04)*3.65)
        f=clamp((.76*blend+.43*thaw))[:,:,None]
        earth=np.float32((109,88,64))+(grit*9+detail*6)[:,:,None]
        rgb=(np.float32((236,242,248))*(1-f)+earth*f)
        rgb-=(shade*35+footprint*12+d*13+grit*6+detail*3.6)[:,:,None]
        result[part]=u8(rgb)
    key='AtlasVillage' if center else 'AtlasFields'
    l.texture(key,result)
    l.mat('Snowpack' if center else 'Pasture','Windblown','WindblownN',macro=key)
    if not center:
        cv2.imwrite(str(OUT/'fields.jpg'),zoom_rgb(result,1280))
def zoom_rgb(img,w):
    return cv2.cvtColor(cv2.resize(img,(w,w),interpolation=cv2.INTER_AREA),cv2.COLOR_RGB2BGR)

def ribbon(s,a,width,kind,index):
    # A road crown with soft shoulders. The bridge deck is independent of the carved bed.
    main=kind=='Pavement'
    base=distance(a)
    steps=np.linspace(0.,base[-1],max(len(base),int(np.ceil(base[-1]/.63))+1))
    a=interp(a,steps)
    base=distance(a)
    count=len(a)
    xx=np.float32((-1,-.985,-.9,-.78,-.44,0,.44,.78,.9,.985,1))
    v=xx*width*.5
    xy=a[:,None,:]+lateral(a)[:,None,:]*v[None,:,None]
    ht=s.z(xy[:,:,0],xy[:,:,1])
    # Place the crown over terrain creases between consecutive cross sections.
    probes=.5*(xy[1:]+xy[:-1])
    diff=s.z(probes[:,:,0],probes[:,:,1])-(ht[1:]+ht[:-1])*.5
    boost=np.maximum(diff-.024,0)
    ht+=np.maximum(np.pad(boost,((0,1),(0,0))),np.pad(boost,((1,0),(0,0))))
    if main:
        crossing=abs(base-s.crossing)
        ht=ht*smooth((crossing[:,None]-45)/7)+.17*smooth((52-crossing[:,None])/24)
    else:
        crossing=np.full(count,10000)
    lift=(.166 if main else .103 if kind=='Lane' else .117)+.0007*index
    ht=ht+lift-.075*abs(xx)**2
    ht[:,[0,-1]]-=.085
    if main:
        b=clamp((47-crossing)/4)
        ht[:,[0,-1]]+=.065*b[:,None]
    uv=np.empty((*xy.shape[:2],2))
    uv[:,:,0]=xx*.5+.5;uv[:,:,1]=base[:,None]/(width*4.)
    pts=np.concatenate([xy,ht[:,:,None]],2)
    m=Mesh()
    m.grid(pts,kind,uv,flip=True)
    return m

def bridge(l,s):
    m=Mesh()
    deck=Mesh()
    def pt(x,y,z):
        q=interp(s.county,[s.crossing+x-.2,s.crossing+x+.2])
        t=(q[1]-q[0]); t/=np.linalg.norm(t)
        p=q.mean(0)+np.array([-t[1],t[0]])*y-s.bridge
        return (*p,z+(.17*smooth(np.array((52-abs(x))/24))))
    def span(x1,x2,y,z,w,h,m,mat="Sill",c=WHITE,cap=None):
        m.beam(pt(x1,y,z),pt(x2,y,z),w,h,mat,c,cap=cap)
    for x in range(-42,42,3):
        span(x,x+3,0,-.29,10.25,.7,deck,'Sill',(191,189,181))
        for y in (-4.68,4.68):
            span(x,x+3,y,.145,1.08,.22,deck,"Sill",cap=("Powder",WHITE))
            span(x,x+3,y*1.105,-.32,.16,1.2,deck,"Sill",(180,183,177))
            for z in (.51,.81,1.23):
                span(x,x+3,y*1.065,z,.076,.084,m,"Iron",(90,104,110),cap=("Paint",SNOW))
            if x%6==0:
                m.beam(pt(x,y*1.065,.17),pt(x,y*1.065,1.32),.136,.136,'Zinc')
            else:
                m.beam(pt(x,y*1.065,.22),pt(x,y*1.065,1.29),.086,.086,'Iron',(75,80,81))
            for off in (.6,1.2,1.8,2.4):
                m.beam(pt(x+off,y*1.065,.5),pt(x+off,y*1.065,1.21),.032,.035,'Iron',(94,101,103))
        for y in (-3.7,-1.5,1.5,3.7):
            span(x,x+3,y,-.85,.44,.83,deck,"Sill",(183,177,172))
    for x in (-37,-18,0,18,37):
        deck.beam(pt(x,-4.9,-1.25),pt(x,4.9,-1.25),1.37,.64,'Sill')
        for y in (-3.18,3.18):
            deck.tube(pt(x,y,-7),pt(x,y,-1.15),.95,.79,'Sill',(165,164,159),12)
        if abs(x)>36:
            deck.beam(pt(x,-5,-3.05),pt(x,5,-3.05),2.,5.5,'Ashlar')
    for e in (-1,1):
        for f in (-1,1):
            m.beam(pt(e*42,f*4.92,.12),pt(e*42,f*4.92,1.48),.44,.44,"Sill")
            m.beam(pt(e*42,f*4.92,1.48),pt(e*42,f*4.92,1.58),.52,.52,"Powder")
            for i in range(7):
                a=e*(42+3*i)
                p=4.85*f
                span(a,a+e*3,p,.74,.102,.265,m,'Zinc')
                span(a,a+e*3,p,.84,.18,.048,m,'Paint',SNOW)
                m.beam(pt(a,p,-.25),pt(a,p,.93),.15,.13,'Zinc')
    for key,mesh in [('CountyDeck',deck),('Parapets',m)]:
        mesh.save(l,key,'Crossing',collision=True,df=.65,rt=True)
        l.place(key,"03 Crossing",(*s.bridge,0),tag='SF_Ground' if key=='CountyDeck' else None)

def roads(l,s):
    for idx,(a,w,k) in enumerate([(s.county,8.4,"Pavement")]+[(a,5.35,"Lane") for a in s.lanes]+
                                 [(a,3.75,"Track") for a in s.tracks]):
        key="County" if not idx else f'{k}_{idx:02}'
        m=ribbon(s,a,w,k,idx)
        m.save(l,key,"Roads",collision=True,rt=True)
        l.place(key,"04 Routes/"+k,tag='SF_Ground')
    bridge(l,s)
    # The sheet extends under the bank. Ice width is driven by the shoreline, not a uniform stripe.
    t=distance(s.river)
    m=Mesh()
    v=lateral(s.river)
    for f in (-1,1):
        w=sample(s.rwidth,*s.river.T)
        ice_width=3.2+np.sin(.13*t+f*3)*1.4+1.3*np.sin(t*.051)+np.cos(t*.77+f)*.53
        hi=w-ice_width
        for p,q,k,z,sc in [(np.zeros_like(w),hi+.12,"Channel",.0,17),(hi,w+8.5,"Ice",.053,10)]:
            sides=np.linspace(p,q,6,axis=1)*f
            pts=s.river[:,None,:]+v[:,None,:]*sides[:,:,None]
            water=np.full(pts.shape[:2],s.water+z)
            if k=='Ice':water+=np.sin(t[:,None]*.31)*.021
            m.grid(np.dstack([pts,water]),k,pts/sc,flip=f>0)
    m.save(l,"RimeCreek","Crossing",collision=False,rt=True,shadow=False)
    l.place("RimeCreek","03 Crossing")
