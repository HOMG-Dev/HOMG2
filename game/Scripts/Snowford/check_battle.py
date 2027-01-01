"""Check the Snowford encounter and the spectator using opt-in Unreal trace logs."""
from pathlib import Path
import re, argparse, json, math, statistics
from collections import Counter, defaultdict, namedtuple
from ctypes import c_float


def team_of(unit):
    return unit // 7 if unit < 14 else (unit - 14) % 2


def number_of(unit):
    return unit % 7 if unit < 14 else 7 + (unit - 14) // 2


def cover_metrics(events, rows, shots, kits):
    """Check actual discharges, not the selected burst length or a HUD state."""
    outstanding = {}
    complete, interrupted, materials = Counter(), Counter(), Counter()
    reservations = defaultdict(set)
    first_response = {}
    distances, openings = [], []
    role_bursts = Counter()
    peeks = sidesteps = returns = hearing = approaches = wall_stops = 0
    indoor_shots = set()
    direct_cqb = 0
    for name, *a in events:
        if name == 'heard':
            hearing += 1
        elif name == 'cqb':
            approaches += 1
        elif name == 'reserve':
            t, who, slot = float(a[0]), int(a[1]), int(a[2])
            reservations[who].add(slot)
            first_response.setdefault(who, t)
            materials[a[7]] += 1
        elif name == 'peek':
            assert int(a[2]) in reservations[int(a[1])]
            peeks += 1
            sidesteps += float(a[3]) > .1
        elif name == 'tucked':
            assert a[3] == '1', ('unprotected return', a)
            assert float(a[4]) > .90, ('not crouching on return', a)
            returns += 1
        elif name == 'interrupt':
            who = int(a[1])
            assert who in outstanding, a
            assert a[2] in ('crossing', 'down', 'end', 'flanked', 'uncovered', 'lost_sight', 'hand_blocked', 'muzzle', 'posture', 'friendly_vehicle', 'dry', 'grenade'), a
            interrupted[a[2]] += 1
            del outstanding[who]
        elif name == 'shot':
            t, who = round(1000 * float(a[0])), int(a[1])
            index, length, slot, road, protected = map(int, a[7:12])
            assert not road, ('fired on the road', a)
            direct_room = len(a) >= 22 and int(a[21]) == 1
            emergency = len(a) >= 25 and int(a[22]) == 1
            extra = dict(x.split('=',1) for x in a[26:] if '=' in x)
            intended = extra.get('intended', None if a[4] == '1' else a[2])
            assert not emergency and a[23] == '0', ('uncovered or moving discharge', a)
            if slot == -1:
                assert direct_room and int(a[17]) and float(a[3]) <= 14.5 and int(a[12]), ('unsafe CQB fire', a)
                direct_cqb += 1
            else:
                # A locally surveyed point uses -2. A reservation is necessary
                # but does not replace the actual directional shelter trace.
                assert not direct_room and slot in reservations[who], ('unreserved fire', a)
                assert extra['protected_origin'] == '1' and float(extra['offset_cm']) <= 125., ('exposed fire', a)
            role = kits[who][0]
            if extra.get('hand') == '1' and 'side' in extra:
                assert role != 'heavy' and slot != -1 and a[12] == '0' and a[23] == '0', ('invalid hand shot', a)
                assert extra['area'] == '1' and intended == '-1' and extra['side'] in ('-1','0','1'), ('tracking hand shot', a)
            maximum, minimum = (16, 9) if role == 'heavy' else (5, 3)
            band = int(extra.get('band',0))
            if band == 1:
                minimum, maximum = (max(1, math.floor(x*.65+.5)) for x in (minimum,maximum))
            elif band in (2,3):
                minimum = maximum = 2 if band == 2 else 1
            else:
                assert band == 0, ('fired with no ammunition',a)
            final_rounds = int(extra.get('left', -1)) == length-index
            assert 1 <= length <= maximum and (length >= minimum or final_rounds), (role, a)
            if index == 1:
                role_bursts[(role, length)] += 1
                assert who not in outstanding, ('overlapping bursts', a)
                outstanding[who] = (t, length, 0)
            start, original, previous = outstanding[who]
            assert index == previous + 1 and length == original
            interval_ms = 1000 * float(extra.get('interval', .075 if role == 'heavy' else .115))
            # The absolute release time is quantised once to the 120 Hz simulation clock.
            assert abs(t - start - (index - 1) * interval_ms) < 9., ('cadence', a, start)
            if index == length:
                complete[length] += 1
                del outstanding[who]
            else:
                outstanding[who] = (start, length, index)
            distances.append(float(a[3]))
            if len(a) >= 18 and a[17] == '1' and float(a[3]) <= 20:
                if len(a)>=21:
                    wall_stopped=int(a[18])
                    wall_stops+=wall_stopped
                    if int(a[4]):
                        assert a[12]=='1' and not wall_stopped, ('hit without clear indoor shot',a)
                if a[12]=='1':
                    indoor_shots.add((who, int(a[2])))
            if t < 60000:
                openings.append(float(a[3]))
    assert not outstanding
    assert peeks >= returns > 0 and 0 < sidesteps < peeks
    # A command is allowed to change while moving, but it cannot turn a
    # route waypoint into a landing or grant clearance before smoke forms.
    unreserved = sorted(set(kits) - set(first_response))
    casualties = set()
    legs = widths = edge_legs = edge_steps = 0
    for name, *a in events:
        if name == 'cover_leg':
            leg = dict(x.split('=', 1) for x in a[2:] if '=' in x)
            legs += 1
            if 'width_pct' in leg:
                widths += 1
                width = int(leg['width_pct'])
                assert width in (range(60, 101, 10) if int(leg['rays']) else (0,)), ('invalid smoke width', a)
                edge_legs += 0 < width < 100
            assert 0 <= float(leg['wait']) <= float(a[0]) + .01, ('invalid cover wait', a)
            assert int(leg['shelter']) or int(leg['pickup']), ('unsafe destination', a)
            assert not int(leg['rays']) or int(leg['screened']), ('unscreened run', a)
        elif name == 'exposure_edge':
            edge = dict(x.split('=', 1) for x in a[2:] if '=' in x)
            assert int(edge['width_pct']) in range(60, 100, 10), ('invalid edge width', a)
            edge_steps += 1
        elif name == 'screen_impact':
            impact = dict(x.split('=', 1) for x in a[2:] if '=' in x)
            assert float(impact['clear_m']) >= 7.45 and int(impact['between']), ('misplaced screen', a)
        elif name == 'exposure_audit':
            audit = dict((k, int(v)) for k,v in (x.split('=') for x in a))
            assert not any(audit[k] for k in ('stopped', 'gaps', 'no_shelter')), audit
            if widths or edge_steps or 'edge_legs' in audit or 'edge_steps' in audit:
                assert widths == legs == audit['legs'], ('missing smoke widths', audit)
                assert edge_legs == audit['edge_legs'] <= audit['screened'], audit
                assert edge_steps == audit['edge_steps'] <= audit['sightlines'], audit
        elif name.startswith('t=') and a and a[0] == 'down':
            casualties.add(int(a[1]))
    inactive = {int(row[1]) for row in rows[-len(kits):] if float(row[7]) <= 0}
    assert set(unreserved) <= (casualties & inactive), ('no cover reservation', unreserved)
    assert complete and all(any(team_of(u) == side for u in first_response) for side in (0, 1))
    assert not hearing or approaches, ('heard inside but never followed',hearing)
    groups = defaultdict(dict)
    for a in rows:
        if float(a[7]) > 0 and int(a[22]):
            groups[(a[0], team_of(int(a[1])))][int(a[1])] = a
    nearest = []
    for by_id in groups.values():
        pack = by_id.values()
        ids = [int(a[18]) for a in pack if int(a[18]) >= 0]
        assert len(ids) == len(set(ids)), ('duplicate reservations', ids)
        if len(pack) < 2:
            continue
        for a in pack:
            nearest.append(min(math.hypot(float(a[2])-float(b[2]), float(a[3])-float(b[3]))
                               for b in pack if b[1] != a[1]))
    return dict(complete_bursts=dict(complete), role_bursts={f'{role}_{length}':count
                    for (role,length),count in role_bursts.items()}, interruptions=dict(interrupted),
                interval_ms=dict(infantry=115, heavy=75), rpm=dict(infantry=round(60000/115), heavy=800), road_shots=sum(int(s[10]) for s in shots),
                defensive_shots=0, protected_origins=sum('protected_origin=1' in s for s in shots),
                median_range_m=round(statistics.median(distances), 1),
                first_minute_median_m=round(statistics.median(openings), 1) if openings else None,
                shots_200m_or_more=sum(d >= 200 for d in distances),
                median_nearest_teammate_m=round(statistics.median(nearest), 1),
                peeks=peeks, sidesteps=sidesteps, protected_returns=returns,
                indoor_sound_contacts=hearing, indoor_search_moves=approaches,direct_cqb_shots=direct_cqb,
                visible_indoor_shooters=len(indoor_shots),indoor_wall_stops=wall_stops,
                first_reservations_s=first_response, unreserved_casualties=unreserved,
                cover_choices=dict(materials))


