"""Walkable building kits, authored in local space. Front faces +Y. Roofs and storeys are separate assets."""
import random
from geo import *
INK=(48,53,55)
CLOUD=(225,223,209)
PINE=(132,81,51)
IRON=(62,68,69)
OAK=(112,77,49)
SHUT=(47,91,119)
F=.41
def turned(m,k,a,x=0.,y=0.,z=0.):
    cs,sn=cos(a),sin(a)
    m.p[k:]=[(x+i*cs-j*sn,y+i*sn+j*cs,z+h) for i,j,h in m.p[k:]]
    m.n[k:]=[(i*cs-j*sn,i*sn+j*cs,h) for i,j,h in m.n[k:]]

def trim_window(m,x,y,z,w,h,rng,trim,shutters,public):
    frame=trim if not public else (211,215,211)
    # Recessed panes, mullions and sill. The recess is built into the brick surround.
    tint=rng.choice([(102,119,126),(138,156,177),(204,206,196),(122,139,150),(156,160,161)])
    m.box(x,y,z,w-.03,.052,h-.03,"Window",tint)
    for v in (-1,1):
        m.box(x+v*(w*.5-.03),y+.013,z,.087,.155,h+.05,c=frame)
        m.box(x,y+.012,z+v*(h*.5-.018),w+.06,.15,.071,c=frame)
        if not public:
            m.box(x+v*(w*.5+.046),y+.156,z,.099,.087,h+.24,c=trim)
        if shutters:
            sx=x+v*(w*.75+.17)
            m.box(sx,y+.19,z,w*.46,.07,h+.06,"Cladding",shutters)
            for p in (-.41,.41):
                m.box(sx,y+.24,z+h*p,w*.47,.035,.067,c=mul(shutters,.8))
    if w>1.4:
        for u in (-.17,.17):m.box(x+w*u,y+.007,z,.042,.115,h,c=frame)
    else:m.box(x,y,z,.04,.12,h,c=frame)
    m.box(x,y+.009,z+h*.18,w,.11,.053,c=frame)
    m.box(x,y+.11,z-h*.5-.045,w+.28,.45,.085,"Sill",cap=("Paint",SNOW))
    if not public:
        m.box(x,y+.17,z+h*.5+.071,w+.29,.135,.1,c=trim,cap=("Paint",SNOW))
        m.box(x,y+.2,z+h*.5+.15,w+.38,.145,.055,c=trim)
    # Cast iron radiator below the internal sill.
    m.box(x,y-.238,z-h*.5-.425,w*.77,.14,.49,"Sill",(190,188,173))
    for j in range(7):
        m.box(x+(j-3)*w*.102,y-.309,z-h*.5-.425,.048,.05,.46,c=(192,191,174))

def portal(m,x,y,z,w,color,public):
    for sign in (-1,1):
        m.box(x+sign*(w/2+.03),y,z+1.135,.112,.39,2.27,c=color)
        if public or sign<0:
            dw=w/(2 if public else 1)
            k=len(m.p)
            m.box(dw*.5,0,1.08,dw,.075,2.14,'Cladding',color)
            m.box(dw*.5,.047,1.46,dw-.2,.046,.85,'Window')
            for t in (0.25,.81,1.99):
                m.box(dw*.5,.052,t,dw-.13,.034,.085,c=mul(color,.74))
            m.box(dw-.13,.085,.94,.12,.072,.04,'Iron',(194,159,82))
            turned(m,k,pi*.52 if sign<0 else pi*.48,x+sign*(w*.5-.04),y+.19,z)
    m.box(x,y,z+2.25,w+.22,.4,.134,c=color)

