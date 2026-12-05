#!/usr/bin/env python3
"""MCV-only native opening, scope and paired city-rush cases; no model calls."""
import argparse
import configparser
import gzip
import fcntl
from functools import wraps
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shlex
import statistics
import subprocess
import sys
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[2]
SWITCHES = ('RushMcvArmySpending', 'RushMcvGarrison', 'RushMcvFirstWave')
ARMS = ('off', 'on')
MAPS = (
    ('penny-revised', '2P - 128x128 - 1v1 - Habbanya-Penny Revised.ini'),
    ('tuono-orac', '2P - 128x128 - 1v1 - Tuono-Orac.ini'),
    ('marlin', '2P - 128x64 - 1v1 - Habbanya-Marlin.ini'),
    ('ergun-sahij', '2P - 128x64 - 1v1 - Ergun-Sahij.ini'),
)
COMBINATIONS = (('harkonnen', 0), ('atreides', 1), ('harkonnen', 1), ('atreides', 0))
TIERS = ('medium', 'hard', 'brutal')


def sha(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(block)
    return value.hexdigest()


def save(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(value, indent=2) + '\n'
    if path.exists():
        if path.read_text() != text:
            raise RuntimeError('Retained evidence differs; choose a new candidate results directory: ' + str(path))
    else:
        path.write_text(text)


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def run(command, log, env=None, cwd=None):
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open('w') as stream:
        subprocess.run([str(arg) for arg in command], env=env, cwd=cwd, stdout=stream,
                       stderr=subprocess.STDOUT, check=True)


def single_flight(function):
    @wraps(function)
    def guarded(args, *arguments, **keywords):
        args.results.mkdir(parents=True, exist_ok=True)
        name = function.__name__ + ('-' + str(arguments[0]) if arguments else '')
        with (args.results / (name + '.lock')).open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            return function(args, *arguments, **keywords)
    return guarded


@single_flight
def prepare(args):
    args.results.mkdir(parents=True, exist_ok=True)
    pointer = args.results / 'runtime.json'
    if args.runtime:
        runtime = json.loads(args.runtime.read_text())
    elif pointer.exists():
        runtime = json.loads(pointer.read_text())
    else:
        # Queue CTest units may each require the same fixture. Prepare exactly
        # once from their committed worker snapshot, never from mutable staging.
        command = [sys.executable, ROOT / 'tests/ai/run-campaign-balance.py', '--build-dir', args.build_dir,
                   '--build-only', '--headless-assets', '--mod', 'dunecity',
                   '--output-dir', args.results / 'prepare-native']
        log = args.results / 'prepare.log'
        if log.exists():
            raise RuntimeError('Earlier preparation failed; retained without implicit retry: ' + str(log))
        run(command, log)
        probe = Path(log.read_text().splitlines()[-1]).resolve()
        runtime = dict(source=args.source_pin, frozen_source=str(ROOT),
                       build_dir=str(args.build_dir.resolve()), probe=str(probe), probe_sha256=sha(probe),
                       immutable_source=False)
    if sha(runtime['probe']) != runtime['probe_sha256']:
        raise RuntimeError('Prepared native binary changed')
    save(pointer, runtime)
    inputs = args.results / 'inputs'
    inputs.mkdir(exist_ok=True)
    script = (ROOT / 'scripts/air-dev-install.sh').read_text()
    names = shlex.split(re.search(r'DEV_SWITCHES=\((.*?)\)', script, re.S).group(1), comments=True)
    # The Air now enables these too; keep each research arm's explicit values unique.
    names = [name for name in names if name not in SWITCHES]
    if not names or set(names) & set(SWITCHES):
        raise AssertionError('MCV baseline must contain only the other Air DEV_SWITCHES')
    for arm in ('off', 'on'):
        profile = '[Force Concentration]\n' + ''.join(name + '=1\n' for name in names)
        profile += ''.join(name + '=' + str(int(arm == 'on')) + '\n' for name in SWITCHES)
        path = inputs / (arm + '.ini')
        if path.exists():
            if path.read_text() != profile:
                raise RuntimeError('The actual Air baseline changed within this candidate')
        else:
            path.write_text(profile)
    support = inputs / 'script-support.ini'
    support_text = ('[Force Concentration]\n' + ''.join(name + '=0\n' for name in names)
                    + ''.join(name + '=0\n' for name in SWITCHES) + 'DuelOpeningPlan=0\n')
    if support.exists() and support.read_text() != support_text:
        raise RuntimeError('The pinned script-side support profile changed')
    if not support.exists():
        support.write_text(support_text)
    options = inputs / 'game-options.ini'
    text = ('[Game Options]\nFog of War=true\nStart with Explored Map=false\nConcrete Required=true\n'
            'Plan Building Sites=true\nImmortal Human Player=false\n')
    if not options.exists():
        options.write_text(text)
    elif options.read_text() != text:
        raise RuntimeError('Candidate game options changed')
    for name, filename in MAPS:
        source = ROOT / 'data/maps/multiplayer' / filename
        parser = configparser.ConfigParser(interpolation=None, strict=False)
        parser.optionxform = str
        parser.read(source)
        mcvs = {'player1': 0, 'player2': 0}
        for section in ('STRUCTURES', 'UNITS'):
            if section not in parser:
                continue
            for key, value in list(parser[section].items()):
                fields = [part.strip() for part in value.split(',')]
                owner = fields[0].lower()
                if owner not in mcvs:
                    continue  # Preserve terrain and neutral wildlife/features.
                if section == 'UNITS' and fields[1].upper() == 'MCV':
                    mcvs[owner] += 1
                else:
                    del parser[section][key]
        if list(mcvs.values()) != [1, 1]:
            raise AssertionError('Authored terrain lacks exactly one MCV per playable slot: ' + name)
        parser['BASIC']['Mod'] = 'dunecity'
        parser['BASIC']['TechLevel'] = '8'
        for player in ('Player1', 'Player2'):
            parser[player]['Credits'] = '2000'
        path = inputs / (name + '-mcv.ini')
        if not path.exists():
            with path.open('w') as stream:
                parser.write(stream, space_around_delimiters=False)
        save(inputs / (name + '-provenance.json'), dict(source=str(source.relative_to(ROOT)),
             source_sha256=sha(source), fixture_sha256=sha(path),
             transformation='Only the two owned MCVs; no owned buildings/other units. Terrain and neutrals retained.'))
    save(args.results / 'inputs.json', dict(native=runtime, air_switches=names,
         air_script_sha256=sha(ROOT / 'scripts/air-dev-install.sh'),
         screen='12 fixed Latin cells: combination=(map_index+tier_index)%4; H0,A1,H1,A0',
         model_calls=0, canonical_benchmark=False))
    return runtime


@single_flight
def native_group(args, group):
    runtime = prepare(args)
    target = args.results / ('native-' + group + '.json')
    if target.exists():
        result = json.loads(target.read_text())
        if result['probe_sha256'] != runtime['probe_sha256']:
            raise RuntimeError('Retained native activation is from another binary')
        if group == 'scope' and not (args.results / 'script-authority/contract.json').is_file():
            raise AssertionError('Native script authority evidence is incomplete')
        return result
    if group == 'scope':
        # Publish each real mod through its normal asset preparer instead of
        # activating an absent mod inside a DuneCity-only thin profile.
        rows = []
        for subgroup in ('scope-city', 'scope-vanilla', 'scope-Dune2R'):
            rows.extend(native_group(args, subgroup)['rows'])
        authority = args.results / 'script-authority'
        if not authority.exists():
            run([sys.executable, ROOT / 'tests/ai/scripted-rusher-contract.py', '--runtime',
                 args.results / 'runtime.json', '--results', authority], args.results / 'script-authority.log')
        if not (authority / 'contract.json').exists():
            raise AssertionError('Script authority did not pass; no pressure score is admissible')
    else:
        directory = args.results / ('native-' + group)
        env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
        env.pop('MINIMAX_API_KEY', None)
        env.update(BALANCE_MCV_RUSH_PROBE=group, BALANCE_MCV_RUSH_BASELINE=str(args.results / 'inputs/off.ini'),
                   BALANCE_DUNECITY_AUDIT='1')
        mod = {'scope-vanilla': 'vanilla', 'scope-Dune2R': 'Dune2R'}.get(group, 'dunecity')
        command = [sys.executable, Path(runtime['frozen_source']) / 'tests/ai/run-campaign-balance.py',
                   '--build-dir', runtime['build_dir'], '--prebuilt-probe', runtime['probe'], '--anti-rush-probe',
                   '--repeatable', '--headless-assets', '--mod', mod, '--level', '8',
                   '--partner-difficulty', 'hard', '--minutes', '1', '--output-dir', directory]
        launch_log = args.results / ('native-' + group + '.launcher.log')
        if launch_log.exists():
            raise RuntimeError('Earlier native fixture failed; no replay: ' + str(launch_log))
        run(command, launch_log, env)
        # run-campaign-balance owns its unique run directory and emits the
        # actual native records after checking that group's completion marker.
        log = launch_log.read_text()
        marker = 'MCV_RUSH_NATIVE_PASS: group=' + group
        if sum(line.strip().endswith(marker) for line in log.splitlines()) != 1:
            raise AssertionError('Native MCV probe did not complete exactly once: ' + str(directory))
        rows = []
        for line in log.splitlines():
            if 'MCV_RUSH_CASE:' in line:
                row = dict(re.findall(r'([a-z0-9_]+)=([^\s]+)', line.split('MCV_RUSH_CASE:', 1)[1]))
                rows.append({key: int(value) if re.fullmatch(r'-?\d+', value) else value for key, value in row.items()})
        if not rows:
            raise AssertionError('Missing actual native MCV case records')
    result = dict(probe_sha256=runtime['probe_sha256'], group=group, rows=rows)
    save(target, result)
    return result


def check_behaviour(args, kind):
    rows = native_group(args, 'opening')['rows']
    on = [row for row in rows if row['mask'] == 7 and not row['recovery']]
    if len(on) != 6 or len({(row['class'], row['house']) for row in on}) != 6:
        raise AssertionError('Need both houses at all three Medium+ native tiers')
    reference = next(row for row in on if row['class'] == 'qBotHard' and row['house'] == 0)
    counterpart = next(row for row in rows if row['mask'] == {'army': 6, 'garrison': 5, 'wave': 3}[kind])
    if kind == 'army':
        if not all(row['scope'] and row['spend'] > 0 and row['military_built'] > 0 and row['army5'] >= 1000 for row in on):
            raise AssertionError('MCV military earmark did not physically fund the opening in every named case')
        if reference['army5'] <= counterpart['army5'] or counterpart['spend'] != 0:
            raise AssertionError('Military-switch counterfactual did not improve actual army@5')
        recovery = next(row for row in rows if row['recovery'])
        if not recovery['worker_loss'] or recovery['recovered_workers'] < 1:
            raise AssertionError('The real complete-worker-loss fixture did not physically recover')
    elif kind == 'garrison':
        if not all(row['hold'] > 0 and row['home5'] >= 1000 and row['home_launch'] >= 1050
                   and row['home8'] >= 1050 and 6 * 3750 <= row['wave_cycle'] <= 8 * 3750 for row in on):
            raise AssertionError('The new opening left too early or failed to keep the paid CY garrison')
        if counterpart['hold'] or not counterpart['wave_cycle'] or counterpart['home_launch'] >= reference['home_launch']:
            raise AssertionError('Garrison-switch counterfactual did not expose the retained native force')
    else:
        if not all(row['wave'] > 0 and row['wave_units'] >= 3 and row['wave_value'] > 0
                   and row['marched'] * 2 >= row['wave_units'] and 6 * 3750 <= row['wave_cycle'] <= 8 * 3750 for row in on):
            raise AssertionError('A first-wave counter/log fired without a timely real departure')
        if counterpart['wave'] or (counterpart['wave_cycle'] and counterpart['wave_cycle'] < reference['wave_cycle']):
            raise AssertionError('The first-wave switch delayed the native counterfactual')
    print('MCV_BEHAVIOUR_PASS', kind, 'six named native cases plus actual switch counterfactual', flush=True)


def cell_spec(index):
    map_index, tier_index = divmod(index, 3)
    house, slot = COMBINATIONS[(map_index + tier_index) % 4]
    return dict(id=f'{MAPS[map_index][0]}-{TIERS[tier_index]}-{house}-{slot}', map=MAPS[map_index][0],
                difficulty=TIERS[tier_index], house=house, start_slot=slot,
                seed=42 if house == 'harkonnen' else 43, start='MCV')


@single_flight
def pressure_identity(args):
    runtime = prepare(args)
    directory = args.results / 'pressure-identity'
    receipt = directory / 'receipt.json'
    if receipt.exists():
        return json.loads(receipt.read_text())
    if directory.exists():
        raise RuntimeError('A failed identity attempt is retained; no implicit replay')
    directory.mkdir()
    controls = load_module('mcv_identity_controls', ROOT / 'benchmarks/dune-bench/native-controls.py')
    case = cell_spec(0)
    fixture, profile, options = (args.results / 'inputs' / name for name in
                                ('penny-revised-mcv.ini', 'off.ini', 'game-options.ini'))
    styles_root = Path(runtime['frozen_source']) / 'tests/ai/play-styles'
    style = os.path.relpath(profile.with_suffix(''), styles_root)
    from agent_seat import native_launch
    before = os.environ.copy()
    try:
        os.environ.update(BALANCE_GAME_OPTIONS=str(options), BALANCE_DUNECITY_AUDIT='1',
                          BALANCE_HOUSE_STYLES='0='+style+',1='+style)
        native = directory / 'ordinary'
        native.mkdir()
        ordinary = dict(case, mode='dunecity', game_seed=42, time_limit_seconds=240,
                        tech=8, credits=2000, map=dict(source=str(fixture), sha256=sha(fixture)))
        controls.run_plain(ordinary, native, SimpleNamespace(source_root=Path(runtime['frozen_source']),
            build_dir=Path(runtime['build_dir']), prebuilt_probe=Path(runtime['probe']), timeout=300), native_launch)
    finally:
        os.environ.clear()
        os.environ.update(before)
    pressure = dict(case, id='identity-pressure6', fixture=str(fixture), fixture_sha256=sha(fixture),
        style='off', style_file=str(profile), options=str(options), minutes=4, force_units=6,
        research_only=True, expected_initial=dict(mcvs=1, structures=0, harvesters=0, military_value=0),
        script_side_style_file=str(profile), script_side_style_sha256=sha(profile), fixed_cohorts=True)
    manifest = directory / 'manifest.json'
    save(manifest, dict(controller_sha256=sha(ROOT / 'tests/ai/scripted_rusher.py'), native_audit=True,
        native_source=runtime['source'], probe_sha256=runtime['probe_sha256'], cases=[pressure]))
    run([sys.executable, ROOT / 'tests/ai/run-rush-study.py', '--runtime', args.results / 'runtime.json',
         '--controller', ROOT / 'tests/ai/scripted_rusher.py', '--observer', ROOT / 'tests/ai/rush_measurements.py',
         '--manifest', manifest, '--style', 'off', '--results', directory / 'pressure'], directory / 'pressure.log')
    evidence = directory / 'pressure/identity-pressure6'
    final = json.loads((evidence / 'final-state.json').read_text())
    until = final['scripted_rusher']['fixture_grants'][0]['cycle']
    def build_log(game, retained):
        paths = list((game / 'profile/ai-decisions').glob('*/events.jsonl*')) + list(retained.glob('*.jsonl.gz'))
        result = []
        for path in paths:
            opener = gzip.open if path.suffix == '.gz' else open
            with opener(path, 'rt') as stream:
                for line in stream:
                    event = json.loads(line)
                    if event.get('house') != 0 or event['cycle'] >= until \
                            or event['event'] not in ('production_order', 'object_built'):
                        continue
                    data = event['data']
                    result.append([event['cycle'], event['event'],
                                   {key: data[key] for key in ('builder', 'item', 'accepted', 'rule', 'object', 'x', 'y')
                                    if key in data}])
        return result
    ordinary_log = build_log(directory / 'ordinary/game', directory / 'no-retained-events')
    pressure_log = build_log(evidence / 'native/game', evidence / 'retained-ai-events')
    save(directory / 'ordinary-build-log.json', ordinary_log)
    save(directory / 'pressure-build-log.json', pressure_log)
    if ordinary_log != pressure_log or not any(69 <= row[0]*.016 <= 72 and row[2].get('item') == 7
            and row[2].get('rule') == 'duel_opening' for row in pressure_log):
        raise AssertionError('Pressure changed the OFF target opening before its first native grant')
    result = dict(native_source=runtime['source'], controllers=final['scripted_rusher']['controller_count'],
                  live_players=final['scripted_rusher']['live_player_count'], first_grant_cycle=until,
                  identical_build_log=pressure_log)
    save(receipt, result)
    print('MCV_PRESSURE_IDENTITY_PASS two real controllers; identical pre-grant OFF opening', flush=True)
    return result


@single_flight
def pressure_outcome(args):
    runtime = prepare(args)
    directory = args.results / 'pressure-outcome'
    receipt = directory / 'receipt.json'
    if receipt.exists():
        return json.loads(receipt.read_text())
    if directory.exists():
        raise RuntimeError('A failed outcome attempt is retained; no implicit replay')
    directory.mkdir()
    case = cell_spec(4)
    fixture = args.results / 'inputs' / (case['map'] + '-mcv.ini')
    profile = args.results / 'inputs/off.ini'
    pressure = dict(case, id='outcome-pressure6', fixture=str(fixture), fixture_sha256=sha(fixture),
        style='off', style_file=str(profile), options=str(args.results / 'inputs/game-options.ini'),
        minutes=12, force_units=6, fixed_cohorts=True, research_only=True,
        expected_initial=dict(mcvs=1, structures=0, harvesters=0, military_value=0),
        script_side_style_file=str(profile), script_side_style_sha256=sha(profile))
    case_path = directory / 'case.json'
    save(case_path, pressure)
    controller = load_module('mcv_outcome_controller', ROOT / 'tests/ai/scripted_rusher.py')
    result = controller.run(args.results / 'runtime.json', case_path, directory / 'game')
    terminal = result['terminal']
    native = json.loads((Path(result['native_directory']) / 'game/summary.json').read_text())
    expected = controller._native_outcome(native, 1 - result['target_house'],
        dict(cycle=terminal['cycle'], outcome=terminal['api_outcome']))
    if expected not in ('won', 'lost') or terminal['rusher_outcome'] != expected:
        raise AssertionError('Reported script-actor outcome differs from actual native team/survival')
    save(receipt, result['terminal'])
    print('MCV_PRESSURE_OUTCOME_PASS', result['terminal'], flush=True)
    return result['terminal']


def assert_literal_mcv(metrics):
    for house in metrics['houses'].values():
        initial = house['initial_native']
        if not (int(initial['mcvs']) == 1 and int(initial['structures']) == 0
                and int(initial['harvesters']) == 0 and int(initial['army_value']) == 0):
            raise AssertionError('Actual native cycle0 was not the literal MCV-only start')


def screen_cell(args, pressure_only=False):
    runtime = prepare(args)
    case = cell_spec(args.cell)
    group = 'defence' if pressure_only else 'ordinary' if getattr(args, 'ordinary_only', False) else 'screen'
    directory = args.results / group / case['id']
    directory.mkdir(parents=True, exist_ok=True)
    completed = directory / 'rows.json'
    if completed.exists():
        return json.loads(completed.read_text())
    controls = load_module('mcv_native_controls', ROOT / 'benchmarks/dune-bench/native-controls.py')
    observer = load_module('mcv_observer', ROOT / 'tests/ai/rush_measurements.py')
    study = load_module('mcv_study', ROOT / 'tests/ai/run-rush-study.py')
    sys.path.insert(0, str(Path(runtime['frozen_source']) / 'tests/ai'))
    from agent_seat import native_launch
    fixture = args.results / 'inputs' / (case['map'] + '-mcv.ini')
    options = args.results / 'inputs/game-options.ini'
    target_id = 0 if case['house'] == 'harkonnen' else 1
    rows = []
    for arm in (() if pressure_only else ARMS):
        profile = args.results / 'inputs' / (arm + '.ini')
        plain_dir = directory / 'ordinary' / arm
        record = plain_dir / 'measured-result.json'
        if record.exists():
            rows.append(json.loads(record.read_text()))
            continue
        native_dir = plain_dir / 'native'
        native_dir.mkdir(parents=True)
        cell = dict(case, mode='dunecity', game_seed=case['seed'], time_limit_seconds=1800,
                    tech=8, credits=2000, map=dict(source=str(fixture), sha256=sha(fixture)))
        paths = Path(runtime['frozen_source']) / 'tests/ai/play-styles'
        styles = ','.join(str(house) + '=' + os.path.relpath(
            (profile if house == target_id else args.results / 'inputs/off.ini').with_suffix(''), paths)
            for house in (0, 1))
        env_before = os.environ.copy()
        try:
            os.environ.pop('MINIMAX_API_KEY', None)
            os.environ.update(BALANCE_GAME_OPTIONS=str(options), BALANCE_DUNECITY_AUDIT='1', BALANCE_HOUSE_STYLES=styles)
            outcome = controls.run_plain(cell, native_dir, SimpleNamespace(source_root=Path(runtime['frozen_source']),
                build_dir=Path(runtime['build_dir']), prebuilt_probe=Path(runtime['probe']), timeout=1800), native_launch)
        finally:
            os.environ.clear()
            os.environ.update(env_before)
        metrics = observer.read(native_dir / 'game', outcome['simulated_seconds'])
        assert_literal_mcv(metrics)
        row = dict(case=case, arm=arm, comparison='ordinary', quantbot_win=outcome['outcome'] == 'won',
                   quantbot_loss=outcome['outcome'] == 'lost', ongoing=outcome['outcome'] == 'time_limit',
                   quantbot=metrics['houses'][str(target_id)], native_outcome=outcome,
                   native_evidence=str(native_dir), native_source=runtime['source'])
        save(record, row)
        study.compact_evidence(plain_dir)
        rows.append(row)
    for units, minutes in (() if getattr(args, 'ordinary_only', False) else ((6, 12), (10, 20))):
        pressure = directory / ('pressure' + str(units))
        for arm in ARMS:
            pressure_case = dict(case, id='rush-' + case['id'] + '-' + arm + '-' + str(units), fixture=str(fixture),
                fixture_sha256=sha(fixture), style=arm, style_file=str(args.results / 'inputs' / (arm + '.ini')),
                options=str(options), minutes=minutes, force_units=units, research_only=True,
                expected_initial=dict(mcvs=1, structures=0, harvesters=0, military_value=0))
            support = args.results / 'inputs/off.ini'
            pressure_case.update(script_side_style_file=str(support), script_side_style_sha256=sha(support))
            pressure_case['fixed_cohorts'] = True
            if units == 10:
                pressure_case.update(wave_count=2, activation_spec=dict(minimum_units=8, maximum_units=12,
                    wave_deadlines_seconds=[480, 900]))
            manifest = pressure / (arm + '-manifest.json')
            save(manifest, dict(controller_sha256=sha(ROOT / 'tests/ai/scripted_rusher.py'), native_audit=True,
                native_source=runtime['source'], probe_sha256=runtime['probe_sha256'], cases=[pressure_case]))
            results = pressure / arm
            if not (results / 'rows.json').exists():
                run([sys.executable, ROOT / 'tests/ai/run-rush-study.py', '--runtime', args.results / 'runtime.json',
                     '--controller', ROOT / 'tests/ai/scripted_rusher.py', '--observer', ROOT / 'tests/ai/rush_measurements.py',
                     '--manifest', manifest, '--style', arm, '--results', results], pressure / (arm + '.launcher.log'))
            measured = json.loads((results / 'rows.json').read_text())['rows']
            if len(measured) != 1 or measured[0]['case'] != pressure_case:
                raise AssertionError('Retained pressure case differs from its fixed required input')
            row = dict(measured[0], arm=arm, comparison='pressure' + str(units), native_source=runtime['source'])
            assert_literal_mcv(dict(houses=row['all_houses']))
            rows.append(row)
    save(completed, rows)
    print('MCV_CELL_COMPLETE', args.cell, case['id'], len(rows), 'native games; MODEL_CALLS0', flush=True)
    return rows


@single_flight
def screen(args, pressure_only=False):
    # Two subprocesses at a time, not threads mutating shared launch environment.
    # Collect every declared cell even if another fails; never kill a native game.
    from concurrent.futures import ThreadPoolExecutor
    prepare(args)
    if pressure_only:
        pressure_identity(args)
    ordinary_only = getattr(args, 'ordinary_only', False)
    group = 'defence' if pressure_only else 'ordinary' if ordinary_only else 'screen'
    indices = tuple(range(12)) if args.cell is None else (args.cell,)
    if all((args.results / group / cell_spec(index)['id'] / 'rows.json').is_file() for index in indices):
        return
    marker = args.results / (group + '-attempt.json')
    if marker.exists():
        raise RuntimeError('Earlier combined attempt is incomplete; preserve it, do not replay failed games')
    games = len(indices) * len(ARMS) * (2 if pressure_only else 1 if ordinary_only else 3)
    save(marker, dict(source=args.source_pin, cases=[cell_spec(index)['id'] for index in indices],
                      games=games, native_workers=min(2, len(indices)), model_calls=0))
    def collect(index):
        mode = 'defence-cell' if pressure_only else 'ordinary-cell' if ordinary_only else 'cell'
        command = [sys.executable, Path(__file__), '--mode', mode, '--cell', str(index),
                   '--build-dir', args.build_dir, '--results', args.root]
        if args.runtime:
            command.extend(('--runtime', args.runtime))
        path = args.results / group / (str(index) + '.launcher.log')
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open('w') as log:
            return subprocess.run([str(arg) for arg in command], stdout=log, stderr=subprocess.STDOUT).returncode
    with ThreadPoolExecutor(max_workers=2) as pool:
        codes = list(pool.map(collect, indices))
    failed = [index for index, code in zip(indices, codes)
              if code or not (args.results / group / cell_spec(index)['id'] / 'rows.json').is_file()]
    if failed:
        raise RuntimeError('Incomplete native cells (evidence retained, not scores): ' + str(failed))
    print('MCV_SCREEN_COLLECTED', games, 'MODEL_CALLS0', flush=True)


def check_cell(args):
    path = args.results / 'screen' / cell_spec(args.cell)['id'] / 'rows.json'
    rows = json.loads(path.read_text())
    on = next(row for row in rows if row['comparison'] == 'ordinary' and row['arm'] == 'on')
    if on['quantbot']['army_value_at_minutes']['5'] is None or on['quantbot']['army_value_at_minutes']['5'] < 1000:
        raise AssertionError('This literal MCV opening did not pay for army@5 of at least1000')
    wave = on['quantbot']['first_main_wave']
    if wave is None or not 360 <= wave['seconds'] <= 480:
        raise AssertionError('This literal MCV opening did not launch its ordinary first wave at6–8min')
    for row in rows:
        houses = row.get('all_houses', {str(0 if row['case']['house'] == 'harkonnen' else 1): row['quantbot']})
        assert_literal_mcv(dict(houses=houses))


def median(values):
    values = [value for value in values if value is not None]
    return None if not values else statistics.median(values)


def report(args, pressure_only=False):
    rows = []
    for index in range(12):
        path = args.results / ('defence' if pressure_only else 'screen') / cell_spec(index)['id'] / 'rows.json'
        rows.extend(json.loads(path.read_text()))
    result, failures = [], []
    for tier in TIERS:
        summary = dict(difficulty=tier, n=4, pressure={})
        if not pressure_only:
            ordinary = [row for row in rows if row['comparison'] == 'ordinary' and row['case']['difficulty'] == tier]
            samples = {arm: [row for row in ordinary if row['arm'] == arm] for arm in ARMS}
            income_ratios = {}
            for reference in ('off',):
                paired = {row['case']['id']: row for row in samples[reference]}
                ratios = []
                for row in samples['on']:
                    before = paired[row['case']['id']]['quantbot']['income_at_minutes']['10']
                    after = row['quantbot']['income_at_minutes']['10']
                    if before is not None and after is not None and before['gross_received']:
                        ratios.append(after['gross_received'] / before['gross_received'])
                income_ratios[reference] = dict(ratio=median(ratios), n=len(ratios))
            summary['ordinary'] = {arm: dict(wins=sum(row['quantbot_win'] for row in sample),
                army={minute: median(row['quantbot']['army_value_at_minutes'][minute] for row in sample)
                      for minute in ('3', '5', '8')},
                waves=[row['quantbot']['first_main_wave'] for row in sample])
                for arm, sample in samples.items()}
            summary.update(ordinary_off_wins=summary['ordinary']['off']['wins'],
                ordinary_on_wins=summary['ordinary']['on']['wins'],
                army5_on=summary['ordinary']['on']['army']['5'],
                paired_income10_ratio=income_ratios['off']['ratio'],
                paired_income10_observations=income_ratios['off']['n'])
            if summary['ordinary_on_wins'] < summary['ordinary_off_wins']:
                failures.append(tier + ':ordinary wins regressed')
            if summary['army5_on'] is None or summary['army5_on'] < 1000:
                failures.append(tier + ':army@5 below1000')
            for reference, income in income_ratios.items():
                if income['ratio'] is None or income['ratio'] < .9:
                    failures.append(tier + ':income@10 below90%' + reference)
            for row in samples['on']:
                wave = row['quantbot']['first_main_wave']
                if wave is None or not 360 <= wave['seconds'] <= 480:
                    failures.append(tier + ':' + row['case']['id'] + ':ordinary first wave outside6–8min')
        for units in (6, 10):
            arms = {}
            for arm in ARMS:
                sample = [row for row in rows if row['comparison'] == 'pressure' + str(units)
                          and row['case']['difficulty'] == tier and row['arm'] == arm]
                arms[arm] = dict(n=len(sample), wins=sum(row['quantbot_win'] for row in sample),
                    early_first_cohort=sum(row['opponent_early_wave_activated'] for row in sample),
                    full_recipe=sum(row['opponent_wave_recipe_fulfilled'] for row in sample),
                    cy={}, censored={})
                for minute in ('8', '12'):
                    snapshots = [row['quantbot']['survival_at_minutes'][minute] for row in sample]
                    arms[arm]['cy'][minute] = sum(value is not None and value['construction_yards'] > 0 for value in snapshots)
                    arms[arm]['censored'][minute] = sum(value is None for value in snapshots)
                arms[arm]['valid'] = (arms[arm]['n'] == 4 and arms[arm]['early_first_cohort'] == 4
                                      and arms[arm]['full_recipe'] == 4)
                if not arms[arm]['valid']:
                    failures.append(f'{tier}:{units}-unit:{arm}:VOID incomplete recipe '
                                    f'{arms[arm]["full_recipe"]}/4, early cohort {arms[arm]["early_first_cohort"]}/4')
            summary['pressure'][str(units)] = arms
        result.append(summary)
    for units in (6, 10):
        for reference in ('off',):
            compared = (reference, 'on')
            if not all(row['pressure'][str(units)][arm]['valid'] for row in result for arm in compared):
                continue
            if any(row['pressure'][str(units)][arm]['censored'][minute]
                   for row in result for arm in compared for minute in ('8', '12')):
                failures.append(str(units) + '-unit:' + reference + ':incomparable censored CY8/CY12 observations')
                continue
            # Six-unit pressure keeps the original loss-reduction/CY8 bar.
            if units == 6:
                off8 = sum(row['pressure']['6'][reference]['cy']['8'] for row in result)
                on8 = sum(row['pressure']['6']['on']['cy']['8'] for row in result)
                off12 = sum(row['pressure']['6'][reference]['cy']['12'] for row in result)
                on12 = sum(row['pressure']['6']['on']['cy']['12'] for row in result)
                if on8 < off8 or 12 - on12 > (12 - off12) // 2:
                    failures.append('6-unit:did not prevent half the freshOFF CY12 losses without CY8 regression')
                continue
            # Main revised only 10+10 to no CY8/CY12 regression.
            for minute in ('8', '12'):
                before = sum(row['pressure'][str(units)][reference]['cy'][minute] for row in result)
                after = sum(row['pressure'][str(units)]['on']['cy'][minute] for row in result)
                if after < before:
                    failures.append(str(units) + '-unit:CY' + minute + ' regressed against ' + reference)
    output = dict(table=result, failures=failures, rows=rows, model_calls=0, cost_usd=0,
                  pressure_valid=all(row['pressure'][str(units)][arm]['valid']
                                     for row in result for units in (6, 10) for arm in ARMS),
                  limitation='12-cell screen, not all48 map/house/start interactions. Censored CY samples are not invented.')
    save(args.results / ('defence-report.json' if pressure_only else 'screen-report.json'), output)
    print(json.dumps(result, indent=2), flush=True)
    if failures:
        raise AssertionError('; '.join(failures))



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mode', required=True, choices=('prepare', 'opening', 'scope', 'army', 'garrison', 'wave', 'cell', 'cell-check', 'screen', 'report', 'pressure-identity', 'pressure-outcome', 'defence-cell', 'defence-screen', 'defence-report', 'ordinary-cell', 'ordinary-screen'))
    parser.add_argument('--runtime', type=Path, default=os.environ.get('MCV_RUSH_RUNTIME'))
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--results', required=True, type=Path)
    parser.add_argument('--cell', type=int, choices=range(12))
    args = parser.parse_args()
    args.ordinary_only = args.mode in ('ordinary-cell', 'ordinary-screen')
    args.root = args.results.resolve()
    if args.runtime:
        args.runtime = args.runtime.resolve()
        args.source_pin = json.loads(args.runtime.read_text())['source']
    else:
        args.source_pin = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True).strip()
    args.results = args.root / args.source_pin
    if args.mode == 'prepare':
        prepare(args)
    elif args.mode in ('opening', 'scope'):
        native_group(args, args.mode)
    elif args.mode in ('army', 'garrison', 'wave'):
        check_behaviour(args, args.mode)
    elif args.mode == 'pressure-identity':
        pressure_identity(args)
    elif args.mode == 'pressure-outcome':
        pressure_outcome(args)
    elif args.mode in ('cell', 'defence-cell', 'ordinary-cell'):
        if args.cell is None:
            parser.error('--cell is required for a native comparison cell')
        screen_cell(args, pressure_only=args.mode == 'defence-cell')
    elif args.mode in ('screen', 'defence-screen', 'ordinary-screen'):
        screen(args, pressure_only=args.mode == 'defence-screen')
    elif args.mode == 'cell-check':
        if args.cell is None:
            parser.error('--cell is required for a literal MCV opening check')
        check_cell(args)
    else:
        report(args, pressure_only=args.mode == 'defence-report')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
