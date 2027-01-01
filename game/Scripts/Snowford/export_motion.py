"""Export fixed-step Snowford samples, paired MP4 clips or one real-time director take."""
import argparse
from bisect import bisect_right
from collections import defaultdict
import json
import math
from pathlib import Path
import re
from urllib.parse import quote
import wave

import imageio_ffmpeg
from PIL import Image, ImageDraw, ImageFont

from analyze_director import read_trace
from review_motion import pair_frames


def trim_after_finish(samples, plans, fps, seconds):
    if not math.isfinite(seconds) or seconds <= 0:
        raise ValueError("Finish tail must be positive")
    if "finished" in samples[0][1]:
        start = next((i for i, (_, row, _) in enumerate(samples) if row.get("finished") == "1"), None)
    else:
        ending = [plan["seq"] for plan in plans if plan.get("event") == "finish" and
                  plan.get("cut") == "1" and plan.get("shadow", "0") == "0"]
        if len(ending) != 1:
            raise ValueError("Expected one recorded finish from the live director")
        start = next((i for i, (_, row, _) in enumerate(samples)
                      if row["seq"] == ending[0] and row["cut"] == "1"), None)
    if start is None:
        raise ValueError("The finish is not in the captured window")
    count = max(1, round(seconds * fps))
    tail = samples[start:start + count]
    if len(tail) != count or any(index != tail[0][0] + offset or
                                 (row.get("finished") != "1" if "finished" in row else row["seq"] != tail[0][1]["seq"])
                                 for offset, (index, row, _) in enumerate(tail)):
        raise ValueError("The requested finish tail is incomplete or interrupted")
    return samples[:start + count]


def load(path, finish_tail=None):
    trace = read_trace(path)
    samples = list(pair_frames(trace))
    if not samples:
        raise ValueError(f"No viewport samples in {path}")
    fps = round(1 / float(samples[0][1]['dt']))
    if fps < 1 or any(abs(float(row['dt']) * fps - 1) > .001 for _, row, _ in samples):
        raise ValueError(f"{path} requires a fixed integer frame rate")
    if finish_tail is not None:
        samples = trim_after_finish(samples, trace.get("plan", ()), fps, finish_tail)
    with Image.open(samples[0][2]) as image:
        size = image.size
    seed = re.search(r'-CombatSeed=(\d+)', path.read_text(encoding="utf-8", errors="replace"))
    return samples, (size, fps, seed[1] if seed else None)


def aligned(samples, baseline):
    """Match by simulation time, never by shot id or capture sequence."""
    by_time = {row["t"]: (i, row, file) for i, row, file in baseline}
    if len(by_time) != len(baseline) or len({r["t"] for _, r, _ in samples}) != len(samples):
        raise ValueError("Repeated simulation time, choose one round before combat ends")
    pairs = [(by_time[row["t"]], (i, row, file)) for i, row, file in samples if row["t"] in by_time]
    if not pairs:
        raise ValueError("No matching simulation times")
    return pairs


def common_windows(pairs, fps):
    """Return playback start and simulation interval for each continuous window."""
    intervals = []
    for n, ((i, _, _), (j, row, _)) in enumerate(pairs):
        t = float(row["t"])
        if not intervals or i != left+1 or j != right+1 or abs(t - intervals[-1][2]) > .001:
            intervals.append([n / fps, t, t])
        intervals[-1][2] = t + 1 / fps
        left, right = i, j
    return intervals


def blind_review(movie, pairs, info):
    # Crop one side of the same encoded video in the browser. Switching
    # views never restarts decoding or introduces a second playback clock.
    (width, height), fps, _ = info
    data = [quote(movie.name), width, height, fps, common_windows(pairs, fps)]
    template = Path(__file__).with_name("blind_motion.html").read_text(encoding="utf-8")
    out = movie.with_suffix(".blind.html")
    out.write_text(template.replace("/*DATA*/null", json.dumps(data)), encoding="utf-8")
    print(out)