def ordnance_metrics(events, shots):
    """Check per-life inventory, loadout assignment, and smoke-fire behavior."""
    kits = {int(a[0]): a[1:] for name, *a in events if name == 'kit'}
    assert len(kits) in (14, 16) and set(kits) == set(range(len(kits))), ('missing loadout records', sorted(kits))
    expected = {}
    for unit, kit in kits.items():
        role, ammo, frags, smokes, rounds = kit
        assert role == ('heavy' if number_of(unit) in (3, 7) else 'infantry'), (unit, kit)
        want = ('100', '4', '3', '8') if role == 'heavy' else ('30', '4', '2', '0')
        assert (ammo, frags, smokes, rounds) == want, (unit, kit, want)
        expected[unit] = {'frag': int(frags), 'smoke': int(smokes), 'rpg': int(rounds)}

    # Zero releases is valid. Every reservation has exactly one outcome and
    # every fighter, including a casualty, retains the unspent balance.
    remaining = {unit: stock.copy() for unit, stock in expected.items()}
    pending, finals, arrivals = {}, {}, {}
    smoke_stock, smoke_max = {}, {}
    designations = {}
    rockets, impacts, bounces = {}, {}, Counter()
    total_bounces = expired = 0
    deviations = []
    releases, cancelled, reasons, screens_released = Counter(), Counter(), Counter(), Counter()
    for name, *a in events:
        if name == 'smoke_stock':
            team, quantity = map(int, a)
            assert team not in smoke_stock and quantity >= 0, a
            smoke_max[team] = smoke_stock[team] = quantity
        elif name == 'smoke_delivery':
            team, amount, count = map(int, a[1:])
            assert smoke_stock[team]+amount == count <= smoke_max[team], a
            assert 0 < amount <= (smoke_max[team]+1)//2, a
            smoke_stock[team] = count
        elif name == 'smoke_issue':
            unit, team, count, held, balance = map(int, a[1:])
            assert team == team_of(unit) and 0 < count <= smoke_stock[team], a
            smoke_stock[team] -= count
            remaining[unit]['smoke'] += count
            assert remaining[unit]['smoke'] == held <= expected[unit]['smoke'] and balance == smoke_stock[team], a
        elif name == 'smoke_call':
            launcher, recipient, team, count = map(int, a[1:5])
            assert team == team_of(recipient) and launcher == -2-team and launcher not in arrivals, a
            assert smoke_stock[team] == count+1 and count >= 0, a
            smoke_stock[team] = count
            arrivals[launcher] = ('smoke', float(a[0]), float(a[0])+float(a[7]))
            bounces[launcher] = 0
            reasons['depot_screen'] += 1
        elif name == 'road_audit':
            road = {k:int(n) for k,n in (part.split('=') for part in a)}
            assert road['steps'] >= road['entries'] and not any(road[k] for k in ('stops','fighting','unscreened')), road
        elif name == 'strike_order':
            unit = int(a[1])
            assert unit not in designations and remaining[unit]['rpg'] > 0, a
            designations[unit] = tuple(map(float, a[2:4]))
        elif name == 'strike_cancel':
            assert designations.pop(int(a[1]), None) is not None, a
        elif name == 'rpg_plan' and int(a[1]) in designations:
            assert math.dist(designations[int(a[1])], tuple(map(float, a[4:6]))) < .002, ('retargeted strike', a)
        elif name == 'inventory_end':
            unit = int(a[1])
            assert unit not in finals and unit not in pending, ('unresolved reservation', a)
            finals[unit] = dict(zip(('frag', 'smoke', 'rpg'), map(int, a[2:5])))
            assert finals[unit] == remaining[unit], ('inventory drift', a, remaining[unit])
        elif name == 'prepare':
            t, unit, kind, purpose, subject = float(a[0]), int(a[1]), a[2], a[3], int(a[4])
            assert unit not in pending and unit not in finals and remaining[unit][kind] > 0, a
            assert sum(team_of(p) == team_of(unit) for p in pending) < 2, ('too many support reservations', a)
            assert kind != 'smoke' or not any(team_of(p) == team_of(unit) and v[1] == 'smoke' for p, v in pending.items()), ('duplicate smoke reservation', a)
            if purpose == 'player_strike':
                assert kind == 'rpg' and subject == -1 and unit in designations, a
            elif purpose == 'crossing':
                assert kind == 'smoke' and subject in kits and team_of(unit) == team_of(subject), a
            else:
                assert subject in kits and subject != unit and (team_of(subject) == team_of(unit)) == (kind == 'smoke'), a
            pending[unit] = (t, kind, purpose, subject, a[5:7])
        elif name == 'cancel_throw':
            unit, reason, kind, balance = int(a[1]), a[2], a[3], int(a[4])
            assert pending.pop(unit)[1] == kind and balance == remaining[unit][kind], a
            cancelled[reason] += 1
        elif name == 'rocket':
            t, unit = float(a[0]), int(a[1])
            origin, end = tuple(map(float, a[2:5])), tuple(map(float, a[5:8]))
            speed, duration = map(float, a[8:10])
            assert pending[unit][1] == 'rpg' and unit not in rockets, a
            assert speed == 225. and abs(math.dist(origin, end)/speed-duration)<.00002, a
            rockets[unit] = (t, origin, end, duration)
        elif name == 'release':
            t, unit, kind, purpose, subject = float(a[0]), int(a[1]), a[2], a[3], int(a[4])
            start, *reservation = pending.pop(unit)
            assert reservation == [kind, purpose, subject, a[6:8]], ('changed target', a, reservation)
            assert (0.85 if kind == 'rpg' else 0.67) <= t-start < 0.91, a
            balance, reason, targets = int(a[5]), a[9], int(a[10])
            assert balance == remaining[unit][kind] - 1 and balance >= 0, a
            if purpose == 'crossing':
                assert kind == 'smoke' and reason == 'crossing' and targets == 0, a
                reasons[purpose] += 1
            elif kind == 'smoke':
                assert purpose in ('advance', 'withdraw', 'rescue') and reason in ('incoming', 'danger'), a
                assert targets == 0, a
                screens_released[(a[0], unit, subject)] += 1
                reasons[purpose] += 1
            elif purpose == 'player_strike':
                assert reason == 'designation' and targets == 0 and unit in designations, a
                del designations[unit]
                reasons[reason] += 1
            else:
                assert purpose == 'attack' and reason in ('cluster', 'pressure', 'firing_position', 'ordered', 'engaged_target', 'covered_target', 'smoke_suppression'), a
                assert targets >= 1, a
                if reason == 'cluster':
                    assert targets >= 2, ('missing group', a)
                if reason in ('firing_position', 'ordered'):
                    assert targets == 1 and balance >= 1, ('last round reserved', a)
                if reason == 'smoke_suppression':
                    assert kind == 'rpg' and targets == 1 and balance >= 1, ('blind-fire reserve', a)
                if reason == 'covered_target':
                    assert kind == 'frag' and targets == 1 and balance >= 1, ('unconfirmed covered throw or last frag', a)
                if reason == 'engaged_target':
                    assert targets == 1 and balance >= (1 if kind == 'rpg' else 2), ('insufficient proactive reserve', a)
                reasons[reason] += 1
            remaining[unit][kind] = balance
            releases[kind] += 1
            assert unit not in arrivals, ('previous projectile still in flight', a)
            duration = float(a[8])
            if kind == 'rpg':
                launch, origin, end, flight = rockets[unit]
                assert launch == t and abs(duration - flight) <= .0051, a
                assert math.dist(end[:2], tuple(map(float, a[6:8]))) <= .009, a
                duration = flight + .75  # hard expiry if nothing blocks the ray
            else:
                assert duration == (2.85 if kind == 'smoke' else 3.15), a
            arrivals[unit] = (kind, t, t+duration)
            bounces[unit] = 0
        elif name == 'bounce':
            t, unit, number = float(a[0]), int(a[1]), int(a[2])
            kind, start, deadline = arrivals[unit]
            assert kind != 'rpg' and start <= t <= deadline+.01, a
            assert number == bounces[unit]+1 and float(a[6]) >= 67.9, a
            bounces[unit] = number
            total_bounces += 1
        elif name == 'expired':
            t, unit = float(a[0]), int(a[1])
            kind, _, deadline = arrivals.pop(unit)
            assert abs(t-deadline) <= .011, a
            if unit < 0:
                assert kind == 'smoke', a
            else:
                assert kind == 'rpg', a
                rockets.pop(unit)
                expired += 1
        elif name == 'impact':
            t, unit = float(a[0]), int(a[1])
            kind, start, deadline = arrivals.pop(unit)
            assert unit not in impacts and start <= t <= deadline+.011, a
            assert int(a[5]) == bounces[unit] and float(a[6]) >= 0, a
            position = tuple(map(float, a[2:5]))
            assert all(math.isfinite(x) for x in position), a
            if kind == 'rpg':
                _, origin, end, flight = rockets.pop(unit)
                # Collision can precede the target. Even a grazing hit must
                # be on the original ray, within one 120 Hz step of its travel time.
                distance = math.dist(position, origin)
                assert -.0011 <= t-start-distance/225. <= .0095, a
                along = distance/math.dist(origin, end)
                ray = tuple(x+(y-x)*along for x, y in zip(origin, end))
                assert math.dist(position, ray) < .025, ('rocket deviated from aim', a)
            elif unit < 0:
                assert kind == 'smoke' and int(a[5]) == 0, ('depot smoke must burst on contact', a)
            else:
                assert abs(t-deadline) <= .01, ('wrong fuse', a, deadline)
                deviations.append(float(a[6]))
            impacts[unit] = (kind, a[2:4], a[0])
        elif name in ('blast', 'cloud'):
            unit = int(a[1])
            kind, point, impact_time = impacts.pop(unit)
            assert ((kind == 'smoke' and name == 'cloud' and point == a[2:4]) or
                    (kind != 'smoke' and name == 'blast' and kind == a[2] and point == a[3:5])), a
            assert a[0] == impact_time, ('delayed effect', a, impact_time)
        elif name == 'end':
            # Elimination can cut off a projectile already in flight.
            assert all(deadline >= float(a[0])-.011 for _, _, deadline in arrivals.values()), ('lost projectile', arrivals)
            assert set(rockets) == {u for u, v in arrivals.items() if v[0] == 'rpg'}
    assert not impacts, ('missing impact effects', impacts)
    assert not designations, ('unfinished player strikes', designations)
    assert not pending and finals == remaining, ('missing final inventory', pending, finals)
    unspent = {k: sum(row[k] for row in finals.values()) for k in ('frag', 'smoke', 'rpg')}

    smoke_events = [a for name, *a in events if name == 'smoke_fire']
    def dense_smoke(event):
        return c_float(float(event[3])).value >= c_float(.64).value
    shot_keys = Counter((round(1000 * float(a[0])), int(a[1])) for name, *a in events if name == 'shot')
    hand_fire = {(round(1000*float(a[0])),int(a[1])) for name,*a in events if name=='shot' and 'hand=1' in a}
    for a in smoke_events:
        haze, accuracy, visible = float(a[3]), float(a[4]), int(a[5])
        assert abs(accuracy - 1. / (1. + haze)) < .002, a
        # C++ compares float32 opacity, including exact equality at .64f.
        # Validate the recorded decision independently of displayed rounding.
        dense = dense_smoke(a)
        if len(a) >= 12:
            raised = (round(1000*float(a[0])),int(a[1])) in hand_fire
            assert (dense or raised) == bool(int(a[11])), ('inconsistent smoke threshold', a)
        if dense:
            assert visible == 0, ('visible target through dense smoke', a)
        key = round(1000 * float(a[0])), int(a[1])
        assert shot_keys[key] > 0, ('smoke status without a fired round', a)
    screens = [a for name, *a in events if name == 'screen']
    assert screens_released == Counter((a[0], int(a[1]), int(a[2])) for a in screens)
    for a in screens:
        thrower, beneficiary = int(a[1]), int(a[2])
        sx, sy, ux, uy, ex, ey, throw_m, lead_m = map(float, a[3:11])
        toward = (ex-ux, ey-uy)
        norm = math.hypot(*toward)
        projection = ((sx-ux)*toward[0]+(sy-uy)*toward[1])/norm
        separation = math.hypot(*toward)
        assert thrower != beneficiary
        assert 8.9 <= throw_m <= 42.1, ('smoke too close to thrower or out of range', a)
        assert 8.9 <= lead_m <= 30.5, ('smoke screen placed at soldier or too far ahead', a)
        assert 8.9 <= projection <= .91*separation and abs(lead_m-projection) < .10, ('smoke missed the enemy approach line', a)
    return kits, dict(loadouts={'infantry': sum(k[0] == 'infantry' for k in kits.values()),
                                'heavy': sum(k[0] == 'heavy' for k in kits.values())},
                      throwable_spent=dict(releases), unspent=unspent, cancellations=dict(cancelled),
                      reasons=dict(reasons), unused_kits=sum(finals[u] == expected[u] for u in finals),
                      bounces=total_bounces, expired_rockets=expired,
                      median_throw_error_m=statistics.median(deviations) if deviations else None,
                      smoke_fire_rounds=len(smoke_events),
                      ahead_of_protected_smokes=len(screens),
                      median_screen_distance_m=round(statistics.median(float(a[10]) for a in screens), 1)
                          if screens else None,
                      dense_smoke_rounds=sum(dense_smoke(a) for a in smoke_events),
                      dense_smoke_accuracy_min=round(min((float(a[4]) for a in smoke_events
                                                          if dense_smoke(a)), default=1.), 3))


