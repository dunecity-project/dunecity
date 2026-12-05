#!/usr/bin/env python3
"""Read-only first-income census of every packaged, actual two-player authored map.

Four ordinary game minutes, Hard and Brutal, both house assignments where the map
has generic slots. No agent seat, injected orders, modified maps or winner assertions.
A completed audit may find bad openings; its PASS means every native case was observed.
With --accept-defaults, require refineries and income by minute four at every start.
Bridge-built refineries must be fully founded. Ordinary degrading foundations are
recorded, with pre-existing gaps named rather than silently passed.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import configparser
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('first_refinery', Path(__file__).with_name('first-refinery.py'))
refinery = importlib.util.module_from_spec(spec)
spec.loader.exec_module(refinery)
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

HOUSES = ('harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar', 'mercenary',
          'neutral', 'rebels', 'custom', 'wildspade', 'kleshmersh', 'tharpique')
CITY_BUILDINGS = {'residential zone', 'zone residential', 'commercial zone', 'zone commercial',
                  'industrial zone', 'zone industrial', 'road', 'power line', 'powerline',
                  'nuclear', 'nuclear plant', 'police station', 'police', 'stadium', 'airport'}
MINUTE_FOUR = 4 * refinery.CYCLES_PER_MINUTE
KNOWN_FOUNDATION_GAPS = {
    ('data/maps/multiplayer/2P - 51x31 - 1v1 - Ergsun-Poke.ini', 'player1'):
        'ergsun_player1_degrading_refinery',
}


def ini_file(path):
    # Match the native runner's treatment of legacy INI junk, not a stricter new parser.
    lines = path.read_text(encoding='utf-8', errors='replace').splitlines()
    ini = configparser.ConfigParser(strict=False, interpolation=None)
    ini.read_string('\n'.join(line for line in lines if line.replace('\t', ' ').isprintable()
                             and (line.strip().startswith(('[', ';', '#')) or '=' in line or not line.strip())))
    return {section.lower(): dict(ini[section]) for section in ini.sections()}


def shipped_maps(minimum_players=2, maximum_players=2):
    """The two packaged chooser roots; count slots as MapMetadata::countPlayers does."""
    maps, excluded = [], []
    for directory in ('singleplayer', 'multiplayer'):
        for path in sorted((ROOT / 'data/maps' / directory).glob('*.ini')):
            if path.name.endswith('.workshop.ini'):
                continue
            raw = path.read_bytes()
            if len(raw) > 1024 * 1024 or b'\0' in raw:
                excluded.append(dict(path=str(path.relative_to(ROOT)), reason='chooser byte rejection'))
                continue
            ini = ini_file(path)
            slots = [name for name in HOUSES if name in ini]
            if 'custom' not in ini and 'corruptique' in ini:
                slots.append('corruptique')
            slots += [f'player{i}' for i in range(1, 13) if f'player{i}' in ini]
            if len(slots) < minimum_players or (maximum_players is not None and len(slots) > maximum_players):
                if path.name.startswith('2P'):
                    excluded.append(dict(path=str(path.relative_to(ROOT)), reason='actual slot count', slots=slots))
                continue
            width, height = (int(ini['map'][key]) for key in ('sizex', 'sizey'))
            anchors = {slot: [] for slot in slots}
            buildings = set()
            for section, wanted in (('structures', 'const yard'), ('units', 'mcv')):
                for value in ini.get(section, {}).values():
                    fields = [field.strip().lower() for field in value.split(',')]
                    if len(fields) < 4:
                        continue
                    if section == 'structures':
                        buildings.add(fields[1])
                    if fields[0] in anchors and fields[1] == wanted:
                        position = int(fields[3])
                        anchors[fields[0]].append([position % width, position // width])
            mod = 'dunecity' if buildings & CITY_BUILDINGS else 'vanilla'
            sidecar = Path(str(path) + '.workshop.ini')
            if sidecar.is_file():
                dependency = ini_file(sidecar).get('workshop', {}).get('mod', mod).strip('"\'')
                mod = {'vanilla': 'vanilla', 'dunecity': 'dunecity'}.get(dependency.lower(), dependency)
            maps.append(dict(path=str(path.relative_to(ROOT)), sha256=hashlib.sha256(raw).hexdigest(),
                             slots=slots, anchors=anchors, width=width, height=height, mod=mod,
                             tech=ini.get('basic', {}).get('techlevel'),
                             credits={slot: ini[slot].get('credits') for slot in slots},
                             generic=all(slot.startswith('player') for slot in slots)))
    return maps, excluded


def opening_states(directory):
    states, mcvs, blockers = {}, [], []
    for line in (directory / 'run.log').read_text(errors='replace').splitlines():
        if 'FIRST_REFINERY_OPENING:' in line:
            row = {key: int(value) for key, value in refinery.fields(line).items()}
            states.setdefault(row['house'], {})[row['cycle']] = row
        elif 'FIRST_REFINERY_MCV:' in line:
            mcvs.append({key: int(value) for key, value in refinery.fields(line).items()})
        elif 'FIRST_REFINERY_MCV_BLOCKER:' in line:
            blockers.append({key: int(value) for key, value in refinery.fields(line).items()})
    return states, mcvs, blockers


def default_failures(houses):
    failures = []
    for house in houses:
        first, reasons = house['first'], []
        if first is None:
            reasons.append('no_first_refinery_by4')
        else:
            if first['cycle'] > MINUTE_FOUR:
                reasons.append('first_refinery_after_minute_four')
            if house['bridge_activations'] and first['foundation_degrades']:
                reasons.append('bridge_refinery_foundation_degrades')
        if house['income4'] is None or house['income4'] <= 0:
            reasons.append('no_income_by4')
        if reasons:
            failures.append(dict(house=house['house'], slot=house['slot'], reasons=reasons))
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--maps', nargs='+', help='Optional case-insensitive filename fragments for a focused diagnosis')
    parser.add_argument('--seeds', nargs='+', type=int, default=[42])
    parser.add_argument('--shard', type=int, default=0)
    parser.add_argument('--shards', type=int, default=1)
    parser.add_argument('--accept-defaults', action='store_true',
                        help='Require shipped Bridge=1/MCV=1 openings on every actual two-player map')
    args = parser.parse_args()
    if args.shards < 1 or not 0 <= args.shard < args.shards:
        parser.error('Invalid shard')
    if args.accept_defaults and args.maps:
        parser.error('--accept-defaults requires the complete shipped map census, without --maps.')
    defaults = ini_file(ROOT / 'config/QuantBot Config.ini.default')['force concentration']
    switches = (1, 1) if args.accept_defaults else (
        int(defaults['firstrefinerybridge']), int(defaults['firstmcvsiterecovery']))
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    maps, excluded = shipped_maps()
    selected = [row for row in maps if not args.maps or any(fragment.lower() in row['path'].lower() for fragment in args.maps)]
    if not selected:
        parser.error('No shipped two-player map matches the requested fragments.')
    (output / 'inventory.json').write_text(json.dumps(dict(maps=maps, excluded=excluded), indent=2) + '\n')
    all_cases = [(row, difficulty, reverse, seed) for row in selected for difficulty in ('hard', 'brutal')
                 for reverse in ((False, True) if row['generic'] else (False,)) for seed in args.seeds]
    cases = [(number, case) for number, case in enumerate(all_cases) if number % args.shards == args.shard]
    if not cases:
        parser.error('Selected shard has no native cases.')
    with scratch_dir('opening-census') as scratch:
        probe = args.prebuilt_probe
        if probe is None:
            prepare = scratch / 'prepare'
            subprocess.run([sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                            '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                            '--build-only', '--headless-assets'], check=True)
            probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                     else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
        probe = probe.resolve()
        binary_hash = hashlib.sha256()
        with probe.open('rb') as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b''):
                binary_hash.update(chunk)

        def play(number_case):
            number, (map_row, difficulty, reverse, seed) = number_case
            started = time.monotonic()
            directory = scratch / f'game-{number:04d}'
            driver_log = scratch / f'driver-{number:04d}.log'
            order = (('atreides', 'harkonnen') if reverse else ('harkonnen', 'atreides')) if map_row['generic'] else map_row['slots']
            roster = ','.join(f'{house}:{i + 1}:qBot{difficulty.title()}' for i, house in enumerate(order))
            ferryman = 'sihaya-ferryman' in map_row['path'].lower()
            command = [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                       '--build-dir', str(args.build_dir), '--prebuilt-probe', str(probe),
                       '--output-dir', str(directory), '--headless-assets', '--scenario',
                       '--scenario-sides', roster, '--local-spectator', '--house', order[0],
                       '--seed', str(seed), '--minutes', '4', '--wall-timeout', '90',
                       '--mod', map_row['mod'], '--custom-map', str(ROOT / map_row['path']), '--concrete-required']
            if not ferryman and not args.accept_defaults:
                command.append('--no-ai-telemetry')
            env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
            for key in ('BALANCE_HOUSE_STYLES', 'BALANCE_SCENARIO_STYLE', 'BALANCE_GENOME_PHASE_DIR',
                        'BALANCE_GAME_OPTIONS', 'BALANCE_FIRST_OPENING_REPLAY', 'BALANCE_HELPER_STYLE',
                        'DUNECITY_QUANTBOT_OVERLAY'):
                env.pop(key, None)
            env['BALANCE_FIRST_REFINERY_OBSERVER'] = '1'
            if ferryman:
                env['BALANCE_FIRST_REFINERY_MCV_AUDIT'] = '1'
                env['DUNECITY_TEST_ECONOMY_LOG'] = '1'
            failed = True
            try:
                with driver_log.open('w') as log:
                    subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
                game = refinery.read_result(directory)
                refinery.assert_switches(game, *switches)
                states, mcvs, blockers = opening_states(directory)
                houses = []
                for house, summary in game['houses'].items():
                    assert summary['players'] == 'qBot' + difficulty.title(), 'Not an ordinary all-AI game'
                    initial = states[house][0]
                    anchor = [initial['yard_x'], initial['yard_y']] if initial['yards'] else [initial['mcv_x'], initial['mcv_y']]
                    slot = next(slot for slot, anchors in map_row['anchors'].items() if anchor in anchors)
                    first = game['first'].get(house)
                    houses.append(dict(house=house, slot=slot, start=anchor, difficulty=difficulty,
                                       refinery_seconds=None if first is None else first['cycle'] * 0.016,
                                       income4=game['income'][house].get(MINUTE_FOUR),
                                       first=first, initial=initial, at4=states[house].get(MINUTE_FOUR),
                                       bridge_activations=game['activations'].get(house, ()),
                                       degrading_foundation=None if first is None else bool(first['foundation_degrades']),
                                       known_gap=KNOWN_FOUNDATION_GAPS.get((map_row['path'], slot))
                                       if first and first['foundation_degrades'] else None,
                                       end=summary, result=game['result']))
                assert len(houses) == 2 and len({house['slot'] for house in houses}) == 2
                record = dict(number=number, map=map_row['path'], map_sha256=map_row['sha256'], mod=map_row['mod'],
                              difficulty=difficulty, reverse=reverse, seed=seed, houses=houses,
                              wall_seconds=round(time.monotonic() - started, 3),
                              digest_chain_sha256=hashlib.sha256(json.dumps(game['digests'], separators=(',', ':')).encode()).hexdigest())
                if args.accept_defaults:
                    record['acceptance_failures'] = default_failures(houses)
                if ferryman:
                    events = []
                    for path in (directory / 'profile/ai-decisions').glob('*/events.jsonl'):
                        with path.open() as stream:
                            for line in stream:
                                event = json.loads(line)
                                if event['event'] in ('first_refinery_bridge', 'first_mcv_site_recovery',
                                                      'mcv_opening_shore', 'mcv_deployment', 'construction_selection',
                                                      'construction_rejected', 'capital_order_blocked', 'production_order',
                                                      'placement_request', 'placement_result', 'placement_deferred'):
                                    events.append(event)
                    record.update(mcv_samples=mcvs, blocker_samples=blockers, decision_events=events)
                (output / f'case-{number:04d}.json').write_text(json.dumps(record, indent=2) + '\n')
                print('OPENING_CENSUS_CASE:', json.dumps(record), flush=True)
                failed = bool(record.get('acceptance_failures'))
                return record
            except Exception as error:
                record = dict(number=number, map=map_row['path'], difficulty=difficulty, reverse=reverse, seed=seed,
                              error=f'{type(error).__name__}: {error}')
                print('OPENING_CENSUS_ERROR:', json.dumps(record), flush=True)
                return record
            finally:
                finish_game(scratch, directory, failed)
                if not failed:
                    driver_log.unlink(missing_ok=True)

        with ThreadPoolExecutor(max_workers=2) as pool:
            records = list(pool.map(play, cases))
        errors = [record for record in records if 'error' in record]
        acceptance_failures = [dict(map=record['map'], difficulty=record['difficulty'],
                                   reverse=record['reverse'], seed=record['seed'], **failure)
                               for record in records for failure in record.get('acceptance_failures', [])]
        missing = [dict(map=record['map'], mod=record['mod'], seed=record['seed'], reverse=record['reverse'], **house)
                   for record in records if 'error' not in record for house in record['houses'] if house['refinery_seconds'] is None]
        degrading = [dict(map=record['map'], difficulty=record['difficulty'], reverse=record['reverse'],
                          seed=record['seed'], house=house['house'], slot=house['slot'],
                          refinery_seconds=house['refinery_seconds'], income4=house['income4'],
                          known_gap=house['known_gap'])
                     for record in records if 'error' not in record
                     for house in record['houses'] if house['degrading_foundation']]
        report = dict(shipped_two_player_maps=len(maps), selected_maps=len(selected), native_games=len(cases),
                      house_games=sum(len(record.get('houses', [])) for record in records),
                      planned_native_games=len(all_cases), shard=args.shard, shards=args.shards,
                      observed_maps=len({record['map'] for record in records}),
                      degrading_foundations=degrading,
                      known_gaps=[row for row in degrading if row['known_gap']],
                      probe_sha256=binary_hash.hexdigest(), excluded=excluded, records=records, no_refinery_by4=missing,
                      mode='accept-defaults' if args.accept_defaults else 'audit',
                      expected_switches=dict(bridge=switches[0], mcv=switches[1]),
                      acceptance_failures=acceptance_failures, errors=errors)
        (output / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
        print('OPENING_CENSUS_SUMMARY:', json.dumps({key: value for key, value in report.items() if key != 'records'}), flush=True)
        assert not errors, f'{len(errors)} native census cases failed; report={output / "report.json"}'
        assert not acceptance_failures, f'{len(acceptance_failures)} default openings failed; report={output / "report.json"}'
    print(f'OPENING_CENSUS_PASS: games={len(cases)} report={output / "report.json"}', flush=True)


if __name__ == '__main__':
    main()