def verify_combat(log, reference, until):
    """Compare logged battle events per category, independent of camera choices."""
    def events(path):
        result = defaultdict(list)
        with path.open(encoding="utf-8", errors="replace") as source:
            for line in source:
                _, marker, message = line.partition("LogCombat: Display: ")
                if not marker:
                    continue
                fields = message.split()
                if len(fields) < 2:
                    continue
                if fields[0] == "Round":
                    continue
                if fields[0].startswith("t="):
                    fields = [fields[1], fields[0][2:], *fields[2:]]
                try:
                    # Kit lines identify a soldier, not a time.
                    t = 0. if fields[0] == "kit" else float(fields[1])
                except ValueError:
                    continue
                if t < until:
                    result[fields[0]].append(fields[1:])
        if not result.get("unit"):
            raise ValueError(f"No unit samples in {path}, enable -CombatTrace")
        return result

    baseline = events(reference)
    actual = events(log)
    for kind in sorted(baseline.keys() | actual.keys()):
        if baseline[kind] != actual[kind]:
            raise ValueError(f"Different combat records for {kind} before {until:.3f}s")
    return {k: len(v) for k, v in actual.items()}


def font(size):
    for name in ('msyh.ttc', 'simhei.ttf', 'NotoSansCJK-Regular.ttc'):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    raise ValueError("Use Microsoft YaHei, SimHei or Noto Sans CJK to render paired captions")


def caption(draw, x, y, w, version, row, style, tint):
    if "wide" in row:
        names = {"overview": "战场", "front": "交战区域", "flank": "侧前方", "rear": "斜后跟拍",
                 "return": "展开", "end": "终场"}
        kind = names.get(row["phase"], row["phase"])
        numbers = f"高度 {float(row['eye']) / 100:.1f} 米    蓝 {row['blue']}   红 {row['red']}"
    else:
        kind = ['全景', '中景', '交火', '投掷物', '救援', '战果', '越肩'][int(row['shot'])]
        if row['shot'] == '3':
            kind = ['投掷物', '出手', '弹道', '爆炸'][int(row['stage'])]
        speed = float(row['speed']) / 100
        turn = float(row['yawvel'])
        numbers = f'{speed:.1f} m/s     {turn:+.1f}°/s' if row['cut'] != '1' else '直切'
    draw.text((x+15, y), f"{version}    {kind}", font=style, fill=tint, anchor='lm')
    draw.text((x+w-15, y), f"{numbers}     {float(row['t']):.2f} s",
              font=style, fill='#d7e3e5', anchor='rm')


