#!/usr/bin/env python3
"""Run the separate experimental two-builder suite; Dune Bench 1.0 stays unchanged."""
import argparse
from collections import Counter, defaultdict
import importlib.util
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
REFERENCE = HERE.parent / 'dune-bench'
SIDES = ('primary', 'opponent')


def module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


# These constructors and schema blocks are shared, not forked or redefined here.
common = module(REFERENCE / 'common.py', 'versus_reference_common')


def schema(path):
    def expand(value, declaring, stack=()):
        if isinstance(value, list):
            return [expand(item, declaring, stack) for item in value]
        if not isinstance(value, dict):
            return value
        if '$ref' not in value:
            return {key: expand(item, declaring, stack) for key, item in value.items()}
        if len(value) != 1:
            raise ValueError('Schema references cannot carry ignored sibling rules')
        filename, pointer = value['$ref'].split('#', 1)
        target = (declaring.parent / filename).resolve() if filename else declaring
        identity = (str(target), pointer)
        if not target.is_relative_to(HERE.parent.resolve()) or identity in stack:
            raise ValueError('Schema reference escapes local tools or is recursive')
        selected = common.load(target)
        for key in pointer.lstrip('/').split('/') if pointer else ():
            selected = selected[key.replace('~1', '/').replace('~0', '~')]
        return expand(selected, target, stack + (identity,))

    path = Path(path).resolve()
    return expand(common.load(path), path)


def validate_manifest(manifest):
    common.validate(manifest, schema(HERE / 'suite.schema.json'))
    cells, blocks = manifest['cells'], defaultdict(list)
    if len({cell['id'] for cell in cells}) != len(cells):
        raise ValueError('Duplicate versus cell ID')
    if manifest['minimum_games_per_pairing'] % 4:
        raise ValueError('Minimum pairing games must be a multiple of four')
    if len(cells) < manifest['minimum_games_per_pairing']:
        raise ValueError('Manifest has fewer games than its declared minimum')
    for cell in cells:
        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]*', cell['id']):
            raise ValueError('Cell IDs must be safe single directory names')
        if cell['time_limit_seconds'] % 60:
            raise ValueError('Native deadlines must be whole minutes')
        if cell['map']['source'] == 'generated':
            if not cell['map'].get('symmetric'):
                raise ValueError('Generated versus maps must be symmetric')
        else:
            path = (ROOT / cell['map']['source']).resolve()
            if not path.is_relative_to(ROOT) or common.sha256(path) != cell['map'].get('sha256'):
                raise ValueError('Authored versus map is missing its exact content digest')
        blocks[block_id(cell)].append(cell)
    expected = {('harkonnen', 0), ('harkonnen', 1), ('atreides', 0), ('atreides', 1)}
    for group in blocks.values():
        if len(group) != 4 or {(cell['house'], cell['start_slot']) for cell in group} != expected:
            raise ValueError('Every shared-game-seed block needs exactly both houses and both slots')
    if manifest['timing']['min_decision_seconds'] > manifest['timing']['seconds']:
        raise ValueError('Minimum decision interval exceeds its shared timer')


def block_id(cell):
    return common.object_digest({key: value for key, value in cell.items()
                                 if key not in ('id', 'house', 'start_slot')})


def stratum_setup(cell):
    setup = {key: value for key, value in cell.items()
             if key not in ('id', 'house', 'start_slot', 'game_seed')}
    if setup['map']['source'] == 'generated':
        setup['map'] = {key: value for key, value in setup['map'].items() if key not in ('seed', 'name')}
    return setup


def stratum_id(cell):
    return common.object_digest(stratum_setup(cell))


def side_for_house(cell, house):
    return 'primary' if house == (0 if cell['house'] == 'harkonnen' else 1) else 'opponent'


def billing(args, side):
    prefix = '' if side == 'primary' else 'opponent_'
    return getattr(args, prefix + 'billing', None) or (
        'pay_per_use' if getattr(args, prefix + 'engine') == 'minimax' else 'unreported')


def cash_fields(seat, basis):
    return dict(charge_type='usage' if basis == 'pay_per_use' else basis,
                cash_cost_usd=seat.get('cost_usd') if basis == 'pay_per_use' else None)


def external_path(path, label):
    path = Path(path).resolve()
    if path == ROOT or ROOT in path.parents:
        raise ValueError(label + ' must be outside the game source checkout')
    return path