def orders_pie_probe(path):
    """Verify the ground and real upper-facade fixtures in a traced OrdersPIE run."""
    raw = path.read_text(encoding="utf-8", errors="replace")
    assert "Result={Success} Name={OrdersPIE}" in raw, "OrdersPIE did not complete successfully"
    assert not any(e in raw for e in ("Fatal error:", "Ensure condition failed", "LogCombat: Error:"))
    rounds = [r for r in raw.split("LogCombat: Display: Round ") if "LogCombat: Display: strike_order " in r]
    assert len(rounds) == 2, "expected ground and wall rounds, run OrdersPIE once with -CombatTrace"
    result = {}
    for block in rounds:
        events = [line.split("LogCombat: Display: ")[-1].split() for line in block.splitlines()
                  if "LogCombat: Display: " in line]
        surface = next(a[-1] for name, *a in events if name == "strike_order")
        assert surface not in result and surface in ("ground", "wall"), surface
        result[surface] = _designation_probe(events, surface)
    return result


def _designation_probe(events, surface):
    orders = [a for name, *a in events if name == "strike_order"]
    cancels = [a for name, *a in events if name == "strike_cancel"]
    releases = [a for name, *a in events if name == "release" and a[3] == "player_strike"]
    ground = surface == "ground"
    assert len(orders) == (2 if ground else 1) and len(cancels) == int(ground) and len(releases) == 1, (orders, cancels, releases)
    shot = releases[0]
    unit = shot[1]
    order = orders[-1]
    assert all(a[1] == unit and a[5] == surface for a in orders)
    if ground:
        assert unit == cancels[0][1] and float(orders[0][0]) <= float(cancels[0][0]) <= float(order[0])
    assert float(order[0]) < float(shot[0])
    assert shot[2:5] == ["rpg", "player_strike", "-1"] and shot[9:] == ["designation", "0"]
    kit = next(a for name, *a in events if name == "kit" and a[0] == unit)
    assert kit[1] == "heavy" and int(kit[-1]) - 1 == int(shot[5]), ("incorrect stock", kit, shot)
    def for_owner(event):
        return [a for name, *a in events if name == event and a[1] == unit and
                float(order[0]) <= float(a[0]) <= float(shot[0])]
    prepared = [a for a in for_owner("prepare") if a[3] == "player_strike"][-1]
    assert prepared[5:7] == shot[6:8] and .85 <= float(shot[0]) - float(prepared[0]) < .91
    target = tuple(map(float, order[2:4]))
    plans = for_owner("rpg_plan")
    assert plans and all(math.dist(target, tuple(map(float, p[4:6]))) < .002 for p in plans)
    assert [r[0] for r in for_owner("rocket")] == [shot[0]], "expected a single physical launch"
    impact = next(a for name, *a in events if name == "rpg_accuracy" and a[1] == unit and float(a[0]) > float(shot[0]))
    assert math.dist(target, tuple(map(float, impact[2:4]))) < .002
    miss = math.dist(target, tuple(map(float, impact[4:6])))
    assert abs(miss - float(impact[6])) < .002
    contact = next(a for name, *a in events if name == "impact" and a[:2] == impact[:2])
    target_z, impact_z = float(order[4]), float(contact[4])
    if not ground:
        assert target_z > 3. and abs(impact_z - target_z) < .7, ("wrong floor", order, contact)
    return dict(unit=int(unit), cancelled=len(cancels), launched=1, balance=int(shot[5]), at_s=float(shot[0]),
                target_m=(*target, target_z), impact_z_m=impact_z, impact_error_m=round(miss, 2))


