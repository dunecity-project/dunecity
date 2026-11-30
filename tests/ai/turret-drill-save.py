#!/usr/bin/env python3
"""The turret drill against Stefan's own demonstration (CTest turret_drill_save).

Stefan, 2026-11-27: "i just build turrets into their base as a mass and they carved a hole in the ebemy
base. you have definitely not been trialling this properly". CLAUDE.md, "Asked-for behaviour", rules 2 and 3:
the AI with the switch on is started from his earlier save and must reach the measured footprint of what he
did, within a stated tolerance, with one assert per acceptance line.

His save tests/saves/data/seewhatidid-dunecity.dls.gz (Metropolis, game minute 72, house 0 Harkonnen) is
played on for 23 game minutes (to minute 95, his moremaginot save), headless, in two arms:
  drill    house 0 plays the turret-drill style (TurretDrill on), the other houses the shipped defaults;
  control  every house plays the shipped defaults.
Each arm is played as four RNG replicates (BALANCE_SAVE_RNG_SKEW 0-3: the game's random generator reseeded
after the load; 0 keeps the save's own), and each line is asserted on the four pooled: counts against four
times the per-game threshold, the density and stand-off over every new turret, the switch in every replicate.
Replicate k of the drill is paired with replicate k of the control, so a drill that does nothing ties it.
One continuation alone flipped the Ordos line either way (2026-11-30, 4 replicates before and after protocol
258: drill minus control +33, +2, +103, -19 and -12, +2, +24, +36). Main, 2026-11-30: "pooling over more
samples with unchanged thresholds is stronger evidence, not a loosening".
Garrisoning and Capturing is pinned off in both continuations: this fixture measures turret-drill
effects, not the later garrison protection/healing rules. The native audit verifies the effective
rule, zero held zones/occupants and zero garrison entries in both arms.
Turrets Can Fire On Buildings is on in both, the Dune City default (Stefan, 2026-11-29, protocol 206: "in dune
city change it so rocket turrets fire on enemy buildings by default again (option enabled)"), as in his
demonstration (1.0.880, where turrets hit buildings). Pinned off, the drill's turrets could not shoot the base
they carve into, and Ordos's losses away from the mass (Death Hand, reactor chain blasts, the other houses)
swung by up to 90 between RNG replicates against the 18-72 the mass added near it. What he did by minute 95,
measured from his saves
(outputs/seewhatidid-20261127/analysis/acceptance-list.md): 76 more Rocket Turrets standing, 96% touching
another, median 10 tiles to the nearest enemy building, 18 within 8 tiles, +308k R-Turret damage value,
Ordos (engine house 2) lost 276 structures. The tolerance is half of each count and the measured band for the
distances; the effect lines must also beat the control. Prints the acceptance table; exits 1 on any FAIL.
docs/handover/2026-11-30-land-value-cities.md has the replicate and control-vs-control runs.
"""
import argparse
import base64
import configparser
import concurrent.futures
import csv
import gzip
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
SAVE = root / 'tests/saves/data/seewhatidid-dunecity.dls.gz'
ARMS = {'drill': 'drill:0=turret-drill;buildings=1', 'control': 'control:;buildings=1'}
MINUTES = 23
REPLICATES = 4  # RNG replicates per arm, BALANCE_SAVE_RNG_SKEW 0..REPLICATES-1, pooled by every line
OWN, ORDOS, ENEMIES = 0, 2, (2, 5, 7)

# Stefan's footprint by minute 95 and the tolerance (half his counts; his measured distance band).
HIS = {'new': 76, 'touching': 96, 'standoff': 10, 'within8': 18, 'damage': 308000, 'ordos_lost': 276}
MIN_NEW, MIN_TOUCHING, STANDOFF_BAND, MIN_WITHIN8 = HIS['new'] // 2, 80, (8, 14), HIS['within8'] // 2
MIN_DAMAGE, MIN_ORDOS_LOST = HIS['damage'] // 2, HIS['ordos_lost'] // 2


def freeze(results):
    data = gzip.decompress(SAVE.read_bytes())
    packed = configparser.ConfigParser(interpolation=None)
    packed.optionxform = str
    packed['Land Value Save'] = {'SHA256': hashlib.sha256(data).hexdigest(),
                                 'GzipBase64': base64.b64encode(gzip.compress(data, mtime=0)).decode()}
    packed['Game Options'] = {'Garrisoning and Capturing': 'false'}
    path = results / 'seewhatidid.ini'
    with path.open('w') as handle:
        packed.write(handle)
    return path


