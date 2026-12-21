"""Rebuild the original deployment atlas with Python, Pillow, NumPy and PyMuPDF."""
from pathlib import Path
import fitz
import numpy as np
from PIL import Image, ImageDraw

out = Path(__file__).resolve().parents[2]/'Saved/Support/Deployment'
out.mkdir(parents=True, exist_ok=True)
atlas = Image.new('RGBA', (1024, 512))
rng = np.random.default_rng(153)

def vector(body, w, h, view=100):
    svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {view} {view*h/w}">{body}</svg>'
    with fitz.open(stream=svg.encode(),filetype='svg') as doc:
        pix = doc[0].get_pixmap(matrix=fitz.Matrix(3,3),alpha=True)
        im = Image.frombytes('RGBa',(pix.width,pix.height),pix.samples).convert('RGBA')
        return im.resize((w,h),Image.Resampling.LANCZOS)

def portrait(heavy):
    # Hand-drawn helmet, optic, ear protection, winter gaiter and flak collar.
    layers = """
    <path fill="#191c1d" stroke="#baae90" stroke-width=".85" d="M2 100L6 85 21 77 27 67 34 64 35 57 28 60 21 51 20 40 16 37 20 18 28 9 46 4 65 6 76 12 82 26 86 30 85 34 81 36 81 50 85 59 80 65 77 77 70 79 91 87 98 100Z"/>
    <path fill="#666456" d="M24 43L26 23 37 17 62 14 80 27 78 44 67 50 52 71 44 77 37 63 29 60Z"/>
    <path fill="#ded3af" d="M17 36Q20 5 50 5Q78 5 82 28L86 31 85 34 51 37 45 32 34 36 30 42Z"/>
    <path fill="#928970" d="M18 37L23 22 33 13 50 7 60 9 75 16 81 29 61 25 51 28 37 27 30 35Z"/>
    <path fill="#4d4c42" d="M18 37L23 24 41 20 44 15 56 17 65 13 73 18 69 22 79 28 50 28 40 32 31 40Z"/>
    <path fill="#b7ab8d" d="M27 17L36 13 35 16 32 19 26 21ZM45 9L53 8 59 12 50 11 45 14 43 11ZM46 17L53 20 58 19 54 24 44 21ZM58 12L67 12 68 15 60 16Z"/>
    <path fill="none" stroke="#282a26" stroke-width="1.4" d="M34 23Q36 12 44 8M58 7Q68 14 69 27M20 31Q45 22 83 30"/>
    <path fill="#262826" stroke="#d2c6a5" stroke-width=".7" d="M25 26L43 22 47 30 29 35Z"/>
    <path stroke="#aaa48c" stroke-width="4" stroke-dasharray="1.3 1.5" d="M29 30L44 26"/>
    <path fill="#232525" stroke="#c5bb9c" d="M69 14L78 13 83 24 78 27 74 25Z"/>
    <path stroke="#8e866d" stroke-width="2" d="M74 15L78 25"/>
    <path fill="#a29c86" d="M20 34L29 34 29 47 24 47Z"/>
    <path fill="#171a1a" d="M42 34L82 33 80 50 70 49 66 47 58 51 43 44Z"/>
    <path fill="#746d57" d="M43 35L83 32 81 35 47 39Z"/>
    <path fill="#111618" stroke="#bbb69c" stroke-width="1.4" d="M48 38L65 36 68 38 72 36 81 36 80 45 74 48 69 44 64 49 54 49 49 45Z"/>
    <path fill="#535956" d="M50 39L65 37 62 41 52 44ZM73 38L80 37 77 41 73 43Z"/>
    <path fill="#f8f1d5" d="M50 39L63 38 54 40 51 43ZM74 38L79 38 75 40Z"/>
    <path fill="#a8a48e" d="M43 44L54 51 62 51 69 45 75 49 83 59 78 70 72 76 55 76 44 66Z"/>
    <path fill="#484943" d="M43 48L54 54 68 49 69 54 82 60 67 58 54 60 74 61 80 60 76 71 66 72 71 75 53 74 39 60Z"/>
    <path fill="#252925" d="M46 51L56 56 67 53 55 58ZM48 60L72 64 77 62 75 66 60 65 68 69 73 70 54 68Z"/>
    <path stroke="#dfd3ab" stroke-width=".8" fill="none" d="M53 52L62 52 69 47 77 53M58 60L74 58 82 60M63 66L76 68M69 73L75 72"/>
    <path fill="#242726" stroke="#9e987e" stroke-width="1" d="M30 36L38 30 45 32 50 42 50 55 43 61 33 59 28 46Z"/>
    <path fill="#928b70" d="M31 39L38 33 43 34 48 43 47 54 42 57 35 55 31 46Z"/>
    <path fill="#5d5949" d="M32 42L40 36 44 39 45 51 39 54 34 50Z"/>
    <circle cx="40" cy="44" r="3.6" fill="#272a26" stroke="#bcb194" stroke-width=".8"/>
    <path fill="#191c1b" stroke="#c7bea0" stroke-width=".72" d="M37 45L36 36 44 24 46 24 39 37 40 45Z"/>
    <path fill="none" stroke="#dfd0aa" stroke-width="1.35" d="M46 51Q55 68 72 65"/>
    <path fill="#181b1b" stroke="#b2a98b" d="M68 62L76 62 77 67 69 68Z"/>
    <path fill="#a49c82" d="M6 100L8 86 24 77 28 66 35 64 44 70 55 73 60 79 69 78 92 89 97 100Z"/>
    <path fill="#454842" d="M6 100L11 88 24 84 31 70 49 74 43 81 33 78 53 96 67 82 76 83 94 96 96 100Z"/>
    <path fill="#252823" d="M10 100L15 92 29 86 38 87 31 94 34 100ZM45 85L60 90 72 83 78 88 70 100 47 100Z"/>
    <path fill="#cac09d" d="M29 81L36 78 49 95 44 100ZM65 100L79 85 84 87 72 100Z"/>
    <path stroke="#777563" fill="none" stroke-width="3" d="M32 81L46 99M69 100L81 87"/>
    <path stroke="#d4c8ab" stroke-width=".9" fill="none" d="M15 87L27 81 30 69 36 67M52 96L59 92 67 91M53 99L68 95M18 93L28 89M14 97L25 93"/>
    """
    if heavy:
        layers += """
        <path fill="#292a26" stroke="#d7c9a9" d="M10 88L12 69 21 67 26 62 40 64 51 76 58 79 72 77 77 84 71 92 52 96 32 84Z"/>
        <path fill="#8b836c" d="M14 83L15 72 28 66 39 67 53 81 72 80 70 85 50 91 30 78Z"/>
        <path fill="none" stroke="#dcd1ac" stroke-width="1.1" d="M19 75L30 70 51 85 69 82M35 81L49 91 66 88"/>
        <path fill="#171a1b" stroke="#cfc5a9" d="M67 9L80 9 81 15 87 15 87 27 79 31 72 28 69 20Z"/>
        <path fill="#777668" d="M69 11L78 11 80 19 84 19 84 25 76 26Z"/>
        <path stroke="#daceac" fill="none" stroke-width="2" d="M73 14L78 23 81 22"/>
        <path fill="#2b2c29" stroke="#cfc2a1" d="M26 93L32 85 46 94 46 100 24 100Z"/>
        <path stroke="#e4bc7b" stroke-width="3" stroke-dasharray="2 1" d="M28 93L44 98M30 89L46 94"/>
        """
    data = np.array(vector(layers,256,256)).astype(float)
    y,x=np.mgrid[:256,:256]
    grain=rng.normal(0,13,x.shape)+np.where((x+y)%6==0,16,0)-np.where(y%4==0,10,0)
    data[:,:,:3]+=grain[:,:,None]
    return Image.fromarray(data.clip(0,255).astype('uint8'))

