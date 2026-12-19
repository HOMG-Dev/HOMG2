"""Generate deterministic effect noise and one-shot PCM audio for UE import."""
from pathlib import Path
import wave
import numpy as np
from scipy.signal import butter,sosfilt
from PIL import Image

out=Path(__file__).resolve().parents[2]/'Saved/Support/Source'
out.mkdir(exist_ok=True,parents=True)
rng=np.random.default_rng(3252)
noise=rng.integers(0,256,size=(256,256),dtype=np.uint8)
Image.fromarray(np.stack([noise,np.roll(noise,(-17,-37),(0,1)),noise],axis=-1)).save(out/'T_SmokeNoise.png')
rate=48000

def sample(seconds):
    return np.arange(int(seconds*rate))/rate

def band(t,low,high,decay):
    x=sosfilt(butter(2,[low,high],btype='band',fs=rate,output='sos'),rng.standard_normal(len(t)))
    return x/x.std()*np.exp(-t/decay)

def write(name,x):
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
t=sample(.55)
write('SW_Launch',.76*band(t,80,340,.11)+.53*band(t,830,4600,.026)+.91*np.sin(2*np.pi*(t*82+4*(1-np.exp(-53*t))))*np.exp(-t/.076))
t=sample(4)
write('SW_Screen',.6*band(t,300,3200,.042)+(.06+.012*np.sin(t*20))*band(t,1200,9600,2.3))
t=sample(.42)
write('SW_Toss',.38*band(t,660,4100,.073)*np.minimum(t*35.,1.))
