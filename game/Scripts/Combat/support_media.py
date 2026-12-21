"""Generate deterministic effect noise and one-shot PCM audio for UE import."""
from pathlib import Path
import sys
import wave
import numpy as np
from scipy.signal import butter,sosfilt
from PIL import Image
from combat_audio import SUPPORT_NAMES, generate_support

ordnance_only='--ordnance-only' in sys.argv
out=Path(__file__).resolve().parents[2]/'Saved/Support/Source'
out.mkdir(exist_ok=True,parents=True)
rng=np.random.default_rng(3252)
noise=rng.integers(0,256,size=(256,256),dtype=np.uint8)
if not ordnance_only:Image.fromarray(np.stack([noise,np.roll(noise,(-17,-37),(0,1)),noise],axis=-1)).save(out/'T_SmokeNoise.png')
rate=48000

def sample(seconds):
    return np.arange(int(seconds*rate))/rate

def band(t,low,high,decay):
    x=sosfilt(butter(2,[low,high],btype='band',fs=rate,output='sos'),rng.standard_normal(len(t)))
    return x/x.std()*np.exp(-t/decay)

def write(name,x):
    if name in SUPPORT_NAMES:return  # Shared authoring keeps battle sources unclipped.
    if ordnance_only and name not in ('SW_Launch','SW_Bounce'):return
    x=np.tanh(x)*np.minimum(sample(len(x)/rate+.001)[:len(x)]*9000.,1.)
    x[-512:]*=np.linspace(1,0,512)
    with wave.open(str(out/(name+'.wav')),'wb') as wav:
        wav.setparams((1,2,rate,0,'NONE','NONE'))
        wav.writeframes(np.clip(x*30200,-32767,32767).astype('<i2').tobytes())

# Each trigger uses one continuous recording. Exactly 3600 samples per round at 800 rpm.
for count in range(6,10):
    t=sample(.48)
    buf=np.zeros(len(t)+(count-1)*3600)
    for i in range(count):
        x=band(t,95,400,.046)*.7+band(t,480,3900,.024)*.51+band(t,3500,12000,.004)*1.24
        x+=np.sin(2*np.pi*(t*rng.uniform(73,92)+1.7*(1-np.exp(-120*t))))*np.exp(-t/.052)
        x+=band(t,90,1250,.14)*.13
        x[1500:]+=band(t,2300,6500,.006)[:-1500]*.16
        buf[i*3600:i*3600+len(t)]+=x
    write('SW_LMG800_'+str(count),buf)
t=sample(2.6)
x=1.5*band(t,43,156,.43)+band(t,140,780,.24)+band(t,800,8100,.042)*1.3
x+=.31*band(t,85,750,.67)+np.sin(2*np.pi*(t*52+4*(1-np.exp(-60*t))))*np.exp(-t/.27)
for i in range(23):
    start=int(rate*rng.uniform(.09,.66))
    x[start:]+=band(t,820,6300,.014)[:-start]*.135
write('SW_Blast',x)
# Preserve the RNG positions of existing throw and screen recordings.
t=sample(.55)
launch=.76*band(t,80,340,.11)+.53*band(t,830,4600,.026)+.91*np.sin(2*np.pi*(t*82+4*(1-np.exp(-53*t))))*np.exp(-t/.076)
t=sample(4)
write('SW_Screen',.6*band(t,300,3200,.042)+(.06+.012*np.sin(t*20))*band(t,1200,9600,2.3))
t=sample(.42)
write('SW_Toss',.38*band(t,660,4100,.073)*np.minimum(t*35.,1.))

# A short clack and decaying metallic ring. Playback volume follows contact speed.
t=sample(.19)
bounce=.71*band(t,190,2700,.014)+.51*band(t,3400,8800,.002)
bounce+=sum(.25*np.sin(2*np.pi*t*f)*np.exp(-t/.034) for f in (371,913,1675))
write('SW_Bounce',bounce)
# Initial discharge and receding jet, with the late reflection on its own envelope.
t=sample(.86)
jet=band(t,400,5100,.172)*np.minimum(1.,t*48.)
report=1.2*band(t,40,164,.092)+.43*band(t,160,860,.27)+.68*jet
report[:len(launch)]+=launch
report[3980:]+=.12*report[:-3980].copy()
write('SW_Launch',report)

# Utility RNG above stays stable. Battle reports use their own reproducible seeds.
generate_support()
