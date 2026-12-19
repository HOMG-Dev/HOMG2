"""Custom vernacular street details, village green, road signs and rural infrastructure."""
import random
import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from shapely import LineString, Point, contains_xy, union_all
from geo import *
from valley import curve,side,distance,interp,sample,lateral
from buildings import turned, INK, CLOUD, OAK, IRON, PINE
from surfaces import read, tone, mix, smooth, fbm, pbr, relief, grey, u8

def clutter(l):
    m=Mesh()
    for dx in (-.92,.92):
        m.box(dx,0,.659,.101,.131,1.42,"Timber")
    for j in range(7):
        for i in range(10-j//3):
            x=(i-4.5+j//3*.5)*.181+.035*(j%2)
            y=.365+sin(i*32+j*7)*.058
            m.tube((x,-.37,.11+j*.157),(x,y,.112+j*.157),.093,.088,"Bark",(134,112,88),7,False)
            m.tube((x,y,.112+j*.157),(x,y+.005,.112+j*.157),.072,mat='Paint',c=(184,146,105),sides=6)
    m.box(0,0,1.299,2.24,.925,.072,'Zinc',cap=("Powder",WHITE))
    m.save(l,'Cord','Props',collision=True,df=.27,rt=True)
    m=Mesh()
    for x,y,z in [(-.417,.05,0),(.397,-.043,0),(.225,-.066,.682)]:
        k=len(m.p)
        m.box(0,0,.314,.702,.69,.611,'Cladding',(192,170,132),cap=('Powder',WHITE))
        for f in (-1,1):
            for s in (-1,1):
                m.box(f*.322,s*.318,.34,.095,.116,.681,'Timber')
            for t in (.057,.569):m.box(0,.36*f,t,.724,.054,.102,'Timber')
        turned(m,k,x*.3,x,y,z)
    m.save(l,'Crates','Props',collision=True,df=.34,rt=True)
    m=Mesh()
    for x,col in [(-.363,(109,140,155)),(.337,(149,92,61))]:
        m.tube((x,0,0),(x,0,.907),.306,.306,'Zinc',col,sides=16)
        for z in (.088,.29,.679,.902):m.tube((x,0,z),(x,0,z+.031),.322,mat="Iron",c=IRON,sides=16)
        m.tube((x,0,.926),(x,0,.967),.299,mat='Powder',sides=16)
    m.save(l,'Tubs','Props',collision=True,rt=True)
    m=Mesh()
    for i in range(5):m.box(0,(i-2)*.112,.479,1.935,.099,.067,"Timber",cap=("Powder",WHITE) if i%4==0 else None)
    for i in range(3):m.box(0,-.286-.021*i,.646+i*.131,1.94,.071,.105,"Timber")
    for f in (-1,1):
        x=f*.76
        for y in (-.192,.18):
            m.tube((x,y,-.074),(x,y,.461),.043,mat='Iron',c=INK)
        m.beam((x,-.189,.248),(x,-.359,.949),.052,.063,'Iron',INK)
        m.beam((x,-.273,.421),(x,.265,.421),.06,.068,'Iron',INK)
        m.beam((x,.193,.421),(x,.193,.665),.047,.045,'Iron',INK)
        m.beam((x,-.27,.654),(x,.252,.654),.051,.059,'Iron',INK)
    m.save(l,'Bench','Props',collision=True,df=.42,rt=True)
    m=Mesh()
    for z,h,r,r2 in [(-.213,.61,.164,.16),(.39,3.2,.094,.059),(3.59,.3,.07,.145)]:
        m.tube((0,0,z),(0,0,z+h),r,r2,'Iron',IRON,sides=9)
    m.tube((0,0,3.88),(0,0,4.295),.141,.23,'Light',(202,186,151),8)
    m.tube((0,0,4.298),(0,0,4.557),.342,.051,'Zinc',sides=8)
    m.tube((0,0,4.322),(0,0,4.61),.342,.049,'Powder',sides=8)
    for i,j in circle(4):m.beam((i*.14,j*.14,3.839),(i*.241,j*.241,4.319),.029,.029,'Iron',INK)
    m.save(l,"Lantern","Props",collision=True,rt=True)
    m=Mesh()
    m.tube((0,0,-.075),(0,0,.741),.241,.28,'Zinc',(94,109,98),sides=12)
    m.tube((0,0,.739),(0,0,.762),.255,mat='Paint',c=INK,sides=12)
    for f in (-1,1):m.box(.276*f,0,.357,.057,.069,.808,c=IRON)
    m.save(l,"Bin","Props",collision=True)

def park(l,s):
    folder="09 Civic green"
    ground=Mesh()
    trim=Mesh()
    r=random.Random(231)
    # Snow-covered square with a cleared cross path and radial stone walks.
    tex=read("cobblestone_pavement")
    pattern=fbm((1024,1024),226)*.82+fbm((1024,1024),36)*.44
    snow=read('snow_01')
    pbr(l,'Flagstones',mix(tone(tex,(154,146,128)),tone(snow,(221,220,213)),smooth(.68+pattern*.87)),
        mix(read('cobblestone_pavement',norm=True),read('snow_01',norm=True),smooth(.68+pattern*.87)),.8)
    cx,cy=1.6,18.49
    def walk(a,b,width,kerb=True,ht=.096):
        p=(*a,ht-.09);q=(*b,ht-.09)
        s.paths.append((np.asarray([a,b]),width+.4))
        ground.beam(p,q,width,.18,'Flagstones')
        if kerb:
            for f in (-1,1):
                v=unit(cross((0,0,1),sub(q,p)))
                delta=add(times(v,f*width*.5),(0,0,.042))
                trim.beam(add(p,delta),add(q,delta),.146,.17,'Sill',cap=('Powder',WHITE))
    loop=[]
    for i,(x,y) in enumerate(circle(36)):
        p=(cx+x*5.86,cy+y*5.86)
        q=(cx+cos((i+1)*pi/18)*5.86,cy+sin((i+1)*pi/18)*5.86)
        ground.face([(cx,cy,.115),(*p,.115),(*q,.115)],"Flagstones",uv=[(cx/4.,cy/4.),(p[0]/4.,p[1]/4.),(q[0]/4.,q[1]/4.)])
        if i%9 not in (0,1,7,8):
            trim.beam((*p,.091),(*q,.091),.179,.216,'Sill',cap=('Paint',SNOW))
        loop.append(p)
    s.paths.append((np.array(loop),3.2))
    walk((cx,5.5),(cx,12.993),3.2)
    walk((cx,23.84),(cx,31.07),2.412)
    walk((cx-5.59,cy),(-20,cy),2.58)
    walk((cx+5.59,cy),(16.4,cy),2.58)
    walk((-25,-6.15),(25,-6.15),1.895,True,.15)
    walk((-25,5.99),(25,5.99),1.663,True,.139)
    walk((-19,-9.014),(22.34,-9.014),2.26,False,.127)
    for u in (-25,25):
        walk((u,5.97),(u,28.5),1.34)
    # Split paving around public entrance and two zebra crossings.
    for x in (-23.,22.9):
        for j in range(-6,7):
            z=.179-.071*abs(j*.536/4.2)**2
            ground.box(x,j*.536,z,2.82,.287,.026,'Sill',(236,232,206),bottom=False)
    for x in (-7.,12.,22.):
        ground.box(x,-7.69,.225,3.21,.903,.315,"Ashlar",cap=('Powder',WHITE))
        for i in (-1,0,1):
            l.instance("Thorn0","08 Undergrowth/Planters",(x+.991*i,-7.69,.319),r.uniform(0,360),r.uniform(.42,.63),210)
    # A local war memorial with carved plinth, bronze wreath, cast finial and snow shelf.
    plinth=Mesh()
    for z,sz,h,mat,col in [(0,4.62,.269,"Ashlar",WHITE),(.26,3.833,.248,"Sill",(187,181,172)),
        (.5,3.133,.241,"Sill",(173,167,162)),(.73,1.98,.456,"Ashlar",WHITE),
        (1.183,1.66,1.186,"Stone",(134,117,112)),(2.325,1.913,.211,"Sill",WHITE)]:
        plinth.box(0,0,z+h/2,sz,sz,h,mat,col,cap=('Powder',WHITE))
    for i in range(4):
        a=i*pi/2;b=a+pi/2
        pt=lambda t,w,z:(cos(t+pi/4)*w,sin(t+pi/4)*w,z)
        plinth.face([pt(a,.934,2.52),pt(b,.934,2.52),pt(b,.471,5.65),pt(a,.471,5.65)],"Stone",(119,123,130))
        plinth.face([pt(a,.48,5.65),pt(b,.48,5.65),(0,0,6.14)],"Powder")
        k=len(plinth.p)
        plinth.box(0,.855,1.78,1.135,.048,.804,'Iron',(115,94,68))
        for j in range(6):
            plinth.box(0,.886,1.551+.089*j,r.uniform(.425,.83),.019,.019,c=(199,180,138))
        turned(plinth,k,a)
    for x,y in circle(16):
        a=atan2(y,x)
        plinth.box(x*.352,.691,3.17+y*.352,.079,.067,.137,'Iron',(141,108,60))
    plinth.save(l,'Obelisk','Props',collision=True,df=1,rt=True)
    l.place('Obelisk',folder,(cx,cy,.1))
    for f in (-1,1):
        for x in (-10.45,11.342):
            l.place('Bench',folder,(x,cy+f*1.997,.019),180 if f>0 else 0)
            l.place('Bin',folder,(x+1.447,cy+f*1.979,.004),0)
            l.place('Lantern',folder,(x-2.157,cy+f*2.13,.025))
        for v in (-1,1):
            l.place('Bench',folder,(cx+v*2.362,cy+f*8.18,.028),-v*90)
            l.place('Lantern',folder,(cx+f*4.094,cy+v*5.309,.026))
        l.place("Lantern",folder,(3+f*4.41,-8.75,.12))
    for x in (-22.51,22.51):
        for y in (-11.21,-5.15):
            l.place('Bin',folder,(x,y,.09))
    for x in (-11.1,14.65,21.94):
        l.place('Bench',folder,(x,-8.89,.117))
    for p in (ground,trim):
        key='Square' if p is ground else 'Curbs'
        p.save(l,key,'Props',collision=True,df=.4,rt=True)
        l.place(key,folder)

def services(l,s):
    """Power route. Positions are taken from the actual road arc length."""
    folder="10 Utilities"
    m=Mesh()
    m.tube((0,0,-.62),(0,0,8.6),.151,.102,'Bark',(140,135,123),8)
    m.box(0,0,.97,.284,.294,2.524,'Sill',(190,188,179))
    for z in (8.09,7.159):
        m.box(0,0,z,.146,2.51,.157,"Timber",cap=('Powder',WHITE))
        for y in (-1.09,-.49,.49,1.09):
            m.tube((0,y,z+.04),(0,y,z+.39),.043,mat="Iron",c=INK,sides=6)
            for j in (.18,.28):
                m.tube((0,y,z+j),(0,y,z+j+.076),.105,.072,"Paint",(177,186,175),sides=6)
        for f in (-1,1):
            m.beam((0,0,z-.641),(0,f*.879,z),.058,.058,'Iron',INK)
    for z in (1.579,2.04):
        m.box(0,0,z,.305,.315,.074,"Iron",INK)
    m.save(l,"PowerPole",'Props',collision=True,rt=True)
    m=Mesh()
    m.beam((0,0,5.821),(0,-1.1,6.74),.056,.057,'Zinc')
    m.beam((0,0,6.627),(0,-1.876,6.848),.083,.087,'Zinc')
    m.box(0,-1.784,6.794,.364,.738,.172,'Zinc',cap=('Paint',SNOW))
    m.box(0,-1.784,6.687,.289,.523,.055,'Light',(218,213,166))
    m.save(l,'RoadLight','Props',rt=True)
    # Split at the river so that the footings are clear of the deck.
    for route,path in enumerate([s.county,s.lanes[1],s.lanes[2],s.lanes[6]]):
        wires=Mesh()
        L=distance(path)[-1]
        schedule=np.arange(14,L-6,32.6 if not route else 29)
        prev=None
        for j,q in enumerate(schedule):
            if not route and abs(q-s.crossing)<50:prev=None;continue
            p=interp(path,[q-.5,q+.5])
            unitvec=unit((*np.diff(p,axis=0)[0],0))
            a=atan2(unitvec[1],unitvec[0])
            x,y=local(*p.mean(axis=0),degrees(a),0,6.156 if not route else 4.064)
            if contains_xy(s.occupied,x,y) or contains_xy(s.roadshape.buffer(-.639),x,y):continue
            if not route and abs(x)<25 and abs(y)<30:
                x,y=local(*p.mean(axis=0),degrees(a),0,7.37)
            z=s.z(x,y)
            if z<s.water+.8:continue
            l.place("PowerPole",folder,(x,y,z),degrees(a),label=f'Pole {route} {j:03}',cull=775)
            if not route and (abs(x)<246 and abs(y)<206 or j%4==0):
                l.place("RoadLight",folder,(x,y,z),degrees(a),cull=442)
            if prev is not None:
                px,py,pz,pa=prev
                if hypot(px-x,py-y)<52:
                    for n,(dy,dz) in enumerate([(-1.09,8.4),(-.49,8.4),(.49,8.4),(1.09,8.4),(-1.09,7.473),(1.09,7.473)]):
                        if route>0 and n<4:continue
                        if not route and abs(x)>290 and n in (1,2,4):continue
                        b=(*local(px,py,pa,0,dy),pz+dz)
                        e=(*local(x,y,degrees(a),0,dy),z+dz)
                        p=b
                        for k in range(1,10):
                            t=k/9
                            v=add(lerp(b,e,t),(0,0,-(.66+n*.032)*4*t*(1-t)))
                            wires.tube(p,v,.022 if n<4 else .031,mat="Paint",c=(38,39,40),sides=3,closed=False)
                            p=v
            prev=(x,y,z,degrees(a))
        if wires.p:
            wires.save(l,f'Overhead_{route}','Props',rt=False)
            l.place(f'Overhead_{route}',folder)
    marker=Mesh()
    marker.box(0,0,.373,.142,.159,1.04,"Sill",cap=("Powder",WHITE))
    marker.box(0,0,.703,.159,.168,.241,c=INK)
    for sign in (-1,1):marker.box(.085*sign,0,.714,.016,.108,.087,c=(219,126,43))
    marker.save(l,'Delineator','Props')
    for f in (-1,1):
        edges=side(s.county,f*4.816)
        for t in np.arange(12,distance(edges)[-1],36):
            p,q=interp(edges,[t,t+.4])
            if np.linalg.norm(p-s.bridge)<69 or np.linalg.norm(p)<184:continue
            l.instance('Delineator',folder,(*p,s.z(*p)),degrees(atan2(*(q-p)[::-1])),cull=473)

def local(x,y,yaw,u,v):
    a,b=rz(radians(yaw),u,v)
    return x+a,y+b
def signs(l,s):
    # Village board, local speed limit and the bus shelter. All painted vector motifs are originals.
    def typeface(size):
        for name in ('C:/Windows/Fonts/arialbd.ttf','DejaVuSans-Bold.ttf'):
            try:return ImageFont.truetype(name,size)
            except OSError:continue
        return ImageFont.load_default(size)
    im=Image.new('RGB',(1024,256),(228,225,210));d=ImageDraw.Draw(im)
    d.rounded_rectangle((12,12,1012,244),radius=22,outline=(46,50,53),width=12)
    d.text((512,134),'СНЕЖНЫЙ',font=typeface(153),anchor='mm',fill=(42,45,47))
    pbr(l,'VillageSign',np.array(im),rough=.58)
    im=Image.new('RGBA',(512,512),(0,0,0,0));d=ImageDraw.Draw(im)
    d.ellipse((3,3,508,508),fill=(239,234,222,255),outline=(166,51,33,255),width=49)
    d.text((256,245),'40',font=typeface(256),anchor='mm',fill=(28,36,42,255))
    pbr(l,'LimitSign',np.array(im),mask=True,two=True)
    m=Mesh()
    for dx in (-1.061,1.061):m.tube((dx,0,-.24),(dx,0,2.663),.069,mat='Zinc')
    m.box(0,0,2.29,3.43,.122,.885,'Zinc',cap=('Paint',SNOW))
    m.face([(1.682,.069,1.88),(-1.682,.069,1.88),(-1.682,.069,2.701),(1.682,.069,2.701)],"VillageSign",
        uv=((0,1),(1,1),(1,0),(0,0)))
    m.tube((0,0,2.73),(0,0,3.54),.055,mat='Iron',c=IRON)
    m.face([(.486,.084,2.68),(-.486,.084,2.68),(-.486,.084,3.652),(.486,.084,3.652)],'LimitSign',
        uv=((0,1),(1,1),(1,0),(0,0)))
    m.save(l,'VillageSign','Props',collision=True,rt=True)
    for q,f in [(s.crossing+139,1),(LineString(s.county).project(Point(233,-146)),-1)]:
        a,b=interp(s.county,[q-.5,q+.5])
        yaw=degrees(atan2(*(b-a)[::-1]))
        p=local(*a,yaw,0,6.64*f)
        l.place('VillageSign','11 Roadside',(*p,s.z(*p)),yaw+90*f)
    bus=Mesh()
    bus.box(0,0,.103,6.65,2.734,.243,'Sill')
    bus.box(0,-1.19,1.55,5.9,.172,2.676,'PlasterOld',(146,191,199))
    for f in (-1,1):
        bus.box(f*2.868,0,1.532,.139,2.31,2.624,'Plaster',(142,167,174))
        bus.box(f*2.87,1.14,1.533,.168,.158,2.675,c=INK)
    bus.box(0,0,2.884,6.41,2.61,.237,'Zinc',cap=('Powder',WHITE))
    bus.box(.39,-1.055,1.668,1.783,.117,1.23,'Timber')
    for t in (-1,0,1):bus.box(.39+t*.524,-.981,1.675,.464,.043,.956,"Sill",(234,220,183))
    bus.box(0,1.329,2.837,6.331,.145,.341,'Zinc',(89,119,129))
    bus.save(l,'BusShelter','Props',collision=True,rt=True,df=.71)
    l.place('BusShelter','11 Roadside',(-88.5,9.2,.011),180)
    for x in (-89.73,-87.34):l.place('Bench','11 Roadside',(x,9.74,.224),180)
    s.paths.append((np.array([[-97,5.2],[-85,5.2],[-80,4.2]]),3.8))


def drifts(l,s):
    from scipy.ndimage import gaussian_filter1d
    rng=np.random.default_rng(7129)
    exits=union_all([LineString(a).buffer(1.97) for a,b in s.paths])
    for j,line in enumerate([s.county]+s.lanes):
        def excluded(a):return a is not line
        other=union_all([LineString(a).buffer(5.2 if a is s.county else 3.73) for a in
            [s.county]+s.lanes+s.tracks if excluded(a)]).union(exits)
        width=4.2 if j==0 else 2.67
        m=Mesh()
        for sign in (-1,1):
            phases=distance(line)
            rough=gaussian_filter1d(rng.normal(0,.167,len(line)),1.24)
            accum=.26+np.sin(phases*.13)*.083+np.sin(phases*.069)*.058+rough
            shift=width+.476+rough*.52
            at=side(line,sign*shift)
            openroad=contains_xy(other,*at.T)
            if not j:openroad|=(abs(phases-s.crossing)<46)
            accum[openroad]=-.46
            accum[~openroad]=np.clip(accum[~openroad],.134,.63)
            profile=np.array([-.748,-.351,.038,.348,.865])
            xy=line[:,None,:]+sign*lateral(line)[:,None,:]*(shift[:,None]+profile)[:,:,None]
            z=s.z(xy[:,:,0],xy[:,:,1])
            z+=accum[:,None]*np.array([.21,.73,1,.651,.12])-.018
            z[:,[0,-1]]-=.143
            z[openroad]-=.45
            col=np.broadcast_to(np.float32([[144,136,126],[189,183,169],[242,241,230],[250,250,250],[225,222,211]]),(*z.shape,3)).copy()
            col+=(rough*96)[:,None,None]
            m.grid(np.dstack([xy,z]),'Powder',xy/1.85,u8(col),flip=sign>0)
        m.save(l,f'Drift_{j}','Roads')
        l.place(f'Drift_{j}','04 Routes/Ploughed verges')
    # Soft snow backs against yard walls, with cuts where the gates swing open.
    m=Mesh()
    for line in s.fence_lines:
        p,q=np.array(line.coords)
        n=max(4,int(line.length))
        path=np.linspace(p,q,n)
        normal=lateral(path)
        xy=path[:,None,:]+normal[:,None,:]*np.array([-.62,-.176,.13,.51])[None,:,None]
        z=s.z(xy[:,:,0],xy[:,:,1])-.032
        z+=np.array([-.05,.21,.27,-.032])[None,:]*rng.uniform(.55,1.41,(n,1))
        m.grid(np.dstack([xy,z]),'Powder',xy/2.19,flip=True)
    m.save(l,"Footings","Props")
    l.place("Footings","06 Enclosures")

def populate(l,s):
    clutter(l)
    for i,(x,y,a,key) in enumerate(s.garden_props):
        if contains_xy(s.occupied.buffer(-.28),x,y):continue
        l.place(key,"06 Enclosures/Farm stores",(x,y,.004),a,cull=346,label=f'{key} {i:02}')
    park(l,s)
    services(l,s)
    signs(l,s)
    vehicles(l,s)
    drifts(l,s)


def vehicles(l,s):
    """A few parked, weathered utility cars at off-road stops."""
    for v,paint in enumerate([(141,62,48),(81,119,139),(209,201,174),(79,102,88)]):
        m=Mesh()
        van=v==3
        m.box(0,0,.423,4.08,1.59,.238,'Iron',(51,52,48))
        m.box(0,0,.717,4.358,1.82,.497,'Paint',paint)
        m.box(.075,0,.949,4.123,1.81,.117,'Paint',paint)
        m.box(1.567,0,1.035,1.08,1.772,.061,'Zinc',paint,cap=('Powder',WHITE))
        back=-2.033 if van else -1.575
        rb=-2.018 if van else -1.132
        front=1.181
        h=1.991 if van else 1.539
        if not van:
            m.box(-1.828,0,1.009,.562,1.811,.096,'Paint',paint,cap=('Powder',WHITE))
        for f in (-1,1):
            m.box(f*2.166,0,.491,.127,1.848,.128,'Zinc')
            u=front if f>0 else back
            top=.657 if f>0 else rb
            m.face([(u,-f*.893,1),(u,f*.893,1),(top,f*.768,h),(top,-f*.768,h)],'Window',(185,196,197))
            m.box(f*2.187,0,.608,.037,.42,.131,c=(205,201,164))
            for a in (-1,1):
                m.box(f*2.187,a*.639,.82,.044,.361,.169,'Light' if f>0 else 'Paint',CLOUD if f>0 else (147,44,35))
                m.beam((u,a*.902,.991),(top,a*.765,h),.068,.075,'Paint',paint)
                m.tube((1.397*f,.754*a,.367),(1.397*f,.954*a,.367),.349,mat='Paint',c=(34,33,33),sides=14)
                m.tube((1.397*f,.954*a,.367),(1.397*f,.966*a,.367),.217,mat='Zinc',c=(176,174,157),sides=12)
                m.tube((1.397*f,.966*a,.367),(1.397*f,.972*a,.367),.127,mat='Paint',c=(82,84,78),sides=8)
            m.face([(front*f if f>0 else back,f*.897,1),(back if f>0 else front,f*.897,1),
                    (rb if f>0 else .657,f*.765,h),(.657 if f>0 else rb,f*.765,h)],'Window',(151,163,174))
            for x in (-.294,):
                m.beam((x,.904*f,.985),(x,f*.768,h),.077,.073,'Paint',paint)
                m.box(x,.918*f,.762,.018,.016,.43,c=INK)
            if van:
                m.face([(-.32,f*.902,1.),(back,f*.902,1.),(rb,f*.78,h),(-.32,f*.78,h)],'Zinc',paint)
                m.box(-1.182,.828*f,1.525,1.583,.044,.784,'Zinc',paint)
            m.box(.748,1.017*f,1.055,.168,.25,.136,'Paint',paint)
            m.box(.771,1.017*f,1.122,.154,.248,.024,'Powder')
            for dx in (-1.187,-.095):m.box(dx,.926*f,.908,.165,.028,.027,'Zinc')
            m.box(.0,f*.922,.53,2.135,.035,.074,'Zinc')
            m.box(-.02,.903*f,.975,4.075,.033,.046,'Iron',INK)
        m.box((rb+.657)/2,0,h,.774-rb,1.624,.125,'Paint',paint,cap=('Powder',WHITE))
        m.box(2.19,0,.828,.025,.761,.218,'Iron',INK)
        for z in (.77,.83,.89):m.box(2.214,0,z,.031,.756,.014,'Zinc')
        m.save(l,f'Car{v}','Props',rt=True,df=.67,collision=True)
    for idx,x,y,yaw in [(0,-16,-8.4,2),(3,24.76,-19.77,93),(1,27.7,15.61,86),
                        (2,-57,-6.7,3),(0,82,-6.3,1),(1,-76,62,-7),(3,308,150,12)]:
        if not contains_xy(s.occupied,x,y):
            l.place(f'Car{idx}','11 Roadside/Parked', (x,y,s.z(x,y)+(.125 if x==-16 else .018)),yaw,cull=624)
            a,b=rz(radians(yaw),4,0)
            s.paths.append((np.array([(x-a,y-b),(x+a,y+b)]),2.21))
