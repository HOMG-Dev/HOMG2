"""Bake winter PBR surfaces from the cached scans and generated masks."""
import cv2
import numpy as np
from geo import *
from scans import CACHE
from PIL import Image,ImageDraw,ImageFont
cv2.setNumThreads(4)
rng=np.random.default_rng(9142)

def clamp(x):return np.clip(x,0,1)
def u8(x):return np.clip(x,0,255).astype('uint8')
def mix(a,b,f):
    f=clamp(f)
    if f.ndim==2:f=f[:,:,None]
    return a+(b-a)*f
def smooth(x):
    x=clamp(x)
    return x*x*(3-2*x)
def zoom(img,shape):
    return cv2.resize(img,(shape[1],shape[0]),interpolation=cv2.INTER_LINEAR)
def noise(shape,px,py=None,g=None):
    """Periodic bicubic noise. px and py give knot spacing in texture pixels."""
    h,w=shape
    a=(g or rng).standard_normal((max(2,round(h/(py or px))),max(2,round(w/px))),dtype=np.float32)
    x,y=np.meshgrid(np.arange(w,dtype='f')*a.shape[1]/w,np.arange(h,dtype='f')*a.shape[0]/h)
    return cv2.remap(a,x,y,cv2.INTER_CUBIC,borderMode=cv2.BORDER_WRAP)
