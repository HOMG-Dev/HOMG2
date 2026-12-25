"""Compare two matching Snowford PNG series. Measure full-size pixels, never JPEG previews."""
import argparse
import csv
from pathlib import Path

import cv2
import numpy as np
from PIL import Image


def luminance(rgb):
    return rgb @ np.array([.2126, .7152, .0722], dtype=np.float32)


def ssim(x, y):
    """Luma SSIM, 11x11 Gaussian window, excluding the incomplete edge windows."""
    def blur(a):
        return cv2.GaussianBlur(a, (11, 11), 1.5)[5:-5, 5:-5]
    mx, my = blur(x), blur(y)
    c1, c2 = (.01*255)**2, (.03*255)**2
    contrast = (2*(blur(x*y)-mx*my)+c2) / (blur(x*x)+blur(y*y)-mx*mx-my*my+c2)
    return float(np.mean(contrast*(2*mx*my+c1)/(mx*mx+my*my+c1)))


def compare(reference, candidate, crop=None):
    def read(path):
        with Image.open(path) as im:
            if crop and not (0 <= crop[0] < crop[2] <= im.width and 0 <= crop[1] < crop[3] <= im.height):
                raise ValueError(f"Invalid crop for {path}")
            return np.array((im.crop(crop) if crop else im).convert("RGB"), dtype=np.float32)
    a, b = read(reference), read(candidate)
    if a.shape != b.shape or min(a.shape[:2]) < 11:
        raise ValueError(f"Check size and camera for {candidate}")
    x, y = luminance(a), luminance(b)
    return [round(float(v), 4) for v in (x.mean(), y.mean(), np.abs(a-b).mean(), ssim(x, y))]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    views = sorted(p.name for p in args.reference.glob("View_*.png"))
    if not views or views != sorted(p.name for p in args.candidate.glob("View_*.png")):
        raise SystemExit("The two folders need identical sets of View_*.png files")
    rows = [[v, *compare(args.reference/v, args.candidate/v)] for v in views]
    with args.output.open("w", newline="", encoding="utf-8-sig") as f:
        writer = csv.writer(f)
        writer.writerow(["view", "original_luma", "candidate_luma", "RGB_MAE", "luma_SSIM"])
        writer.writerows(rows)
    print("views, mean luma, RGB MAE and luma SSIM:", len(rows), np.mean([r[1:] for r in rows], axis=0))
