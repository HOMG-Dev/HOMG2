"""Validate opt-in GPU smoke readbacks in the Snowford impact fixtures."""
from argparse import ArgumentParser
from pathlib import Path
import json
import math
import re

DEFAULT = Path(__file__).resolve().parents[2] / 'Saved/Support/BlastLab'
# ImpactGas.usf stops entraining surface dust at 1.62 s. Start with the next
# sampled age so a source-driven increase cannot be mistaken for a leak.
FIRST_POST_SOURCE_SAMPLE = 1.75


def read_capture(path, view):
    data = path.read_text(encoding='utf8', errors='replace')
    assert f'Projectile clip {view} complete' in data and 'LogExit: Exiting.' in data, path
    for error in ('SmokeGrid invalid', 'SmokeGrid readback incomplete', 'Failed to compile Material',
                  'Default Material will be used', 'LogShaderCompilers: Error:',
                  'LogCombat: Error:', 'Fatal error:', 'Ensure condition failed'):
        assert error not in data, (path, error)
    detail = re.findall(r'SmokeGrid detail seams=(\d+) energy=([0-9.]+)', data)
    assert detail and all(int(seams) == 0 and 0 < float(energy) < math.inf for seams, energy in detail), (
        'non-periodic or empty 3D flow detail', path, detail)
    if view == 16:
        assert 'end 3.00 winner=0 elimination' in data, 'fixture failed to end the round'
    diagnostics = dict(boundary_mismatches=max(int(s) for s, _ in detail),
                       field_energy=min(float(e) for _, e in detail))
    # View 14 interleaves three volumes with different launch times.
    volumes = {}
    for line in data.splitlines():
        debris = 'ImpactDebris t=' in line
        if not debris and 'SmokeGrid t=' not in line:
            continue
        row = {}
        for k, v in re.findall(r'([a-z]+)=([0-9.,-]+)', line):
            vals = [float(x) for x in v.split(',')]
            assert all(map(math.isfinite, vals)), (path, line)
            row[k] = vals if k == 'center' else vals[0]
        samples = volumes.setdefault(row.get('born', 0), [])
        if debris:
            assert samples and samples[-1]['t'] == row['t'] and 'launched' not in samples[-1], (path, line)
            samples[-1].update(row)
            continue
        assert row['active'] > 0 and min(row['peak'], row['depth'], row['mass']) > 0, row
        assert 0 <= row['fade'] <= 1, row
        samples.append(row)
    assert len(volumes) == (3 if view == 14 else 1), (path, list(volumes))
    for samples in volumes.values():
        assert samples and 0 < samples[0]['t'] < .1, path
        assert all(a['t'] < b['t'] for a,b in zip(samples, samples[1:])), path
    return list(volumes.values()), diagnostics


def read_trace(path, view):
    (samples,), diagnostics = read_capture(path, view)
    verify_decay(samples, view)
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
    return samples, diagnostics


def sampled(rows, age):
    row = min(rows, key=lambda r: abs(r['t']-age))
    assert abs(row['t']-age) < .05, ('missing readback', age, row)
    return row


def verify_decay(rows, view):
    cooled = rows[rows.index(sampled(rows, FIRST_POST_SOURCE_SAMPLE)):]
    assert len(cooled) >= 2, ('missing post-source readback', view)
    for a, b in zip(cooled, cooled[1:]):
        assert b['mass'] <= a['mass'], ('mass gain after cutoff', view, a['t'], b['t'], a['mass'], b['mass'])