for i in range(2):
    atlas.paste(portrait(i),(256*i,0))

# Distinct silhouettes stay readable even in a 40px field marker.
rifle = 'M5 29H34V34H60V26H69V30H126V24H130V29H165L172 20H175V34H203V31H219V40H202V38H175V44H115L111 48L120 68L104 74L95 50H80L75 67H62L66 49H55V41H35L13 57H5Z M75 30V21H80V17H94V24H89V30Z'
lmg = 'M4 28H32L47 35H56V28H62V22H92V29H131V24H153V29H166V20H171V32H199V29H220V39H201V37H170L191 63L186 65L165 43L162 69H156L159 42H124V47H109V71H73V49H67L62 65H49L54 46H43L31 43L13 57H5Z M78 25V16H84V11H107V19H100V28Z'
for i,shape in enumerate((rifle,lmg)):
    atlas.paste(vector(f'<path fill="white" d="{shape}"/>',256,96,224),(512+256*i,0))
icons = [
    # shield, crosshair, undo, restore, start, banner, map, mouse
    'M50 21L25 37V50L50 35 75 50V37ZM50 44L25 60 50 80 75 60Z',
    'M45 4H55V30H45ZM45 70H55V96H45ZM4 45H30V55H4ZM70 45H96V55H70ZM42 42H58V58H42Z',
    'M8 41L44 10V32H58Q91 32 91 61T58 90H34V76H58Q76 76 76 61T58 46H44V69Z',
    'M8 7L23 21Q57 -6 83 25A41 41 0 1 1 10 66L24 61A27 27 0 1 0 35 32L49 45H8Z',
    'M9 12H30L61 50 30 88H9L40 50ZM44 12H65L96 50 65 88H44L75 50Z',
    'M18 9H28V93H18ZM33 13Q45 5 58 13T88 12V59Q72 66 56 59T33 59Z',
    'M5 22L32 9V78L5 91ZM39 9L61 22V91L39 78ZM68 22L95 9V78L68 91Z',
    'M18 85L34 68 47 77 52 92H32ZM8 5L87 56 51 61 32 81Z',
    # frag, smoke, RPG, building, square, person, ammo and attention
    'M38 8H67L86 36 80 41 63 17H56V26H34ZM30 29H44V45H20ZM49 29H63L74 45H49ZM17 50H43V67H17ZM49 50H77V67H49ZM20 72H43V90H31ZM49 72H74L63 90H49Z',
    'M39 8H62L77 29H69L58 17H51V26H35ZM25 29H72V40H25ZM25 45H72V75H25ZM25 80H72V91H25Z',
    'M49 3H54L70 34H31ZM31 38H70L58 55H43ZM43 59H58V77L69 90V94H33V90L43 77Z',
    'M4 31L50 5 96 31V38H4ZM8 81H92V92H8ZM16 44H29V76H16ZM43 44H56V76H43ZM70 44H83V76H70Z',
    'M44 9H56L61 59H39ZM30 63H70V73H30ZM17 76H83V88H17Z',
    'M34 28Q34 8 50 8T66 28Q66 49 50 49T34 28ZM12 89V75Q12 61 40 53L50 64 60 53Q88 61 88 75V89Z',
    'M14 85V36H32V85ZM14 31L23 9 32 31ZM41 85V36H59V85ZM41 31L50 9 59 31ZM68 85V36H86V85ZM68 31L77 9 86 31Z',
    'M40 12H60L56 62H44ZM41 71H59V89H41Z',
]
for i,d in enumerate(icons):
    svg = f'<path fill="white" d="{d}"/>'
    if i==0: svg+='<path stroke-width="7" stroke="white" fill="none" d="M50 6L13 21V63L50 95 87 63V21Z"/>'
    if i==1: svg+='<circle cx="50" cy="50" r="33" stroke="white" stroke-width="7" fill="none"/>'
    atlas.paste(vector(svg,64,64),(64*i,256))