def wall(m,width,depth,z,h,holes,exterior,paint,rng,angle=0,trim=CLOUD,shutter=None,public=False):
    start=len(m.p)
    y=depth/2-.143
    def panel(a,b,t,q):
        if b-a<=.012 or q-t<=.012:return
        u=(a+b)/2
        height=q-t
        m.box(u,y,z+(t+q)/2,b-a,.286,height,exterior,paint,3.3 if exterior!="Masonry" else 1.95,
              shade=t==0,offset=(a/2.76,(h-q)/3.3))
        # Painted plaster inner reveal is independent of the weather-facing cladding.
        m.face(((a,y-.145,z+t),(b,y-.145,z+t),(b,y-.145,z+q),(a,y-.145,z+q)),'Rooms',
               (232,224,210) if public else (236,221,205),
               uv=((a/3,1-t/h),(b/3,1-t/h),(b/3,1-q/h),(a/3,1-q/h)))
        if t==0:m.box(u,y-.156,z+.062,b-a,.06,.124,c=(94,75,61))
    previous=-width/2
    for x,w,door in holes:
        a=x-w*.5;b=x+w*.5
        assert a>previous and b<width/2,(x,w,width)
        panel(previous,a,0,h)
        if door:
            panel(a,b,2.28,h)
            portal(m,x,y,z,w,(50,76,77) if public else mul(trim,.71),public)
        else:
            bottom=.88 if public else .83
            top=h-.59
            panel(a,b,0,bottom)
            panel(a,b,top,h)
            trim_window(m,x,y,z+(bottom+top)*.5,w,top-bottom,rng,trim,shutter,public)
        previous=b
    panel(previous,width/2,0,h)
    if public:
        m.box(0,y+.18,z+h-.07,width+.055,.132,.125,'Sill',(202,198,190),cap=('Powder',WHITE))
    turned(m,start,angle)

def inner(m,x,y,z,L,h,angle=0,door=None,col=(226,226,219)):
    k=len(m.p)
    def panel(a,b,base,top):
        if b-a<.02:return
        m.box((a+b)/2,0,(base+top)*.5,b-a,.139,top-base,"Rooms",col,h,offset=(a/h,(h-top)/h))
        if not base:m.box((a+b)/2,0,.067,b-a,.164,.133,'Timber',(140,122,105))
    if door is None:panel(-L*.5,L*.5,0,h)
    else:
        half=.596
        panel(-L*.5,door-half,0,h)
        panel(door+half,L*.5,0,h)
        panel(door-half,door+half,2.23,h)
        for f in (-1,1):m.box(door+f*half,0,1.113,.072,.177,2.226,c=(139,111,82))
        m.box(door,0,2.23,1.275,.185,.097,c=(141,109,82))
    turned(m,k,angle,x,y,z)

def stair(m,z,start,h):
    # Two nine-riser flights, a full landing and two stringers. Clear opening = 2.86 x 4.08.
    step=.299
    for f in (-1,1):
        cx=f*.685
        back=start-step*9
        initial=start if f<0 else back
        base=z+(h*.5 if f>0 else 0)
        for i in range(9):
            top=base+(i+1)*h/18
            y=initial+(i+.5)*step*f
            m.box(cx,y,top-.107,1.235,step+.004,.214,'Oak')
            m.box(cx,y+step*.45*(-f),top-.013,1.26,.045,.026,'Zinc')
            if i%2==0:
                m.box(f*.105,y,top+.432,.04,.043,.885,'Iron',IRON)
        end=initial+step*f*9
        for dx in (-.576,.576):
            m.beam((cx+dx,initial,base-.14),(cx+dx,end,base+h*.5-.14),.085,.17,"Zinc")
        m.beam((f*.105,initial,base+.99),(f*.105,end,base+h*.5+.99),.082,.075,"Timber")
        m.beam((f*1.27,initial,base+.99),(f*1.27,end,base+h*.5+.99),.068,.069,"Timber")
    m.box(0,back-.606,z+h*.5-.113,2.67,1.22,.226,"Sill")
    for f in (-1,1):
        m.box(f*1.21,back-1.05,z+h*.25-.074,.14,.14,h*.5-.11,"Zinc")

