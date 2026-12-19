"""Render the featured match and a real-time overhead replay. All assets are local."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

if __package__:
    from .battle_replay import ART, STEM, SEED, TICKS, BattleReplay
    from .battle_audio import soundtrack
    from .battle_film import Director, Overlay, W, H, Scene
else:
    from battle_replay import ART, STEM, SEED, TICKS, BattleReplay
    from battle_audio import soundtrack
    from battle_film import Director, Overlay, W, H, Scene

FPS=30


def encode(clip,scene,stem,wide,split=False):
    if split:
        if __package__:
            from .battle_split import DualDirector,DualOverlay
        else:
            from battle_split import DualDirector,DualOverlay
        director=DualDirector(clip)
        art=DualOverlay(clip,director)
    else:
        director=Director(clip,wide)
        art=Overlay(clip,director)
    tag="duel" if split else "wide" if wide else "battle"
    name=f"{stem}-{tag}"
    ffmpeg=shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError("FFmpeg is required")
    fps=24 if wide else FPS
    count=round(director.duration*fps)
    start=time.monotonic()
    with tempfile.TemporaryDirectory(prefix=".render-",dir=ART) as scratch:
        audio_path=Path(scratch)/"audio.wav"
        soundtrack(clip,director,audio_path)
        out=Path(scratch)/"film.mp4"
        title="谷地交锋  |  18 对 18  AI 对战  /  "+("村口对照" if split else "固定全景" if wide else "战斗跟拍")
        command=[ffmpeg,"-y","-loglevel","error","-f","rawvideo","-pix_fmt","rgb24",
                 "-s",f"{W}x{H}","-r",str(fps),"-i","pipe:0","-i",str(audio_path),
                 "-map","0:v:0","-map","1:a:0","-c:v","libx264","-threads","6","-g",str(fps*2),
                 "-crf","17" if wide else "17.5","-preset","medium","-pix_fmt","yuv420p",
                 "-vf","scale=in_range=full:out_range=tv:out_color_matrix=bt709",
                 "-colorspace","bt709","-color_primaries","bt709","-color_trc","bt709",
                 "-c:a","aac","-b:a","192k","-movflags","+faststart",
                 "-metadata",f"title={title}","-metadata","comment=Procedural 3D prototype from recorded game events",
                 str(out)]
        print(f"{name}   {count} frames   {director.duration:.1f} s",flush=True)
        process=subprocess.Popen(command,stdin=subprocess.PIPE)
        try:
            cover=round((60.1 if split else 98 if wide else 16.2)*fps)
            last=None
            for i in range(count):
                if i/fps<director.times[-1] or last is None:
                    frame=art.draw(scene,i/fps)
                    if i/fps>=director.times[-1]:
                        last=frame.tobytes()
                    if i==cover:
                        frame.save(ART/f"{name}.jpg",quality=96,subsampling=0)
                    raw=frame.tobytes()
                else:
                    raw=last
                process.stdin.write(raw)
                if i%(fps*10)==0:
                    print(f"{name}   {i/fps:.1f}s  ({time.monotonic()-start:.1f}s elapsed)",flush=True)
        finally:
            process.stdin.close()
            process.wait()
        if process.returncode:
            raise RuntimeError(f"FFmpeg exited with {process.returncode}")
        ready=ART/f"{name}.mp4"
        out.replace(ready)
        print(f"Saved {ready} {ready.stat().st_size} bytes",flush=True)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--view",choices=("battle","wide","both","duel","all"),default="all")
    parser.add_argument("--seed",type=int,default=SEED)
    parser.add_argument("--layout",type=int,default=71)
    args=parser.parse_args()
    custom=(args.seed,args.layout)!=(SEED,71)
    stem=STEM if not custom else f"{STEM}-seed{args.seed}-map{args.layout}"
    clip=BattleReplay(args.seed,TICKS,layout=args.layout)
    print(clip.verify(showcase=not custom),flush=True)
    clip.export(stem=stem)
    scene=Scene(clip,W,H,4,4096)
    try:
        if not custom and args.view in ("battle","both","all"):
            encode(clip,scene,stem,False)
        if custom or args.view in ("wide","both","all"):
            encode(clip,scene,stem,True)
        if not custom and args.view in ("duel","all"):
            encode(clip,scene,stem,False,True)
    finally:
        scene.close()


if __name__=="__main__":
    main()
