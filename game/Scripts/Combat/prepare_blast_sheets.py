"""Convert a local explosion pack into intermediate textures for import_blast_sheets.py.

Run with the system Python (OpenCV, NumPy and Pillow). No game installation
or external files are needed after the Unreal import.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np
from PIL import Image


OUTPUT = Path(__file__).resolve().parents[2] / 'Saved/Support/BlastSheets'
# These are the takes in the supplied clips, in order of appearance.
TAKES = {
    'Snap': 'ue_snap_1', 'Cinder': 'ue_cinder_1',
    'Screen1': 'xg_hq_smoke_1_snow', 'Screen3': 'xg_hq_smoke_3_snow',
    'Screen4': 'xg_hq_smoke_4_snow',
    'Smoulder': 'ue_smoulder_1', 'Ember': 'ue_ember_1',
    'Shell58': 'xg_col_c58_1_grass', 'Shell63': 'xg_col_c63_1_grass',
    'Bomb25': 'xg_col_c25_1_grass', 'Bomb61': 'xg_col_c61_1_grass',
}

# The four randomised large columns are pinned to the sizes in the
# supplied capture logs. Grenades, rockets and vehicles use tier sizes.
COLUMN_SPANS = {'Shell58': 41.6, 'Shell63': 54.2, 'Bomb25': 53.8, 'Bomb61': 64.2}


def make_puffs():
    """Pack the broad, torn and residual puff masks into separate channels."""
    size = 112
    y, x = np.mgrid[-1:1:112j, -1:1:112j].astype(np.float32)
    radius = np.hypot(x, y)
    theta = np.arctan2(y, x)
    atlas = np.full((size * 4, size * 4, 4), 255, np.uint8)
    for channel, seed in enumerate([60613, 60614, 4271]):
        rng = np.random.default_rng(seed)
        torn = channel == 1
        for i in range(16):
            radial = np.zeros_like(theta)
            for k in range(2, 16 if torn else 9):
                radial += np.sin(theta*k + rng.uniform(-np.pi, np.pi)) / (k**.8)
            reach = np.clip(.72 + .128*radial, .46, .96)
            edge = np.clip(1 - radius/reach, 0, 1)
            edge = edge*edge*(3 - 2*edge)
            grain = np.zeros_like(theta)
            for octave in range(4):
                n = (13 if torn else 8) << octave
                noise = rng.standard_normal((n, n)).astype(np.float32)
                grain += .55**octave * cv2.resize(noise, (size, size), interpolation=cv2.INTER_CUBIC)
            bite = (1 - np.clip(.5 + .25*grain, 0, 1)) * (.53 if torn else .44)
            opacity = np.clip(edge*(.34+.66*edge)*1.72 - bite, 0, 1)
            cell(atlas, 4, 4, i)[:, :, channel] = np.rint(255*opacity)
    Image.fromarray(atlas).save(OUTPUT / 'T_Blast_Puffs.tga')


def read_image(root, name, checksums):
    if Path(name).name != name:
        raise ValueError(name)
    raw = (root / 'assets/decoded_png' / name).read_bytes()
    if hashlib.sha256(raw).hexdigest() != checksums[name]:
        raise ValueError(f'Checksum mismatch for {name}')
    image = cv2.imdecode(np.frombuffer(raw, np.uint8), cv2.IMREAD_UNCHANGED)
    if image is None or image.dtype != np.uint8 or image.ndim != 3:
        raise ValueError(f'Expected 8-bit image for {name}')
    return image


def cell(image, cols, rows, i):
    # Some companion atlases were resized as a whole and have half-pixel
    # cell widths. Never let their resampling filter see a neighbouring cell.
    x, y = i % cols, i // cols
    dx, dy = image.shape[1] / cols, image.shape[0] / rows
    return image[round(y*dy):round((y+1)*dy), round(x*dx):round((x+1)*dx)]


def smoke_windows(frames, aspect):
    # The baked wind carries the emitter a long way across the image. Follow
    # the dense part smoothly, keeping the screen over the game's cover area.
    track = []
    for image in frames:
        a = image[:, :, 3].astype(np.float32) / 255
        total = a.sum()
        if total < 1:
            raise ValueError('Empty frame in smoke track')
        def moment(density):
            x = (np.arange(density.size) + .5) / density.size
            center = x @ density / total
            return center, np.sqrt((x - center)**2 @ density / total)
        u, sx = moment(a.sum(axis=0))
        v, sy = moment(a.sum(axis=1))
        width = max(.135, sx * 5.65, sy * 5.85 * 1.5 / aspect)
        track.append([u, v, width, width * aspect / 1.5])
    # A smooth moving crop preserves wisps without the pumping caused by
    # fitting an exact bounding box separately on each frame.
    return cv2.GaussianBlur(np.float32(track), (1, 13), 2., borderType=cv2.BORDER_REPLICATE)


def resample(src, size, window, neutral=0):
    if window is None:
        return cv2.resize(src, size, interpolation=cv2.INTER_AREA)
    w, h = size
    u, v, sx, sy = window
    x, y = src.shape[1] * sx / w, src.shape[0] * sy / h
    matrix = np.float32([[x, 0, src.shape[1] * u - .5 - x*(w-1)*.5],
                         [0, y, src.shape[0] * v - .5 - y*(h-1)*.5]])
    return cv2.warpAffine(src, matrix, (w, h), flags=cv2.WARP_INVERSE_MAP | cv2.INTER_LINEAR,
                          borderValue=(neutral,) * 4)


def rebase_flow(values, windows, i, scale):
    # A pixel in the next frame lives in a different moving crop. Transport
    # both directions through those transforms before quantising the flow.
    h, w = values.shape[:2]
    xy = (np.indices((h, w), np.float32)[::-1].transpose(1, 2, 0) + .5) / (w, h) - .5
    src = windows[i]
    for pair, step in [([2, 1], 1), ([0, 3], -1)]:  # OpenCV stores BGRA
        dst = windows[max(0, min(len(windows) - 1, i + step))]
        motion = (values[:, :, pair].astype(np.float32) / 127.5 - 1.) * scale
        moved = (src[:2] - dst[:2] + xy * src[2:] + motion) / dst[2:] - xy
        values[:, :, pair] = np.clip(np.rint(127.5 + moved * (127.5 / .125)), 0, 255)


def ground_pass(root, name, meta, frames, checksums, anchor, screen):
    """Put direct shadow and contact AO into one light-aligned footprint.

    Atlas coordinates are (-.55 .. .97, -.76 .. .76) in units of take
    height. Reorienting here keeps the in-game projection independent of
    the camera and lets the actual directional light set the bearing.
    """
    cols, rows, dim = meta['cols'], meta['rows'], 96
    atlas = np.zeros((dim * rows, dim * cols, 4), np.uint8)
    atlas[:, :, 3] = 255
    y, x = (np.indices((dim, dim), np.float32) + .5) * (1.52 / dim)
    x -= .55
    y -= .76
    ground = None
    if 'ground_sheet' in meta:
        ground = read_image(root, meta['ground_sheet'], checksums)
        x0, z0, x1, z1 = meta['shadow_rect']
        ax, _, az = meta['shadow_sun']
        length = np.hypot(ax, az)
        ax, az = -ax / length, -az / length
        span = meta['ortho_w'] / meta.get('cell_aspect', 1.)
        if screen:
            # Match the moving crop of the smoke itself using the contact
            # pass, which is unaffected by the direction of sunlight.
            track = []
            for i in range(len(frames)):
                mask = cell(ground, cols, rows, i)[:, :, 1].astype(np.float32)
                v, u = np.indices(mask.shape, np.float32) + .5
                u = u / mask.shape[1] * (x1 - x0) + x0
                v = v / mask.shape[0] * (z1 - z0) + z0
                norm = max(1., mask.sum())
                cx, cz = (mask*u).sum()/norm, (mask*v).sum()/norm
                spread = np.sqrt((mask*((u-cx)**2+(v-cz)**2)).sum()/norm)
                track.append([cx, cz, max(1.7, spread*2.68)])
            track = cv2.GaussianBlur(np.float32(track), (1, 13), 2., borderType=cv2.BORDER_REPLICATE)
    for i, frame in enumerate(frames):
        dst = cell(atlas, cols, rows, i)
        if ground is not None:
            src = cell(ground, cols, rows, i)
            cx, cz, size = track[i] if screen else (0., 0., span)
            # Fit the long, low-angle baked cast within the proxy, retaining
            # the unconstrained width of the contact component.
            along = x + np.maximum(0., x) * (.45 if screen else 1.28)
            u = ((ax*along - az*y)*size + cx - x0) / (x1-x0)
            v = ((az*along + ax*y)*size + cz - z0) / (z1-z0)
            dst[:, :, 2] = cv2.remap(src[:, :, 2], np.float32(u*src.shape[1]-.5),
                                     np.float32(v*src.shape[0]-.5), cv2.INTER_LINEAR)
            u = ((ax*x - az*y)*size + cx - x0) / (x1-x0)
            v = ((az*x + ax*y)*size + cz - z0) / (z1-z0)
            dst[:, :, 1] = cv2.remap(src[:, :, 1], np.float32(u*src.shape[1]-.5),
                                     np.float32(v*src.shape[0]-.5), cv2.INTER_LINEAR)
        else:
            # The Niagara takes carry no ground pass. Project their own
            # alpha downsun and soften the penumbra as the smoke rises.
            u = (anchor[0]+y)*frame.shape[1]-.5
            v = (anchor[1]-x*.97)*frame.shape[0]-.5
            footprint = cv2.remap(frame[:, :, 3], u, v, cv2.INTER_LINEAR)
            dst[:, :, 2] = cv2.GaussianBlur(footprint, (0, 0), 1.4 + i / 43.)
    filename = f'T_Blast_{name}_Ground'
    Image.fromarray(cv2.cvtColor(atlas, cv2.COLOR_BGRA2RGBA)).save(OUTPUT / (filename + '.tga'))
    return filename


def director_opacity(frames):
    """Small CPU copies of the two in-battle takes, after the shader's alpha curve."""
    return np.stack([np.rint(255 * cv2.resize(np.sqrt(f[:, :, 3].astype(np.float32) / 255.),
                                              (24, 24), interpolation=cv2.INTER_AREA))
                     for f in frames]).astype(np.uint8).ravel().tolist()


