#!/usr/bin/env python3
"""Checkpoint continuation, combined-switch openings and shipped-default digest controls."""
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
spec = importlib.util.spec_from_file_location('first_mcv', Path(__file__).with_name('first-mcv-site-recovery.py'))
mcv = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mcv)
census, refinery = mcv.census, mcv.refinery
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

RESCUED = {str(refinery.MAPS[key].relative_to(ROOT)): starts for key, starts in {
    'face': ('31:46',), 'twin': ('31:46',), 'cliffs': ('3:6', '59:6'),
    'broken-mountains': ('50:12',), 'sanctuarys': ('39:6', '22:55')}.items()}
RESCUED[mcv.FERRYMAN] = ('16:114',)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--results', required=True, type=Path)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--cases', required=True, choices=('replay', 'combined', 'default-controls'))
    parser.add_argument('--shard', type=int, default=0)
    parser.add_argument('--shards', type=int, default=1)
    args = parser.parse_args()
    if args.shards < 1 or not 0 <= args.shard < args.shards:
        parser.error('Invalid shard')
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    if args.cases == 'default-controls':
        maps, excluded = [], []
        cases = [(dict(path=setup, mod='vanilla', generic=True), difficulty, reverse)
                 for setup in ('ready', 'fortress') for difficulty in ('hard', 'brutal')
                 for reverse in (False, True)]
    else:
        maps, excluded = census.shipped_maps(maximum_players=None if args.cases == 'replay' else 2)
    if args.cases == 'replay':
        # expanded.py imports RESCUED to identify new starts; do not expand that contract.
        replay_starts = {**RESCUED, **mcv.STALL_STARTS}
        missing = set(replay_starts) - {row['path'] for row in maps}
        assert not missing, f'Replay maps missing from the packaged census: {sorted(missing)}'
        cases = [(row, 'hard', False, start) for row in maps if row['path'] in replay_starts
                 for start in replay_starts[row['path']]]
    elif args.cases == 'combined':
        assert len(maps) == 53, 'Packaged two-player inventory changed; review the control scope'
        cases = [(row, difficulty, reverse) for row in maps for difficulty in ('hard', 'brutal')
                 for reverse in ((False, True) if row['generic'] else (False,))]
        cases += [(dict(path='ready', mod='vanilla', generic=True), difficulty, reverse)
                  for difficulty in ('hard', 'brutal') for reverse in (False, True)]
    cases = [(number, case) for number, case in enumerate(cases) if number % args.shards == args.shard]
    records, errors = [], []
    with scratch_dir('first-opening-promotion') as scratch:
        probe = args.prebuilt_probe
        if probe is None:
            prepare = scratch / 'prepare'
            subprocess.run([sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                            '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                            '--build-only', '--headless-assets'], check=True)
            probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                     else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
        probe = probe.resolve()
        binary_hash = hashlib.sha256(probe.read_bytes()).hexdigest()

        def play(number, case, arm, replay_house=None):
            row, difficulty, reverse = case[:3]
            directory = scratch / f'game-{number:04d}-{arm}'
            driver_log = scratch / f'driver-{number:04d}-{arm}.log'
            slots = row.get('slots', ('player1', 'player2'))
            if len(slots) == 2 and row['generic']:
                order = ['atreides', 'harkonnen'] if reverse else ['harkonnen', 'atreides']
            else:
                # The expanded census convention: retain named houses, then fill generic slots.
                order = ['custom' if name == 'corruptique' else name for name in slots
                         if not name.startswith('player')]
                order += [name for name in census.HOUSES if name not in order][:len(slots) - len(order)]
            assert len(set(order)) == len(slots), 'Authored slots did not receive distinct houses'
            roster = ','.join(f'{house}:{i + 1}:qBot{difficulty.title()}' for i, house in enumerate(order))
            command = [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                       '--build-dir', str(args.build_dir), '--prebuilt-probe', str(probe),
                       '--output-dir', str(directory), '--headless-assets', '--scenario',
                       '--scenario-sides', roster, '--local-spectator', '--house', order[0],
                       '--seed', '42', '--minutes', '4', '--wall-timeout', '90',
                       '--mod', row['mod'], '--concrete-required']
            if row['path'] in ('ready', 'fortress'):
                base = 'medium' if row['path'] == 'ready' else 'fortress'
                command += ['--skirmish', f'size=64,base={base},army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1']
            else:
                command += ['--custom-map', str(ROOT / row['path'])]
            env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
            for key in ('BALANCE_HOUSE_STYLES', 'BALANCE_SCENARIO_STYLE', 'BALANCE_GENOME_PHASE_DIR',
                        'BALANCE_GAME_OPTIONS', 'BALANCE_FIRST_OPENING_REPLAY', 'BALANCE_HELPER_STYLE',
                        'DUNECITY_QUANTBOT_OVERLAY'):
                env.pop(key, None)
            env['BALANCE_FIRST_REFINERY_OBSERVER'] = '1'
            if arm == 'off':
                env['BALANCE_SCENARIO_STYLE'] = 'first-opening-off'
            elif arm != 'default':
                style = {'both': 'first-opening-both', 'bridge': 'first-refinery-bridge',
                         'mcv': 'first-mcv-site-recovery'}[arm]
                if replay_house is None:
                    env['BALANCE_SCENARIO_STYLE'] = style
                else:
                    # Unlike research styles, real profile rules are captured in the save's revision.
                    config = census.configparser.ConfigParser(strict=False, interpolation=None)
                    config.optionxform = str
                    config.read(ROOT / 'config/QuantBot Config.ini.default')
                    config.set('Force Concentration', 'FirstRefineryBridge', '1' if arm == 'bridge' else '0')
                    config.set('Force Concentration', 'FirstMcvSiteRecovery', '1' if arm == 'mcv' else '0')
                    config_path = scratch / f'replay-config-{number:04d}.ini'
                    with config_path.open('w') as stream:
                        config.write(stream)
                    command += ['--vanilla-quantbot-config', str(config_path)]
                    env['BALANCE_FIRST_OPENING_REPLAY'] = str(replay_house)
            failed = True
            try:
                with driver_log.open('w') as log:
                    subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
                if replay_house is not None:
                    text = (directory / 'run.log').read_text()
                    markers = [line.split('FIRST_OPENING_REPLAY_', 1)[1] for line in text.splitlines()
                               if 'FIRST_OPENING_REPLAY_' in line]
                    assert any(line.startswith('RESULT:') and refinery.fields(line).get('result') == 'pass'
                               for line in markers), 'Missing native replay PASS'
                    digests = [line for line in markers if line.startswith('DIGEST:')]
                    (output / f'replay-digests-{number:04d}.json').write_text(json.dumps(digests) + '\n')
                    result = dict(directory=str(directory),
                                  markers=[line for line in markers if not line.startswith('DIGEST:')],
                                  phases=[refinery.fields(line)['moment'] for line in markers
                                          if line.startswith('SAVE:')],
                                  digest_samples=len(digests),
                                  digest_chain_sha256=hashlib.sha256('\n'.join(digests).encode()).hexdigest())
                else:
                    result = mcv.read_game(directory, expected_houses=None if args.cases == 'replay' else 2)
                    expected_ids = {census.HOUSES.index(name) for name in order}
                    assert set(result['opening']) == expected_ids, 'Declared start did not receive its controller'
                    assert set(result['houses']) == set(result['configs']), 'An occupied QuantBot house was not measured'
                    assert all(house['players'] == 'qBot' + difficulty.title() for house in result['houses'].values())
                    bridge, recovery = {'off': (0, 0), 'both': (1, 1), 'bridge': (1, 0),
                                        'mcv': (0, 1), 'default': (1, 0)}[arm]
                    refinery.assert_switches(result, bridge, recovery)
                failed = False
                return result
            finally:
                if failed:
                    # Preserve durable diagnostics before managed scratch retention.
                    destination = output / f'failure-{number:04d}-{arm}'
                    destination.mkdir(exist_ok=True)
                    for source in (driver_log, directory / 'run.log'):
                        if source.is_file():
                            (destination / source.name).write_bytes(source.read_bytes())
                    for index, source in enumerate((directory / 'profile/ai-decisions').glob('*/events.jsonl')):
                        (destination / f'events-{index}.jsonl').write_bytes(source.read_bytes())
                    finish_game(scratch, directory, True)
                else:
                    driver_log.unlink(missing_ok=True)

        for number, case in cases:
            games = []
            failed = True
            row, difficulty, reverse = case[:3]
            record = dict(number=number, map=row['path'], difficulty=difficulty, reverse=reverse)
            try:
                if args.cases == 'replay':
                    # Anchor/house identity is measured in an ordinary baseline, not assumed from INI slot order.
                    baseline = play(number, case, 'off')
                    games.append(baseline)
                    start = case[3]
                    house = next(h for h, state in baseline['houses'].items() if state['start'] == start)
                    arm = 'mcv' if row['path'] in mcv.STALL_STARTS else 'bridge'
                    resumed = play(number, case, arm, house)
                    games.append(resumed)
                    record.update(start=start, house=house, switch=arm, replay=resumed['markers'], phases=resumed['phases'],
                                  digest_samples=resumed['digest_samples'],
                                  digest_chain_sha256=resumed['digest_chain_sha256'], verdict='PASS')
                elif args.cases == 'default-controls':
                    off = play(number, case, 'off')
                    games.append(off)
                    default = play(number, case, 'default')
                    games.append(default)
                    record.update(off=mcv.metrics(off), default=mcv.metrics(default),
                                  checkpoints=len(off['digests']), digests_equal=off['digests'] == default['digests'],
                                  events={arm: dict(bridge=game['activations'], mcv=game['site_recovery'])
                                          for arm, game in (('off', off), ('default', default))})
                    assert off['configs'].keys() == default['configs'].keys(), 'Occupied QuantBot houses changed'
                    assert all(off['configs'][h] != default['configs'][h] for h in off['configs']), 'Default bridge switch was not loaded'
                    for game in (off, default):
                        assert game['digests'][0][0] == 0 and game['digests'][-1][0] == 4 * refinery.CYCLES_PER_MINUTE, 'Default control did not cover four game minutes'
                        assert not game['activations'] and not game['site_recovery'], 'Ready-base control activated an opening rescue'
                        assert set(game['first']) == set(game['configs']) and all(
                            first['cycle'] == 0 for first in game['first'].values()), 'Generated control did not start with ready refineries'
                    assert off['digests'] == default['digests'], 'Shipped defaults changed the complete ready-base native digest series'
                    record['verdict'] = 'inactive-identical'
                else:
                    off, both = play(number, case, 'off'), play(number, case, 'both')
                    games.extend((off, both))
                    assert off['configs'].keys() == both['configs'].keys()
                    assert all(off['configs'][h] != both['configs'][h] for h in off['configs']), 'Both switches not loaded'
                    assert not off['activations'] and not off['site_recovery']
                    events = dict(bridge=both['activations'], mcv=both['site_recovery'])
                    active_kinds = [kind for kind, by_house in events.items() if by_house]
                    record.update(off=mcv.metrics(off), both=mcv.metrics(both), events=events,
                                  checkpoints=len(off['digests']), digests_equal=off['digests'] == both['digests'])
                    if not active_kinds:
                        assert off['digests'] == both['digests'], 'World changed without either opening switch activating'
                        record['verdict'] = 'inactive-identical'
                    else:
                        assert len(active_kinds) == 1, 'Both behaviors activated in one game; investigate interaction'
                        single = play(number, case, active_kinds[0])
                        games.append(single)
                        record.update(single=mcv.metrics(single), single_digests_equal=single['digests'] == both['digests'])
                        assert single['digests'] == both['digests'], 'Combined switches diverged from relevant single switch'
                        assert both['activations'] == single['activations'] and both['site_recovery'] == single['site_recovery']
                        assert both['first'] == single['first'], 'Refinery completion changed with combined switches'
                        for kind in active_kinds:
                            for house in events[kind]:
                                assert house in both['first'], 'Activated opening did not reach a refinery'
                                assert both['first'][house]['cycle'] <= 4 * refinery.CYCLES_PER_MINUTE
                                assert both['first'][house]['foundation_degrades'] == 0
                                assert both['income'][house][4 * refinery.CYCLES_PER_MINUTE] > 0
                        record['verdict'] = 'active-single-identical'
                    expected = set(RESCUED.get(row['path'], ()))
                    observed = {both['houses'][h]['start'] for kind in active_kinds for h in events[kind]}
                    assert expected == observed, 'Opening activation starts changed from the rescued control set'
                    record['rescued'] = [dict(start=state['start'], house=h,
                                             yard_seconds=record['both']['houses'][h]['yard_seconds'],
                                             refinery_seconds=record['both']['houses'][h]['refinery_seconds'])
                                         for h, state in both['houses'].items() if state['start'] in expected]
                failed = False
            except Exception as error:
                record.update(verdict='FAIL', error=repr(error))
                errors.append(record)
            finally:
                for game in games:
                    finish_game(scratch, Path(game['directory']), failed)
            records.append(record)
            (output / f'case-{number:04d}.json').write_text(json.dumps(record, indent=2) + '\n')
            print('FIRST_OPENING_PROMOTION_CASE:', json.dumps(record, separators=(',', ':')), flush=True)
        report = dict(cases=args.cases, shard=args.shard, shards=args.shards, seed=42, minutes=4,
                      maps=len(maps), excluded=excluded, probe_sha256=binary_hash, records=records, errors=errors)
        (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
        assert not errors, f'{len(errors)} failures; report={output / "report.json"}'
    print(f'FIRST_OPENING_PROMOTION_PASS: cases={len(records)} report={output / "report.json"}', flush=True)


if __name__ == '__main__':
    main()