def fbm(shape,k=96):
    return sum(noise(shape,max(1,k//2**i)) * f for i,f in enumerate((.67,.44,.32,.24,.17,.11,.09)))
def read(k,s=(1024,1024),norm=False):
    name=CACHE/(k+('_nor_dx.jpg' if norm else '_Diffuse.jpg'))
    if not name.is_file():raise FileNotFoundError(name)
    a=cv2.imread(str(name))
    a=cv2.resize(a,(s[1],s[0]),interpolation=cv2.INTER_AREA)
    return cv2.cvtColor(a,cv2.COLOR_BGR2RGB).astype('f')
def grey(img):
    return cv2.cvtColor(img,cv2.COLOR_RGB2GRAY)
def tone(a,target,contrast=1):
    target=np.float32(target)
    return (a-a.mean(axis=(0,1)))*contrast+target
def relief(height,strength=1):
    v,u=np.gradient(height)
    a=np.dstack((-u*strength,v*strength,np.ones_like(v)))
    return (a/np.linalg.norm(a,axis=-1,keepdims=True))*127+128
def pbr(l,key,img,n=None,rough=.8,**kw):
    l.texture(key,img)
    if n is not None:l.texture(key+'N',n,True)
    l.mat(key,key,key+'N' if n is not None else None,rough=rough,**kw)

def facades(l):
    l.mat("Paint",rough=.68)
    l.mat("Iron",rough=.39)
    l.mat("Light",rough=.47,glow=1.35)
    l.mat("Twig",two=True)
    for key,file,target,amount,bump,r in [
        ('Masonry','red_brick_03',(160,106,78),1.1,.9,.84),
        ('Cinder','old_stone_wall_02',(174,168,157),1.35,.9,.92),
        ('Ashlar','stone_wall_05',(159,155,152),1.35,1,.89),
        ('Sill','dirty_concrete',(193,191,182),1.14,.78,.78),
        ('Timber','old_planks_02',(190,164,139),1.22,.91,.83),
        ('Cladding','weathered_planks',(205,197,185),1.35,.81,.79),
        ('Oak','wood_floor_worn',(177,135,101),1.1,.58,.53),
        ('Parquet','old_wood_floor',(166,135,111),1.55,.7,.6),
        ('Linoleum','old_linoleum_flooring_01',(188,161,132),1,.55,.55),
        ('Tile','dirty_tiles',(179,164,149),1.32,.6,.68),
        ('Bark','tree_bark_03',(156,147,131),1.05,.87,.86),
        ('Stone','gravel_floor_03',(163,158,147),1.4,.82,.86),
        ('Zinc','rusty_metal_sheet',(167,166,161),1.08,.76,.55),
        ('Cobbles','cobblestone_pavement',(175,166,155),1.05,.85,.86),
        ('WornPaint','wood_peeling_paint_weathered',(165,159,143),1.0,.7,.65)
    ]:
        a=tone(read(file),target,amount)
        n=read(file,norm=True)
        n[:,:,:2]=(n[:,:,:2]-128)*bump+128
        pbr(l,key,a,n,r)
    s=(1024,1024)
    for key,weathered in [('Plaster',False),('PlasterOld',True),('Rooms',False)]:
        k='painted_plaster_wall' if key!='PlasterOld' else 'blue_plaster_weathered'
        base=tone(read(k),(212,210,202),1.24)
        erosion=fbm(s,156)+.35*fbm(s,41)
        patch=smooth((erosion-(.94 if weathered else 1.44))*4.8)
        cracked=read('rough_plaster_brick_02' if weathered else 'worn_plaster_wall')
        a=mix(base,tone(cracked,(139,128,113),1.25),patch)
        n=mix(read(k,norm=True),read('rough_plaster_brick_02' if weathered else 'worn_plaster_wall',norm=True),patch)
        a*=1-.033*noise(s,17,210)[:,:,None]
        a+=noise(s,43,65)[:,:,None]*5
        if key=='Rooms':
            mask=smooth((np.arange(1024,dtype='f')[:,None]-603+fbm(s,55)*13)/15)
            a=mix(a,a*[.71,.83,.81],mask)
            a[586:594]*=.51
            aging=smooth(1.4*(fbm(s,159)+.27*fbm(s,24)-.72))
            a=mix(a,tone(read('rough_plaster_brick_04'),(153,140,125),1.16),aging*.79)
        pbr(l,key,a,n,.84)
    # The edge of the snow line catches on the ribs and varies from roof to roof.
    for i,k in enumerate(('rusty_corrugated_iron','corrugated_iron_02','corrugated_iron_03')):
        s=(1024,1024)
        y,x=np.mgrid[0:1024,0:1024].astype('f')
        a=tone(read(k),[(134,70,43),(79,89,99),(68,104,116)][i],1.25)
        rig=np.cos(x*2*np.pi*30/1024)
        a+= (rig*19+np.sin(x*2*np.pi*60/1024)*5)[:,:,None]
        metaln=read(k,norm=True)
        metaln[:,:,0]=128+49*np.sin(x*2*np.pi*30/1024)+.54*(metaln[:,:,0]-128)
        snow=tone(read('snow_02'),(213,220,226),1.15)
        field=fbm(s,205)*.65+noise(s,21,142)*.42-rig*.18+noise(s,3,50)*.08
        field+=.45*np.cos(y*2*np.pi/1024)+(-.16,.17,.59)[i]
        # edges with a few drifts kept on the ridge and near the gutter
        # More snow remains at the eaves and gathers in the grooves of the metal.
        cover=smooth((field+np.cos(y*2*np.pi/1024)*.135)*3.7)
        nm=mix(metaln,read("snow_02",norm=True),cover)
        nm[:,:,:2]+=(relief(cover,2.5)[:,:,:2]-128)
        pbr(l,('Oxide','Slate','Frost')[i],mix(a,snow,cover),nm,.74)
    g=fbm(s,105)
    glass=np.float32((89,111,128))[None,None,:]+np.clip(g[:,:,None]*12,-30,22)
    glass+=np.exp(-((x-480+y*.6)/260)**2)[:,:,None]*18
    glass+=noise(s,22,600)[:,:,None]*6
    pbr(l,'Window',glass,rough=.19)
    # Repeating textile border with embroidered centre medallion.
    u,v=(x-512)/512,(y-512)/512
    edge=np.maximum(abs(u),abs(v))
    cloth=np.empty((1024,1024,3),'f');cloth[:]=(129,55,42)
    for b in (.68,.71,.88,.91,.975):
        cloth[np.abs(edge-b)<.012]=(212,166,115)
    pattern=np.abs(np.cos(u*14*np.pi)+np.cos(v*12*np.pi))
    cloth[(pattern>1.18)&(edge<.88)&(edge>.715)]=(192,154,106)
    for j in (.61,.47,.25,.14):
        cloth[np.abs(abs(u)+abs(v)-j)<.022]=(222,174,121)
    cloth+=rng.normal(0,12,(1024,1024,1)).astype('f')
    pbr(l,'Kilim',cloth,rough=.95)

def roads(l):
    s=(2048,512)
    y,x=np.mgrid[0:s[0],0:s[1]].astype('f')
    u=x/512*8.4-4.2
    drift=noise(s,80,160)*.048 + noise(s,130,530)*.072
    chip=fbm(s,62)
    rough=noise(s,4)
    asphalt=np.tile(tone(read("asphalt_02",(512,512)),(63,66,70),1.25),(4,1,1))
    grit=np.tile(tone(read('asphalt_snow',(512,512)),(115,106,94),1.12),(4,1,1))
    packed=np.tile(tone(read("snow_01",(512,512)),(195,199,202),1.37),(4,1,1))
    tire=np.minimum(abs(abs(u+drift)-.95),abs(abs(u+drift)-2.57))
    ridges=np.exp(-(tire/.275)**2)
    slush=.16+smooth((abs(u)-2.83)*.96)*.87+.20*chip+.08*rough+.09*noise(s,52,300)-ridges*.27
    slush+=.13*np.exp(-(u/.5)**2)
    dirt=mix(asphalt,grit,clamp(.36+.35*chip))
    dashed=(abs(u)<.071)&((y%512)<215)
    lines=(abs(abs(u)-3.38)<.061)
    paint=(dashed|lines)*clamp(1+rough*.38+chip*.24)
    dirt=mix(dirt,np.float32([243,226,171]),paint*.97)
    r=mix(dirt,packed,slush)
    r-=ridges[:,:,None]*18
    r+=noise(s,1.2,29)[:,:,None]*6
    n=relief(grey(r)*.0022+slush*.26,1.4)
    pbr(l,"Pavement",r,n,.65)
    for i,name in enumerate(("Track","Lane")):
        d=abs(abs(u/1.65+drift*.4)-.79)
        t=np.exp(-(d/.24)**2)
        a=.54+clamp((abs(u)-2.5)*.62)*.57-t*.51+.23*chip+.10*rough+.14*noise(s,6,84)
        a+=.13*np.sin((y+np.abs(d)*48)*np.pi/5.4)*t
        lane=mix(grit*.74,packed*1.08,a)
        pbr(l,name,lane if i==0 else lane*.7+r*.3,relief(a*.71),.76)
    s=(1024,1024)
    a=fbm(s,167)
    frozen=smooth((a-.1)*1.4)
    wave=noise(s,5,1.4)+fbm(s,25)*.6
    water=mix(np.float32([52,72,82]),np.float32([67,89,96]),frozen)
    water+=wave[:,:,None]*4
    pbr(l,"Channel",water,relief(wave,.083),.29)
    ice=read('snow_field_aerial')
    pbr(l,'Ice',tone(ice,(176,194,200),.73),relief(fbm(s,53),.18),.44)

def ground(l):
    s=(1024,1024)
    granular=grey(read('snow_03'))
    powder=grey(read('snow_02'))
    grain=grey(read('snow_field_aerial'))
    fine=grey(read('snow_01'))
    detail=clamp(.33+fbm(s,93)*.28)
    gray=(powder-198)*.57+229+(fine-185)*.39+detail*(granular-176)*.67+(grain-128)*.32
    n=mix(read('snow_02',norm=True),read('snow_03',norm=True),detail*.74)
    l.texture('Windblown',np.dstack([gray]*3))
    l.texture('WindblownN',n,True)
    pbr(l,"Powder",tone(read('snow_02'),(232,235,239),.66),read('snow_02',norm=True),.83)
    a=tone(read('snow_02'),(209,216,224),.99)
    r=fbm(s,156)+fbm(s,43)*.55
    pbr(l,'RoofDrift',mix(a,tone(read('snow_03'),(185,184,173),.95),smooth((r-.69)*1.71)),
        read('snow_02',norm=True),.85)
    pbr(l,"Crunch",tone(read('snow_03'),(177,167,148),1.17),read('snow_03',norm=True),.83)
    r=tone(read('snow_05'),(163,156,143),1.21)
    pbr(l,"Ruts",r,read('snow_05',norm=True),.87)
    s=(1024,1024)
    k=fbm(s,35)
    f=read('snow_04')
    soil=read('farm_soil')
    pbr(l,'Furrows',mix(f,soil,clamp(.13+.29*k)),read('snow_04',norm=True),.91)
    pbr(l,'Scrub',mix(read('snow_03'),read('withered_grass'),clamp(.49+.36*k)),read('snow_03',norm=True),.86)

def create(l):
    facades(l)
    roads(l)
    ground(l)
    print('Baked weathered materials',len(l.mats),flush=True)
