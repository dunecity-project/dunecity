#!/usr/bin/env python3
"""Expanded ordinary-game OFF/both-ON opening sweep; no controller orders."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def module(name, filename):
    spec = importlib.util.spec_from_file_location(name, Path(__file__).with_name(filename))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


mcv = module('expanded_mcv', 'first-mcv-site-recovery.py')
census, refinery = mcv.census, mcv.refinery
promotion = module('opening_promotion', 'first-opening-promotion.py')
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

STALL_CONTROLS = (
    'data/maps/multiplayer/5P - 128x128 - Ergsun-Sooiny.ini',
    'data/maps/multiplayer/5P - 128x128 - Gridlocked.ini',
)


def roster(row, difficulty, reverse=False):
    if len(row['slots']) == 2 and row['generic']:
        houses = ['atreides', 'harkonnen'] if reverse else ['harkonnen', 'atreides']
    else:
        houses = ['custom' if name == 'corruptique' else name for name in row['slots'] if not name.startswith('player')]
        houses += [name for name in census.HOUSES if name not in houses][:len(row['slots']) - len(houses)]
    assert len(set(houses)) == len(row['slots'])
    return ','.join(f'{house}:{index + 1}:qBot{difficulty.title()}' for index, house in enumerate(houses)), houses


def inventory(group):
    exclusions = []
    if group == 'scenarios':
        return module('opening_campaign_cases', 'first-opening-campaign-cases.py').inventory()
    targeted = group in ('mcv-stall', 'mcv-stall-controls')
    if targeted:
        maps, rejected = census.shipped_maps(2, None)
        wanted = mcv.STALL_STARTS if group == 'mcv-stall' else STALL_CONTROLS
        maps = [row for row in maps if row['path'] in wanted]
        assert {row['path'] for row in maps} == set(wanted), 'Targeted first-MCV map inventory changed'
    else:
        maps, rejected = census.shipped_maps(3, None) if group == 'multiplayer' else census.shipped_maps()
    exclusions += [row for row in rejected if row['reason'] == 'chooser byte rejection']
    cases = []
    tiers = ('easy', 'medium') if group == 'lower' else ('hard', 'brutal')
    for row in maps:
        mirrored = row['generic'] and (group == 'lower' or (group == 'mcv-stall' and len(row['slots']) == 2))
        for difficulty in tiers:
            for reverse in ((False, True) if mirrored else (False,)):
                sides, houses = roster(row, difficulty, reverse)
                case = dict(id=f'{group}/{row["path"]}/{difficulty}/{int(reverse)}', category=group,
                            mod=row['mod'], map=row['path'], difficulty=difficulty,
                            expected_houses=len(row['slots']), houses=houses, map_sha256=row['sha256'],
                            args=['--scenario', '--scenario-sides', sides, '--local-spectator',
                                  '--house', houses[0], '--custom-map', str(ROOT / row['path']),
                                  '--concrete-required'])
                if group == 'mcv-stall':
                    case['target_starts'] = mcv.STALL_STARTS[row['path']]
                cases.append(case)
    if group == 'lower':
        for difficulty in tiers:
            for reverse in (False, True):
                sides, houses = roster(dict(slots=['player1', 'player2'], generic=True), difficulty, reverse)
                cases.append(dict(id=f'lower/ready/{difficulty}/{int(reverse)}', category=group,
                                  mod='vanilla', map='ready', difficulty=difficulty, expected_houses=2, houses=houses,
                                  args=['--scenario', '--scenario-sides', sides, '--local-spectator', '--house', houses[0],
                                        '--skirmish', 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1',
                                        '--concrete-required']))
    return cases, exclusions


def events(game):
    return dict(bridge=game['activations'], mcv=game['site_recovery'])


def activations(case, game):
    return [dict(switch=kind, house=house, start=game['houses'][house]['start'],
                 events=rows, new_start=game['houses'][house]['start'] not in promotion.RESCUED.get(case.get('map'), ()))
            for kind, houses in events(game).items() for house, rows in houses.items()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--group', choices=('multiplayer', 'lower', 'scenarios', 'mcv-stall', 'mcv-stall-controls'), required=True)
    parser.add_argument('--shard', type=int, default=0)
    parser.add_argument('--shards', type=int, default=1)
    args = parser.parse_args()
    if args.shards < 1 or not 0 <= args.shard < args.shards:
        parser.error('Invalid shard')
    targeted = args.group in ('mcv-stall', 'mcv-stall-controls')
    minutes = 10 if targeted else 4
    all_cases, exclusions = inventory(args.group)
    cases = [(number, case) for number, case in enumerate(all_cases) if number % args.shards == args.shard]
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    (output / 'inventory.json').write_text(json.dumps(dict(cases=all_cases, exclusions=exclusions), indent=2) + '\n')
    print('FIRST_OPENING_EXPANDED_INVENTORY:', json.dumps(dict(group=args.group, total_cases=len(all_cases),
          shard=args.shard, shards=args.shards, selected=len(cases), exclusions=exclusions)), flush=True)
    records, errors = [], []
    with scratch_dir('first-opening-expanded') as scratch:
        probe = args.prebuilt_probe
        if probe is None:
            prepare = scratch / 'prepare'
            subprocess.run([sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                            '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                            '--build-only', '--headless-assets'], check=True)
            probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                     else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
        probe = probe.resolve()
        probe_hash = hashlib.sha256(probe.read_bytes()).hexdigest()

        def play(number, case, arm, minutes):
            directory = scratch / f'game-{number:04d}-{arm}-{minutes}'
            driver_log = scratch / f'driver-{number:04d}-{arm}-{minutes}.log'
            command = [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                       '--build-dir', str(args.build_dir), '--prebuilt-probe', str(probe),
                       '--output-dir', str(directory), '--headless-assets', '--seed', '42',
                       '--minutes', str(minutes), '--wall-timeout', '120', '--mod', case['mod'], *case['args']]
            env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
            for key in ('BALANCE_HOUSE_STYLES', 'BALANCE_SCENARIO_STYLE', 'BALANCE_GENOME_PHASE_DIR',
                        'BALANCE_GAME_OPTIONS', 'BALANCE_FIRST_OPENING_REPLAY', 'BALANCE_HELPER_STYLE',
                        'DUNECITY_QUANTBOT_OVERLAY'):
                env.pop(key, None)
            env['BALANCE_FIRST_REFINERY_OBSERVER'] = '1'
            env['BALANCE_SCENARIO_STYLE'] = 'first-opening-both' if arm == 'both' else 'first-opening-off'
            try:
                with driver_log.open('w') as log:
                    subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=150)
                # Scenario summaries contain initially living houses only; the
                # existing opening observer also records registered empty starts.
                game = mcv.read_game(directory, expected_houses=None)
                refinery.assert_switches(game, int(arm == 'both'), int(arm == 'both'))
                game['registered'] = {h: samples[0] for h, samples in game['opening'].items()}
                if case['expected_houses'] is not None:
                    assert len(game['registered']) == case['expected_houses'], 'Declared start did not receive a controller'
                quantbots = {h for h, row in game['houses'].items() if row['players'].startswith('qBot')}
                assert quantbots and quantbots == set(game['configs']), 'A QuantBot house was not measured'
                assert all(game['houses'][h]['players'] == 'qBot' + case['difficulty'].title()
                           for h in quantbots), 'Unexpected QuantBot difficulty'
                assert all('Human' not in row['players'] for row in game['houses'].values()), 'Unexpected human controller'
                if args.group != 'scenarios':
                    assert quantbots == set(game['houses']), 'An occupied map start was not filled by QuantBot'
                    expected_ids = {census.HOUSES.index(name) for name in case['houses']}
                    assert set(game['registered']) == expected_ids, 'Registered map roster changed'
                    assert all(row['bridge'] == row['mcv'] == int(arm == 'both')
                               for row in game['registered'].values()), 'Registered start did not receive both QuantBot switches'
                if case.get('controllers'):
                    expected = {census.HOUSES.index(name): player for name, player in case['controllers'].items()}
                    assert set(game['houses']) <= set(expected), 'Unexpected occupied template house'
                    assert all(row['players'] == expected[h] for h, row in game['houses'].items()), 'Template controllers changed'
                return game
            except Exception:
                destination = output / f'failure-{number:04d}-{arm}-{minutes}'
                destination.mkdir(exist_ok=True)
                for source in (driver_log, directory / 'run.log'):
                    if source.is_file():
                        (destination / source.name).write_bytes(source.read_bytes())
                finish_game(scratch, directory, True)
                raise

        for number, case in cases:
            record = dict(number=number, **case)
            games = []
            failed = True
            try:
                off = play(number, case, 'off', minutes)
                games.append(off)
                both = play(number, case, 'both', minutes)
                games.append(both)
                assert not off['activations'] and not off['site_recovery'], 'Explicit OFF rules activated an opening switch'
                assert off['configs'].keys() == both['configs'].keys()
                assert all(off['configs'][h] != both['configs'][h] for h in off['configs']), 'Both switches not loaded on a house'
                assert off['registered'].keys() == both['registered'].keys()
                observed = activations(case, both)
                record.update(checkpoints=len(off['digests']), digests_equal=off['digests'] == both['digests'],
                              off=mcv.metrics(off), both=mcv.metrics(both), activations=observed,
                              registered_starts=both['registered'],
                              inactive_registered_houses=sorted(set(both['registered']) - set(both['houses'])),
                              verdict='active-observed' if observed else 'inactive-identical')
                if not observed:
                    assert off['digests'] == both['digests'], 'Ordinary game changed without either switch activating'
                if targeted:
                    record.update(minutes=minutes, checkpoint_cycles={
                        arm: [game['digests'][0][0], game['digests'][-1][0]]
                        for arm, game in (('off', off), ('both', both))})
                    for arm, game in (('off', off), ('both', both)):
                        assert game['digests'][0][0] == 0 and game['digests'][-1][0] >= 10 * refinery.CYCLES_PER_MINUTE, 'Targeted arm did not cover ten game minutes'
                        assert all(row['income10'] is not None for row in record[arm]['houses'].values()), 'Missing ten-minute income observation'
                if args.group == 'mcv-stall':
                    starts = case['target_starts']
                    record['targets'] = [
                        dict(house=h, start=row['start'], off=record['off']['houses'][h],
                             both=record['both']['houses'][h],
                             off_at4=off['opening'][h].get(4 * refinery.CYCLES_PER_MINUTE),
                             both_at4=both['opening'][h].get(4 * refinery.CYCLES_PER_MINUTE),
                             events=both['site_recovery'].get(h, []))
                        for h, row in off['houses'].items() if row['start'] in starts]
                    assert len(record['targets']) == len(starts) and {row['start'] for row in record['targets']} == set(starts), 'A targeted failed start was not measured'
                    for target in record['targets']:
                        before, after = target['off'], target['both']
                        assert before['start'] == after['start'], 'Targeted house start changed between arms'
                        assert target['off_at4'] and target['off_at4']['yards'] == 0, 'OFF no longer reproduces the four-minute first-yard stall'
                        assert before['yard_seconds'] is None or before['yard_seconds'] > 240, 'OFF already deployed its first yard by minute four'
                        assert before['refinery_seconds'] is None or before['refinery_seconds'] > 240, 'OFF already completed its first refinery by minute four'
                        assert before['income4'] == 0, 'OFF already had income by minute four'
                        mcv.assert_stalled_recovery(target['events'])
                        actual_yard = (after['yard_x'], after['yard_y'])
                        at4 = target['both_at4']
                        assert at4 and at4['yards'] == 1 and actual_yard == (at4['yard_x'], at4['yard_y']), 'First yard was not observed at the deployed site'
                        recovery = target['events'][-1]
                        assert actual_yard == (recovery['target_x'], recovery['target_y']), 'First yard missed the recovery goal'
                        if case['map'] == mcv.FERRYMAN:
                            assert (actual_yard[0] <= recovery['from_x'] < actual_yard[0] + 2
                                    and actual_yard[1] <= recovery['from_y'] < actual_yard[1] + 2), 'Deploying MCV still excluded its own first-yard footprint'
                        yard_deadline = 60 if case['map'] == mcv.FERRYMAN else 240
                        assert after['yard_seconds'] is not None and after['yard_seconds'] <= yard_deadline, 'ON missed the first-yard deadline'
                        assert after['refinery_seconds'] is not None and after['refinery_seconds'] <= 240, 'ON did not complete its first refinery by minute four'
                        assert after['foundation_degrades'] == 0, 'First refinery was not fully founded'
                        assert after['income4'] > 0, 'ON had no income by minute four'
                        assert after['income10'] > 0, 'ON had no income by minute ten'
                        assert not (before['result'] == 'won' and after['result'] == 'lost'), 'Recovery reversed a previous win'
                    record['verdict'] = 'stalled-rescued'
                elif args.group == 'mcv-stall-controls':
                    assert not observed, 'Healthy opening activated a bridge or first-MCV recovery'
                    assert off['digests'] == both['digests'], 'Healthy opening changed within ten game minutes'
                    record['verdict'] = 'inactive-identical'
                elif any(row['new_start'] for row in observed):
                    long_off = play(number, case, 'off', 10)
                    games.append(long_off)
                    long_both = play(number, case, 'both', 10)
                    games.append(long_both)
                    for short, long in ((off, long_off), (both, long_both)):
                        assert short['digests'] == [sample for sample in long['digests']
                                                    if sample[0] <= 4 * refinery.CYCLES_PER_MINUTE], 'Ten-minute arm changed its four-minute prefix'
                    long_active = activations(case, long_both)
                    a, b = mcv.metrics(long_off), mcv.metrics(long_both)
                    comparison = []
                    for activation in long_active:
                        if not activation['new_start']:
                            continue
                        h = activation['house']
                        before, after = a['houses'][h], b['houses'][h]
                        later_refinery = before['refinery_seconds'] is not None and (
                            after['refinery_seconds'] is None or after['refinery_seconds'] > before['refinery_seconds'])
                        lost_previous_win = before['result'] == 'won' and after['result'] == 'lost'
                        comparison.append(dict(switch=activation['switch'], house=h, start=activation['start'],
                            off=before, both=after,
                            new_yard=before['yard_seconds'] is None and after['yard_seconds'] is not None,
                            new_refinery=before['refinery_seconds'] is None and after['refinery_seconds'] is not None,
                            later_refinery=later_refinery, lost_previous_win=lost_previous_win,
                            outcome_limit='ten game minutes or native game end'))
                    record['ten_minute'] = dict(off=a, both=b, comparisons=comparison,
                                               activations=long_active)
                    assert not any(row['later_refinery'] or row['lost_previous_win'] for row in comparison), 'New activation worsened refinery timing or reversed a win'
                failed = False
            except Exception as error:
                message = f'{type(error).__name__}: {error}'
                record.update(verdict='FAIL', error=message)
                errors.append(dict(number=number, id=case['id'], error=message))
            finally:
                for game in games:
                    finish_game(scratch, Path(game['directory']), failed)
            records.append(record)
            (output / f'case-{number:04d}.json').write_text(json.dumps(record, indent=2) + '\n')
            print('FIRST_OPENING_EXPANDED_CASE:', json.dumps(record, separators=(',', ':')), flush=True)
        report = dict(group=args.group, shard=args.shard, shards=args.shards, total_cases=len(all_cases),
                      seed=42, identity_minutes=minutes, probe_sha256=probe_hash, exclusions=exclusions,
                      records=records, errors=errors)
        (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
        assert not errors, f'{len(errors)} failures; report={output / "report.json"}'
    print(f'FIRST_OPENING_EXPANDED_PASS: group={args.group} cases={len(records)} report={output / "report.json"}', flush=True)


if __name__ == '__main__':
    main()