def play(args, options, arm, replicate):
    out = Path(args.results) / f'rep{replicate}' / arm
    out.parent.mkdir(parents=True, exist_ok=True)
    command = [sys.executable, str(root / 'tests/ai/save-house-audit.py'), '--build-dir', args.build_dir,
               '--results', str(out), '--game-options', str(options), '--arms', '--arm', ARMS[arm],
               '--extra-minutes', str(MINUTES), '--audit-at', str(MINUTES)]
    env = dict(os.environ, BALANCE_SAVE_RNG_SKEW=str(replicate))
    process = subprocess.run(command, cwd=root, capture_output=True, text=True, env=env)
    (out.parent / (arm + '-audit.log')).write_text(process.stdout[-20000:] + process.stderr[-20000:])
    return arm, replicate, process.returncode


def measure(results, arm):
    """House 0's turrets and the R-Turret / enemy structure record, load (minute 72) to the audit (95)."""
    out = results / arm
    rows = [json.loads(line) for line in (out / 'houses.jsonl').read_text().splitlines() if line.strip()]
    own = lambda phase: [r for r in rows if r['phase'] == phase and r['house'] == OWN]  # noqa: E731
    loaded, audited = own('loaded'), own('at')
    if not loaded or not audited:
        raise RuntimeError(f'{arm}: no loaded/audit rows in {out}/houses.jsonl')
    start = {(x, y) for x, y, *_ in loaded[0]['turrets']}
    turrets = {(x, y): enemy_building for x, y, enemy_building, _ in audited[0]['turrets']}
    new = [p for p in turrets if p not in start]
    touching = sum(1 for p in new if any(q != p and max(abs(p[0] - q[0]), abs(p[1] - q[1])) <= 1 for q in turrets))
    standoff = sorted(turrets[p] for p in new)
    with (out / 'units.csv').open(newline='') as handle:
        units = list(csv.DictReader(handle))

    def state(phase):
        cycles = sorted({int(r['cycle']) for r in units if r['phase'] == phase})
        return {(int(r['house']), r['name']): r for r in units if r['phase'] == phase and int(r['cycle']) == cycles[0]}

    before, after = state('loaded'), state('at')
    delta = lambda key, field: int(float(after.get(key, {}).get(field, 0) or 0)) - int(  # noqa: E731
        float(before.get(key, {}).get(field, 0) or 0))
    lost = {h: sum(delta((h, n), 'lost') for (hh, n), r in after.items() if hh == h and r['kind'] == 'structure')
            for h in ENEMIES}
    log = gzip.decompress((out / f'{arm}-run.log.gz').read_bytes()).decode(errors='replace')
    count = lambda marker: len(re.findall(rf'{marker}: house={OWN} rule=turret_drill\b', log))  # noqa: E731
    return {'new': len(new), 'touching': touching, 'standoffs': standoff, 'within8': sum(d <= 8 for d in standoff),
            'damage': delta((OWN, 'R-Turret'), 'damage_value'), 'kills': delta((OWN, 'R-Turret'), 'kills'),
            'ordos_lost': lost[ORDOS], 'enemy_lost': sum(lost.values()),
            'ordered': count('TURRET_FRONT'), 'placed': count('TURRET_FRONT_PLACED'),
            'engaged': count('TURRET_FRONT_ENGAGED'),
            'garrison_rule': any(row['garrisoning_and_capturing'] for row in rows),
            'garrisoned_zones': max(row['garrisoned_zones'] for row in rows),
            'garrisoned_units': max(row['garrisoned_units'] for row in rows),
            'garrison_entries': len(re.findall(r'ZONE_GARRISON: event=entered\b', log))}