def support_probe(path):
    raw = path.read_text(encoding='utf-8', errors='replace')
    result = re.search(r"support_test cases=(\d+) failures=(\d+)", raw)
    assert result and int(result[1]) > 0 and int(result[2]) == 0, ('support decision test failed', path)
    assert 'LogCombat: Error:' not in raw and 'LogExit: Exiting.' in raw
    accuracy = {}
    for surface, samples, hits, near, far, wrong_height in re.findall(
            r"designation_accuracy (ground|wall) samples=(\d+) impacts=(\d+) within5=(\d+) within10=(\d+) wrong_height=(\d+)", raw):
        total = int(samples)
        assert total >= 4096 and int(hits) == total and int(wrong_height) == 0, (surface, hits, wrong_height)
        p5, p10 = int(near) / total, int(far) / total
        assert abs(p5 - .50) < .02 and abs(p10 - .90) < .02, (surface, p5, p10)
        accuracy[surface] = dict(samples=total, within5=p5, within10=p10)
    assert set(accuracy) == {"ground", "wall"}, "missing designated strike accuracy results"
    approaches = {}
    for block in raw.split("LogCombat: Display: Round ")[1:]:
        if "LogCombat: Display: wall_approach " not in block:
            continue
        events = [line.split("LogCombat: Display: ")[1].split() for line in block.splitlines()
                  if "LogCombat: Display: " in line]
        reports = [dict(item.split("=", 1) for item in row[1:]) for row in events if row[0] == "wall_approach"]
        assert len(reports) == 1, "duplicate wall approach report"
        record = reports[0]
        slot = int(record["slot"])
        assert slot >= 0 and slot not in approaches and record["reached"] == "1", record
        assert 0 < float(record["launch"]) <= 42. and int(record["stock"]) == 7, record
        if any(row[0] in ("kit", "strike_order", "cover_leg") for row in events):
            shot = _designation_probe(events, "wall")
            assert shot["at_s"] == float(record["launch"]), record
            legs = [row for row in events if row[0] == "cover_leg" and int(row[2]) == shot["unit"]]
            assert len(legs) >= 2 and any("screened=1" in row for row in legs), ("missing screened approach", slot)
            assert any(row[0] == "arrived" and int(row[2]) == shot["unit"] and int(row[3]) == slot
                       for row in events), ("wrong first shelter", slot)
            assert all("shelter=1" in row for row in legs), ("unprotected approach", slot)
            assert not any(row[0] == "exposure_violation" for row in events), ("unsafe transit", slot)
            approaches[slot] = dict(**shot, legs=len(legs), travel_m=float(record["travel"]))
        else:
            approaches[slot] = record
    if approaches:
        assert len(approaches) >= 2, "expected both starting fence posts"
    return dict(cases=int(result[1]), failures=0, designations=accuracy, wall_approaches=approaches)


