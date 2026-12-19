"""Check the Snowford encounter and the spectator using opt-in Unreal trace logs."""
from pathlib import Path
import re, argparse, json, math, statistics
from collections import Counter, defaultdict, namedtuple


def cover_metrics(events, rows, shots):
    """Check actual discharges, not the selected burst length or a HUD state."""
    outstanding = {}
    complete, interrupted, materials = Counter(), Counter(), Counter()
    reservations = {}
    first_response = {}
    distances, openings = [], []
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
            reservations[who] = slot
            first_response.setdefault(who, t)
            materials[a[7]] += 1
        elif name == 'peek':
            assert reservations[int(a[1])] == int(a[2])
            peeks += 1
            sidesteps += float(a[3]) > .1
        elif name == 'tucked':
            assert a[3] == '1', ('unprotected return', a)
            assert float(a[4]) > .90, ('not crouching on return', a)
            returns += 1
        elif name == 'interrupt':
            who = int(a[1])
            assert who in outstanding, a
            assert a[2] in ('crossing', 'down', 'end'), a
            interrupted[a[2]] += 1
            del outstanding[who]
        elif name == 'shot':
            t, who = round(1000 * float(a[0])), int(a[1])
            index, length, slot, road, protected = map(int, a[7:12])
            if slot < 0:
                # Uncovered shots are allowed only in a short, same-building
                # contact after the target has a clear visual solution.
                assert int(a[17]) == 1 and float(a[3]) <= 14.5 and not road, ('unsafe CQB fire', a)
                direct_cqb += 1
            else:
                assert slot == reservations[who] and protected and not road, ('exposed fire', a)
            assert 3 <= length <= 5
            if index == 1:
                assert who not in outstanding, ('overlapping bursts', a)
                outstanding[who] = (t, length, 0)
            start, original, previous = outstanding[who]
            assert index == previous + 1 and length == original
            assert t == start + (index - 1) * 75, ('cadence', a, start)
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
    assert len(first_response) == 14 and len(complete) == 3
    assert not hearing or approaches, ('heard inside but never followed',hearing)
    groups = defaultdict(dict)
    for a in rows:
        if float(a[7]) > 0 and int(a[22]):
            groups[(a[0], int(a[1]) // 7)][int(a[1])] = a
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
    return dict(complete_bursts=dict(complete), interruptions=dict(interrupted),
                interval_ms=75, rpm=800, road_shots=sum(int(s[10]) for s in shots),
                protected_origins=sum(int(s[11]) for s in shots),
                median_range_m=round(statistics.median(distances), 1),
                first_minute_median_m=round(statistics.median(openings), 1),
                shots_200m_or_more=sum(d >= 200 for d in distances),
                median_nearest_teammate_m=round(statistics.median(nearest), 1),
                peeks=peeks, sidesteps=sidesteps, protected_returns=returns,
                indoor_sound_contacts=hearing, indoor_search_moves=approaches,direct_cqb_shots=direct_cqb,
                visible_indoor_shooters=len(indoor_shots),indoor_wall_stops=wall_stops,
                first_reservations_s=first_response, cover_choices=dict(materials))


def cqb_probe(path):
    """Verify indoor pursuit over the real map's blocked wall and door graph."""
    raw=path.read_text(encoding="utf-8",errors="replace")
    assert "[CQB TEST] wall-separated pair" in raw
    assert "direct=0" in raw
    heard=[l for l in raw.splitlines() if "LogCombat: Display: heard " in l]
    moves=[l for l in raw.splitlines() if "LogCombat: Display: cqb " in l and " move" in l]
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
    """A revival must belong to the same uninterrupted, verified evacuation."""
    active = {}
    counts = Counter()
    lengths = []
    for name, *a in events:
        if name == 'unit' and a[17] == '急救':
            assert a[20] == '0', ('medic on the road', a)
        if name == 'evac_cancel':
            active.pop((a[1], a[2]), None)
            counts['cancelled'] += 1
        elif name in ('drag', 'drop', 'aid'):
            t, key, slot = float(a[0]), (a[1], a[2]), int(a[3])
            assert slot >= 0 and key[0] != key[1] and int(key[0]) // 7 == int(key[1]) // 7
            if name == 'drag':
                assert key not in active and a[9].startswith('SM_'), ('no physical cover', a)
                counts['from_road'] += int(a[4])
            else:
                previous, old_slot, start = active[key]
                assert slot == old_slot and t > start
                assert float(a[4]) >= .85, ('no actual drag', a)
                if name == 'drop':
                    assert previous == 'drag'
                    lengths.append(float(a[4]))
                else:
                    assert previous == 'drop' and t - start >= .49
                    assert a[5:9] == ['0', '0', '1', '1'], ('unsafe first aid', a)
            counts[name] += 1
            active[key] = name, slot, t
        elif name.startswith('t=') and a[:1] == ['treatment']:
            assert a[2] == 'revived'
            state, slot, start = active.pop((a[1], a[3]))
            assert state == 'aid' and float(name[2:]) - start >= 3.19, ('premature revive', a)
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
        assert phys[7., 0][2] == '0' and phys[7., 1][1] == '1'
    else:
        assert counts.get('revived',0) == 1 and metrics['drag_distances_m'][0] > 4.
        treating = [t for (t, who), p in phys.items() if who == 1 and p[0] == '急救']
        assert treating and all(phys[t, 0][1:3] == ['1', '0'] and phys[t, 0][-1] == '0' for t in treating)
        assert phys[20., 0][1:3] == ['0', '0'] and float(phys[20., 0][6]) > 80.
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
        assert "14 riflemen. HandGrip=1 Muzzle=1" in raw[:130]
        events=[v.split('LogCombat: Display: ')[-1].split() for v in raw.splitlines() if 'LogCombat: Display: ' in v]
        rows=[v[1:] for v in events if v[0]=="unit"]
        shots=[v[1:] for v in events if v[0]=="shot"]
        assert len(rows)>=14 and shots
        assert sorted(int(a[1]) for a in rows[:14])==list(range(14))
        assert all(float(a[2])*(-1 if int(a[1])<7 else 1)>80 for a in rows[:14])
        assert all(int(a[1])//7!=int(a[2])//7 for a in shots)
        assert all(0<=float(v[i])<=100 for v in rows for i in (7,8,9))
        assert all(math.isfinite(float(v[i])) for v in rows for i in (2,3,4))
        assert set(int(v[1])//7 for v in shots)=={0,1}
        target=[]
        for zone in (14,15):
            sides=[{round(float(a[0])) for a in rows if int(a[1])//7==team and a[zone]=='1'} for team in range(2)]
            target.append(dict(blue=min(sides[0],default=None),red=min(sides[1],default=None),both=len(sides[0]&sides[1])))
        end=next(e for e in events if e[0]=='end')
        assert float(end[1])<=180.1 and end[2] in ('winner=-1','winner=0','winner=1')
        metrics=cover_metrics(events,rows,shots) if len(shots[0])>=15 else {}
        runs.append(dict(seed=seed,duration=float(end[1]),winner=int(end[2].split('=')[1]),points=[float(end[4]),float(end[5])],
            fighters=[int(end[7]),int(end[8])],zones=target,shots=len(shots),rescues=raw.count(" revived "),
            range_m=[min(float(s[3]) for s in shots),max(float(s[3]) for s in shots)],
            evacuation=rescue_metrics(events), **metrics))
    assert runs
    if len(runs)>1:
        assert sum(r["rescues"] for r in runs)>0
        assert all(any(r["zones"][i]["both"]>0 for r in runs) for i in (0,1))
    return runs

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--dir",type=Path,default=Path(__file__).resolve().parents[2]/"Saved/Snowford/Skirmish")
    p.add_argument("--prefix",default="main")
    p.add_argument("--cqb",type=Path,default=None)
    p.add_argument("--evac",type=Path)
    p.add_argument("--interrupted",type=Path)
    p.add_argument("--shadows",type=Path,nargs="+")
    a=p.parse_args()
    result=dict(camera=camera(a.dir/(a.prefix+"keys.log")),rounds=report(a.dir/(a.prefix+"rounds.log")))
    if a.cqb:result["cqb"]=cqb_probe(a.cqb)
    if a.evac:result["evacuation"]=rescue_probe(a.evac)
    if a.interrupted:result["interruption"]=rescue_probe(a.interrupted, interrupted=True)
    if a.shadows:result["shadows"]={p.name:shadow_probe(p) for p in a.shadows}
    (a.dir/"checks.json").write_text(json.dumps(result,indent=2))
    print("Camera",result["camera"])
    print("Rounds",len(result["rounds"]),"win counts",Counter(v["winner"] for v in result["rounds"]))
    print("Opening seed",result["rounds"][0])