def pooled(results, arm):
    """ARM's replicates as one sample: counts summed, every new turret's stand-off, and each replicate's own."""
    reps = [measure(results / f'rep{replicate}', arm) for replicate in range(REPLICATES)]
    total = {key: sum(rep[key] for rep in reps)
             for key in ('new', 'touching', 'within8', 'damage', 'kills', 'ordos_lost', 'enemy_lost', 'ordered',
                         'placed', 'engaged', 'garrisoned_zones', 'garrisoned_units', 'garrison_entries')}
    standoffs = sorted(d for rep in reps for d in rep['standoffs'])
    total.update(reps=reps, garrison_rule=any(rep['garrison_rule'] for rep in reps),
                 touching_pct=100 * total['touching'] // max(1, total['new']),
                 standoff=standoffs[len(standoffs) // 2] if standoffs else None)
    return total


def acceptance(results):
    drill, control = pooled(results, 'drill'), pooled(results, 'control')
    n = REPLICATES
    pairs = lambda key, scale=1: ', '.join(f"{d[key] // scale}/{c[key] // scale}"  # noqa: E731
                                           for d, c in zip(drill['reps'], control['reps']))
    rows = []

    def line(request, measured, ok):
        rows.append((request, measured, 'PASS' if ok else 'FAIL'))

    line('both arms isolate the turret drill: Garrisoning and Capturing off, no occupants or entries',
         '; '.join(f"{name}: rule={int(state['garrison_rule'])}, zones={state['garrisoned_zones']}, "
                   f"occupants={state['garrisoned_units']}, entries={state['garrison_entries']}"
                   for name, state in (('drill', drill), ('control', control))),
         all(not any(state[key] for key in ('garrison_rule', 'garrisoned_zones', 'garrisoned_units', 'garrison_entries'))
             for state in (drill, control)))
    line('the switch fires: drill orders with TurretDrill on in every replicate, none off',
         f"drill {', '.join(str(rep['ordered']) for rep in drill['reps'])} ordered; control {control['ordered']}",
         all(rep['ordered'] > 0 for rep in drill['reps']) and control['ordered'] == 0)
    line('the orders become turrets that fight (placed >= 50% of ordered, engaged >= 80% of placed)',
         f"{drill['placed']} placed, {drill['engaged']} engaged of {drill['ordered']}",
         drill['placed'] * 2 >= drill['ordered'] and drill['engaged'] * 5 >= drill['placed'] * 4)
    line(f"\"build turrets ... as a mass\": >= {MIN_NEW} new turrets standing by minute 95 (his {HIS['new']})",
         f"{drill['new'] / n:.0f} a game ({pairs('new')})", drill['new'] >= MIN_NEW * n)
    line(f"a mass, not a scatter: >= {MIN_TOUCHING}% of them touching another turret (his {HIS['touching']}%)",
         f"{drill['touching_pct']}% (control {control['touching_pct']}%)", drill['touching_pct'] >= MIN_TOUCHING)
    line(f"\"into their base\": median distance to the nearest enemy building {STANDOFF_BAND[0]}-{STANDOFF_BAND[1]} "
         f"tiles (his {HIS['standoff']})", f"{drill['standoff']} (control {control['standoff']})",
         drill['standoff'] is not None and STANDOFF_BAND[0] <= drill['standoff'] <= STANDOFF_BAND[1])
    line(f"... and >= {MIN_WITHIN8} of them within 8 tiles of an enemy building (his {HIS['within8']})",
         f"{drill['within8'] / n:.0f} a game ({pairs('within8')})", drill['within8'] >= MIN_WITHIN8 * n)
    line(f"\"carved a hole\": R-Turret damage value minute 72-95 >= {MIN_DAMAGE // 1000}k (his "
         f"{HIS['damage'] // 1000}k) and above the control",
         f"{drill['damage'] // n // 1000}k a game, {drill['kills']} kills (control {control['damage'] // n // 1000}k; "
         f"{pairs('damage', 1000)})",
         drill['damage'] >= MIN_DAMAGE * n and drill['damage'] > control['damage'])
    line(f"... in the enemy base: Ordos structures lost minute 72-95 >= {MIN_ORDOS_LOST} (his {HIS['ordos_lost']}) "
         f"and above the control", f"{drill['ordos_lost'] / n:.0f} a game (control {control['ordos_lost'] / n:.0f}; "
         f"{pairs('ordos_lost')}); all enemies {drill['enemy_lost'] / n:.0f} (control {control['enemy_lost'] / n:.0f})",
         drill['ordos_lost'] >= MIN_ORDOS_LOST * n and drill['ordos_lost'] > control['ordos_lost'])
    print(f'| request line | measured (drill arm, minute 72 -> 95, {n} RNG replicates pooled; '
          'per replicate drill/control) | result |')
    print('|---|---|---|')
    for request, measured, result in rows:
        print(f'| {request} | {measured} | {result} |')
    return [r for r in rows if r[2] == 'FAIL']


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', default=str(root / 'build-int'))
    parser.add_argument('--results', required=True)
    parser.add_argument('--report', action='store_true', help='Assert on existing --results without playing')
    args = parser.parse_args()
    results = Path(args.results)
    if not args.report:
        shutil.rmtree(results, ignore_errors=True)
        results.mkdir(parents=True)
        options = freeze(results)
        jobs = [(arm, replicate) for replicate in range(REPLICATES) for arm in ARMS]
        with concurrent.futures.ThreadPoolExecutor(len(jobs)) as pool:
            played = list(pool.map(lambda job: play(args, options, *job), jobs))
        for arm, replicate, code in played:
            print(f'arm {arm} replicate {replicate}: save-house-audit rc={code}', flush=True)
        failed = [(arm, replicate) for arm, replicate, code in played if code]
        for arm, replicate in failed:
            print((results / f'rep{replicate}' / (arm + '-audit.log')).read_text()[-4000:])
        if failed:
            print('TURRET_DRILL_ACCEPTANCE: the game did not finish')
            return 1
    failures = acceptance(results)
    print(f'\nTURRET_DRILL_ACCEPTANCE: {len(failures)} failed')
    return 1 if failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