def cqb_probe(path):
    """Verify indoor pursuit over the real map's blocked wall and door graph."""
    raw=path.read_text(encoding="utf-8",errors="replace")
    assert "[CQB TEST] wall-separated pair" in raw
    assert "direct=0" in raw
    heard=[l for l in raw.splitlines() if "LogCombat: Display: t=" in l and " heard " in l and "hall=1" in l]
    moves=[l for l in raw.splitlines() if "LogCombat: Display: cover_leg " in l and "shelter=1" in l]
    openings=[l for l in raw.splitlines() if "LogCombat: Display: opening " in l]
    shots=[l.split("LogCombat: Display: shot ")[1].split() for l in raw.splitlines()
           if "LogCombat: Display: shot " in l]
    wall=[s for s in shots if len(s)>=21 and s[17]=="1" and s[18]=="1"]
    clear=[s for s in shots if len(s)>=21 and s[17]=="1" and s[12]=="1" and s[18]=="0"]
    assert heard and moves and openings, (len(heard),len(moves),len(openings))
    assert shots and clear, (len(shots),len(clear))
    assert all(s[4]=="0" for s in wall), ('wall-blocked hit',wall)
    assert not any("Fatal error:" in l or "LogCombat: Error:" in l or "Ensure condition failed" in l
                   for l in raw.splitlines())
    return dict(pair_trace=next(l.strip().split("[CQB TEST] ")[1] for l in raw.splitlines()
                                if "[CQB TEST] wall-separated pair" in l),
                sound_reports=len(heard),doorway_routes=len(openings),search_moves=len(moves),
                indoor_shots=len(shots),clear_visible_shots=len(clear),wall_blocked_rounds=len(wall),
                indoor_hits=sum(int(s[4]) for s in shots),wall_penetration_hits=sum(int(s[4]) for s in wall))

