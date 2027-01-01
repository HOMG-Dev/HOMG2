"""Inspect consecutive Snowford viewport frames together with the applied camera trace."""
import argparse
import base64
import csv
import json
import math
from pathlib import Path

from analyze_director import read_trace, vector


def measure_flow(previous, current, dt):
    """Median and upper quartile of screened feature speeds in screen widths/s."""
    import cv2
    import numpy as np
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
    """Pair images to their camera records and return them in capture order.

    Async JPEG writes can finish out of order. New logs therefore use the
    monotonically increasing ``sample`` identifier, then validate the payload
    metadata against that camera row. Older synchronous PNG logs are still
    accepted through their exact (sequence, timestamp) pair.
    """
    cameras = trace['camera']
    if any(float(b['t']) < float(a['t']) for a, b in zip(cameras, cameras[1:])):
        raise ValueError('Use one battle per trace')

    requests = trace.get('motion_frame', [])
    if not requests:
        return

    has_samples = ['sample' in request for request in requests]
    if any(has_samples) and not all(has_samples):
        raise ValueError('Mixed sampled and legacy viewport frame records')

    pairs = []
    if all(has_samples):
        by_sample = {}
        for index, camera in enumerate(cameras):
            raw_sample = camera.get('sample', '0')
            try:
                sample = int(raw_sample)
            except (TypeError, ValueError) as error:
                raise ValueError(f'Invalid camera sample {raw_sample!r}') from error
            if sample <= 0:
                continue
            if sample in by_sample:
                raise ValueError(f'Duplicate camera sample {sample}')
            by_sample[sample] = (index, camera)

        seen = set()
        for request in requests:
            try:
                sample = int(request['sample'])
            except (KeyError, TypeError, ValueError) as error:
                raise ValueError(f"Invalid viewport sample {request.get('sample')!r}") from error
            if sample <= 0:
                raise ValueError(f'Invalid viewport sample {sample}')
            if sample in seen:
                raise ValueError(f'Duplicate viewport sample {sample}')
            seen.add(sample)
            match = by_sample.get(sample)
            if match is None:
                raise ValueError(f"Unpaired viewport sample {sample} at {request.get('t', '?')}")
            index, camera = match

            for request_field, camera_field in (('engineframe', 'engineframe'), ('seq', 'seq')):
                if request_field in request and camera_field in camera:
                    if request[request_field] != camera[camera_field]:
                        raise ValueError(
                            f'Viewport sample {sample} has mismatched {request_field}: '
                            f"image={request[request_field]} camera={camera[camera_field]}")
            # Camera rows are printed to four decimal places, while completed
            # frame rows retain six. Allow only the camera log's rounding error.
            if 't' in request and 't' in camera and abs(float(request['t']) - float(camera['t'])) > .000051:
                raise ValueError(
                    f'Viewport sample {sample} has mismatched battle time: '
                    f"image={request['t']} camera={camera['t']}")
            pairs.append((index, camera, Path(request['file'])))
    else:
        by_key = {}
        for index, camera in enumerate(cameras):
            by_key.setdefault((camera.get('seq'), camera.get('t')), []).append((index, camera))
        consumed = {}
        for request in requests:
            key = (request.get('seq'), request.get('t'))
            offset = consumed.get(key, 0)
            candidates = by_key.get(key, [])
            if offset >= len(candidates):
                raise ValueError(f"Unpaired viewport frame at {request.get('t', '?')}")
            index, camera = candidates[offset]
            consumed[key] = offset + 1
            pairs.append((index, camera, Path(request['file'])))

    # Render-thread/readback and JPEG completion can reorder the log records.
    pairs.sort(key=lambda pair: pair[0])
    yield from pairs


