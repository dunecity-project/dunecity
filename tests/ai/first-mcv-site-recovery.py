#!/usr/bin/env python3
"""Ordinary-game first-MCV recovery acceptance and complete two-player digest controls."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('opening_census', Path(__file__).with_name('opening-census.py'))
census = importlib.util.module_from_spec(spec)
spec.loader.exec_module(census)
refinery = census.refinery
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402


FERRYMAN = 'data/maps/multiplayer/2P - 128x128 - 1v1 - Sihaya-Ferryman.ini'
STALL_STARTS = {
    FERRYMAN: ('16:114',),
    'data/maps/multiplayer/4P - 128x64 - 2v2 - Sihaya-Toto.ini': ('29:47', '98:16'),
    'data/maps/multiplayer/2P - 51x128 - 2v2 - Sihaya-Adreena.ini': ('40:9',),
    'data/maps/multiplayer/3P - 128x128 - FFA - Ergsun-Fwiffo.ini': ('8:4',),
    'data/maps/multiplayer/4P - 128x128 - Ergsun-Odenkirk.ini': ('22:12',),
    'data/maps/multiplayer/4P - 128x128 - Sihaya-Bowie.ini': ('27:18', '27:109'),
}


def read_game(directory, expected_houses=2):
    game = refinery.read_result(directory, expected_houses)
    states, _, _ = census.opening_states(directory)
    game.update(opening=states, site_recovery={}, deployments={})
    for path in (directory / 'profile/ai-decisions').glob('*/events.jsonl'):
        with path.open() as stream:
            for line in stream:
                event = json.loads(line)
                if event['event'] == 'first_mcv_site_recovery':
                    game['site_recovery'].setdefault(event['house'], []).append(dict(cycle=event['cycle'], **event['data']))
                elif event['event'] == 'mcv_deployment' and event['data']['deployed']:
                    game['deployments'].setdefault(event['house'], []).append(dict(cycle=event['cycle'], **event['data']))
    return game


def metrics(game):
    result = refinery.retained_metrics(game)
    for house, row in result['houses'].items():
        initial = game['opening'][house][0]
        deployed = game['deployments'].get(house)
        row['yard_seconds'] = 0 if initial['yards'] else deployed[0]['cycle'] * 0.016 if deployed else None
        site = ((initial['yard_x'], initial['yard_y']) if initial['yards']
                else (deployed[0]['x'], deployed[0]['y']) if deployed else (None, None))
        row.update(yard_x=site[0], yard_y=site[1])
        at4 = game['opening'][house].get(4 * refinery.CYCLES_PER_MINUTE)
        if not initial['yards'] and deployed and at4 and at4['yards'] == 1:
            assert site == (at4['yard_x'], at4['yard_y']), 'Deployed first-yard site differs from the observed yard'
        row['activations'] = len(game['site_recovery'].get(house, []))
    return result


def assert_stalled_recovery(rows):
    assert rows, 'No blocked-site recovery occurred'
    for event in rows:
        assert event['result'] == 'stalled_own_origin', 'Recovery did not retarget an actually stalled own-unit origin'
        assert event['failed_paths'] >= 2, 'Recovery acted before two failed native route queries'
        assert max(abs(event['from_x'] - event['x']), abs(event['from_y'] - event['y'])) == 1, 'MCV was not adjacent to the blocked origin'
        assert (event['target_x'], event['target_y']) != (event['x'], event['y']), 'Recovery did not change the blocked goal'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--cases', choices=('rescue', 'controls'), required=True)
    parser.add_argument('--shard', type=int, default=0)
    parser.add_argument('--shards', type=int, default=1)
    args = parser.parse_args()
    if args.shards < 1 or not 0 <= args.shard < args.shards:
        parser.error('--shard must be within --shards.')
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    maps, _ = census.shipped_maps()
    if args.cases == 'rescue':
        maps = [row for row in maps if row['path'] == FERRYMAN]
    cases = [(row, difficulty, reverse) for row in maps for difficulty in ('hard', 'brutal')
             for reverse in ((False, True) if row['generic'] else (False,))]
    if args.cases == 'controls':
        cases += [(dict(path='ready', mod='vanilla', generic=True), difficulty, reverse)
                  for difficulty in ('hard', 'brutal') for reverse in (False, True)]
    cases = [(number, case) for number, case in enumerate(cases) if number % args.shards == args.shard]
    with scratch_dir('first-mcv-site-recovery') as scratch:
        probe = args.prebuilt_probe
        if probe is None:
            prepare = scratch / 'prepare'
            subprocess.run([sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                            '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                            '--build-only', '--headless-assets'], check=True)
            probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                     else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
        probe = probe.resolve()

        def play(number, case, arm, targets=()):
            map_row, difficulty, reverse = case
            directory = scratch / f'game-{number:04d}-{arm}'
            driver_log = scratch / f'driver-{number:04d}-{arm}.log'
            order = (('atreides', 'harkonnen') if reverse else ('harkonnen', 'atreides')) if map_row['generic'] else map_row['slots']
            roster = ','.join(f'{house}:{i + 1}:qBot{difficulty.title()}' for i, house in enumerate(order))
            command = [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                       '--build-dir', str(args.build_dir), '--prebuilt-probe', str(probe),
                       '--output-dir', str(directory), '--headless-assets', '--scenario',
                       '--scenario-sides', roster, '--local-spectator', '--house', order[0],
                       '--seed', '42', '--minutes', '30' if args.cases == 'rescue' else '4',
                       '--wall-timeout', '120', '--mod', map_row['mod'], '--concrete-required']
            if map_row['path'] == 'ready':
                command += ['--skirmish', 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1']
            else:
                command += ['--custom-map', str(ROOT / map_row['path'])]
            env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
            for key in ('BALANCE_HOUSE_STYLES', 'BALANCE_SCENARIO_STYLE', 'BALANCE_GENOME_PHASE_DIR',
                        'BALANCE_GAME_OPTIONS', 'BALANCE_FIRST_OPENING_REPLAY', 'BALANCE_HELPER_STYLE',
                        'DUNECITY_QUANTBOT_OVERLAY'):
                env.pop(key, None)
            env['BALANCE_FIRST_REFINERY_OBSERVER'] = '1'
            env['BALANCE_SCENARIO_STYLE'] = 'first-opening-off'
            if targets:
                env['BALANCE_HOUSE_STYLES'] = ','.join(f'{house}=first-mcv-site-recovery' for house in targets)
            failed = True
            try:
                with driver_log.open('w') as log:
                    subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=150)
                game = read_game(directory)
                refinery.assert_switches(game, 0, 1, targets)
                assert not game['activations'], 'MCV-only arm activated the refinery bridge'
                assert all(row['players'] == 'qBot' + difficulty.title() for row in game['houses'].values())
                failed = False
                return game
            finally:
                if failed:
                    finish_game(scratch, directory, True)
                else:
                    driver_log.unlink(missing_ok=True)

        def compare(number_case):
            number, case = number_case
            map_row, difficulty, reverse = case
            games = []
            failed = True
            try:
                off = play(number, case, 'off')
                games.append(off)
                if map_row['path'] == FERRYMAN:
                    coordinate = '16:114' if args.cases == 'rescue' else '111:114'
                    targets = (next(house for house, row in off['houses'].items() if row['start'] == coordinate),)
                else:
                    targets = tuple(off['houses'])
                on = play(number, case, 'on', targets)
                games.append(on)
                assert off['configs'].keys() == on['configs'].keys(), 'Occupied QuantBot houses changed'
                assert all(off['configs'][h] == on['configs'][h] for h in off['configs'] if h not in targets), 'Untargeted house configuration changed'
                assert not off['site_recovery'], 'Explicit OFF recovery unexpectedly activated'
                assert set(on['site_recovery']) <= set(targets), 'Untargeted house recovered its MCV site'
                record = dict(number=number, map=map_row['path'], difficulty=difficulty, reverse=reverse,
                              targets=targets, checkpoints=len(off['digests']), off=metrics(off), on=metrics(on),
                              site_recovery=on['site_recovery'], deployments=on['deployments'])
                print('FIRST_MCV_RECOVERY_OBSERVED:', json.dumps(record), flush=True)
                for house in targets:
                    assert off['configs'][house] != on['configs'][house], 'Recovery switch was not loaded'
                if args.cases == 'rescue':
                    house = targets[0]
                    assert off['opening'][house][4 * refinery.CYCLES_PER_MINUTE]['yards'] == 0, 'OFF no longer has the first-yard opening deadlock'
                    assert off['income'][house][4 * refinery.CYCLES_PER_MINUTE] == 0
                    assert off['income'][house][10 * refinery.CYCLES_PER_MINUTE] == 0
                    assert_stalled_recovery(on['site_recovery'].get(house))
                    assert on['deployments'][house][0]['cycle'] <= refinery.CYCLES_PER_MINUTE, 'No first yard by minute one'
                    assert on['first'][house]['cycle'] <= 4 * refinery.CYCLES_PER_MINUTE, 'No first refinery by minute four'
                    assert on['first'][house]['foundation_degrades'] == 0, 'First refinery was not fully founded'
                    assert on['income'][house][4 * refinery.CYCLES_PER_MINUTE] > 0
                    if float(on['result']['end_s']) >= 600:
                        assert on['income'][house][10 * refinery.CYCLES_PER_MINUTE] > 0
                    record['verdict'] = 'rescued'
                else:
                    assert off['digests'] == on['digests'], f'Unrelated ordinary game changed: {map_row["path"]}, {difficulty}, {reverse}'
                    assert not on['site_recovery'], 'Recovery acted outside the observed first-MCV defect'
                    record['verdict'] = 'byte-identical'
                (output / f'case-{number:04d}.json').write_text(json.dumps(record, indent=2) + '\n')
                print('FIRST_MCV_RECOVERY_CASE:', json.dumps(record), flush=True)
                failed = False
                return record
            finally:
                for game in games:
                    finish_game(scratch, game['directory'], failed)

        with ThreadPoolExecutor(max_workers=2) as pool:
            records = list(pool.map(compare, cases))
        report = dict(cases=args.cases, shard=args.shard, shards=args.shards, records=records)
        (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'FIRST_MCV_RECOVERY_PASS: pairs={len(records)} report={output / "report.json"}', flush=True)


if __name__ == '__main__':
    main()