def game_arguments(cell):
    # Public primary/opponent name models A/B. Native primary is always Harkonnen.
    harkonnen_slot = cell['start_slot'] if cell['house'] == 'harkonnen' else 1 - cell['start_slot']
    command = ['--minutes', str(cell['time_limit_seconds'] // 60), '--seed', str(cell['game_seed']),
               '--house', 'harkonnen', '--partner-difficulty', cell['difficulty'],
               '--enemy-difficulty', cell['difficulty'], '--mod', 'vanilla', '--no-fog']
    if harkonnen_slot:
        command.append('--swap-starts')
    if cell['map']['source'] == 'generated':
        kit, terrain = cell['starting_kit'], cell['map']
        values = dict(size=terrain['size'], base=kit['base'], army=kit['army_selector'],
                      city=kit['city_selector'], seed=terrain['seed'], tech=cell['tech'],
                      credits=cell['credits'], symmetric=1)
        command += ['--skirmish', ','.join(f'{key}={value}' for key, value in values.items())]
    else:
        command += ['--custom-map', str((ROOT / cell['map']['source']).resolve())]
    return command


def environment(runtime, results):
    prohibited = [name for name in os.environ if name.startswith('BALANCE_')]
    if prohibited:
        raise ValueError('Unset private native overrides: ' + ', '.join(sorted(prohibited)))
    env = {name: value for name, value in os.environ.items()
           if not name.startswith(('AGENT_SEAT_', 'DUNECITY_HEADLESS_'))}
    env.update(DUNECITY_HEADLESS_MOD_CACHE=str(runtime['mod_cache']),
               AGENT_SEAT_CONCURRENCY_LIMIT='1', AGENT_SEAT_MODEL_CLOCK=str(results / '.subscription-clock'),
               AGENT_SEAT_MODEL_START_SPACING='10')
    return env


def verify_control(runtime, directory, *, native_prepare=None):
    directory.mkdir(parents=True, exist_ok=True)
    identity = {name: runtime[name] for name in ('source_sha', 'binary_sha256', 'data_sha256')}
    receipt = directory / 'receipt.json'
    if receipt.exists():
        saved = common.load(receipt)
        if saved['identity'] != identity:
            raise ValueError('Arena integrity receipt belongs to another native runtime')
        common.validate_result_block(saved['integrity'], 'integrity')
        for record in saved['integrity']['evidence']:
            path = (directory / record['path']).resolve()
            if not path.is_relative_to(directory.resolve()) or common.sha256(path) != record['sha256']:
                raise ValueError('Arena parity evidence changed or escaped its root')
        return saved['integrity']
    # CLI uses this checkout's strict preparer. Native acceptance may explicitly
    # validate a retained native runtime with its ORIGINAL preparer/source root.
    prepare = native_prepare or module(REFERENCE / 'prepare.py', 'versus_reference_prepare')
    integrity = prepare.verify_control(runtime, Path(runtime['source_root']), directory / 'single')
    sys.path.insert(0, str(ROOT / 'scenarios/harness'))
    acceptance = module(ROOT / 'scenarios/harness/agent-seat-controls.py', 'versus_native_acceptance')
    probe = ['--prebuilt-probe', str(runtime['probe'])]
    original_cache = os.environ.get('DUNECITY_HEADLESS_MOD_CACHE')
    os.environ['DUNECITY_HEADLESS_MOD_CACHE'] = str(runtime['mod_cache'])
    try:
        checks = dict(medium=acceptance.parity_case(runtime['build_dir'], directory, probe),
                      construction_yard=acceptance.parity_case(runtime['build_dir'], directory, probe, custom=True))
    finally:
        if original_cache is None:
            os.environ.pop('DUNECITY_HEADLESS_MOD_CACHE', None)
        else:
            os.environ['DUNECITY_HEADLESS_MOD_CACHE'] = original_cache
    common.atomic_json(directory / 'checkpoints.json', checks)
    integrity['evidence'].append(common.evidence(directory / 'checkpoints.json', directory))
    integrity['limitations'] += (' Two-seat none/none also matches detached all-AI at start, 60 seconds and '
                                 'native end on ready-medium and Duality; not all states or remote attestation.')
    common.validate_result_block(integrity, 'integrity')
    common.atomic_json(receipt, dict(identity=identity, integrity=integrity))
    return integrity


def harness_metadata(args, manifest, side):
    prefix = '' if side == 'primary' else 'opponent_'
    engine, model_id = getattr(args, prefix + 'engine'), getattr(args, prefix + 'model')
    if not model_id:
        raise ValueError('Every playing engine requires an explicit model identifier')
    config_path = getattr(args, prefix + 'harness')
    configuration = dict(manifest['harness_defaults'][side])
    if config_path:
        configuration.update(common.load(config_path))
    metadata_path = getattr(args, prefix + 'harness_file')
    command = getattr(args, prefix + 'command')
    if engine == 'command' and not command:
        raise ValueError('The command engine requires --command (or --opponent-command)')
    if command and not metadata_path:
        raise ValueError('Custom commands need --harness-file (or --opponent-harness-file)')
    owned = common.load(metadata_path) if metadata_path else dict(
        name='agent-seat-versus-reference', version='0.2.0',
        repository='https://github.com/dunecity-project/dunecity',
        description='Two-builder observer arena; reference state, reports and standing plans. No tools, coaching, cross-game memory or post-game review.',
        learns_across_games=False, human_in_the_loop=False, seat_route='observer')
    if owned.get('seat_route') != 'observer':
        raise ValueError('Versus harness metadata must declare seat_route: observer')
    recorded = dict(configuration, command=command, timing=manifest['timing'], billing=billing(args, side),
                    files={str(path.relative_to(ROOT)): common.sha256(path) for path in
                           (HERE / 'run.py', ROOT / 'scenarios/harness/agent-seat-versus.py', ROOT / 'scenarios/harness/agent-seat-loop.py',
                            ROOT / 'scenarios/harness/agent_seat.py', ROOT / 'scenarios/harness/agent_seat_plans.py',
                            ROOT / 'scenarios/harness/agent_seat_report.py', ROOT / 'scenarios/harness/agent_seat_minimax.py')})
    block = common.harness_block(owned, engine=engine, model_id=model_id, thinking_effort=configuration.get('effort', 'low'),
                                configuration=recorded, game_order=[cell['id'] for cell in manifest['cells']])
    return configuration, block


def invoke(command, directory, env):
    common.atomic_json(directory / 'command.json', command)
    started = time.monotonic()
    with (directory / 'stdout.log').open('wb') as log:
        child = subprocess.Popen(command, env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            returncode = child.wait()
        except BaseException:
            try:
                os.killpg(child.pid, signal.SIGTERM)
                child.wait(timeout=15)
            except ProcessLookupError:
                pass
            except subprocess.TimeoutExpired:
                os.killpg(child.pid, signal.SIGKILL)
                child.wait()
            raise
    record = dict(returncode=returncode, wall_seconds=time.monotonic() - started)
    common.atomic_json(directory / 'process.json', record)
    return record


def public_failure(cell, reason):
    if 'house' not in reason:
        return reason  # A whole-game native failure has no model to blame.
    return dict(reason, side=side_for_house(cell, reason['house']), native_side=reason['side'])


def retryable_void(score, process, interrupted):
    if interrupted:
        return True
    if not score:
        return process['returncode'] is None or process['returncode'] < 0
    outages = [reason for reason in score['void_reasons'] if reason.get('kind') == 'provider_outage']
    if not outages:
        return True
    # Billing/authentication/bad-model errors remain void, but need operator
    # correction, not a burst of automatic calls to the same broken account.
    return all(re.search(r'http\s*(?:408|409|429|5\d\d)\b|timeout|timed out|connection|overload|unavailable',
                         reason['reason'], re.I) for reason in outages)


def play(cell, runtime, args, manifest, configurations, env):
    cell_dir = args.results / 'cells' / cell['id']
    cell_dir.mkdir(parents=True, exist_ok=True)
    journal = cell_dir / 'attempts.json'
    attempts = common.load(journal) if journal.exists() else []
    for attempt in attempts:
        for record in attempt['evidence']:
            path = (args.results / record['path']).resolve()
            if not path.is_relative_to(args.results) or common.sha256(path) != record['sha256']:
                raise ValueError('Retained match evidence changed or escaped its root')
    selected = next((row for row in attempts if row['classification'] == 'resolved'), None)
    if selected:
        if selected is not attempts[-1]:
            raise ValueError('A resolved game was replayed')
        if not any(record['path'] == selected['score_path'] for record in selected['evidence']):
            raise ValueError('Resolved score is not retained as hashed evidence')
        return common.load(args.results / selected['score_path']), attempts
    timing = manifest['timing']
    for _ in range(args.infrastructure_retries + 1):
        index = len(attempts) + 1
        directory = cell_dir / f'attempt-{index:04d}'
        interrupted = directory.exists()
        if not interrupted:
            directory.mkdir()
            command = [sys.executable, str(ROOT / 'scenarios/harness/agent-seat-versus.py'),
                       '--build-dir', str(runtime['build_dir']), '--prebuilt-probe', str(runtime['probe']),
                       '--build-sha', runtime['source_sha'], '--results', str(directory),
                       '--agent-timeout', str(args.agent_timeout), '--max-turns', '3000',
                       '--seconds', str(timing['seconds']), '--min-decision-seconds', str(timing['min_decision_seconds']),
                       '--min-decision-wall-seconds', str(timing['min_decision_wall_seconds']),
                       '--minimax-budget', str(args.spend_ledger), *game_arguments(cell)]
            for house, native_prefix in ((0, ''), (1, 'opponent-')):
                side = side_for_house(cell, house)
                attr = '' if side == 'primary' else 'opponent_'
                config = directory / (('primary' if house == 0 else 'opponent') + '-harness.json')
                common.atomic_json(config, configurations[side])
                engine = getattr(args, attr + 'engine')
                command += ['--' + native_prefix + 'engine', engine,
                            '--' + native_prefix + 'model', getattr(args, attr + 'model'),
                            '--' + native_prefix + 'billing', 'subscription' if billing(args, side) == 'subscription' else 'usage',
                            '--' + native_prefix + 'harness', str(config)]
                if getattr(args, attr + 'command'):
                    command += ['--' + native_prefix + 'command', getattr(args, attr + 'command')]
            process = invoke(command, directory, env)
        else:
            process = common.load(directory / 'process.json') if (directory / 'process.json').exists() else dict(returncode=None, wall_seconds=None)
        score_path = directory / 'score.json'
        score = common.load(score_path) if score_path.exists() else None
        resolved = bool(score and score.get('execution_status') in ('completed', 'forfeit'))
        accounting = []
        if score:
            for seat in score['seats']:
                side = side_for_house(cell, seat['house'])
                accounting.append(dict(
                    {key: seat.get(key) for key in ('calls', 'tokens', 'token_usage', 'known_token_usage', 'cost_usd', 'cost_basis')},
                    side=side, native_side=seat['side'], house=seat['house'], **cash_fields(seat, billing(args, side))))
        files = [path for path in directory.rglob('*') if path.is_file() and
                 (path.name in ('score.json', 'model-turns.jsonl', 'rounds.jsonl', 'command.json', 'process.json') or path.name.startswith('failure'))]
        reason = dict(forfeits=[public_failure(cell, row) for row in score['forfeit_reasons']],
                      voids=[public_failure(cell, row) for row in score['void_reasons']]) if score else (
            'Interrupted attempt' if interrupted else f"Process exited {process['returncode']} without a score")
        attempt = dict(index=index, classification='resolved' if resolved else 'void',
                       outcome=score.get('outcome') if score else None,
                       score_path=str(score_path.relative_to(args.results)) if score else None,
                       reason=reason, wall_seconds=process['wall_seconds'], accounting=accounting if score else None,
                       evidence=[common.evidence(path, args.results) for path in sorted(files)])
        attempts.append(attempt)
        common.atomic_json(journal, attempts)
        if resolved:
            return score, attempts
        if not retryable_void(score, process, interrupted):
            break
    return None, attempts


def match_row(cell, score, attempts, metadata):
    seats = {seat['house']: seat for seat in score['seats']}
    if set(seats) != {0, 1} or len(score['seats']) != 2:
        raise ValueError('Native match must have exactly one seat per house')
    rows = []
    for index, side in enumerate(SIDES):
        house = (0 if cell['house'] == 'harkonnen' else 1) if index == 0 else (1 if cell['house'] == 'harkonnen' else 0)
        seat, native_side = seats[house], 'primary' if house == 0 else 'opponent'
        slot = cell['start_slot'] if side == 'primary' else 1 - cell['start_slot']
        if (seat['side'] != native_side or seat['start_slot'] != slot or
                seat['model'] != metadata[side]['model_id'] or seat['engine'] != metadata[side]['engine']):
            raise ValueError('Native model/engine identity or assignment disagrees with the declared harness')
        outcome = score['outcome'] if score['outcome'] in ('time_limit', 'draw', 'double_forfeit') else (
            'won' if seat['points'] == 1 else 'forfeit' if score['execution_status'] == 'forfeit' else 'lost')
        rows.append(dict(side=side, native_side=native_side, house=house, start_slot=slot,
                         model_id=seat['model'], reported_model_ids=seat.get('reported_model_ids', []),
                         points=seat['points'], calls=seat['calls'], tokens=seat.get('tokens'),
                         cost_usd=seat.get('cost_usd'), cost_basis=seat['cost_basis'],
                         **cash_fields(seat, metadata[side]['configuration']['billing']), outcome=outcome))
    reasons = [public_failure(cell, reason) for reason in score['forfeit_reasons']]
    return dict(cell_id=cell['id'], block_id=block_id(cell), stratum=stratum_id(cell), match_id=score['game_id'],
                difficulty=cell['difficulty'], seed=cell['game_seed'],
                execution_status=score['execution_status'], outcome=score['outcome'],
                winner_side=next((row['side'] for row in rows if row['points'] == 1), None),
                simulated_seconds=score['final_native_state']['seconds'], final_digest=str(score['final_digest']),
                sides=rows, forfeit_reasons=reasons, attempts=attempts, evidence=attempts[-1]['evidence'])


_summary_core = None
_summary_module = module(HERE / 'summary.py', 'versus_points_summary')


def summarize_results(results, manifest):
    global _summary_core
    if _summary_core is None:
        sys.path.insert(0, str(ROOT / 'scenarios/harness'))
        _summary_core = module(ROOT / 'scenarios/harness/agent-seat-versus.py', 'versus_complete_block_core')
    return _summary_module.summarize(results, manifest, common, _summary_core._complete_seed_blocks,
                                     stratum_id, stratum_setup)


def validate_result(result, manifest, manifest_path):
    common.validate(result, schema(HERE / 'result.schema.json'))
    if result['suite'] != dict(id=manifest['suite_id'], version=manifest['suite_version'], manifest_sha256=common.sha256(manifest_path)):
        raise ValueError('Result identifies another manifest')
    if [seat['side'] for seat in result['seats']] != list(SIDES):
        raise ValueError('Result must identify the primary and opponent harness exactly once')
    if result['seats'][0]['game'] != result['seats'][1]['game']:
        raise ValueError('Both seats must share one native game identity')
    cells = {cell['id']: cell for cell in manifest['cells']}
    for seat in result['seats']:
        harness = seat['harness']
        if harness['configuration_sha256'] != common.object_digest(harness['configuration']):
            raise ValueError('Harness configuration checksum disagrees with its content')
        if harness['game_order'] != list(cells):
            raise ValueError('Harness game order differs from the declared schedule')
        if seat['integrity']['verified'] is not True or seat['integrity']['match'] is not True:
            raise ValueError('Versus requires verified native observer parity')
    ids = [row['cell_id'] for row in result['matches']]
    if len(set(ids)) != len(ids) or set(ids) - set(cells):
        raise ValueError('Duplicate or foreign match')
    if result['pending_cells'] != [cell for cell in cells if cell not in ids]:
        raise ValueError('Pending cells disagree with the actual schedule')
    pending = [row['cell_id'] for row in result['pending_attempts']]
    if len(set(pending)) != len(pending) or set(pending) - set(result['pending_cells']):
        raise ValueError('Censored attempts do not belong to unique pending cells')
    for item in result['pending_attempts']:
        attempts = item['attempts']
        if ([attempt['index'] for attempt in attempts] != list(range(1, len(attempts) + 1)) or
                any(attempt['classification'] != 'void' for attempt in attempts)):
            raise ValueError('Pending cells may retain only ordered infrastructure-void attempts')
    for row in result['matches']:
        resolved = [attempt for attempt in row['attempts'] if attempt['classification'] == 'resolved']
        if len(resolved) != 1 or resolved[0] is not row['attempts'][-1]:
            raise ValueError('Only the first resolved attempt may count')
        if [attempt['index'] for attempt in row['attempts']] != list(range(1, len(row['attempts']) + 1)):
            raise ValueError('Attempt history has a gap or changed ordering')
        if any(attempt['classification'] != 'void' for attempt in row['attempts'][:-1]) or resolved[0]['outcome'] != row['outcome']:
            raise ValueError('Attempt outcome/classification disagrees with the scored first resolution')
        if ([side['side'] for side in row['sides']] != list(SIDES) or
                any(side['points'] not in (0, .5, 1) for side in row['sides']) or
                sum(side['points'] for side in row['sides']) != 1):
            raise ValueError('Match side/point allocation is inconsistent')
        winner = next((side['side'] for side in row['sides'] if side['points'] == 1), None)
        if row['winner_side'] != winner:
            raise ValueError('Winner disagrees with the awarded points')
        tied = row['outcome'] in ('time_limit', 'draw', 'double_forfeit')
        if tied != all(side['points'] == .5 for side in row['sides']):
            raise ValueError('Native time limit/draw or forfeit was scored as a different result')
        if (row['execution_status'] == 'forfeit') != (row['outcome'] in ('forfeit', 'double_forfeit')):
            raise ValueError('Reply-forfeit status disagrees with its outcome')
        cell = cells[row['cell_id']]
        if (row['block_id'] != block_id(cell) or row['stratum'] != stratum_id(cell) or
                row['seed'] != cell['game_seed'] or row['difficulty'] != cell['difficulty']):
            raise ValueError('Match belongs to another physical seed/setup block')
        if row['outcome'] == 'time_limit' and row['simulated_seconds'] < cell['time_limit_seconds']:
            raise ValueError('Time-limit result ended before the declared native deadline')
        for index, side in enumerate(row['sides']):
            house = (0 if cell['house'] == 'harkonnen' else 1) if index == 0 else (1 if cell['house'] == 'harkonnen' else 0)
            if (side['house'] != house or side['start_slot'] != (cell['start_slot'] if index == 0 else 1 - cell['start_slot']) or
                    side['native_side'] != ('primary' if house == 0 else 'opponent')):
                raise ValueError('Match assigned the model to a different house or starting slot')
            harness = result['seats'][index]['harness']
            if side['model_id'] != harness['model_id']:
                raise ValueError('Per-game model identity disagrees with its declared harness')
            expected = cash_fields(side, harness['configuration']['billing'])
            if any(side[key] != value for key, value in expected.items()):
                raise ValueError('Cash accounting disagrees with the declared billing basis')
    if result['status'] != ('partial' if result['pending_cells'] else 'completed'):
        raise ValueError('Run completion disagrees with pending cells')
    if result['summary'] != summarize_results([result], manifest):
        raise ValueError('Summary disagrees with complete blocks or retained attempt accounting')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--suite', type=Path, default=ROOT / 'benchmarks/dune-bench-versus/0.2.0.json')
    parser.add_argument('--results', type=Path)
    parser.add_argument('--runtime', type=Path)
    parser.add_argument('--build-dir', type=Path, default=ROOT.parent / (ROOT.name + '-dune-bench-build'))
    parser.add_argument('--build-jobs', type=int, default=4)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex', 'minimax', 'command'), default='minimax')
    parser.add_argument('--model', help='Exact model ID; required for every playing engine')
    parser.add_argument('--opponent-engine', choices=('omp', 'claude', 'codex', 'minimax', 'command'), default='minimax')
    parser.add_argument('--opponent-model', help='Exact opponent model ID; required for every playing engine')
    parser.add_argument('--command')
    parser.add_argument('--opponent-command')
    parser.add_argument('--harness', type=Path)
    parser.add_argument('--opponent-harness', type=Path)
    parser.add_argument('--harness-file', type=Path)
    parser.add_argument('--opponent-harness-file', type=Path)
    parser.add_argument('--billing', choices=('subscription', 'pay_per_use', 'unreported'))
    parser.add_argument('--opponent-billing', choices=('subscription', 'pay_per_use', 'unreported'))
    parser.add_argument('--spend-ledger', type=Path)
    parser.add_argument('--agent-timeout', type=int, default=1800)
    parser.add_argument('--infrastructure-retries', type=int, default=2)
    parser.add_argument('--validate-result', type=Path)
    args = parser.parse_args()
    if min(args.agent_timeout, args.build_jobs) <= 0 or args.infrastructure_retries < 0:
        parser.error('Positive timeouts/jobs and nonnegative infrastructure retries required')
    manifest_path = args.suite.resolve()
    manifest = common.load(manifest_path)
    validate_manifest(manifest)
    if args.validate_result:
        validate_result(common.load(args.validate_result), manifest, manifest_path)
        print('VALID ' + str(args.validate_result))
        return 0
    for prefix in ('', 'opponent_'):
        if not getattr(args, prefix + 'model'):
            parser.error('--' + prefix.replace('_', '-') + 'model is required for every playing engine')
        if bool(getattr(args, prefix + 'command')) != (getattr(args, prefix + 'engine') == 'command'):
            parser.error('--engine command and --command must be used together, including the opponent')
    if not args.runtime:
        parser.error('--runtime is required for a match run')
    args.results = external_path(args.results or ROOT.parent / 'dune-bench-versus-results' /
                                 (common.now().replace(':', '-') + '-' + uuid.uuid4().hex[:8]), 'Results')
    args.spend_ledger = external_path(args.spend_ledger or args.results / 'spend.json', 'Spend ledger')
    args.runtime = external_path(args.runtime, 'Runtime')
    args.results.mkdir(parents=True, exist_ok=True)
    configs, metadata = {}, {}
    for side in SIDES:
        configs[side], metadata[side] = harness_metadata(args, manifest, side)
    prepare = module(REFERENCE / 'prepare.py', 'versus_reference_prepare')
    runtime = prepare.prepare(ROOT, args.build_dir.resolve(), args.runtime, args.build_jobs)
    identity = dict(suite=dict(id=manifest['suite_id'], version=manifest['suite_version'], manifest_sha256=common.sha256(manifest_path)),
                    game=common.game_block(runtime), harnesses=metadata)
    env = environment(runtime, args.results)
    with common.lock(args.results / '.run.lock'):
        checkpoint = args.results / 'run.json'
        if checkpoint.exists():
            recorded = common.load(checkpoint)
            if recorded['identity'] != identity:
                raise ValueError('Resume identity changed; choose a fresh result directory')
        else:
            recorded = dict(run_id=uuid.uuid4().hex, created_at=common.now(), identity=identity)
            common.atomic_json(checkpoint, recorded)
        integrity = verify_control(runtime, args.results / 'integrity')
        integrity['evidence'] = [dict(row, path='integrity/' + row['path']) for row in integrity['evidence']]
        result = dict(schema_version=1, mode='versus', experimental=True, run_id=recorded['run_id'],
                      created_at=recorded['created_at'], suite=identity['suite'], status='partial', self_reported=True,
                      seats=[dict(side=side, game=identity['game'], integrity=integrity, harness=metadata[side]) for side in SIDES],
                      matches=[], pending_cells=[cell['id'] for cell in manifest['cells']], pending_attempts=[], summary={},
                      notes=['Experimental observer arena, separate from Dune Bench 1.0.',
                             'Public primary/opponent identify model A/B; native primary is always Harkonnen.',
                             'First resolved attempt counts; provider/native errors are voids, never model losses.',
                             'Points use complete same-seed blocks; rates require20games/fiveblocks per stratum.',
                             'Subscription/unreported cash is unknown, not a free API receipt.',
                             'Self-reported digests are not remote attestation.'])
        def save():
            result['summary'] = summarize_results([result], manifest)
            result['status'] = 'partial' if result['pending_cells'] else 'completed'
            validate_result(result, manifest, manifest_path)
            common.atomic_json(args.results / 'result.json', result)
        save()
        for cell in manifest['cells']:
            score, attempts = play(cell, runtime, args, manifest, configs, env)
            if score:
                result['matches'].append(match_row(cell, score, attempts, metadata))
                result['pending_cells'].remove(cell['id'])
            else:
                result['pending_attempts'].append(dict(cell_id=cell['id'], attempts=attempts))
            save()
            if score is None:
                break
        print(json.dumps(result['summary'], sort_keys=True))
        return 0 if result['status'] == 'completed' else 2


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (ValueError, RuntimeError, OSError) as error:
        print(str(error), file=sys.stderr)
        raise SystemExit(2)