def chair(m,x,y,z,angle=0):
    k=len(m.p)
    m.box(0,0,.461,.448,.423,.063,'Oak')
    for dx in (-.176,.176):
        m.box(dx,-.169,.43,.045,.049,.86,c=OAK)
        m.box(dx,.161,.216,.045,.049,.432,c=OAK)
    m.box(0,-.17,.741,.43,.049,.182,'Oak')
    turned(m,k,angle,x,y,z)
def desk(m,x,y,z,angle=0):
    k=len(m.p)
    m.box(0,0,.778,1.56,.769,.072,"Oak")
    m.box(.521,0,.395,.414,.72,.79,"Timber")
    for i in range(3):
        m.box(.521,.364,.21+.194*i,.37,.04,.175,'Oak')
        m.box(.521,.391,.231+.194*i,.12,.037,.018,'Iron',INK)
    for dy in (-.29,.29):m.box(-.645,dy,.398,.068,.067,.79,'Timber')
    m.box(-.255,.03,.829,.31,.22,.027,c=(218,209,193),a=.2)
    m.box(.47,-.099,.86,.26,.36,.09,c=(88,56,44),a=-.14)
    chair(m,-.19,.685,0,pi+.17)
    turned(m,k,angle,x,y,z)
def couch(m,x,y,z,angle,col):
    k=len(m.p)
    for f in (-1,1):
        for g in (-1,1):m.box(.87*f,.31*g,.126,.096,.096,.24,c=INK)
    m.box(0,0,.298,2.03,.899,.304,"Plaster",col)
    m.box(0,-.363,.671,2.04,.186,.643,"Plaster",col)
    for i in (-1,0,1):m.box(i*.599,.071,.485,.58,.617,.152,"Plaster",mul(col,1.09))
    for i in (-1,1):m.box(i*.939,.014,.525,.193,.831,.388,"Plaster",mul(col,.92))
    turned(m,k,angle,x,y,z)
def wardrobe(m,x,y,z,angle,c):
    k=len(m.p)
    m.box(0,0,.956,1.18,.561,1.913,'Cladding',c)
    m.box(0,0,1.939,1.237,.618,.084,'Timber',c)
    for f in (-1,1):
        m.box(.288*f,.286,.999,.548,.045,1.75,'Cladding',c)
        m.box(.096*f,.331,1.079,.031,.058,.11,'Iron',INK)
    turned(m,k,angle,x,y,z)
def bed(m,x,y,z,a=0):
    k=len(m.p)
    m.box(0,0,.27,1.414,2,.391,'Timber')
    m.box(0,-.975,.617,1.448,.081,.684,'Timber')
    m.box(0,0,.53,1.372,1.93,.22,'Plaster',(248,238,219))
    m.box(0,.283,.645,1.399,1.414,.111,'Plaster',(138,155,148))
    for f in (-1,1):m.box(.333*f,-.692,.711,.557,.361,.14,'Plaster',CLOUD)
    turned(m,k,a,x,y,z)
def stove(m,x,y,z,h):
    m.box(x,y,z+.466,.68,.655,.933,'Zinc',(122,127,134))
    m.box(x,y+.339,z+.513,.54,.035,.481,'Iron',INK)
    m.box(x,y+.371,z+.682,.327,.034,.036,'Zinc')
    m.tube((x,y-.16,z+.916),(x,y-.16,z+h),.088,mat='Iron',c=IRON,sides=9)
    for u in (-.17,.17):m.tube((x+u,y+.076,z+.933),(x+u,y+.076,z+.957),.138,mat='Iron',c=INK,sides=12)
def carpet(m,x,y,z,w,d):
    m.face(((x-w/2,y-d/2,z+.012),(x+w/2,y-d/2,z+.012),(x+w/2,y+d/2,z+.012),(x-w/2,y+d/2,z+.012)),
           'Kilim',uv=((0,0),(1,0),(1,1),(0,1)))

