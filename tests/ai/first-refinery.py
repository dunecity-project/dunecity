#!/usr/bin/env python3
"""First-income rescue and ordinary-game digest controls, without an agent seat."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
CYCLES_PER_MINUTE = 3750
MAPS = {
    'face': ROOT / 'data/maps/multiplayer/2P - 64x64 - Face Off.ini',
    'twin': ROOT / 'data/maps/singleplayer/2P - 64x64 - Twin Fists.ini',
    'duality': ROOT / 'data/maps/singleplayer/2P - 64x64 - Duality.ini',
    'north-south': ROOT / 'data/maps/singleplayer/2P - 64x64 - North vs. South.ini',
    'canyon': ROOT / 'data/maps/singleplayer/2P - 32x128 - Canyon.ini',
}


def fields(line):
    return dict(re.findall(r'(\w+)=([^\s]+)', line))


def read_result(directory):
    lines = (directory / 'run.log').read_text().splitlines()
    houses, first, income, census, configs = {}, {}, {}, {}, {}
    digests, sites, result = [], [], None
    for line in lines:
        row = fields(line)
        if 'SCENARIO_HOUSE:' in line:
            houses[int(row['house'])] = row
        elif 'FIRST_REFINERY_COMPLETE:' in line:
            first[int(row['house'])] = {k: int(v) for k, v in row.items()}
        elif 'FIRST_REFINERY_INCOME:' in line:
            income.setdefault(int(row['house']), {})[int(row['cycle'])] = int(row['income'])
        elif 'FIRST_REFINERY_CENSUS:' in line:
            census[int(row['house'])] = {k: int(v) for k, v in row.items()}
        elif 'FIRST_REFINERY_SITE:' in line:
            sites.append({k: int(v) for k, v in row.items()})
        elif 'SCENARIO_AI_CONFIG:' in line:
            configs[int(row['house'])] = row['config_hash']
        elif 'PROBE_DIGEST:' in line:
            digests.append((int(row['cycle']), row['digest']))
        elif 'SCENARIO_RESULT:' in line:
            result = row
    assert result and digests and len(houses) == 2, f'Incomplete native result: {directory}'
    activations, placements, rejections = {}, [], []
    for path in (directory / 'profile/ai-decisions').glob('*/events.jsonl'):
        with path.open() as stream:
            for line in stream:
                event = json.loads(line)
                if event['event'] == 'first_refinery_bridge':
                    activations.setdefault(event['house'], []).append(dict(cycle=event['cycle'], **event['data']))
                elif event['event'] == 'placement_result' and event['data'].get('item') in (10, 14, 15):
                    placements.append(dict(cycle=event['cycle'], house=event['house'], **event['data']))
                elif event['event'] == 'construction_rejected':
                    rejections.append(dict(cycle=event['cycle'], house=event['house'], **event['data']))
    return dict(directory=str(directory), houses=houses, first=first, income=income, census=census,
                sites=sites, configs=configs, digests=digests, result=result,
                activations=activations, placements=placements, rejections=rejections)

def retained_metrics(game):
    """Put acceptance evidence in the durable CTest log as well as node-local JSON."""
    winner = int(game['result']['winner_team'])
    houses = {}
    for house, row in game['houses'].items():
        first = game['first'].get(house)
        houses[house] = dict(
            start=row['start'],
            refinery_seconds=None if first is None else first['cycle'] * 0.016,
            foundation_degrades=None if first is None else first['foundation_degrades'],
            income4=game['income'][house].get(4 * CYCLES_PER_MINUTE),
            income10=game['income'][house].get(10 * CYCLES_PER_MINUTE),
            result='time_limit' if winner == 0 else 'won' if winner == int(row['team']) else 'lost',
            end_seconds=float(game['result']['end_s']),
            army_end=int(row['army_value']),
            activations=len(game['activations'].get(house, [])))
    chain = hashlib.sha256(json.dumps(game['digests'], separators=(',', ':')).encode()).hexdigest()
    return dict(houses=houses, digest_chain_sha256=chain)



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--cases', choices=('rescue', 'controls'), required=True)
    parser.add_argument('--maps', nargs='+', choices=(*MAPS, 'ready'),
                        help='Run only these maps from the selected acceptance group')
    parser.add_argument('--prebuilt-probe', type=Path)
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    style = 'first-refinery-bridge'
    probe = args.prebuilt_probe
    if probe is None:
        prepare = run / 'prepare'
        subprocess.run([sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                        '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                        '--build-only', '--headless-assets'], check=True)
        probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                 else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
    probe = probe.resolve()

    def play(case, arm, targets=()):
        map_name, difficulty, reverse = case
        label = f'{map_name}-{difficulty}-' + ('reverse' if reverse else 'normal') + '-' + arm
        directory = run / label
        order = ('atreides', 'harkonnen') if reverse else ('harkonnen', 'atreides')
        roster = ','.join(f'{house}:{i + 1}:qBot{difficulty.title()}' for i, house in enumerate(order))
        command = [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                   '--build-dir', str(args.build_dir), '--prebuilt-probe', str(probe),
                   '--output-dir', str(directory), '--headless-assets', '--scenario',
                   '--scenario-sides', roster, '--local-spectator', '--house', 'harkonnen',
                   '--seed', '42', '--minutes', '30' if map_name == 'duality' or args.cases == 'rescue' else '10',
                   '--concrete-required']
        if map_name == 'ready':
            command += ['--skirmish', 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1']
        else:
            command += ['--custom-map', str(MAPS[map_name])]
        env = dict(os.environ, BALANCE_FIRST_REFINERY_OBSERVER='1')
        env.pop('BALANCE_HOUSE_STYLES', None)
        if targets:
            env['BALANCE_HOUSE_STYLES'] = ','.join(f'{house}={style}' for house in targets)
        with (run / (label + '.log')).open('w') as log:
            subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
        row = read_result(directory)
        row.update(case=case, arm=arm, targets=targets)
        return row

    def compare(case):
        off = play(case, 'off')
        south = next((h for h, row in off['houses'].items() if row['start'] == '31:46'), None)
        north_start = {'face': '38:18', 'twin': '31:18'}.get(case[0])
        targets = ((south,) if args.cases == 'rescue' else
                   (next(h for h, row in off['houses'].items() if row['start'] == north_start),)
                   if north_start and case[1] != 'medium' else tuple(off['houses']))
        on = play(case, 'on', targets)
        for house in targets:
            assert off['configs'][house] != on['configs'][house], 'ON switch was not loaded'
        if args.cases == 'rescue':
            assert south is not None
            assert south not in off['first'] and not off['activations'], 'OFF no longer reproduces the opening stall'
            assert off['income'][south][4 * CYCLES_PER_MINUTE] == 0
            assert off['income'][south][10 * CYCLES_PER_MINUTE] == 0
            assert on['activations'].get(south), 'Rescue never acted'
            assert on['first'][south]['cycle'] <= 4 * CYCLES_PER_MINUTE, 'No first refinery by minute four'
            assert on['first'][south]['foundation_degrades'] == 0, 'Refinery was not fully founded'
            assert on['income'][south][4 * CYCLES_PER_MINUTE] > 0, 'No income by minute four'
            assert on['income'][south][10 * CYCLES_PER_MINUTE] > 0, 'No income by minute ten'
            assert not [r for r in on['rejections'] if r['house'] == south and r.get('reason') == 'foundation_incomplete']
            verdict = 'rescued'
        elif off['digests'] == on['digests']:
            assert not on['activations'], 'Unexpected activation in an unchanged ordinary game'
            verdict = 'byte-identical'
        else:
            # A control map may share the same defect, but unrelated drift is a failure.
            assert on['activations'], 'Ordinary game drifted without a first-income rescue'
            for house in on['activations']:
                assert house not in off['first'] and off['income'][house][4 * CYCLES_PER_MINUTE] == 0
                assert on['first'][house]['cycle'] <= 4 * CYCLES_PER_MINUTE
                assert on['first'][house]['foundation_degrades'] == 0
                assert on['income'][house][4 * CYCLES_PER_MINUTE] > 0
            verdict = 'same-defect-rescued'
        proof = dict(case=case, verdict=verdict, off=off, on=on,
                     digest_checkpoints=len(off['digests']))
        (run / ('-'.join(map(str, case)) + '-proof.json')).write_text(json.dumps(proof, indent=2) + '\n')
        print('FIRST_REFINERY_CASE:', json.dumps(dict(
              case=case, verdict=verdict, off=retained_metrics(off), on=retained_metrics(on),
              bridges=on['activations'], census=off['census'],
              checkpoints=len(off['digests']))), flush=True)
        return proof

    if args.cases == 'rescue':
        cases = [(m, d, r) for m in ('face', 'twin') for d in ('hard', 'brutal') for r in (False, True)]
    else:
        cases = [(m, d, r) for m in ('face', 'twin') for d in ('medium', 'hard', 'brutal') for r in (False, True)]
        cases += [('duality', d, r) for d in ('hard', 'brutal') for r in (False, True)]
        cases += [(m, 'hard', r) for m in ('north-south', 'canyon') for r in (False, True)]
        cases += [('ready', d, r) for d in ('hard', 'brutal') for r in (False, True)]
    if args.maps:
        cases = [case for case in cases if case[0] in args.maps]
        if not cases:
            parser.error('Selected maps have no cases in this acceptance group.')
    with ThreadPoolExecutor(max_workers=2) as pool:
        proofs = list(pool.map(compare, cases))
    report = dict(cases=args.cases, probe=str(probe),
                  probe_sha256=hashlib.sha256(probe.read_bytes()).hexdigest(), comparisons=proofs)
    (run / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'FIRST_REFINERY_PASS: cases={len(proofs)} report={run / "report.json"}', flush=True)


if __name__ == '__main__':
    main()