# Panel geometry is drawn in the HUD at native resolution for sharp edges.
# Small HUD glyphs share one optical weight at 15-20 screen pixels.
line='stroke="white" stroke-width="8" stroke-linecap="round" stroke-linejoin="round" fill="none"'
fine='stroke="white" stroke-width="6" stroke-linecap="round" stroke-linejoin="round" fill="none"'
glyphs=[
    # Medicine, organisation, stamina, incoming fire
    '<path fill="white" d="M36 10H64V36H90V64H64V90H36V64H10V36H36Z"/>',
    f'<path {line} d="M50 8L84 21V48Q83 74 50 92Q17 74 16 48V21Z"/><path {fine} d="M33 51L50 37 67 51M33 66L50 53 67 66"/>',
    '<path fill="white" d="M55 5H77L57 39H84L32 96 43 56H16Z"/>',
    '<path fill="white" d="M15 76Q17 45 42 41V36H57V41Q82 45 85 76H92V87H8V76Z"/>'
    f'<path {fine} d="M21 12L31 28M50 5V23M79 12L69 28"/>',
    # Start, help, pause, place pin
    '<path fill="white" d="M20 7L94 50 20 93Z"/>',
    f'<circle {fine} cx="50" cy="50" r="40"/><path {line} d="M36 38C36 17 71 20 63 42Q60 48 50 53V57"/><circle cx="50" cy="72" r="5" fill="white"/>',
    '<path fill="white" d="M24 14H41V86H24ZM59 14H76V86H59Z"/>',
    f'<path {line} d="M50 92C42 80 17 58 17 39A33 33 0 0 1 83 39C83 58 58 80 50 92Z"/><circle cx="50" cy="39" r="12" fill="white"/>',
    # Thin reset, undo, status check, detail
    f'<path {line} d="M13 12V39H40M13 39A39 39 0 1 1 17 69"/>',
    f'<path {line} d="M40 15L12 40 40 64M14 40H63C96 40 96 83 63 83H39"/>',
    f'<path {line} d="M12 53L39 78 88 23"/>',
    f'<path {line} d="M10 25H90M10 50H90M10 75H90"/>'
]
for i,svg in enumerate(glyphs):
    atlas.paste(vector(svg,64,64),(256+64*i,448))

