"""Convert fixed-step Snowford viewport samples to real-time or paired MP4 clips."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
from urllib.parse import quote

import imageio_ffmpeg
from PIL import Image, ImageDraw, ImageFont

from analyze_director import read_trace
from review_motion import pair_frames


def load(path):
    trace = read_trace(path)
    samples = list(pair_frames(trace))
    if not samples:
        raise ValueError(f"No viewport samples in {path}")
    fps = round(1 / float(samples[0][1]['dt']))
    if fps < 1 or any(abs(float(row['dt']) * fps - 1) > .001 for _, row, _ in samples):
        raise ValueError(f"{path} requires a fixed integer frame rate")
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
                    caption(draw, column*w, 24, w, ['快照', '新版'][column], row, style,
                            ['#efc88a', '#8ee2cb'][column])
            if last+1 != i:
                print(f"{out.name} | seed {seed} | segment at {row['t']}s")
            last = i
            stream.send(frame.tobytes())
    finally:
        stream.close()
    print(out, f"{len(rows)} frames, {len(rows)/fps:.2f} seconds, {fps} fps")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--reference', type=Path, help='pair with this earlier fixed-seed run')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--blind-review', action='store_true',
                        help='make an offline A/B viewer next to the paired MP4')
    parser.add_argument('--verify-combat', action='store_true',
                        help='require identical combat traces up to the end of the shared recording')
    args = parser.parse_args()
    if args.verify_combat and not args.reference:
        parser.error('--verify-combat needs --reference')
    if args.blind_review and not args.reference:
        parser.error('--blind-review needs --reference')
    samples, info = load(args.log)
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