def camera(path):
    """Exercise the playable controller and compare motion to the camera actor's actual axes."""
    raw = path.read_text(encoding="utf-8", errors="replace")
    assert not any(e in raw for e in ("Fatal error:", "LogCombat: Error:", "Ensure condition failed"))
    Sample = namedtuple("Sample", "height desired pitch yaw roll x y eye_x eye_y altitude fx fy fz rx ry clock")
    samples = {}
    for line in raw.splitlines():
        if "SnowfordInput " in line:
            frame, *values = line.split("SnowfordInput ")[1].split()
            samples[int(frame)] = Sample(*map(float, values))
    assert set(samples) == set(range(1, 401)), "incomplete camera input trace"
    for s in samples.values():
        assert 285 <= s.height <= 170000 and 285 <= s.desired <= 170000
        assert -180 <= s.pitch <= 180 and -180 <= s.yaw <= 180 and s.roll == 0
        assert abs(s.altitude - s.height) < .01, ("unexpected vertical offset", s)

    # Input is queued before FreeLook, so sample n+1 shows the effect of event n.
    before, up, down = (samples[i] for i in (91, 92, 93))
    assert up.pitch > before.pitch and up.fz > before.fz
    assert down.fz < up.fz and abs(down.pitch - before.pitch) < .01
    assert (samples[114].pitch, samples[114].yaw) == (samples[117].pitch, samples[117].yaw)
    turn = sum((samples[i+1].yaw - samples[i].yaw + 180) % 360 - 180 for i in range(94, 114))
    assert turn > 360 and abs(samples[114].yaw - before.yaw) > 90
    assert samples[125].pitch == -90 and samples[131].pitch < -90
    assert samples[40].height > samples[118].height < samples[210].height

    def check_pan(key, start, end, turning=False):
        a, b = samples[start], samples[end]
        assert a.desired == b.desired and abs(a.altitude - b.altitude) < .5, (key, a, b)
        # Orbit moves the eye around the focus. While turning, isolate the pan of the focus.
        if turning:
            dx, dy = b.x - a.x, b.y - a.y
        else:
            dx, dy = b.eye_x - a.eye_x, b.eye_y - a.eye_y
        if key in "WS":
            fx, fy = b.fx, b.fy
            if math.hypot(fx, fy) < .0001:
                fx, fy = math.cos(math.radians(b.yaw)), math.sin(math.radians(b.yaw))
        else:
            fx, fy = b.rx, b.ry
        distance = math.hypot(dx, dy)
        assert distance > .5, ("no motion", key, start, end)
        sign = 1 if key in "WD" else -1
        alignment = sign * (dx * fx + dy * fy) / (distance * math.hypot(fx, fy))
        assert alignment > .9999, ("motion disagrees with camera", key, start, end, alignment)
        return round(distance / 100, 3)

    high = check_pan("W", 8, 28)
    low = check_pan("W", 118, 124)
    check_pan("W", 125, 129)
    check_pan("W", 130, 134)
    assert high > low * 20 / 6
    pans = {key: check_pan(key, n, n+20) for key, n in (("D", 190), ("S", 245), ("A", 300))}
    assert abs(samples[372].yaw - samples[362].yaw) > 80
    for i in range(362, 372):
        check_pan("W", i, i+1, turning=True)
    assert samples[400].clock < samples[389].clock and samples[400].height == samples[8].height
    return dict(camera_relative_xy=True, vertical_wrap=True, yaw_turn_deg=round(turn, 2),
                pitch_before_up_down_deg=[before.pitch, up.pitch, down.pitch],
                pan_meters=dict(W_high=high, W_low=low, **pans), moving_turn=True, reset=True)