# Silver relief portraits blend into the card at the lower edge.
for i in range(2):
    tile=atlas.crop((256*i,0,256*(i+1),256))
    pixels=np.array(tile,dtype=float)
    luma=pixels[:,:,:3]@np.array([.30,.59,.11])
    pixels[:,:,:3]=luma[:,:,None]*np.array([1.105,1.095,1.045])[None,None,:]
    pixels[:,:,3]*=np.clip((256.-np.arange(256)[:,None])/53,0,1)
    atlas.paste(Image.fromarray(pixels.clip(0,255).astype('uint8')),(256*i,0))

# Mouse diagram, with one button or the wheel illuminated.
for i in range(3):
    svg='<rect x="18" y="6" width="64" height="88" rx="29" stroke-width="6" stroke="white" fill="none"/>'
    svg+='<path stroke="white" stroke-width="5" fill="none" d="M50 7V46M18 46H82"/>'
    svg+='<path fill="white" d="'+['M22 42V36Q22 12 45 10V42Z','M78 42V36Q78 12 55 10V42Z','M42 16H58V38H42Z'][i]+'"/>'
    atlas.paste(vector(svg,64,64),(i*64,448))
atlas.paste(vector('<path fill="#fff" stroke="#181818" stroke-width="4" d="M9 6L76 55H44L60 86 48 92 32 61 10 82Z"/>',64,64),(192,448))
# Antialiased selection ring and a feathered line for long leader strokes.
for i,thickness in enumerate([7,4]):
    ring=f'<circle cx="50" cy="50" r="43" fill="none" stroke="white" stroke-width="{thickness}" stroke-dasharray="61.54 6" transform="rotate(4 50 50)"/>'
    atlas.paste(vector(ring,128,128),(512+128*i,112))
fade=Image.new("RGBA",(128,32),"white")
fade.putalpha(Image.fromarray(np.tile((np.minimum(1,(16.-np.abs(np.arange(32)-15.5))/10)*255).astype("uint8")[:,None],(1,128))))
atlas.paste(fade,(768,128))
# Two independently rotating destination rings. The outer arc ends at 55/128
# of the tile width. Fractional coverage and dark rims keep it legible on snow.
def order_ring(outer):
    n = 128
    oversample = 6
    samples = (np.arange(n * oversample) + .5) / oversample - n / 2
    x, y = np.meshgrid(samples, samples)
    r = np.hypot(x, y)
    a = np.degrees(np.arctan2(y, x)) % 360
    if outer:
        phase = a % 120
        arc = ((phase < 83) | ((phase > 91) & (phase < 103))) & (abs(r - 52.4) < 2.6)
        # Slightly brighter short index marks on the leading edge.
        accent = (phase < 16) & (abs(r - 52.4) < 3.1)
        rail = (abs(r - 52.4) < 1.05)
    else:
        phase = (a + 18) % 180
        arc = ((phase < 112) | ((phase > 126) & (phase < 147))) & (abs(r - 36.5) < 2.1)
        accent = (phase < 30) & (abs(r - 36.5) < 3.4)
        rail = (abs(r - 36.5) < .9)
    from PIL import ImageFilter
    mask = Image.fromarray(np.where(accent | arc, 255, np.where(rail, 100, 0)).astype('uint8'))
    edge = mask.filter(ImageFilter.MaxFilter(19)).filter(ImageFilter.GaussianBlur(4))
    ink = Image.new('RGBA',mask.size,(8,17,24))
    ink.putalpha(edge.point(lambda v: round(v*.8)))
    light = Image.new('RGBA',mask.size,'white')
    light.putalpha(mask)
    return Image.alpha_composite(ink, light).resize((n,n), Image.Resampling.LANCZOS)

atlas.paste(order_ring(True),(0,320))
atlas.paste(order_ring(False),(128,320))
atlas.save(out/'T_Deployment.png')
