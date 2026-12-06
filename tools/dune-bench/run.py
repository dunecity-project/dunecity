#!/usr/bin/env python3
"""Run an immutable Dune Bench tier with matched native controls and resumable evidence."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import platform
import signal
import subprocess
import sys
import threading
import time
import uuid

from common import (ROOT, cell_definition, fighter_difficulty, scenario_sides, shown, suite_versions, wld, atomic_json, evidence, first_resolved, game_block, harness_block,
                    load, lock, money, now, object_digest, sha256, summarize, validate_document,
                    validate_manifest, validate_result)

HERE = Path(__file__).resolve().parent
STOP = threading.Event()


def interrupted(_signal, _frame):
    STOP.set()
    raise KeyboardInterrupt()


def configured_build_dir(requested, runtime_path):
    if requested is not None:
        return requested.resolve()
    receipt = runtime_path / 'runtime.json'
    if receipt.is_file():
        return Path(load(receipt)['native_build_dir']).resolve()
    return (ROOT.parent / (ROOT.name + '-dune-bench-build')).resolve()


def game_arguments(cell):
    args = ['--minutes', str(cell['time_limit_seconds'] // 60), '--seed', str(cell['game_seed']),
            '--house', cell['house'], '--partner-difficulty', fighter_difficulty(cell),
            '--enemy-difficulty', cell['difficulty'], '--mod', 'vanilla', '--no-fog']
    if scenario_sides(cell):
        args += ['--scenario-sides', scenario_sides(cell)]
    if 'game_options' in cell:
        args += ['--game-options', str((ROOT / cell['game_options']['path']).resolve())]
    if cell['start_slot']:
        args.append('--swap-starts')
    if cell['map']['source'] == 'generated':
        kit, map_ = cell['starting_kit'], cell['map']
        if not isinstance(cell['credits'], int):
            raise ValueError('Generated cells require one symmetric credit grant')
        specification = dict(size=map_['size'], base=kit['base'], army=kit['army_selector'],
                             city=kit['city_selector'], seed=map_['seed'], tech=cell['tech'],
                             credits=cell['credits'], symmetric=int(map_['symmetric']))
        args += ['--skirmish', ','.join(f'{key}={value}' for key, value in specification.items())]
    else:
        args += ['--custom-map', str((ROOT / cell['map']['source']).resolve())]
    return args


def classify(score):
    if score.get('execution_status') == 'failed':
        failure = score.get('failure', {})
        # The loop distinguishes model reply errors from process/network failures.
        return 'reply_failure' if failure.get('type') == 'DecisionFormatError' else None
    outcome = score.get('outcome')
    return outcome if outcome in ('won', 'lost', 'time_limit') else None


def retryable_infrastructure(score, process, interrupted):
    """Replay interrupted/provider-availability failures, not broken configuration."""
    if process['returncode'] in (-1, -2, -9, -15) or (interrupted and score is None):
        return True
    failure = score.get('failure', {}) if score else {}
    if failure.get('retryable') or failure.get('type') in (
            'TimeoutError', 'TimeoutExpired', 'InterruptedError', 'ConnectionResetError',
            'ConnectionAbortedError', 'BrokenPipeError'):
        return True
    message = failure.get('message', '').lower()
    return any(marker in message for marker in (
        'overload', 'rate limit', 'rate_limit', 'http 429', 'http 500', 'http 502',
        'http 503', 'http 504', 'temporarily unavailable'))


def accounting(directory, score, ledger):
    calls = score.get('scorecard', {}).get('agent_calls', 0) if score else 0
    failures, observed_calls, prices, models = 0, 0, [], set()
    game_id = score.get('game_id') if score else None
    lines = directory / 'model-turns.jsonl'
    if lines.exists():
        with lines.open() as stream:
            for line in stream:
                if not line.strip():
                    continue
                try:
                    row = json.loads(line)
                except json.JSONDecodeError:
                    if not line.endswith('\n'):
                        break  # A killed writer may leave one final torn JSONL record.
                    raise
                game_id = game_id or row.get('game_id')
                if row.get('reported_model'):
                    models.add(row['reported_model'])
                for attempt in row.get('attempts', []):
                    observed_calls += 1
                    failures += 'error' in attempt
                    usage = attempt.get('tokens')
                    prices.append(usage.get('cost_usd') if isinstance(usage, dict) else None)
    if score:
        failed_attempts = score.get('failure', {}).get('attempts', [])
        reply_error = score.get('failure', {}).get('type') == 'DecisionFormatError'
        for index, attempt in enumerate(failed_attempts):
            observed_calls += 1
            failures += 'error' in attempt and (reply_error or index + 1 < len(failed_attempts))
            if attempt.get('reported_model'):
                models.add(attempt['reported_model'])
            usage = attempt.get('tokens')
            prices.append(usage.get('cost_usd') if isinstance(usage, dict) else None)
    if not game_id and (directory / 'notes.json').exists():
        try:
            game_id = load(directory / 'notes.json').get('game_id')
        except json.JSONDecodeError:
            pass  # A process can be interrupted during its first, pre-call notes write.
    calls = max(calls, observed_calls)
    cost = money(prices) if prices and all(price is not None for price in prices) else None
    if game_id and ledger.exists():
        with lock(ledger.with_suffix('.lock')):
            game = load(ledger).get('games', {}).get(game_id)
        if game:
            calls = max(calls, game['calls'])
            cost = game['spent_nusd'] / 1_000_000_000 if not game.get('unknown_cost_calls') else None
    if calls == 0 and score:
        cost = 0.0
    return calls, failures, cost, sorted(models)


def game_evidence(directory, results):
    return [evidence(directory / name, results) for name in
            ('score.json', 'failure.json', 'model-turns.jsonl', 'turns.jsonl', 'report.md',
             'notes.json', 'command.json', 'process.json') if (directory / name).is_file()]


def subprocess_game(command, directory, environment):
    atomic_json(directory / 'command.json', command)
    started = time.monotonic()
    with (directory / 'stdout.log').open('wb') as stream:
        process = subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT,
                                   env=environment, start_new_session=True)
        try:
            while True:
                if STOP.is_set():
                    raise InterruptedError('Benchmark cancelled')
                try:
                    returncode = process.wait(timeout=0.5)
                    break
                except subprocess.TimeoutExpired:
                    pass
        except BaseException:
            # harness.py converts TERM into an exception, closing its owned native Game.
            try:
                os.killpg(process.pid, signal.SIGTERM)
                process.wait(timeout=15)
            except ProcessLookupError:
                pass
            except subprocess.TimeoutExpired:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
            raise
    record = dict(returncode=returncode, wall_seconds=time.monotonic() - started)
    atomic_json(directory / 'process.json', record)
    return record


def native_environment(runtime):
    environment = dict(os.environ)
    # Never accept inherited private research settings as a standardized game.
    prohibited = [key for key in environment if key.startswith('BALANCE_')]
    if prohibited:
        raise ValueError('Unset native research overrides: ' + ', '.join(sorted(prohibited)))
    for key in list(environment):
        if key.startswith('AGENT_SEAT_') or key.startswith('DUNECITY_HEADLESS_'):
            del environment[key]
    environment.update(DUNECITY_HEADLESS_MOD_CACHE=str(runtime['mod_cache']),
                       AGENT_SEAT_CONCURRENCY_LIMIT='1')
    return environment


def loop_command(runtime, cell, directory, preset, args):
    command = [sys.executable, str(HERE / 'harness.py'), cell['cadence'],
               '--build-dir', str(runtime['build_dir']), '--prebuilt-probe', str(runtime['probe']),
               '--build-sha', runtime['source_sha'], '--results', str(directory),
               '--preset', preset, '--observer', '--max-turns', '3000', '--seconds', '60',
               '--observation-detail', '6', '--strategy', 'standing', '--wake-policy', 'all',
               '--effort', args.effort, '--agent-timeout', str(args.agent_timeout),
               *game_arguments(cell)]
    if cell['cadence'] != '5311':
        command.append('--describe-match')
    if preset != 'none':
        command += ['--engine', 'omp' if args.engine == 'command' else args.engine, '--model', args.model]
        if args.engine == 'command':
            command += ['--command', args.command]
        if args.engine == 'minimax':
            command += ['--minimax-budget', str(args.spend_ledger)]
    return command


def control_for(cell, runtime, args, results, environment):
    key = object_digest(dict(cell=cell, binary=runtime['binary_sha256'],
                             data=runtime['data_sha256'], seat=runtime.get('probe_sha256', runtime['binary_sha256']),
                             seat_route='observer', harness=harness_digest(cell['cadence'])))
    cache = args.control_cache / key
    with lock(args.control_cache / (key + '.lock')):
        receipt = args.control_cache / (key + '.json')
        if receipt.exists():
            cached = load(receipt)
            score_path = Path(cached['directory']) / 'score.json'
            if cached.get('cache_key') != key or not score_path.is_file() or sha256(score_path) != cached['score_sha256']:
                raise ValueError('Native control cache is corrupted: ' + str(cache))
        else:
            if cache.exists():
                # A crashed native control is not a scored model attempt. Preserve it.
                cache = args.control_cache / (key + '.recovery-' + uuid.uuid4().hex[:8])
            cache.mkdir(parents=True)
            command = loop_command(runtime, cell, cache, 'none', args)
            clean = dict(environment)
            clean.pop('MINIMAX_API_KEY', None)
            process = subprocess_game(command, cache, clean)
            if process['returncode'] or not (cache / 'score.json').exists():
                raise RuntimeError('Native control failed; retained evidence: ' + str(cache))
            score = load(cache / 'score.json')
            if classify(score) not in ('won', 'lost', 'time_limit'):
                raise RuntimeError('Native control did not resolve: ' + str(cache))
            cached = dict(cache_key=key, score_sha256=sha256(cache / 'score.json'),
                          score=score, directory=str(cache))
            atomic_json(cache / 'control.json', cached)
            # The stable receipt points to either the original or a recovered control.
            atomic_json(receipt, cached)
    destination = results / 'controls' / (cell['id'] + '.json')
    atomic_json(destination, cached['score'])
    score = cached['score']
    return dict(outcome=score['outcome'], simulated_seconds=score['scorecard']['game_seconds'],
                digest=str(score['digest']), cache_key=key, evidence=[evidence(destination, results)],
                reference=cell['expected_control']['reference'])


def harness_digest(cadence):
    paths = [HERE / 'harness.py', ROOT / 'scenarios/harness/agent_seat.py', ROOT / 'scenarios/harness/agent_seat_plans.py',
             ROOT / 'scenarios/harness/agent_seat_report.py', ROOT / 'scenarios/harness/agent_seat_minimax.py',
             ROOT / 'scenarios/harness/agent_seat_minimax_transport.py']
    paths += ([HERE / 'reference/5311/agent-seat-loop.py', HERE / 'reference/5311/agent-seat-omp.yml']
              if cadence == '5311' else [ROOT / 'scenarios/harness/agent-seat-loop.py', ROOT / 'scenarios/harness/agent-seat-omp.yml'])
    return object_digest({str(path.relative_to(ROOT)): sha256(path) for path in paths})


def resolved_cell(cell, attempts, control, results):
    resolved = first_resolved(attempts)
    if not resolved:
        return None
    for attempt in attempts:
        for record in attempt['evidence']:
            path = (results / record['path']).resolve()
            if not path.is_relative_to(results) or sha256(path) != record['sha256']:
                raise ValueError('Recorded model evidence changed: ' + record['path'])
    score = load(results / resolved['score_path'])
    setup_passed = None
    if 'smoke' in cell['tiers']:
        setup_passed = (resolved['outcome'] != 'reply_failure' and resolved['model_calls'] > 0
                        and (score.get('activation', {}).get('placed_buildings', 0) > 0
                             or score['scorecard'].get('army_value_built', 0) > 0))
    return dict(cell_id=cell['id'], outcome=resolved['outcome'],
                simulated_seconds=score['scorecard']['game_seconds'],
                wall_seconds=resolved['wall_seconds'], model_calls=resolved['model_calls'],
                reply_failures=resolved['reply_failures'], cost_usd=resolved['cost_usd'],
                control=control, attempts=[{key: value for key, value in row.items()
                                           if key not in ('score_path', 'reported_model_ids')} for row in attempts],
                evidence=resolved['evidence'], reported_model_ids=resolved['reported_model_ids'],
                harness_revision=cell['cadence'] + '+reply-format-1', setup_passed=setup_passed)


def play_cell(cell, runtime, args, results, environment):
    if STOP.is_set():
        return None
    cell_dir = results / 'cells' / cell['id']
    cell_dir.mkdir(parents=True, exist_ok=True)
    with lock(cell_dir / '.lock'):
        control = control_for(cell, runtime, args, results, environment)
        journal = cell_dir / 'attempts.json'
        attempts = load(journal) if journal.exists() else []
        if first_resolved(attempts):
            return resolved_cell(cell, attempts, control, results)
        for _ in range(args.infrastructure_retries + 1):
            index = len(attempts) + 1
            directory = cell_dir / f'attempt-{index:04d}'
            # Reconcile a process that completed between score writing and journal commit.
            interrupted = directory.exists()
            if not interrupted:
                directory.mkdir()
                atomic_json(directory / 'started.json', {'started_at': now()})
                command = loop_command(runtime, cell, directory, 'builder', args)
                launched = time.monotonic()
                try:
                    process = subprocess_game(command, directory, environment)
                except InterruptedError:
                    process = dict(returncode=None, wall_seconds=time.monotonic() - launched)
                    atomic_json(directory / 'process.json', process)
                    interrupted = True
            else:
                process = load(directory / 'process.json') if (directory / 'process.json').exists() else dict(wall_seconds=None, returncode=None)
            score = load(directory / 'score.json') if (directory / 'score.json').exists() else None
            outcome = classify(score) if score else None
            calls, failures, cost, models = accounting(directory, score, args.spend_ledger)
            if args.billing != 'pay_per_use':
                cost = None
            started = load(directory / 'started.json') if (directory / 'started.json').exists() else {}
            attempt = dict(index=index, classification='resolved' if outcome else 'infrastructure_failure',
                           outcome=outcome, started_at=started.get('started_at'),
                           wall_seconds=process['wall_seconds'], model_calls=calls,
                           reply_failures=failures, cost_usd=cost,
                           reason=(score.get('failure', {}).get('message') if score else
                                   'Interrupted execution' if interrupted else f"Process exited {process['returncode']} without a score"),
                           evidence=game_evidence(directory, results),
                           score_path=str((directory / 'score.json').relative_to(results)) if score else None,
                           reported_model_ids=models)
            attempts.append(attempt)
            atomic_json(journal, attempts)
            if outcome:
                return resolved_cell(cell, attempts, control, results)
            print(f"{cell['id']}: censored infrastructure attempt {index}; evidence retained", file=sys.stderr, flush=True)
            if STOP.is_set() or not retryable_infrastructure(score, process, interrupted):
                break
            if _ < args.infrastructure_retries:
                time.sleep(args.retry_delay)
        return None


def filled_elsewhere(paths, cells, harness):
    """Cells of this tier that earlier runs of the same harness, model and effort already resolved.

    A cell counts only when its definition is identical in the earlier run's suite version, so a
    model fills in new tests without replaying old ones. The first resolved run of a cell counts."""
    wanted = {cell['id']: cell_definition(cell) for cell in cells}
    found = {}
    for path in paths:
        earlier = load(path)
        suite = earlier['suite']
        manifest_path = ROOT / 'benchmarks/dune-bench' / (suite['version'] + '.json')
        if suite['id'] != 'dune-bench' or not manifest_path.is_file() or sha256(manifest_path) != suite['manifest_sha256']:
            raise ValueError(f'{path}: unknown or changed suite version {suite["version"]}')
        manifest = load(manifest_path)
        validate_result(earlier, manifest)
        identity = ('name', 'version', 'model_id', 'thinking_effort', 'seat_route')
        if any(earlier['harness'][key] != harness[key] for key in identity):
            raise ValueError(f'{path}: another harness, harness version, model, effort or seat route')
        definitions = {cell['id']: cell_definition(cell) for cell in manifest['cells']}
        for cell in earlier['cells']:
            if wanted.get(cell['cell_id']) == definitions.get(cell['cell_id']):
                row = dict(cell_id=cell['cell_id'], run_id=earlier['run_id'], outcome=cell['outcome'])
                previous = found.get(cell['cell_id'])
                if previous is None or earlier['created_at'] < previous[0]:
                    found[cell['cell_id']] = (earlier['created_at'], row)
    return [found[cell['id']][1] for cell in cells if cell['id'] in found]


def own_suite_version(args):
    """A result is checked, and a run resumed, against the suite version it was started on."""
    if args.validate_result:
        return load(args.validate_result)['suite']['version']
    checkpoint = args.results / 'run.json' if args.results else None
    if checkpoint and checkpoint.is_file():
        return load(checkpoint)['identity']['suite']['version']
    return None


def harness_metadata(args, cells):
    configuration = dict(engine=args.engine, model=args.model, effort=args.effort,
                         command=args.command, schedules={cadence: harness_digest(cadence)
                                                         for cadence in sorted({cell['cadence'] for cell in cells})},
                         seconds=60, max_turns=3000, strategy='standing', observation_detail=6,
                         wake_policy='all', management_report=True, describe_match='new-cells-only',
                         billing=args.billing)
    if args.harness_file:
        metadata = load(args.harness_file)
        external = metadata.pop('configuration', {})
        if not isinstance(external, dict):
            raise ValueError('External harness configuration must be a JSON object')
        configuration['external'] = external
        # Validate the complete public block after adding runner-owned fields below.
    else:
        if args.engine == 'command':
            raise ValueError('External harnesses require --harness-file (see PROTOCOL.md)')
        metadata = dict(name='agent-seat-reference', version='1.0.0',
                        repository='https://github.com/dunecity-project/dunecity', engine=args.engine,
                        model_id=args.model, thinking_effort=args.effort,
                        description='Shipped reference prompt, visible native state, management report and finite standing plans; no external tools, cross-game memory, coaching or post-game review. Observer route, frozen5311/core or cadence-v2/new cells, with reply-format correctness patch1.',
                        learns_across_games=False, human_in_the_loop=False)
    metadata['seat_route'] = 'observer'
    return harness_block(metadata, engine=args.engine, model_id=args.model,
                         thinking_effort=args.effort, configuration=configuration,
                         game_order=[cell['id'] for cell in cells])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--suite', default='dune-bench', help='Suite id or explicit manifest path')
    parser.add_argument('--suite-version',
                        help="Suite manifest version (default: the result's or resumed run's own version, else the newest)")
    parser.add_argument('--tier', default='standard', help="One of the manifest's tiers")
    parser.add_argument('--fill-gaps', type=Path, nargs='+', default=[], metavar='RESULT',
                        help='Earlier result.json files of this harness, model and effort: play only the cells they did not resolve')
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex', 'minimax', 'command'), default='minimax')
    parser.add_argument('--model', help='Exact model ID supported by the selected engine; required for play')
    parser.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default='low')
    parser.add_argument('--command', help='External harness command; {model} is replaced by the model id')
    parser.add_argument('--harness-file', type=Path, help='Public harness metadata JSON')
    parser.add_argument('--billing', choices=('subscription', 'pay_per_use', 'unreported'),
                        help='Cash-cost basis; defaults to pay_per_use for direct MiniMax, otherwise unreported')
    parser.add_argument('--results', type=Path, help='Run directory; repeat this exact command to resume')
    parser.add_argument('--runtime', type=Path, help='Verified immutable runtime directory, or prepare a new one here')
    parser.add_argument('--build-dir', type=Path, help='New native build directory; existing runtimes reuse their recorded build unless explicitly overridden')
    parser.add_argument('--build-jobs', type=int, default=4)
    parser.add_argument('--jobs', type=int, default=1, help='Concurrent cells; learning harnesses must use1')
    parser.add_argument('--infrastructure-retries', type=int, default=2, help='Availability/interruption replays per invocation; configuration errors require a corrected resume')
    parser.add_argument('--retry-delay', type=float, default=30)
    parser.add_argument('--agent-timeout', type=int, default=1800)
    parser.add_argument('--control-cache', type=Path)
    parser.add_argument('--spend-ledger', type=Path, help='Shared MiniMax accounting ledger; contains no API key')
    parser.add_argument('--validate-result', type=Path, help='Validate an existing result and exit without building/playing')
    args = parser.parse_args()
    if not args.validate_result and not args.model:
        hints = {
            'minimax': 'MiniMax-M4, MiniMax-M3 or MiniMax-M3.1-Flash',
            'omp': 'an installed provider/model ID, for example openai-codex/gpt-6.1-sol',
            'claude': 'an installed Claude ID, for example claude-sonnet-5-5 or claude-opus-5-5',
            'codex': 'an exact ID from your configured Codex provider model catalogue',
            'command': 'the exact model ID your external harness calls',
        }
        parser.error(f'--engine {args.engine} requires --model; supported IDs: {hints[args.engine]}')
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGINT, interrupted)
    if min(args.jobs, args.build_jobs, args.agent_timeout) < 1 or args.infrastructure_retries < 0 or args.retry_delay < 0:
        parser.error('Jobs/timeouts must be positive; retry count/delay nonnegative')
    if bool(args.command) != (args.engine == 'command'):
        parser.error('--engine command and --command must be used together')
    if args.billing is None:
        args.billing = 'pay_per_use' if args.engine == 'minimax' else 'unreported'
    if args.suite_version is None:
        args.suite_version = own_suite_version(args) or suite_versions(ROOT / 'benchmarks/dune-bench')[-1]
    manifest_path = (ROOT / 'benchmarks/dune-bench' / (args.suite_version + '.json')
                     if args.suite == 'dune-bench' else Path(args.suite).resolve())
    manifest = load(manifest_path)
    validate_manifest(manifest)
    if args.validate_result:
        checked = load(args.validate_result)
        validate_result(checked, manifest)
        if checked['suite']['manifest_sha256'] != sha256(manifest_path):
            raise ValueError('Result does not identify the exact manifest bytes')
        print('VALID ' + str(args.validate_result))
        print('Model:  ' + wld(cell['outcome'] for cell in checked['cells']))
        print('Native: ' + wld(cell['control']['outcome'] for cell in checked['cells'] if cell['control']['outcome']))
        return 0
    if args.tier not in manifest['tiers']:
        parser.error(f"--tier must be one of: {', '.join(manifest['tiers'])}")
    cells = [cell for cell in manifest['cells'] if args.tier in cell['tiers']]
    filled = filled_elsewhere(args.fill_gaps, cells, harness_metadata(args, cells))
    cells = [cell for cell in cells if cell['id'] not in {row['cell_id'] for row in filled}]
    if args.fill_gaps:
        print(f"Filling gaps: {len(filled)} cells already resolved elsewhere, {len(cells)} to play", flush=True)
    metadata = harness_metadata(args, cells)
    if metadata['learns_across_games'] and args.jobs != 1:
        parser.error('Cross-game learning requires serial declared game order (--jobs1)')
    cache_root = Path(os.environ.get('XDG_CACHE_HOME', str(Path.home() / '.cache'))) / 'dune-bench'
    source_sha = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True).strip()
    runtime_path = (args.runtime or cache_root / source_sha / (platform.system().lower() + '-' + platform.machine())).resolve()
    args.results = (args.results or ROOT.parent / 'dune-bench-results' / (now().replace(':', '-') + '-' + uuid.uuid4().hex[:8])).resolve()
    args.control_cache = (args.control_cache or cache_root / 'controls').resolve()
    args.spend_ledger = (args.spend_ledger or args.results / 'spend.json').resolve()
    for name, path in (('Results', args.results), ('Control cache', args.control_cache),
                       ('Spend ledger', args.spend_ledger)):
        if path == ROOT or ROOT in path.parents:
            raise ValueError(name + ' must be outside the source checkout to keep build inputs immutable')
    args.results.mkdir(parents=True, exist_ok=True)
    import prepare
    with lock(runtime_path.parent / (runtime_path.name + '.prepare.lock')):
        runtime = prepare.prepare(ROOT, configured_build_dir(args.build_dir, runtime_path), runtime_path, args.build_jobs)
    environment = native_environment(runtime)
    environment['AGENT_SEAT_MODEL_CLOCK'] = str(args.results / '.subscription-clock')
    environment['AGENT_SEAT_MODEL_START_SPACING'] = '10'
    environment['DUNE_BENCH_MODEL_ID'] = args.model
    environment['DUNE_BENCH_THINKING_EFFORT'] = args.effort
    identity = dict(suite=dict(id=manifest['suite_id'], version=manifest['suite_version'], manifest_sha256=sha256(manifest_path)),
                    tier=args.tier, game=game_block(runtime),
                    harness=metadata)
    if filled:
        identity['filled_elsewhere'] = filled
    with lock(args.results / '.run.lock'):
        checkpoint = args.results / 'run.json'
        if checkpoint.exists():
            recorded = load(checkpoint)
            if recorded['identity'] != identity:
                raise ValueError('Resume identity differs (suite, game or harness); choose a new result directory')
        else:
            recorded = dict(run_id=uuid.uuid4().hex, created_at=now(), identity=identity)
            atomic_json(checkpoint, recorded)
        integrity = prepare.verify_control(runtime, ROOT, args.results / 'integrity')
        result = dict(schema_version=1, run_id=recorded['run_id'], created_at=recorded['created_at'],
                      **identity, status='partial', run_before_release=False, self_reported=True,
                      integrity=integrity, cells=[], pending_cells=[cell['id'] for cell in cells], pending_attempts=[],
                      summary=summarize([], len(cells), args.tier, gap_fill=bool(filled)),
                      notes=['Self-reported; digests establish matched execution, not remote attestation.',
                             'First resolved attempt scores; infrastructure cut-offs are retained and replayed.',
                             'Historical controls are context only; this run uses exact current binary/data controls.'])
        validate_document(result, 'result')
        completed = {}
        def save():
            result['cells'] = [completed[cell['id']] for cell in cells if cell['id'] in completed]
            result['pending_cells'] = [cell['id'] for cell in cells if cell['id'] not in completed]
            result['pending_attempts'] = []
            for cell_id in result['pending_cells']:
                journal = args.results / 'cells' / cell_id / 'attempts.json'
                if journal.exists():
                    attempts = [{key: value for key, value in row.items()
                                 if key not in ('score_path', 'reported_model_ids')} for row in load(journal)]
                    if attempts and first_resolved(attempts) is None:
                        result['pending_attempts'].append(dict(cell_id=cell_id, attempts=attempts))
            result['status'] = 'partial' if result['pending_cells'] else 'completed'
            if args.tier == 'smoke' and not result['pending_cells'] and not all(row['setup_passed'] for row in result['cells']):
                result['status'] = 'failed'
            result['summary'] = summarize(result['cells'], len(cells), args.tier, result['pending_attempts'],
                                          gap_fill=bool(filled))
            validate_result(result, manifest)
            atomic_json(args.results / 'result.json', result)
        save()
        futures = {}
        try:
            with ThreadPoolExecutor(max_workers=args.jobs) as pool:
                futures = {pool.submit(play_cell, cell, runtime, args, args.results, environment): cell for cell in cells}
                for future in as_completed(futures):
                    cell = futures[future]
                    try:
                        row = future.result()
                    except BaseException:
                        STOP.set()
                        for pending in futures:
                            pending.cancel()
                        raise
                    if row:
                        completed[cell['id']] = row
                        print(f"{cell['id']:<48} {shown(row['outcome']):<14} {row['simulated_seconds']/60:6.2f}min  calls={row['model_calls']}  native={shown(row['control']['outcome'])}", flush=True)
                    else:
                        STOP.set()
                        for pending in futures:
                            pending.cancel()
                    save()
                    if row is None:
                        break
        finally:
            for future, cell in futures.items():
                if future.done() and not future.cancelled() and future.exception() is None:
                    row = future.result()
                    if row:
                        completed[cell['id']] = row
            save()
        print('\nResult: ' + str(args.results / 'result.json'))
        print(f"Resolved {result['summary']['resolved']}/{len(cells)}: {wld(cell['outcome'] for cell in result['cells'])}")
        print('Native on the same games: ' + wld(cell['control']['outcome'] for cell in result['cells'] if cell['control']['outcome']))
        if args.tier == 'smoke':
            print('Smoke checks native setup/agent effects only: not a ranked win rate.')
            if result['status'] == 'failed':
                print('Smoke failed: each setup cell needs a valid model reply and a completed building or produced army item.', file=sys.stderr)
                return 1
        return 0 if result['status'] == 'completed' else 2


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        STOP.set()
        print('Dune Bench cancelled; existing evidence is retained. Repeat the same command to resume.', file=sys.stderr)
        raise SystemExit(130)
    except (ValueError, RuntimeError, OSError, subprocess.SubprocessError) as error:
        print('Dune Bench: ' + str(error), file=sys.stderr)
        raise SystemExit(1)
