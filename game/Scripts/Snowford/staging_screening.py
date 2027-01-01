"""Export four verified views of the same battle on a single playback clock."""

import argparse
import json
from pathlib import Path
from urllib.parse import quote

import imageio_ffmpeg
from PIL import Image

from export_motion import load
from staging_audit import battle_profile, match_combat


STORIES = {"stories", "risk", "aid", "echo"}
MOTION = {"motion", "arc", "pan", "passage", "depth"}
VERSIONS = ("摄影 v1", "仅改选题", "仅改调度", "完整 v2")


def check_modes(modes):
    if len(modes) != 4:
        raise ValueError("需要四组实播记录")
    for label, mode, expected in zip(VERSIONS, modes, (set(), STORIES, MOTION, STORIES | MOTION)):
        for field in STORIES | MOTION:
            if mode.get(field) != str(int(field in expected)):
                raise ValueError(f"{label} 的 {field} 开关不匹配")


def synchronized(samples, fps):
    if len(samples) != 4 or not samples[0]:
        raise ValueError("四版需要连续且非空的原图序列")
    times = [row["t"] for _, row, _ in samples[0]]
    for left, right in zip(times, times[1:]):
        if abs(float(right) - float(left) - 1. / fps) > .0002:
            raise ValueError("首版的采样不连续")
    for group in samples[1:]:
        if [row["t"] for _, row, _ in group] != times:
            raise ValueError("不同步或有漏帧，不能缩短区间拼接")
    return float(times[0]), float(times[-1]) + 1. / fps


def encode(movie, groups, size, fps):
    width, height = size
    stream = imageio_ffmpeg.write_frames(str(movie), (width * 2, height * 2), fps=fps, codec="libx264",
        quality=None, macro_block_size=1, output_params=["-crf", "17", "-preset", "fast",
        "-threads", "4", "-movflags", "+faststart"])
    stream.send(None)
    try:
        for views in zip(*groups):
            frame = Image.new("RGB", (width * 2, height * 2))
            for index, (_, _, path) in enumerate(views):
                with Image.open(path) as source:
                    if source.size != size:
                        raise ValueError(f"分辨率改变：{path}")
                    frame.paste(source, ((index % 2) * width, (index // 2) * height))
            stream.send(frame.tobytes())
    finally:
        stream.close()
    if not movie.is_file() or not movie.stat().st_size:
        raise ValueError("视频未生成")


def screen(paths, folder):
    profiles = [battle_profile(path) for path in paths]
    check_modes([profile["mode"] for profile in profiles])
    baseline = profiles[0]
    if any(not profile["closed"] for profile in profiles):
        raise ValueError("四版日志必须都正常结束")
    if not baseline["seconds"] or not baseline["fps"] or not baseline["map"] or baseline["seed"] is None:
        raise ValueError("缺少地图、种子、帧率或定步长时长")
    if len(baseline["initial"]) != 16 or len(baseline["kits"]) != 16:
        raise ValueError("缺少完整阵型或装备")
    groups, formats = zip(*(load(path) for path in paths))
    if len(set(formats)) != 1:
        raise ValueError("四版像素尺寸、采集帧率或种子不同")
    size, fps, seed = formats[0]
    start, end = synchronized(groups, fps)
    if fps != baseline["fps"] or end > baseline["seconds"] + .001:
        raise ValueError("实拍帧率或时长与登记不符")
    for path, profile in zip(paths[1:], profiles[1:]):
        match_combat(path, paths[0], min(profile["evidence_end"], baseline["evidence_end"]),
                     profile, baseline)
    folder.mkdir(parents=True, exist_ok=True)
    page = folder / "index.html"
    movie = folder / "views.mp4"
    template = Path(__file__).with_name("staging_screening.html").read_text(encoding="utf-8")
    data = dict(movie=quote(movie.name), seed=seed, fps=fps, frames=len(groups[0]), start=start,
                width=size[0], height=size[1], versions=VERSIONS)
    encode(movie, groups, size, fps)
    page.write_text(template.replace("__DATA__", json.dumps(data, ensure_ascii=False)), encoding="utf-8")
    print(f"{page} · {seed} · {start:.3f}–{end:.3f} s · {len(groups[0])} 帧 × 4")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("v1", "stories", "motion", "v2", "out"):
        parser.add_argument("--" + key, required=True, type=Path)
    args = parser.parse_args()
    screen([args.v1, args.stories, args.motion, args.v2], args.out)