def foyer(m,d,wide=False):
    w=4.6 if wide else 2.49
    stop=2.19 if wide else 1.5
    for i in range(3):
        steps=stop+.33*(2-i)
        m.box(0,d*.5+steps*.5,.138*(i+.5),w,steps,.138,"Sill",cap=("Sill",WHITE))
    m.box(0,d*.5+stop*.5,F+2.42,w+.24,stop+.41,.149,'Zinc',(177,181,180),cap=('Powder',WHITE))
    for f in (-1,1):
        m.box(f*(w*.5-.13),d*.5+stop-.12,F+1.182,.137,.137,2.37,'Iron',IRON)
        m.beam((f*(w*.5-.13),d*.5+stop-.12,F+1.794),(f*(w*.5-.13),d*.5+stop-.745,F+2.41),.065,.073,'Iron',IRON)
    if wide:
        for f in (-1,1):
            m.box(f*1.6,d*.5+.14,1.71,.364,.091,.419,'Iron',(51,76,86))
            m.box(f*1.6,d*.5+.21,1.71,.248,.025,.227,'Light',(231,190,124))

def slab(m,z,w,d,mat,opening=None):
    # Split the slab around the stair void. All wall doors are true openings.
    if opening is None:
        m.box(0,0,z-.121,w,d,.242,mat,scale=3)
    else:
        front,back=opening
        for f in (-1,1):
            m.box(f*(w*.25+.7),0,z-.121,w*.5-1.4,d,.242,mat,scale=3)
        m.box(0,(d*.5+front)*.5,z-.121,2.8,d*.5-front,.242,mat,scale=3)
        if d*.5+back>.01:m.box(0,(back-d*.5)*.5,z-.121,2.8,d*.5+back,.242,mat,scale=3)
        # Guard the side above the descending first flight, leaving the landing open.
        for x in (-1.32,-.72,-.125):
            m.box(x,front+.061,z+.48,.051,.05,.96,'Iron',IRON)
        m.box(-.726,front+.061,z+.945,1.267,.059,.079,'Timber')
    if z<1:m.box(0,0,z-.642,w+.12,d+.12,.8,'Ashlar',scale=2.,shade=True)
def chim(m,x,y,z,h,wide=False):
    w=.92 if wide else .555
    m.box(x,y,z+h*.5,w,.547,h,"Masonry",scale=1.56)
    m.box(x,y,z+h-.065,w+.111,.646,.142,'Sill',cap=('Powder',WHITE))
    for i in ((-.21,.21) if wide else (0,)):
        m.tube((x+i,y,z+h),(x+i,y,z+h+.362),.14,.137,'Iron',INK,sides=10)
        m.tube((x+i,y,z+h+.355),(x+i,y,z+h+.416),.182,.091,'Zinc',sides=10)

