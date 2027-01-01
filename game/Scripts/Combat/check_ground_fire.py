"""Compare actual impacts, ammunition, terrain and completion in Snowford trace runs."""
from collections import Counter
from pathlib import Path
import argparse
import json
import math
import re
import runpy
import statistics

def analyze(paths, strict=False):
    reports = []
    check = runpy.run_path(str(Path(__file__).parents[1]/"Snowford"/"check_battle.py"))["report"] if strict else None
    for path in paths:
        log = path.read_text(encoding='utf8', errors='replace')
        errors = ('Fatal error:', 'Ensure condition failed', 'LogCombat: Error:', 'GroundFX could not rebuild', 'Assertion failed:')
        assert not any(e in log for e in errors), path
        if check:
            assert 'LogCombat: Display: incomplete ' not in log, ('unfinished game', path)
            check(path)
        for block in log.split('LogCombat: Display: Round ')[1:]:
            result = re.search(r'end (\S+) winner=(-?\d+) elimination remaining (\d+) (\d+)', block)
            if not result and not strict:
                continue
            assert result and 0 in map(int, result.groups()[2:]), (path, block[:60])
            seed = int(block.split()[0])
            rockets = {}
            plans = {}
            shots = []
            inventory = {}
            grenades = screens = 0
            for event in block.splitlines():
                if 'LogCombat: Display: ' not in event:
                    continue
                fields = event.split('LogCombat: Display: ')[1].split()
                if not fields:
                    continue
                name = fields[0]
                if name == 'kit' and fields[2] == 'heavy':
                    inventory[int(fields[1])] = int(fields[6])
                if name == 'rpg_plan' and len(fields) >= 8:
                    who = int(fields[2])
                    assert who not in plans
                    plans[who] = dict(aim=list(map(float,fields[5:7])), range_m=float(fields[4]),
                                      through_smoke=bool(int(fields[7])), stance=fields[3])
                if name == 'cancel_throw' and fields[4] == 'rpg':
                    plans.pop(int(fields[2]), None)
                if name == 'release':
                    if fields[3] == 'frag':
                        grenades += 1
                    elif fields[3] == 'smoke':
                        screens += 1
                    elif fields[3] == 'rpg':
                        who = int(fields[2])
                        inventory[who] -= 1
                        assert who not in rockets and inventory[who] >= 0 and inventory[who] == int(fields[6])
                        plan = plans.pop(who, {})
                        assert plan or not strict, ('missing original aim', seed, who)
                        rockets[who] = dict(at=float(fields[1]), owner=who, reason=fields[10],
                                            endpoint=list(map(float,fields[7:9])), **plan)
                        if plan:
                            rockets[who]['spread_m'] = round(math.dist(plan['aim'],rockets[who]['endpoint']),3)
                        shots.append(rockets[who])
                if name == 'impact' and int(fields[2]) in rockets:
                    shot = rockets[int(fields[2])]
                    shot.update(impact=list(map(float,fields[3:5])), ray_error_m=float(fields[7]))
                if name == 'rpg_accuracy':
                    shot = rockets[int(fields[2])]
                    aim, impact = list(map(float,fields[3:5])), list(map(float,fields[5:7]))
                    assert shot['aim'] == aim and shot['through_smoke'] == bool(int(fields[8]))
                    assert math.dist(shot['impact'],impact) < .008 and 'error_m' not in shot
                    error = math.dist(aim,impact)
                    assert abs(error-float(fields[7]))<.00021, (seed, shot, fields)
                    shot.update(impact=impact, error_m=round(error,4))
                if name == 'blast' and fields[3] == 'rpg':
                    shot = rockets.pop(int(fields[2]))
                    assert 'error_m' in shot or not strict, ('impact without measured aim', seed, shot)
                    shot.update(hits=int(fields[6]), blocked=int(fields[7]))
                if name == 'expired':
                    rockets.pop(int(fields[2]))['expired'] = True
                if name == 'inventory_end' and int(fields[2]) in inventory:
                    assert inventory[int(fields[2])] == int(fields[5])
            assert not strict or not plans, (seed, plans)
            for shot in rockets.values():
                shot['in_flight_at_end'] = True
            assert len(inventory) == 4 and sum(inventory.values()) == 32-len(shots)
            craters = [dict(kind=k, surface=s, radius_cm=float(r), depth_cm=float(d), actual_cm=float(z), ms=float(t))
                       for k, s, r, d, z, t in re.findall(
                          r'GroundFX crater \S+ (\w+) (\w+) x=\S+ y=\S+ radius=(\S+) depth=(\S+) actual=(\S+) lip=\S+ layers=\d+ ms=(\S+)', block)]
            if strict:
                assert all(('error_m' in s) + ('expired' in s) + ('in_flight_at_end' in s) == 1
                           for s in shots), ('unaccounted rocket', seed)
                for hole in craters:
                    base = 185. if hole['kind']=='rpg' else .185*455*(110/92)**.5*.70
                    if hole['surface']=='paving':
                        base *= .89
                    assert base*.7-.06 <= hole['radius_cm'] <= base*1.3+.06, (seed,hole)
            reports.append(dict(seed=seed, winner=int(result[2]), duration=float(result[1]),
                                shots=shots, frag=grenades, smoke=screens, holes=craters))
    assert len({r["seed"] for r in reports}) == len(reports)
    return sorted(reports,key=lambda m:m['seed'])


