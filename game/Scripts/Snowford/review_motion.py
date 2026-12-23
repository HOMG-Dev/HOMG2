"""Inspect consecutive Snowford viewport frames together with the applied camera trace."""
import argparse
import base64
import csv
import json
import math
from pathlib import Path

import cv2
import numpy as np

from analyze_director import read_trace, vector


def measure_flow(previous, current, dt):
    """Median and upper quartile of screened feature speeds in screen widths/s."""
    h, w = previous.shape
    mask = np.zeros_like(previous)
    mask[int(.12*h):int(.93*h), int(.04*w):int(.96*w)] = 255
    # Prefer world texture to the HUD, soldier tags and the foreground subject.
    for channel in (previous, current):
        mask[channel > 245] = 0
    points = cv2.goodFeaturesToTrack(previous, 300, .012, max(6, w//48), mask=mask)
    if points is None:
        return None, None, 0
    options = dict(winSize=(19, 19), maxLevel=3)
    nxt, ok, _ = cv2.calcOpticalFlowPyrLK(previous, current, points, None, **options)
    back, valid, _ = cv2.calcOpticalFlowPyrLK(current, previous, nxt, None, **options)
    keep = (ok & valid).ravel().astype(bool) & (np.linalg.norm(back-points, axis=2).ravel() < 1.25)
    count = int(keep.sum())
    if count < 24:
        return None, None, count
    speed = np.linalg.norm((nxt-points)[keep], axis=2).ravel() / (w*dt)
    mid, upper = np.percentile(speed, [50, 75])
    return round(float(mid), 4), round(float(upper), 4), count


def pair_frames(trace):
    """A frame must match a unique camera sample. Never bridge omitted frames."""
    cameras = trace['camera']
    if any(float(b['t']) < float(a['t']) for a, b in zip(cameras, cameras[1:])):
        raise ValueError('Use one battle per trace')
    index = 0
    for request in trace['motion_frame']:
        while index < len(cameras) and (cameras[index]['seq'], cameras[index]['t']) != (
                request['seq'], request['t']):
            index += 1
        if index == len(cameras):
            raise ValueError(f"Unpaired viewport frame at {request['t']}")
        yield index, cameras[index], Path(request['file'])
        index += 1


def inspect(trace):
    result, images = [], []
    previous = last_camera = None
    last_index = -2
    releases = {r["key"]: r for r in trace.get("release_in_frame", []) if "key" in r}
    decisions = {r["seq"]: r.get("reason", "") for r in trace.get("shot", []) if "seq" in r}
    shown = set()
    for index, row, path in pair_frames(trace):
        image = cv2.imdecode(np.frombuffer(path.read_bytes(), np.uint8), cv2.IMREAD_COLOR)
        if image is None:
            raise ValueError(f"Unreadable viewport image {path}")
        gray = cv2.cvtColor(image, cv2.COLOR_BGR2GRAY)
        dt = float(row['dt'])
        t = float(row['t'])
        if dt <= 0:
            raise ValueError(f"Invalid frame duration at {t}")
        gap = (index != last_index+1 or t-float(last_camera['t']) > max(.08, 2*dt)
               or gray.shape != previous.shape)
        sample = {k:float(row[k]) for k in ('t','dt','speed','yawvel','pitchvel','px','py','motion','fov')}
        sample.update({k:int(row[k]) for k in ('seq','cut','shot','stage','pvis','primary','secondary','comp')})
        release = releases.get(row.get('key'))
        at_release = bool(release and release["key"] not in shown and
                          -.0051 <= t-float(release["t"]) <= dt+.012)
        if at_release:
            shown.add(release["key"])
        sample.update(reason=decisions.get(row['seq'], ''), release=at_release,
                      payload=release.get('payload') if release else None,
                      ordvis=int(row.get('ordvis', 0)), runner=int(row.get('runner', 0)),
                      brake=float(row.get('brake', 0)), smoke_wait=int(row.get('smoke_wait', 0)),
                      fallen=int(row.get('fallen', -1)), approach=float(row.get('approach', 0)),
                      phase=row['phase'], gap=gap, flow=None, upper=None, tracks=0,
                      change=None, drift=None, turn=None, luma=None)
        if not gap and not sample['cut']:
            sample['flow'], sample['upper'], sample['tracks'] = measure_flow(previous, gray, dt)
            sample['luma'] = round(float(cv2.absdiff(previous, gray).mean())/255, 4)
            last = result[-1]
            if sample['pvis'] and last['pvis'] and sample['primary'] == last['primary']:
                # UE reports NDC coordinates in [-1,1]. Convert both axes to frame widths.
                sample['drift'] = round(math.hypot(sample['px']-last['px'],
                    (sample['py']-last['py'])*gray.shape[0]/gray.shape[1])/(2*dt), 3)
            if not (last['gap'] or last['cut']):
                sample['change'] = round(math.dist(vector(row,'vel'), vector(last_camera,'vel'))/100, 3)
                sample['turn'] = round(math.hypot(sample['yawvel']-last['yawvel'],
                                                  sample['pitchvel']-last['pitchvel']), 2)
        result.append(sample)
        previous, last_camera, last_index = gray, row, index
        ok, jpg = cv2.imencode('.jpg', image, [cv2.IMWRITE_JPEG_QUALITY, 83])
        if not ok:
            raise ValueError(f"Cannot encode {path}")
        images.append(base64.b64encode(jpg).decode('ascii'))
    if len(result) < 2:
        raise ValueError('Need consecutive frames. Enable -SnowfordDirectorTrace -SnowfordMotionWindows=5-16')
    mark_faults(result)
    return result, images


def mark_faults(rows):
    """Mark uninterrupted intervals only. Gaps and cuts cannot establish flow."""
    sweep = []
    elapsed = 0.
    for r in rows:
        r['spike'] = (r['phase'] == 'hold' and not r['stage'] and
                      (r['turn'] or 0.) > 6.)
        r['sweep'] = False
        if not (r['phase'] in ('hold', 'transition') and not r['stage'] and
                (r['flow'] or 0.) > .8 and not (r['gap'] or r['cut'])):
            sweep.clear()
            elapsed = 0.
            continue
        sweep.append(r)
        elapsed += r['dt']
        if elapsed >= .15 - 1e-5:
            sweep[0]['sweep'] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--out', type=Path, help='output directory, defaults to the log directory')
    args = parser.parse_args()
    cv2.setNumThreads(2)
    rows, images = inspect(read_trace(args.log))
    folder = args.out or args.log.parent
    folder.mkdir(exist_ok=True, parents=True)
    name = args.log.stem + '.motion'
    with (folder / (name+'.csv')).open('w', newline='', encoding='utf-8-sig') as file:
        table = csv.DictWriter(file, fieldnames=rows[0].keys())
        table.writeheader()
        table.writerows(rows)
    template = Path(__file__).with_name('motion_viewer.html').read_text(encoding='utf-8')
    page = folder / (name+'.html')
    page.write_text(template.replace('/*DATA*/null', json.dumps([rows, images], separators=(',',':'))),
                    encoding='utf-8')
    print(page, len(rows), 'frames,', sum(r['gap'] for r in rows), 'segments,',
          sum(r['flow'] is not None for r in rows), 'frame pairs with reliable tracks')
    for key in ('spike', 'sweep'):
        print(key, [round(r['t'], 3) for r in rows if r[key]])
    for key in ('turn','change','flow','drift','luma'):
        peaks = []
        for r in sorted(rows, key=lambda x:x[key] or 0, reverse=True):
            if r[key] and all(abs(r['t']-q['t'])>.5 for q in peaks):
                peaks.append(r)
                if len(peaks)==6:
                    break
        print(key, ' '.join(f"{r['t']:.3f}s={r[key]}" for r in peaks))


if __name__ == '__main__':
    main()