def roof(m,w,d,z,mat,hip,rng,wallmat,paint):
    x=w/2+.496;y=d/2+.454
    r=x-hip
    h=min(3.84,y*(.56 if hip else .64))
    base=z-.073; ridge=base+h
    for f in (-1,1):
        if not hip:
            m.face([(f*w/2,-d/2*f,base),(f*w/2,d/2*f,base),(f*w/2,0,ridge-.05)],wallmat,paint,scale=3)
            m.box(f*(w/2+.047),0,z+h*.4,.089,.685,.711,"Cladding",mul(paint,.62))
            for j in range(5):m.box(f*(w/2+.127),0,z+h*.4+(j-2)*.105,.091,.589,.042,c=INK)
        qa=(-f*x,-f*y,base);qb=(f*x,-f*y,base)
        qc=(f*r,0,ridge);qd=(-f*r,0,ridge)
        m.face([qa,qb,qc,qd],mat,WHITE,uv=((0,1),(w/7,1),((w-hip)/7,0),(hip/7,0)))
        # Raised standing seams carry a fine bright edge above the oxidised panels.
        for j in range(1,int(w/.418)+1):
            sx=-x+j*.418
            t=min(1.,(x-abs(sx))/max(hip,.001))
            if t<.07: continue
            m.beam((sx,-f*y,base+.009),(sx,-f*y*(1-t),base+t*h+.01),.031,.037,"Zinc",
                (201,197,187),cap=("Paint",(226,227,222)))
        m.beam(qa,qb,.148,.178,"Cladding",(141,130,108),cap=("Powder",WHITE))
        m.tube((-x,-f*(y+.09),base-.043),(x,-f*(y+.09),base-.043),.082,mat="Zinc",sides=7)
        for i in (-1,1):
            m.beam((x*i,-f*y,base),(r*i,0,ridge),.085,.095,"Zinc",cap=("Paint",SNOW))
        if hip:
            m.face([qb,(f*x,f*y,base),qc],mat,WHITE,uv=((0,1),(d/6,1),(d/12,0)))
            m.beam(qb,(f*x,f*y,base),.159,.174,"Timber",cap=("Paint",SNOW))
        v=f*(w/2-.348)
        m.tube((v,f*y,base-.058),(v,f*(d/2+.084),base-.613),.062,mat="Zinc")
        m.tube((v,f*(d/2+.084),base-.613),(v,f*(d/2+.084),.29),.064,mat="Zinc")
        for j in range(int(w*1.4)):
            ix=rng.uniform(-x,x)
            m.tube((ix,f*(y+.105),base-.07),(ix,f*(y+.105),base-rng.uniform(.13,.454)),rng.uniform(.012,.034),.003,'Paint',(213,229,233),4,False)
    m.beam((-r-.075,0,ridge),(r+.075,0,ridge),.235,.118,'Zinc',cap=('Powder',WHITE))
    m.box(0,0,z-.053,w,d,.101,'Timber')
    chim(m,-w*.187,.646,ridge-1.129,1.904,True)
    if w>10.9:chim(m,w*.27,-1.361,ridge-1.684,2.036)
    if w>=11.5:
        ox=w*.302
        m.tube((ox,0,ridge-.252),(ox,0,ridge+2.248),.022,mat='Iron',c=INK)
        m.beam((ox-1.,0,ridge+2.04),(ox+.65,0,ridge+2.04),.027,.029,"Iron",IRON)
        for i in range(5):
            dx=ox-.86+.3*i
            m.beam((dx,-.38,ridge+2.04),(dx,.38,ridge+2.04),.021,.022,"Iron",IRON)

def flat_roof(m,w,d,z):
    m.box(0,0,z+.062,w+.156,d+.156,.324,'Sill',cap=("RoofDrift",WHITE),scale=14)
    for f in (-1,1):
        m.box(w/2*f,0,z+.394,.241,d+.22,.619,'Sill',cap=("Powder",WHITE))
        m.box(0,d/2*f,z+.394,w,.241,.619,'Sill',cap=("Powder",WHITE))
        x=w*.291*f
        m.box(x,-.749,z+.992,4.73,4.219,1.65,"Plaster")
        m.box(x,-.749,z+1.831,4.96,4.57,.254,"Zinc",cap=("Powder",WHITE))
        m.box(x,1.407,z+.972,1.025,.141,1.483,"Cladding",(91,103,105))
        for t in (-.12,.09,.443):
            bx=t*w
            m.box(bx,f*3.896,z+.714,.795,.848,1.06,"Sill")
            m.box(bx,f*3.896,z+1.28,.958,1.023,.127,"Zinc",cap=("Powder",WHITE))
        for t in (-.36,.04,.312):
            m.tube((w*.436*f,t*d,z+.129),(w*.436*f,t*d,z+1),.126,mat="Zinc")
        for t in (-.42,-.24,.24,.42):
            x=w*t
            m.tube((x,f*(d/2+.145),.354),(x,f*(d/2+.145),z+.463),.071,mat="Zinc")
    m.box(0,-3.601,z+.431,2.85,2.655,.467,'Zinc',cap=('Powder',WHITE))
    m.tube((1.6,-3,z+.185),(1.6,-3,z+4.56),.033,mat='Iron',c=IRON)
    for x,y in ((-1.5,-5),(4,-5),(2,-.5)):m.beam((1.6,-3,z+3.88),(x,y,z+.262),.017,.017,"Iron",IRON)