def verify_burst(rows, grenade):
    """Check launch, silhouette and a gravitational return in the same shot."""
    early, lift, crest, fall, end = [sampled(rows, age) for age in (.11, .18, .5, 1.25, 2)]
    roll = sampled(rows, .76)
    scale = .58 if grenade else 1.
    assert lift['tip'] > early['tip'] > 3.5*scale, ('slow launch', lift)
    assert lift['soottop'] > 4*scale, ('short launch', lift)
    assert 4*scale < lift['span'] < 8*scale, ('broad but contained launch', lift)
    assert 2 <= lift['lobes'] <= 14, ('expected separated launch tongues', lift)
    assert lift['column'] > .68 and crest['column'] > .62, ('missing central smoke core', lift, crest)
    assert lift['rise'] > 1.6*scale and crest['rise'] > 2.8*scale, ('weak upward roll', lift, crest)
    assert 0.62*scale < lift['width'] < 1.9*scale and crest['width'] > .9*scale, (
        'column radius outside the test envelope', lift, crest)
    assert roll['outward'] > .2 and roll['return'] > .18, ('no outer turnover', roll)
    assert all(r['tip'] < r['ceiling']-.15 for r in rows), ('clipped spray', lift)
    assert fall['tip'] < .9*crest['tip'] and end['grains'] < .02*crest['grains'], ('no fallout', fall)
    assert end['sootz'] > crest['sootz'] and end['soottop'] > end['tip'] + 3*scale, ('lost smoke', end)
    middle = sampled(rows, 1.5)
    dense = (roll, fall, middle, end)
    assert all(a['sootz'] < b['sootz'] for a,b in zip(dense, dense[1:])), ('stalled smoke column', dense)
    assert all(r['depth'] > 3*scale and r['column'] > .16 and r['rise'] > 1.25*scale
               and r['return'] > .16*scale for r in dense[1:]), ('thin or detached core', dense)
    assert middle['sootz'] - middle['dustz'] > 1.4*scale and end['sootz'] - end['dustz'] > .9*scale, (
        'surface dust and rising smoke merged', middle, end)
    debris = [r for r in rows if r['t'] < 2.1]
    count = early['launched']
    assert count > 0 and all(r['launched'] == count and 0 <= r['contacts'] <= count-r['descending']
                             and r['descending'] >= 0 for r in debris), ('debris counts', debris)
    assert all(a['contacts'] <= b['contacts'] for a,b in zip(debris, debris[1:])), 'lost first contact'
    assert early['descending'] < .2*count and crest['descending'] > .5*count, ('no gravity arc', crest)
    assert end['contacts'] >= .85*count and end['radius'] > 4*scale, ('no surface contacts', end)
    return dict(born=lift['born'], early_s=lift['t'], lobes=int(lift['lobes']), tip_m=lift['tip'],
                soot_top_m=lift['soottop'], span_m=lift['span'], core_share_lift=lift['column'],
                core_share_crest=crest['column'], inner_up_velocity_mps=round(crest['rise'],2),
                plume_width_m=round(crest['width'],2), flank_outward_velocity_mps=round(roll['outward'],2),
                flank_return_velocity_mps=round(roll['return'],2), launched=int(count),
                soot_height_at_two_seconds_m=end['sootz'], dust_height_at_two_seconds_m=end['dustz'],
                core_share_at_two_seconds=end['column'], depth_at_two_seconds=end['depth'],
                falling_at_half_second=int(crest['descending']), contacts_at_two_seconds=int(end['contacts']),
                farthest_contact_m=end['radius'])


def verify_bursts(folder):
    result = {}
    for view in (14, 20, 21, 22, 23):
        volumes, _ = read_capture(folder / f'plume_{view}.log', view)
        result[view] = []
        for index, rows in enumerate(volumes):
            grenade = view in (22, 23) or (view == 14 and index == 1)
            verify_decay(rows, view)
            result[view].append(verify_burst(rows, grenade))
            if view == 14:
                assert sampled(rows, 6)['depth'] > .2, ('lost overlapping volume', index)
    for rocket, grenade in ((20, 22), (21, 23)):
        assert result[rocket][0]['soot_top_m'] > result[grenade][0]['soot_top_m'], ('payload scale', rocket)
    return result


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
    parser.add_argument('--burst', action='store_true', help='also verify views 14 and 20 to 23')
    args=parser.parse_args()
    result=verify({v:args.dir / f'plume_{v}.log' for v in (8,12,15,16)})
    if args.burst:
        result['bursts'] = verify_bursts(args.dir)
        print('Burst checks passed for road, snow, hand grenades and three simultaneous plumes.')
    (args.dir/'verification.json').write_text(json.dumps(result,indent=2),encoding='utf8')
    print('Impact volume checks passed. Horizontal drift at 30 s',result['drift_30s_metres'],'m')