def summary(games):
    n = len(games)
    if not n:
        return {}
    all_shots = [s for m in games for s in m['shots']]
    holes = [h for m in games for h in m['holes']]
    stats = {}
    for label, condition in [('all', lambda s:True), ('clear', lambda s:s.get('through_smoke') is False),
                             ('smoke',lambda s:s.get('through_smoke') is True)]:
        shots = [s for s in all_shots if condition(s)]
        if not shots:
            continue
        errors = [s['error_m'] for s in shots if 'error_m' in s]
        hit = sum(s.get('hits', 0)>0 for s in shots)
        metric = dict(fired=len(shots), per_game=round(len(shots)/n,2),
                      first_60s=sum(s['at']<60 for s in shots),
                      hit_at_least_one=hit, hit_pct=round(100*hit/len(shots),2),
                      impacts_measured=len(errors), expired=sum('expired' in s for s in shots),
                      in_flight_at_end=sum('in_flight_at_end' in s for s in shots),
                      enemy_damage_events=sum(s.get('hits',0) for s in shots))
        if errors:
            for radius in (5,10,20,25,50):
                count = sum(e <= radius for e in errors)
                metric[f'within_{radius}m'] = count
                metric[f'within_{radius}m_pct'] = round(100*count/len(errors),2)
                metric[f'within_{radius}m_all_fired_pct'] = round(100*count/len(shots),2)
            metric.update(avg_error_m=round(statistics.mean(errors),2), median_m=round(statistics.median(errors),2))
        stats[label] = metric
    costs = sorted(h['ms'] for h in holes)
    return dict(matches=n, wins=dict(Counter(m['winner'] for m in games)), rpg=stats,
                frag=sum(m['frag'] for m in games), smoke=sum(m['smoke'] for m in games),
                average_duration_s=round(statistics.mean(m['duration'] for m in games),2),
                craters=dict(Counter(h['kind']+'_'+h['surface'] for h in holes)),
                cost_ms=dict(median=round(statistics.median(costs),2), p95=costs[int(.95*len(costs))],
                             max=costs[-1]) if costs else {})


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('prefix', type=Path, nargs='+', help='One or more paths ending in a run prefix')
    ap.add_argument('--strict', action='store_true')
    ap.add_argument('--out', type=Path)
    ap.add_argument('--expected', type=int, help='Require this many distinct completed rounds')
    ap.add_argument('--accuracy-tolerance', type=float, metavar='PP',
                    help='For large batches, check 50%% within 10 m and 90%% within 25 m to this many percentage points.')
    a = ap.parse_args()
    files = [path for prefix in a.prefix for path in sorted(prefix.parent.glob(prefix.name+'_*.log'))]
    games = analyze(files, a.strict)
    assert games and (a.expected is None or len(games)==a.expected), ('completed rounds', len(games), a.expected)
    stats=summary(games)
    print(json.dumps(stats,ensure_ascii=False))
    if a.accuracy_tolerance is not None:
        # Validate first contacts only. The report also includes every launch,
        # even if elimination closed the round before the last collision.
        all_shots = stats['rpg']['all']
        total = all_shots['impacts_measured']
        assert total > 0 and a.accuracy_tolerance >= 0
        for radius, target in ((10, 50.), (25, 90.)):
            measured = 100 * all_shots[f'within_{radius}m'] / total
            assert abs(measured-target) <= a.accuracy_tolerance, (radius, measured, target, a.accuracy_tolerance)
    if a.out:
        a.out.write_text(json.dumps(dict(summary=stats,games=games),ensure_ascii=False,indent=2),'utf8')