def bookcase(m,x,y,z,a,seed):
    r=random.Random(seed)
    k=len(m.p)
    m.box(0,-.162,1.01,1.435,.079,2.02,'Timber',(178,164,135))
    for f in (-1,1):m.box(f*.701,0,1.01,.052,.388,2.02,'Oak')
    for j in range(6):
        m.box(0,0,.089+j*.384,1.462,.412,.055,'Oak')
        if j==5:break
        width=0
        while width<r.uniform(.67,1.21):
            t=r.uniform(.058,.125)
            h=r.uniform(.212,.334)
            c=r.choice(((128,101,68),(78,88,70),(113,83,68),(76,95,102),(171,155,135)))
            m.box(width+t*.5-.67,.052,.125+j*.384+h*.5,t,.238,h,c=c)
            width+=t+.008
    turned(m,k,a,x,y,z)

def public(l):
    w,d,h=33.4,13.65,3.35
    rng=random.Random(21)
    keys=[]
    for floor in range(3):
        m=Mesh()
        z=F+h*floor
        slab(m,z,w,d,"Linoleum" if not floor else "Parquet",(-1.34,-5.4) if floor else None)
        if not floor:foyer(m,d,True)
        for side in (0,1):
            holes=[(i*2.71,1.57,False) for i in range(-5,6) if i]
            if not side and floor==0:holes.append((0,2.21,True))
            else: holes.append((0,1.77,False))
            wall(m,w,d,z,h,sorted(holes),"Plaster",(241,240,231),rng,pi*side,public=True)
            wall(m,d-.58,w,z,h,[(i*4.,1.47,False) for i in range(-1,2)],"PlasterOld",(217,214,205),rng,pi*(side+.5),public=True)
        # A central lobby with four offices either side of the corridor.
        if floor<2:stair(m,z,-1.36,h)
        # Bury partition caps inside the next slab, clear of its finished floor.
        partition_h=h-.03 if floor<2 else h
        for f in (-1,1):
            for yi in (-1,1):
                yc=(d/2-.283+1.34)*.5*yi
                depth=d/2-.283-1.34
                inner(m,f*1.55,yc,z,depth,partition_h,pi/2)
                inner(m,f*8.79,yc,z,depth,partition_h,pi/2)
                for j,(xa,xb) in enumerate([(1.55,8.79),(8.79,w*.5-.281)]):
                    x=(xa+xb)*.5*f; width=xb-xa
                    inner(m,x,yi*1.34,z,width,partition_h,0,door=(-1 if j else 1)*f*.952)
                    corner=(j+floor+(yi>0)+(f>0))%4
                    if corner==0 or corner==3:
                        m.box(x,yc,z+.012,width-.153,depth-.15,.024,'Oak',scale=3.29)
                        carpet(m,x,yc+.4*yi,z+.027,2.84,1.95)
                        couch(m,x-2.77*f,yc,z+.03,-f*pi*.5,(91,81,69) if f<0 else (95,103,95))
                        desk(m,x+1.644*f,yc+yi*.84,z+.025,pi if yi>0 else 0)
                    elif corner==1:
                        desk(m,x-1.667*f,yc,z,pi*.5*f)
                        desk(m,x+1.477*f,yc+yi*.75,z,pi if yi>0 else 0)
                    else:
                        m.box(x,yc,z+.755,2.786,1.162,.089,'Oak')
                        for v in (-1,1):
                            m.box(x+v*1.01,yc,z+.383,.163,1.081,.742,'Cladding')
                            for dx in (-.91,0,.91):chair(m,x+dx,yc+v*.979,z,pi if v==1 else 0)
                        m.box(x-.29,yc,z+.811,.45,.293,.026,c=(216,211,189),a=-.28)
                        m.box(x+.43,yc,z+.844,.369,.289,.078,'Cladding',(92,139,123),a=.17)
                    if corner in (0,2):
                        bookcase(m,x+2.664*f,yc-1.486*yi,z,0 if yi<0 else pi,floor+14*j+11*yi+29*f)
                    else:
                        wardrobe(m,x+2.664*f,yc-1.486*yi,z,0 if yi<0 else pi,(181,178,161))
                    m.box(x-1.919*f,yi*1.44,z+1.48,.991,.079,.691,'Timber')
                    m.box(x-1.919*f,yi*1.489,z+1.48,.876,.033,.581,c=(201,186,148))
        if floor>0:
            for f in (-1,1):m.box(f*1.31,3.83,z+.47,.227,4.885,.93,'Sill',scale=2.3)
        for f in (-1,1):
            m.box(f*13.655,.86,z+.247,2.2,.51,.493,'Timber')
            m.box(f*9.19,-1.224,z+1.41,.432,.092,.511,"Iron",(144,63,47))
        key=f'CountyHall_L{floor+1}'
        m.save(l,key,'Buildings',collision=True,rt=True,df=1.)
        keys.append(key)
    m=Mesh()
    flat_roof(m,w,d,F+h*3)
    m.save(l,'CountyHall_Roof','Buildings',collision=True,rt=True,df=1.)
    return (w,d,keys+['CountyHall_Roof'])