def rescue_metrics(events):
    """Require a safe in-place site or an actual drag and release before aid."""
    active, needed = {}, {}
    counts = Counter()
    lengths = []
    for name, *a in events:
        if name == 'unit' and a[17] == '急救':
            assert a[20] == '0', ('medic on the road', a)
        if name in ('evac_cancel','evac_retry'):
            key = a[1], a[2]
            active.pop(key, None)
            needed.pop(key, None)
            counts['cancelled' if name == 'evac_cancel' else 'retried'] += 1
        elif name in ('drag','drop','aid','aid_site'):
            t, key = float(a[0]), (a[1], a[2])
            slot = -1 if name == 'aid_site' else int(a[3])
            assert key[0] != key[1] and team_of(int(key[0])) == team_of(int(key[1]))
            if name == 'aid_site':
                assert a[3] == 'in_place' and key not in active
            elif name == 'drag':
                assert key not in active, ('overlapping evacuation', a)
                if slot == -1:
                    assert a[9] == 'Terrain', ('unknown drag site', a)
                else:
                    assert slot >= 0 and (a[9].startswith('SM_') or a[9] in ('TreeTrunk', 'Rubble', 'BreachedWall')), a
                counts['from_road'] += int(a[4])
            else:
                previous, old_slot, start = active[key]
                # A medic already at a safe site may start aid in the
                # same simulation tick. A physical tow still takes time.
                assert slot == old_slot and (t >= start if previous == 'aid_site' else t > start), (previous, start, a)
                if name == 'drop':
                    assert previous == 'drag' and float(a[4]) >= .85, ('no actual drag', a)
                    lengths.append(float(a[4]))
                else:
                    if previous == 'aid_site':
                        assert slot == -1 and float(a[4]) == 0.
                    else:
                        assert previous == 'drop' and t - start >= .49 and float(a[4]) >= .85
                    assert a[5:9] == ['0', '0', '1', '1'], ('unsafe first aid', a)
                    detail = dict(x.split('=',1) for x in a[11:] if '=' in x)
                    duration, prior = float(detail.get('required',3.2)), float(detail.get('prior',0.))
                    assert 0. <= prior < 1. and duration > 0.
                    needed[key] = duration * (1. - prior)
            counts[name] += 1
            active[key] = name, slot, t
        elif name.startswith('t=') and a[:1] == ['treatment']:
            assert a[2] == 'revived'
            key = a[1], a[3]
            state, slot, start = active.pop(key)
            assert state == 'aid' and float(name[2:]) - start >= needed.pop(key) - .011, ('premature revive', a)
            counts['revived'] += 1
    assert not active, ('evacuation never released', active)
    return dict(counts=dict(counts), drag_distances_m=lengths)


def rescue_probe(path, interrupted=False):
    raw = path.read_text(encoding='utf-8', errors='replace')
    assert 'evac_test road=1' in raw and 'evac_test reset' in raw
    assert not any(e in raw for e in ('Fatal error:', 'Ensure condition failed', 'LogCombat: Error:',
                                        'LogPhysics: Warning:', 'LogChaos: Warning:'))
    events = [l.split('LogCombat: Display: ')[1].split() for l in raw.splitlines()
              if 'LogCombat: Display: ' in l]
    metrics = rescue_metrics(events)
    phys = {(float(e[1]), int(e[2])): e[3:] for e in events if e[0] == 'phys'}
    assert phys[1.8, 2][1] == '0' and phys[2.4, 2][1] == '1'
    assert float(phys[1.8, 2][6]) - float(phys[3.6, 2][6]) > 80.
    assert all(p[1] == '1' and 0. < float(p[5]) < 55.
               for (t, who), p in phys.items() if who == 2 and t >= 4.)
    held = [p for (t, who), p in phys.items() if who == 0 and p[2] == '1']
    assert held and all(p[1] == '1' for p in held)
    counts = metrics['counts']
    assert counts['from_road'] > 0
    if interrupted:
        assert 'helper_down' in raw and not counts.get('aid',0) and not counts.get('revived',0)
        # Smoke readiness can move the pickup later in the recording.
        loss = next(float(e[1]) for e in events if e[0] == 'evac_cancel' and e[4] == 'helper_down')
        after = min(t for t, who in phys if who == 1 and t >= loss + .6)
        assert after <= loss + 1. and phys[after, 0][2] == '0' and phys[after, 1][1] == '1'
    else:
        assert counts.get('revived',0) == 1 and metrics['drag_distances_m'][0] > 4.
        treating = [t for (t, who), p in phys.items() if who == 1 and p[0] == '急救']
        assert treating and all(phys[t, 0][1:3] == ['1', '0'] and phys[t, 0][-1] == '0' for t in treating)
        recovered = [p for (t, who), p in phys.items() if who == 0 and t > max(treating)+1.]
        assert recovered and recovered[-1][1:3] == ['0', '0'] and float(recovered[-1][6]) > 80.
    return dict(**metrics, release_on_interruption=interrupted, reset=True,
                fatality_head_height_cm=[float(phys[t, 2][6]) for t in (1.8, 2.4, 3.6)])