def verify_viewport(gray, path):
    """Reject a partial native readback before normalizing flow by image width."""
    import numpy as np
    h, w = gray.shape
    # No right or bottom image, yet a populated top-left quadrant. Black
    # fades and ordinary letterboxing must not trigger this guard.
    if (np.mean(gray[h//2:, :] > 12) < .001 and np.mean(gray[:, w//2:] > 12) < .001 and
            np.mean(gray[:h//2, :w//2] > 16) > .15):
        raise ValueError(f"Partial viewport in {path}. Re-record at native readback size.")


def inspect(trace, include_images=True):
    import cv2
    import numpy as np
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
        verify_viewport(gray, path)
        dt = float(row['dt'])
        t = float(row['t'])
        if dt <= 0:
            raise ValueError(f"Invalid frame duration at {t}")
        gap = (index != last_index+1 or t-float(last_camera['t']) > max(.08, 2*dt)
               or ("engineframe" in row and "engineframe" in last_camera and
                   int(row["engineframe"]) != int(last_camera["engineframe"])+1)
               or gray.shape != previous.shape)
        sample = {k:float(row[k]) for k in ('t','dt','speed','yawvel','pitchvel','px','py','motion','fov')}
        height, width = gray.shape
        centre = gray[height//10:height-height//10, width//10:width-width//10]
        sample['contrast'] = round(float(centre.std()), 3)
        sample['texture'] = round(float(cv2.absdiff(centre[:, 1:], centre[:, :-1]).mean()), 3)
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
        # Keep absolute image differences on both sides of a cut to check
        # viewport timing, but exclude that discontinuity from optical flow.
        sample['image_change'] = None if gap else round(float(cv2.absdiff(previous, gray).mean())/255, 4)
        if not gap and not sample['cut']:
            sample['flow'], sample['upper'], sample['tracks'] = measure_flow(previous, gray, dt)
            sample['luma'] = sample['image_change']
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
        if include_images:
            ok, jpg = cv2.imencode('.jpg', image, [cv2.IMWRITE_JPEG_QUALITY, 83])
            if not ok:
                raise ValueError(f"Cannot encode {path}")
            images.append(base64.b64encode(jpg).decode('ascii'))
    if len(result) < 2:
        raise ValueError('Need consecutive frames. Enable -SnowfordDirectorTrace -SnowfordMotionWindows=5-16')
    mark_faults(result)
    check_cut_alignment(result)
    return result, images


def check_cut_alignment(rows):
    """Flag a stronger neighboring image discontinuity for human review.

    Explosions can exceed a legitimate cut. Flag only large discrepancies,
    never move the cut or shift a sample on the basis of image intensity.
    """
    for i, row in enumerate(rows):
        row["cut_offset"] = None
        if not row["cut"] or i < 2 or i+2 >= len(rows):
            continue
        window = rows[i-2:i+3]
        if any(r["image_change"] is None for r in window) or sum(r["cut"] for r in window) != 1:
            continue
        peak = max(range(5), key=lambda k: window[k]["image_change"])
        row["cut_offset"] = 0
        if window[peak]["image_change"] > max(.10, 2*row["image_change"]):
            row["cut_offset"] = peak-2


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
    parser.add_argument('--csv-only', action='store_true', help='analyze all frames without embedding a copy of every image in HTML')
    args = parser.parse_args()
    import cv2
    cv2.setNumThreads(2)
    rows, images = inspect(read_trace(args.log), include_images=not args.csv_only)
    folder = args.out or args.log.parent
    folder.mkdir(exist_ok=True, parents=True)
    name = args.log.stem + '.motion'
    output = folder / (name+'.csv')
    with output.open('w', newline='', encoding='utf-8-sig') as file:
        table = csv.DictWriter(file, fieldnames=rows[0].keys())
        table.writeheader()
        table.writerows(rows)
    if not args.csv_only:
        template = Path(__file__).with_name('motion_viewer.html').read_text(encoding='utf-8')
        output = folder / (name+'.html')
        output.write_text(template.replace('/*DATA*/null', json.dumps([rows, images], separators=(',',':'))),
                          encoding='utf-8')
    checked = [r for r in rows if r["cut_offset"] is not None]
    flagged = [(r["t"], r["cut_offset"]) for r in checked if r["cut_offset"]]
    print("cut alignment:", len(checked), "checked, review (time, offset in frames):", flagged)
    print(output, len(rows), 'frames,', sum(r['gap'] for r in rows), 'segments,',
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