OPTIONS=[
 # width, depth, floors, facade, walls, roofing, hip, trim, painted shutters
 (11.6,9.2,1,'Cladding',(117,154,165),"Oxide",0,CLOUD,(64,102,130)),
 (13.4,10.2,2,'Plaster',(230,206,163),"Slate",4.2,(221,222,210),None),
 (11.9,9.4,1,'PlasterOld',(209,219,221),"Frost",3.9,SHUT,(62,94,126)),
 (10.65,8.4,1,'Timber',(172,153,125),"Oxide",0,CLOUD,None),
 (14.4,10.6,2,'Masonry',(247,238,220),"Frost",0,CLOUD,None),
 (13.4,9.6,1,'Plaster',(165,195,157),"Slate",0,CLOUD,(59,110,87)),
 (11.1,9.,1,'Cladding',(141,137,119),"Frost",3.35,(206,201,180),None),
 (15.4,10.4,2,'PlasterOld',(207,209,210),"Oxide",4.24,(148,171,189),None),
 (12.6,9.,1,'Masonry',(228,218,198),"Slate",0,CLOUD,None),
 (11.8,9.4,1,'Cladding',(99,128,156),"Frost",3.05,CLOUD,(74,98,134)),
 (15.7,10.7,2,'Plaster',(216,221,209),"Slate",.0,(69,104,109),None),
 (13.2,10.,2,'Cladding',(123,154,136),"Oxide",0,CLOUD,None)]