def shadow_probe(path):
    raw = path.read_text(encoding='utf-8', errors='replace')
    assert 'SnowfordInput 400 ' in raw and 'LogExit: Exiting.' in raw
    assert not any(e in raw for e in ('Marking Job Queue overflow', '标记工作队列溢出',
                                      'missing usage flag Nanite', 'Fatal error:', 'Ensure condition failed'))
    return dict(frames=400, queue_overflows=0,
                large_instances_reported=raw.count('Non-Nanite VSM page overlap performance Warning'))


def report(path):
    t=path.read_text(encoding="utf-8",errors="replace")
    runs=[]
    assert "Fatal error:" not in t and "LogCombat: Error:" not in t
    for raw in t.split("LogCombat: Display: Round ")[1:]:
        seed=int(raw.split()[0])
        incomplete = re.search(r"LogCombat: Display: (incomplete [^\r\n]+)", raw)
        if incomplete:
            raise ValueError(f"seed {seed} did not finish, {incomplete[1]}")
        if 'LogCombat: Display: end ' not in raw:
            raise ValueError(f"seed {seed} has no elimination record")
        header = re.search(r"ready\. (14|16) soldiers\. HandGrip=1 Muzzle=1", raw[:140])
        assert header
        roster_count = int(header[1])
        events=[v.split('LogCombat: Display: ')[-1].split() for v in raw.splitlines() if 'LogCombat: Display: ' in v]
        if any(e[0] == "cover_leg" for e in events):
            for audit in ("road_audit", "exposure_audit"):
                if sum(e[0] == audit for e in events) != 1:
                    raise ValueError(f"seed {seed} must have one {audit} record")
        rows=[v[1:] for v in events if v[0]=="unit"]
        shots=[v[1:] for v in events if v[0]=="shot"]
        assert len(rows)>=roster_count and shots
        kits, ordnance = ordnance_metrics(events, shots)
        assert sorted(int(a[1]) for a in rows[:roster_count])==list(range(roster_count))
        assert all(float(a[2])*(-1 if team_of(int(a[1]))==0 else 1)>80 for a in rows[:roster_count])
        assert all(team_of(int(a[1]))!=team_of(int(a[2])) for a in shots)
        assert all(0<=float(v[i])<=100 for v in rows for i in (7,8,9))
        assert all(math.isfinite(float(v[i])) for v in rows for i in (2,3,4))
        assert set(team_of(int(v[1])) for v in shots)=={0,1}
        target=[]
        for zone in (14,15):
            sides=[{round(float(a[0])) for a in rows if team_of(int(a[1]))==team and a[zone]=='1'} for team in range(2)]
            target.append(dict(blue=min(sides[0],default=None),red=min(sides[1],default=None),both=len(sides[0]&sides[1])))
        end=next(e for e in events if e[0]=='end')
        assert end[3:5] == ['elimination', 'remaining'] and len(end) == 7, end
        alive = [int(end[5]), int(end[6])]
        assert not all(alive) and all(0 <= n <= roster_count // 2 for n in alive), ('premature end', end)
        assert len(rows) >= roster_count and [sum(float(u[7]) > 0 and team_of(int(u[1])) == side for u in rows[-roster_count:])
                                    for side in (0, 1)] == alive, ('incorrect survivors', end)
        winner = int(end[2].split('=')[1])
        assert winner == (0 if alive[0] else 1 if alive[1] else -1), ('incorrect winner', end)
        metrics=cover_metrics(events,rows,shots,kits) if len(shots[0])>=15 else {}
        runs.append(dict(seed=seed,duration=float(end[1]),winner=winner,
            fighters=alive,landmarks=target,shots=len(shots),rescues=raw.count(" revived "),
            range_m=[min(float(s[3]) for s in shots),max(float(s[3]) for s in shots)],
            evacuation=rescue_metrics(events), ordnance=ordnance, **metrics))
    assert runs
    if len(runs)>1:
        assert sum(r["rescues"] for r in runs)>0
        assert len({r["seed"] for r in runs}) == len(runs), "duplicate seeds"
    return runs

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--dir",type=Path,default=Path(__file__).resolve().parents[2]/"Saved/Snowford/Skirmish")
    p.add_argument("--prefix",default="main")
    p.add_argument("--cqb",type=Path,default=None)
    p.add_argument("--support",type=Path)
    p.add_argument("--orders-pie", type=Path, help="check only a traced OrdersPIE log, without a full battle")
    p.add_argument("--evac",type=Path)
    p.add_argument("--interrupted",type=Path)
    p.add_argument("--shadows",type=Path,nargs="+")
    a=p.parse_args()
    if a.orders_pie:
        print("OrdersPIE", orders_pie_probe(a.orders_pie))
        raise SystemExit(0)
    result=dict(camera=camera(a.dir/(a.prefix+"keys.log")),rounds=report(a.dir/(a.prefix+"rounds.log")))
    if a.support:result["support"]=support_probe(a.support)
    if a.cqb:result["cqb"]=cqb_probe(a.cqb)
    if a.evac:result["evacuation"]=rescue_probe(a.evac)
    if a.interrupted:result["interruption"]=rescue_probe(a.interrupted, interrupted=True)
    if a.shadows:result["shadows"]={p.name:shadow_probe(p) for p in a.shadows}
    (a.dir/"checks.json").write_text(json.dumps(result,indent=2))
    print("Camera",result["camera"])
    print("Rounds",len(result["rounds"]),"win counts",Counter(v["winner"] for v in result["rounds"]))
    print("Opening seed",result["rounds"][0])
