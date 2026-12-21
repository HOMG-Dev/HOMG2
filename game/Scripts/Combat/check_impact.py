"""Validate opt-in GPU smoke readbacks in the Snowford impact fixtures."""
from argparse import ArgumentParser
from pathlib import Path
import json
import math
import re

DEFAULT = Path(__file__).resolve().parents[2] / 'Saved/Support/BlastLab'


def read_trace(path, view):
    data = path.read_text(encoding='utf8', errors='replace')
    assert f'Projectile clip {view} complete' in data and 'LogExit: Exiting.' in data, path
    for error in ('SmokeGrid invalid', 'SmokeGrid readback incomplete', 'Failed to compile Material',
                  'LogCombat: Error:', 'Fatal error:', 'Ensure condition failed'):
        assert error not in data, (path, error)
    detail = re.findall(r'SmokeGrid detail seams=(\d+) energy=([0-9.]+)', data)
    assert detail and all(int(seams) == 0 and 0 < float(energy) < math.inf for seams, energy in detail), (
        'non-periodic or empty 3D flow detail', path, detail)
    if view == 16:
        assert 'end 3.00 winner=0 elimination' in data, 'fixture failed to end the round'
    samples = []
    for line in data.splitlines():
        if 'SmokeGrid t=' not in line:
            continue
        row = {}
        for k, v in re.findall(r'([a-z]+)=([0-9.,-]+)', line.split('SmokeGrid ')[1]):
            vals = [float(x) for x in v.split(',')]
            assert all(map(math.isfinite, vals)), (path, line)
            row[k] = vals if k == 'center' else vals[0]
        assert row['active'] > 0 and min(row['peak'], row['depth'], row['mass']) > 0, row
        assert 0 <= row['fade'] <= 1, row
        samples.append(row)
    assert samples and 0 < samples[0]['t'] < .1, path
    assert all(a['t'] < b['t'] for a,b in zip(samples, samples[1:])), path
    cooled = [r for r in samples if r['t'] >= .5]
    assert all(a['mass'] >= b['mass'] for a,b in zip(cooled, cooled[1:])), ('mass gain', view)
    assert sampled(samples, 10)['heat'] < .01 < sampled(samples, .5)['heat'], ('cooling', view)
    assert sampled(samples, 10)['active'] > 1000 and sampled(samples, 10)['depth'] > .2
    risen = sampled(samples, 2)
    assert risen['sootz'] > risen['dustz'] and risen['sootz'] > sampled(samples, .5)['sootz'], (
        'smoke must rise clear of the dust', view, risen)
    if view in (8,16):
        assert sampled(samples,30)['depth'] * sampled(samples,30)['fade'] > .1
        assert sampled(samples,41.8)['fade'] < .001
    if view == 15:
        assert sampled(samples,22)['fade'] < .03
    diagnostics = dict(boundary_mismatches=max(int(s) for s, _ in detail),
                       field_energy=min(float(e) for _, e in detail))
    return samples, diagnostics


def sampled(rows, age):
    row = min(rows, key=lambda r: abs(r['t']-age))
    assert abs(row['t']-age) < .05, ('missing readback', age, row)
    return row


def verify(paths):
    traces = {v: read_trace(f, v) for v,f in paths.items()}
    table = {v: rows for v, (rows, _) in traces.items()}
    normal = sampled(table[8],10)['center']
    reverse = sampled(table[12],10)['center']
    assert normal[0]>3 and reverse[0]<-3 and normal[1]<-1 and reverse[1]>1
    assert math.dist(normal, sampled(table[16],10)['center']) < .5, 'round end changed plume motion'
    return dict(views={8:'road',12:'reversed wind',15:'hand grenade',16:'early elimination'},
                detail_field={v: metrics for v, (_, metrics) in traces.items()},
                forward_10s_metres=normal, reverse_10s_metres=reverse,
                drift_30s_metres=round(math.hypot(*sampled(table[8],30)['center'][:2]),2),
                samples=table)


if __name__ == '__main__':
    parser = ArgumentParser()
    parser.add_argument('--dir',type=Path,default=DEFAULT)
    args=parser.parse_args()
    result=verify({v:args.dir / f'plume_{v}.log' for v in (8,12,15,16)})
    (args.dir/'verification.json').write_text(json.dumps(result,indent=2),encoding='utf8')
    print('Impact volume checks passed. Horizontal drift at 30 s',result['drift_30s_metres'],'m')