def cottage(l,i):
    w,d,floors,wallmat,color,tin,hip,trim,shutter=OPTIONS[i]
    rng=random.Random(977+i)
    h=3.04
    keys=[]
    for floor in range(floors):
        m=Mesh()
        z=F+floor*h
        slab(m,z,w,d,("Oak","Parquet","Linoleum")[i%3],(.0,-4.07) if floor else None)
        if not floor:foyer(m,d)
        for j in (0,1):
            holes=[(t*w,1.128,False) for t in (-.385,-.181,.181,.385)]
            holes.append((0,1.219,not j and floor==0))
            wall(m,w,d,z,h,sorted(holes),wallmat,color,rng,j*pi,trim,shutter if w>12 else None)
            wall(m,d-.58,w,z,h,[(-d*.25,1.21,False),(d*.25,1.21,False)],wallmat,color,rng,
                 (j+.5)*pi,trim,shutter)
            for t in (-1,1):
                m.box((w/2-.044)*t,(-1)**j*(d/2-.032),z+h*.5,.2,.191,h+.026,c=trim)
            m.box(0,(-1)**j*d*.5,z+h-.183,w+.209,.206,.165,'Cladding',trim)
        if not floor and floors>1:stair(m,z,-.025,h)
        partition_h=h-.03 if floor+1<floors else h
        for f in (-1,1):
            cx=f*(w*.25+.623)
            # The door from the vestibule leads to a living room and through to the back room.
            inner(m,1.52*f,0,z,d-.566,partition_h,pi*.5,1.509,(229,222,208))
            inner(m,(w*.25+.62)*f,0,z,w*.5-1.809,partition_h,door=f*.68,col=(231,215,196))
            if f<0:
                couch(m,cx+.014,d*.5-1.16,z,pi,(107,93,84))
                carpet(m,cx,d*.24,z,2.64,1.71)
                m.box(cx,d*.25,z+.347,1.213,.613,.195,'Oak')
                for v in (-1,1):m.box(cx+v*.439,d*.25,z+.162,.126,.439,.324,'Timber')
                bed(m,cx+1.03,-d*.27,z)
                wardrobe(m,cx-1.25,-d*.37,z,0,(171,172,154))
            else:
                desk(m,cx,d*.25,z,pi)
                stove(m,w*.5-.922,.813,z,h)
                bed(m,cx+.98,-d*.255,z)
                wardrobe(m,cx-.879,-d*.362,z,0,(188,166,132))
        if floors==1:
            inner(m,0,-.81,z,2.894,h,0,0)
            wardrobe(m,-.719,-d*.352,z,0,(188,170,147))
        key=f'House_{i:02}_L{floor+1}'
        m.save(l,key,"Buildings",collision=True,df=.8,rt=True)
        keys.append(key)
    m=Mesh()
    roof(m,w,d,F+h*floors,tin,hip,rng,wallmat,color)
    key=f'House_{i:02}_Roof'
    m.save(l,key,'Buildings',collision=True,df=.75,rt=True)
    return w,d,keys+[key]

def shed(l,i):
    m=Mesh()
    w,d,h=(5.8,4.35,2.51) if i!=2 else (8.55,5.8,3.4)
    paint=((123,106,86),(96,126,133),(172,145,103))[i]
    m.box(0,0,-.16,w,d,.51,'Sill')
    m.box(0,-d*.5,h*.5,w,.155,h,"Timber",paint,shade=True)
    for f in (-1,1):
        m.box(f*(w*.245+.642),d*.5,h*.5,w*.5-1.14,.134,h,'Timber',paint,shade=True)
        m.box(f*w*.5,0,h*.5,.136,d,h,'Cladding',paint,shade=True)
        k=len(m.p)
        m.box(f*.602,0,1.115,1.23,.134,2.206,'Timber',mul(paint,.83))
        for z in (.241,2.011):m.box(f*.611,.095,z,1.12,.055,.072,c=(112,95,73))
        m.beam((f*.044,.095,.241),(f*1.182,.095,2.011),.059,.078,'Timber')
        turned(m,k,f*.32,f*1.204,d*.5+.147)
        m.face([(f*w*.5,-d*.5*f,h),(f*w*.5,d*.5*f,h),(f*w*.5,0,h+1.52)],"Cladding",paint)
        m.box(f*(w*.5-.72),-.67,.456,.833,1.5,.756,'Timber')
    m.box(0,d*.5,(h+2.247)*.5,2.58,.156,h-2.237,'Timber',paint)
    m.save(l,f'Shed{i}','Buildings',df=.76,collision=True,rt=True)
    r=Mesh()
    for f in (-1,1):
        a,b=(w+.562)*.5*f,(d+.52)*.5*f
        r.face([(-a,-b,h-.091),(a,-b,h-.091),(a,0,h+1.52),(-a,0,h+1.52)],('Slate','Oxide','Frost')[i],
               uv=((0,1),(1,1),(1,.05),(0,.05)))
        r.beam((-a,-b,h-.127),(a,-b,h-.127),.131,.146,'Timber')
        for x in (-a,a):r.beam((x,-b,h-.107),(x,0,h+1.5),.074,.115,'Timber',paint)
    r.save(l,f'Shed{i}_Roof','Buildings',df=.5,collision=True,rt=True)
    return w,d,[f'Shed{i}',f'Shed{i}_Roof']