def convert(root, name, source, checksums):
    meta = json.loads((root / 'assets/metadata/baked_json' / f'exp_{source}.json').read_text(encoding='utf8'))
    cols, rows, count = (int(meta[k]) for k in ('cols', 'rows', 'frames'))
    if not (1 < count <= cols * rows <= 256 and meta['premultiplied']):
        raise ValueError(f'Unsupported atlas in {name}')
    keys = np.array(meta.get('cell_frames', range(count)), dtype=np.float64)
    if keys.size != count or keys[0] != 0 or not np.all(np.diff(keys) > 0):
        raise ValueError(f'Invalid frame timing in {name}')
    screen = name.startswith('Screen')
    aspect = meta.get('cell_aspect', 1.)
    origin = meta.get('origin', [.5, meta['deck']])
    anchor = [.5, .5] if screen else [origin[0], 1 - origin[1]]
    flow = meta.get('flow_scale', .03)
    windows = None
    images = {}
    opacity = []
    for kind, key in [('Color', 'sheet'), ('Light', 'data_sheet'), ('Flow', 'flow_sheet')]:
        image = read_image(root, meta[key], checksums)
        if image.shape[2] != 4:
            raise ValueError(f'{meta[key]} must have four channels')
        frames = [cell(image, cols, rows, i) for i in range(count)]
        if kind == 'Color':
            images['Ground'] = ground_pass(root, name, meta, frames, checksums, anchor, screen)
            if name in ('Snap', 'Cinder'):
                opacity = director_opacity(frames)
            if screen:
                windows = smoke_windows(frames, aspect)
            # Retain the original resolution of small takes, downsample
            # metre-scale plumes per cell to limit VRAM and avoid leakage.
            width, height = (384, 256) if screen else (
                (448, 448) if 'depth_sheet' in meta else frames[0].shape[1::-1])
        w, h = (width, height) if kind == 'Color' else (width//2, height//2)
        out = np.zeros((rows*h, cols*w, 4), np.uint8)
        depth = read_image(root, meta['depth_sheet'], checksums) if kind == 'Light' and 'depth_sheet' in meta else None
        for i, frame in enumerate(frames):
            window = windows[i] if screen else None
            dst = resample(frame, (w, h), window, 128 if kind == 'Flow' else 0)
            if screen and kind == 'Flow':
                rebase_flow(dst, windows, i, flow)
            if depth is not None:
                # Preserve the heat and normals. Depth replaces the scatter
                # channel only on takes that actually provide a depth pass.
                dst[:, :, 3] = resample(cell(depth, cols, rows, i)[:, :, 2], (w, h), window)
            cell(out, cols, rows, i)[:] = dst
        # TGA bypasses PNG transparent-pixel infill on UE import. In particular
        # the fourth flow channel is a signed Y velocity, never opacity.
        texture = f'T_Blast_{name}_{kind}'
        Image.fromarray(cv2.cvtColor(out, cv2.COLOR_BGRA2RGBA)).save(OUTPUT / (texture + '.tga'))
        images[kind] = texture
        del frames, image, depth, out
    depth_range = np.asarray(meta.get('depth_range', [0, 0])) * aspect / meta.get('ortho_w', 1.)
    speed = meta.get('speed', [1.85, .62, .22, 2., 4.])
    if len(speed) != 5 or not np.all(np.isfinite(speed)) or min(speed) <= 0 or speed[3] > speed[4]:
        raise ValueError(f'Invalid speed curve in {name}')
    if speed[3] < .5 or (speed[4] - speed[3] < 1 and not speed[0] == speed[1] == speed[2]):
        raise ValueError(f'Unsupported overlapping speed transitions in {name}')
    box = meta['content']
    return dict(name=name, textures=images, columns=cols, rows=rows, anchor=anchor,
                speed=speed, content_width=np.clip((box[2]-box[0])*aspect, .05, 1.),
                column_span=COLUMN_SPANS.get(name, 0), smoke_tint=meta['late_color'],
                aspect=1.5 if screen else aspect, flow_scale=.125 if screen else flow,
                depth_range=depth_range.tolist(), duration=meta['duration'],
                frame_times=(keys / keys[-1]).tolist(), director_opacity=opacity)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pack', type=Path, help='Folder containing assets/ and manifest/')
    args = parser.parse_args()
    with (args.pack / 'manifest/assets_manifest.csv').open(encoding='utf-8-sig') as fp:
        checksums = {r['png']: r['sha256_png'] for r in csv.DictReader(fp)}
    OUTPUT.mkdir(parents=True, exist_ok=True)
    make_puffs()
    records = []
    for name, source in TAKES.items():
        records.append(convert(args.pack, name, source, checksums))
        print(f'{name}: {len(records[-1]["frame_times"])} frames', flush=True)
    (OUTPUT / 'sheets.json').write_text(json.dumps(records, indent=2), encoding='utf8')
    print(f'Prepared {len(records)} takes in {OUTPUT}')


if __name__ == '__main__':
    main()