def encode(out, rows, info, paired):
    (w, h), fps, seed = info
    size = (w*2, h+48) if paired else (w, h)
    style = font(min(19, max(10, w//32))) if paired else None
    if w % 2 or h % 2:
        raise ValueError("H.264 output needs even dimensions")
    out.parent.mkdir(parents=True, exist_ok=True)
    stream = imageio_ffmpeg.write_frames(str(out), size, fps=fps, codec='libx264',
        quality=None, macro_block_size=1, output_params=['-crf', '17', '-preset', 'fast',
        '-threads', '4', '-movflags', '+faststart'])
    stream.send(None)
    last = -2
    try:
        for group in rows:
            frame = Image.new("RGB", size, '#101e25')
            draw = ImageDraw.Draw(frame)
            for column, (i, row, file) in enumerate(group):
                with Image.open(file) as viewport:
                    if viewport.size != (w, h):
                        raise ValueError(f"Resolution changed at {file}")
                    frame.paste(viewport, (column*w, 48 if paired else 0))
                if paired:
                    caption(draw, column*w, 24, w, ['镜头 A', '镜头 B'][column], row, style,
                            ['#efc88a', '#8ee2cb'][column])
            if last+1 != i:
                print(f"{out.name} | seed {seed} | segment at {row['t']}s")
            last = i
            stream.send(frame.tobytes())
    finally:
        stream.close()
    print(out, f"{len(rows)} frames, {len(rows)/fps:.2f} seconds, {fps} fps")


def live_timeline(trace, fps=60):
    if [item["mode"] for item in trace["clock"]] != ["realtime"] or len(trace["live_end"]) != 1:
        raise ValueError("Expected a single completed real-time director take")
    ending = trace["live_end"][0]
    frames = trace["live_frame"]
    elapsed = float(ending["wall"])
    if not frames or int(ending["frames"]) != len(frames):
        raise ValueError("Missing real-time frames")
    times = []
    for index, frame in enumerate(frames):
        stamp = float(frame["wall"])
        if (int(frame["frame"]) != index or not 0 <= stamp < elapsed or
                (times and stamp <= times[-1])):
            raise ValueError(f"Invalid real-time frame {index}")
        times.append(stamp)
    if not math.isfinite(elapsed) or elapsed > 720 or times[0] > 1 / fps:
        raise ValueError("Invalid real-time capture interval")
    return elapsed, [max(0, bisect_right(times, index / fps) - 1)
                     for index in range(math.ceil(elapsed * fps))]


def encode_live(log, out):
    fps = 60
    trace = read_trace(log)
    elapsed, timeline = live_timeline(trace, fps)
    with log.open(encoding="utf-8", errors="replace") as source:
        recordings = [line.partition(" directory=")[2].strip() for line in source
                      if "Snowford director audio start=" in line]
    if len(recordings) != 1 or not re.fullmatch(r"\d{8}_\d{6}", Path(recordings[0]).name):
        raise ValueError("Missing or ambiguous audio directory for this take")
    folder = Path(__file__).resolve().parents[2] / "Saved/Snowford/DirectorAudio" / Path(recordings[0]).name
    audio = folder / "Master.wav"
    with wave.open(str(audio), "rb") as track:
        duration = track.getnframes() / track.getframerate()
    if abs(duration - elapsed) > .10:
        raise ValueError(f"Audio duration {duration:.3f}s differs from real-time take {elapsed:.3f}s")
    images = [folder / f"take_{index:06d}.jpg" for index in range(len(trace["live_frame"]))]
    if not all(image.is_file() for image in images):
        raise ValueError(f"Missing real-time images in {folder}")
    with Image.open(images[0]) as first:
        size = first.size
    if any(side % 2 for side in size) or out.suffix.lower() != ".mp4":
        raise ValueError("Live export requires even dimensions and an MP4 output")
    out.parent.mkdir(parents=True, exist_ok=True)
    stream = imageio_ffmpeg.write_frames(str(out), size, fps=fps, codec="libx264",
        quality=None, macro_block_size=1, audio_path=str(audio), audio_codec="aac",
        output_params=["-crf", "17", "-preset", "fast", "-threads", "4", "-movflags", "+faststart"])
    stream.send(None)
    last_index = None
    try:
        for index in timeline:
            if last_index != index:
                with Image.open(images[index]) as image:
                    if image.size != size:
                        raise ValueError(f"Resolution changed at {images[index]}")
                    pixels = image.convert("RGB").tobytes()
                last_index = index
            stream.send(pixels)
    finally:
        stream.close()
    if not out.is_file() or not out.stat().st_size:
        raise ValueError("No live MP4 was produced")
    print(out, f"{len(images)} source frames, {elapsed:.3f}s wall, {duration:.3f}s audio, "
               f"{len(timeline)} output frames at {fps} fps")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--live', action='store_true', help='use the real clock and master audio from -SnowfordDirectorTake')
    parser.add_argument('--reference', type=Path, help='pair with this earlier fixed-seed run')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--finish-tail', type=float, metavar='SECONDS',
                        help='keep this much of the final shot in a single fixed-step recording')
    parser.add_argument('--blind-review', action='store_true',
                        help='make an offline A/B viewer next to the paired MP4')
    parser.add_argument('--verify-combat', action='store_true',
                        help='require identical combat traces up to the end of the shared recording')
    args = parser.parse_args()
    if args.finish_tail is not None and (args.live or args.reference):
        parser.error('--finish-tail is only for a single fixed-step take')
    if args.live:
        if args.reference or args.verify_combat or args.blind_review:
            parser.error('--live is for a single real-time take, not a fixed-step comparison')
        encode_live(args.log, args.out)
        return
    if args.verify_combat and not args.reference:
        parser.error('--verify-combat needs --reference')
    if args.blind_review and not args.reference:
        parser.error('--blind-review needs --reference')
    samples, info = load(args.log, args.finish_tail)
    if args.reference:
        baseline, properties = load(args.reference)
        if properties != info or info[2] is None:
            raise ValueError("Use the same resolution, fixed frame rate and explicit combat seed")
        pairs = aligned(samples, baseline)
        if args.verify_combat:
            until = round(float(pairs[-1][1][1]['t']) + 1 / info[1], 3)
            counts = verify_combat(args.log, args.reference, until)
            print(f"Matched {sum(counts.values())} combat records before {until:.3f}s", counts)
        encode(args.out, pairs, info, True)
        if args.blind_review:
            blind_review(args.out, pairs, info)
    else:
        encode(args.out, [(r,) for r in samples], info, False)


if __name__ == '__main__':
    main()
