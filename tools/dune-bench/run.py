#!/usr/bin/env python3
"""Run an immutable Dune Bench tier with matched native controls and resumable evidence."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parent))  # The Python the game ships on Windows does not add it.
from common import (BENCHMARKS_DIR, HARNESS_DIR, ROOT, cell_definition, fighter_difficulty, resolve_repo_file,
                    scenario_sides, shown, suite_versions, wld, atomic_json, evidence, first_resolved, game_block,
                    harness_block, load, lock, money, now, object_digest, public_reason, reject_local_paths, sha256,
                    summarize, validate_document, validate_manifest, validate_result)
import agent_seat_platform
import installed

HERE = Path(__file__).resolve().parent
PYTHON = [sys.executable, '-B', '-X', 'utf8']
STOP = threading.Event()
CLOSED = threading.Event()  # The person watching closed the game window: a stop, not a failure.
WINDOW_CLOSED = 3  # This program's exit code after that.
INFORMED_FIX_ROUNDS = 3
# Direct API / local / subscription providers reusing Dune City's built-in agent_seat_api & agent_seat_chatgpt.
# Fields: (loop_engine, default_base_url, default_key_env, default_billing)
DIRECT_PROVIDERS = {
    'anthropic':  ('anthropic', None, 'ANTHROPIC_API_KEY', 'pay_per_use'),
    'openai':     ('openai', None, 'OPENAI_API_KEY', 'pay_per_use'),
    'gemini':     ('openai', 'https://generativelanguage.googleapis.com/v1beta/openai', 'GEMINI_API_KEY', 'pay_per_use'),
    'openrouter': ('openai', 'https://openrouter.ai/api/v1', 'OPENROUTER_API_KEY', 'pay_per_use'),
    'xai':        ('openai', 'https://api.x.ai/v1', 'XAI_API_KEY', 'pay_per_use'),
    'groq':       ('openai', 'https://api.groq.com/openai/v1', 'GROQ_API_KEY', 'pay_per_use'),
    'deepseek':   ('openai', 'https://api.deepseek.com/v1', 'DEEPSEEK_API_KEY', 'pay_per_use'),
    'mistral':    ('openai', 'https://api.mistral.ai/v1', 'MISTRAL_API_KEY', 'pay_per_use'),
    'ollama':     ('openai', 'http://localhost:11434/v1', None, 'unreported'),
    'lmstudio':   ('openai', 'http://localhost:1234/v1', None, 'unreported'),
    'server':     ('openai', None, 'OPENAI_API_KEY', 'unreported'),
    'chatgpt':    ('chatgpt', None, None, 'subscription'),
}
ALL_ENGINES = ('omp', 'claude', 'codex', 'antigravity', 'minimax', *DIRECT_PROVIDERS.keys(), 'command')
API_KEY_VARS = (
    'MINIMAX_API_KEY', 'ANTHROPIC_API_KEY', 'OPENAI_API_KEY', 'GEMINI_API_KEY',
    'OPENROUTER_API_KEY', 'XAI_API_KEY', 'GROQ_API_KEY', 'DEEPSEEK_API_KEY',
    'MISTRAL_API_KEY', 'DUNE_BENCH_API_KEY',
)
INFORMED = {  # informed cadence: (seat revision, harness description)
    'informed-v1': (1, (
        'Informed reference seat (informed-v1): the shipped prompt plus a written manual and pages generated for the game '
        '(rules, tech tree, initial conditions, enemy, terrain), an exact per-turn intelligence section (no fog), a '
        'whole-army attack/retreat/auto order that QuantBot applies, a decision journal the model keeps and reviews, '
        'same-turn correction of rejected orders, and optionally the native control game as a benchmark. Observer '
        'route, reply-format-2.')),
    'informed-v2': (2, (
        'Informed reference seat (informed-v2): the shipped prompt plus a written manual and pages generated for the game '
        '(rules, tech tree, initial conditions, enemy, terrain), an exact per-turn intelligence section (no fog) with the '
        "army's combat record (kills, losses, K/D and damage, per turn, over time and per wave), an early-attack order "
        'that QuantBot applies (no retreat; QuantBot still launches its own waves, and each one wakes the model), a '
        'decision journal the model keeps and reviews against waves launched and the enemy economy, same-turn correction '
        'of rejected orders, and optionally the native control game as a benchmark with its waves and army traded. '
        'Observer route, reply-format-2.')),
    'informed-v3': (2, (
        'Informed reference seat (informed-v3): what informed-v2 shows, in one chat with the model for the whole game. The '
        'chat starts with the prompt, the manual and a complete report; every later message holds only what has changed, and '
        'the model still has its own earlier answers. A chat that has become long goes on in a new one, with a complete '
        "report and the model's own notes, goals, standing plans and decisions. A model on the player's own computer is "
        'asked one complete question at a time. Observer route, reply-format-2.')),
}
ONE_CHAT = ('informed-v3',)
LIVE = (' Live: the game runs in a window at normal speed and does not wait for the model; orders reach it when the reply does, '
        'and rejected ones come back with the next question.')
REFLECTION = ' After each round the model writes the memory for the next one, from pages on its decisions, QuantBot and losses.'


def interrupted(_signal, _frame):
    STOP.set()
    raise KeyboardInterrupt()


def _load_agent_profile(agent_id, config_path=None):
    """Load a saved AI model profile (from Dune City's Settings -> AI Models or dunecity-agent)."""
    import importlib.util
    agent_py = HARNESS_DIR / 'dunecity-agent.py'
    if not agent_py.is_file():
        raise ValueError(f'--agent requires dunecity-agent.py at {agent_py}')
    spec = importlib.util.spec_from_file_location('dune_bench_dunecity_agent', agent_py)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    cfg = Path(config_path).resolve() if config_path else (mod.user_directory() / mod.CONFIG_NAME)
    profiles = mod.Profiles(cfg)
    values = profiles.values(agent_id)
    if values is None:
        available = [s['id'] for s, _ in mod.usable(profiles, mod.Keys(profiles.keys_path))]
        hint = f" Available: {', '.join(available)}" if available else " Add one in Dune City (Settings -> AI Models) or with `dunecity-agent add`."
        raise ValueError(f'Unknown Dune City AI model profile {agent_id!r} in {cfg}.{hint}')
    settings, problems = mod.read_profile(agent_id, values)
    if problems:
        raise ValueError(f"Profile {agent_id!r} has configuration problems: {'; '.join(problems)}")
    key = mod.Keys(profiles.keys_path).find(settings)
    return settings, key, cfg.parent


def _resolve_engine_call(args):
    """Map run.py's public engine name to (loop_engine, base_url, api_key_env) for subprocesses."""
    if args.engine == 'command':
        return 'omp', None, None
    if args.engine in DIRECT_PROVIDERS:
        loop_engine, default_url, default_key, _ = DIRECT_PROVIDERS[args.engine]
        base_url = args.base_url or default_url
        key_env = args.api_key_env or default_key
        if args.engine == 'server' and not base_url:
            raise ValueError('--engine server requires --base-url (e.g. http://localhost:8000/v1)')
        return loop_engine, base_url, key_env
    return args.engine, None, None


def game_arguments(cell):
    args = ['--minutes', str(cell['time_limit_seconds'] // 60), '--seed', str(cell['game_seed']),
            '--house', cell['house'], '--partner-difficulty', fighter_difficulty(cell),
            '--enemy-difficulty', cell['difficulty'], '--mod', 'vanilla', '--no-fog']
    if scenario_sides(cell):
        args += ['--scenario-sides', scenario_sides(cell)]
    if 'game_options' in cell:
        args += ['--game-options', str(resolve_repo_file(cell['game_options']['path']).resolve())]
    if cell['start_slot']:
        args.append('--swap-starts')
    if cell.get('loss_on_last_building'):
        args.append('--loss-on-last-building')
    if cell.get('concrete_first'):
        args.append('--concrete-first')
    if cell['map']['source'] == 'generated':
        kit, map_ = cell['starting_kit'], cell['map']
        if not isinstance(cell['credits'], int):
            raise ValueError('Generated cells require one symmetric credit grant')
        specification = dict(size=map_['size'], base=kit['base'], army=kit['army_selector'],
                             city=kit['city_selector'], seed=map_['seed'], tech=cell['tech'],
                             credits=cell['credits'], symmetric=int(map_['symmetric']))
        args += ['--skirmish', ','.join(f'{key}={value}' for key, value in specification.items())]
    else:
        args += ['--custom-map', str(resolve_repo_file(cell['map']['source']).resolve())]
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
             'notes.json', 'command.json', 'process.json', 'brief.md', 'decision-journal.jsonl',
             'decision-summary.md', 'benchmark.json') if (directory / name).is_file()]


def subprocess_game(command, directory, environment):
    atomic_json(directory / 'command.json', command)
    started = time.monotonic()
    with (directory / 'stdout.log').open('wb') as stream:
        process = subprocess.Popen(command, stdout=stream, stderr=subprocess.STDOUT,
                                   stdin=subprocess.DEVNULL, env=environment, **agent_seat_platform.NEW_GROUP)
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
            agent_seat_platform.end(process)
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                agent_seat_platform.end(process, force=True)
                process.wait()
            raise
    record = dict(returncode=returncode, wall_seconds=time.monotonic() - started)
    atomic_json(directory / 'process.json', record)
    return record


def last_words(directory, process, results):
    """Why a game ended without a score: the last line its process printed."""
    log = directory / 'stdout.log'
    lines = log.read_text(encoding='utf-8', errors='replace').splitlines() if log.is_file() else []
    said = next((line.strip() for line in reversed(lines) if line.strip() and not line.startswith('{')), None)
    return public_reason(said, results) if said else f"Process exited {process['returncode']} without a score"


def stopped_because(result, results):
    """Why the first unfinished game stopped, in the words of the model's provider or program."""
    for pending in result['pending_attempts']:
        reason = pending['attempts'][-1]['reason']
        said = re.search(r'\bsee (cells[\\/][^()]+\.stderr)', reason)
        if said and (results / said[1]).is_file():
            lines = (results / said[1]).read_text(encoding='utf-8', errors='replace').split('\n')
            reason = next((line.strip() for line in reversed(lines) if line.strip()), reason)
        return re.sub(r' \(Agent/hook exited [^()]*\)$', '', reason)
    return 'the game could not be played'


def game_environment():
    """This process's environment without anything that would change a standardized game."""
    environment = {key: value for key, value in os.environ.items()
                   if not key.startswith(('BALANCE_', 'AGENT_SEAT_', 'DUNECITY_HEADLESS_'))}
    return dict(environment, AGENT_SEAT_CONCURRENCY_LIMIT='1')


def loop_command(runtime, cell, directory, preset, args, *, prior_memory=None, prior_rounds_path=None, benchmark_dir=None, multi_map=False):
    command = [*PYTHON, str(HERE / 'harness.py'), cell['cadence'],
               '--game', str(runtime['game']), '--build-sha', runtime['source_sha'] or runtime['version'],
               '--results', str(directory),
               '--preset', preset, '--observer', '--max-turns', '3000', '--seconds', '60',
               '--observation-detail', '6', '--strategy', 'standing', '--wake-policy', 'all',
               '--effort', args.effort, '--agent-timeout', str(args.agent_timeout),
               *game_arguments(cell)]
    if cell['cadence'] != '5311':
        command.append('--describe-match')
    if preset != 'none':
        if args.watch:
            command += ['--watch', args.watch, '--watch-file', str(args.results / 'watch.ini')]
        loop_engine, base_url, api_key_env = _resolve_engine_call(args)
        command += ['--engine', loop_engine, '--model', args.model]
        if base_url:
            command += ['--base-url', base_url]
        if api_key_env:
            command += ['--api-key-env', api_key_env]
        if args.engine == 'command':
            command += ['--command', args.command]
        if args.engine == 'minimax':
            command += ['--minimax-budget', str(args.spend_ledger)]
        if 'round' in cell:
            command += ['--round', str(cell['round']), '--total-rounds', str(cell['total_rounds'])]
            if multi_map:
                command.append('--multi-map')
            if prior_rounds_path is not None:
                command += ['--prior-rounds-json', str(prior_rounds_path)]
            if prior_memory is not None:
                command += ['--prior-memory', str(prior_memory)]
        if cell['cadence'] in INFORMED:
            command += ['--informed', str(INFORMED[cell['cadence']][0]), '--fix-rounds', str(0 if args.watch else INFORMED_FIX_ROUNDS)]
            if cell['cadence'] in ONE_CHAT:
                command.append('--chat')
            if benchmark_dir is not None:
                command += ['--benchmark-dir', str(benchmark_dir)]
    return command


def control_for(cell, runtime, args, results, environment):
    game = {key: value for key, value in cell_definition(cell).items()
            if key not in ('id', 'series_id', 'round', 'total_rounds')}
    key = object_digest(dict(cell=game, binary=runtime['binary_sha256'],
                             data=runtime['data_sha256'], seat_route='observer', harness=harness_digest(cell['cadence'])))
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
            for key_var in API_KEY_VARS:
                clean.pop(key_var, None)
            if args.api_key_env:
                clean.pop(args.api_key_env, None)
            clean.pop('DUNECITY_CHATGPT_HOME', None)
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
    paths = [HERE / 'harness.py', HARNESS_DIR / 'agent_seat.py', HARNESS_DIR / 'agent_seat_plans.py',
             HARNESS_DIR / 'agent_seat_report.py', HARNESS_DIR / 'agent_seat_minimax.py',
             HARNESS_DIR / 'agent_seat_minimax_transport.py']
    paths += ([HERE / 'reference/5311/agent-seat-loop.py', HERE / 'reference/5311/agent-seat-omp.yml']
              if cadence == '5311' else [HARNESS_DIR / 'agent-seat-loop.py', HARNESS_DIR / 'agent-seat-omp.yml'])
    if cadence in INFORMED:
        paths += [HARNESS_DIR / 'agent_seat_informed.py', HARNESS_DIR / 'agent-seat-brief.md']
    if cadence in ONE_CHAT:
        paths += [HARNESS_DIR / name for name in ('agent_seat_chat.py', 'agent_seat_api.py', 'agent_seat_chatgpt.py')]
    labels = {}
    for path in paths:
        try:
            key = path.relative_to(ROOT).as_posix()
        except ValueError:
            key = path.name
        labels[key] = sha256(path)
    return object_digest(labels)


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
    standings = score.get('draw_standings')
    return dict(cell_id=cell['id'], outcome=resolved['outcome'],
                simulated_seconds=score['scorecard']['game_seconds'],
                wall_seconds=resolved['wall_seconds'], model_calls=resolved['model_calls'],
                reply_failures=resolved['reply_failures'], cost_usd=resolved['cost_usd'],
                control=control, attempts=[{key: value for key, value in row.items()
                                           if key not in ('score_path', 'reported_model_ids')} for row in attempts],
                evidence=resolved['evidence'], reported_model_ids=resolved['reported_model_ids'],
                harness_revision=cell['cadence'] + ('+reply-format-2' if cell['cadence'] in INFORMED else '+reply-format-1'), setup_passed=setup_passed,
                **(dict(draw=dict(place=standings['rank'], houses=len(standings['houses']))) if standings else {}))


def save_feedback(cell, directory, attempt, args, runtime):
    """Keep a small private report across --again. Only a newly finished game writes one, never a reused cell."""
    if INFORMED.get(cell['cadence'], (0,))[0] < 2:
        return
    from agent_seat_informed import MAX_FEEDBACK
    try:
        path = directory / 'feedback.jsonl'
        feedback = []
        if path.is_file():
            with path.open(encoding='utf-8') as records:
                for line in records:
                    feedback.append(json.loads(line))
                    if len(feedback) == MAX_FEEDBACK:
                        break
        game = dict(suite=args.suite_version, version=runtime['version'], cell=cell['id'],
                    map=cell['map'].get('name', cell['id']), model=args.model, effort=args.effort,
                    reported_models=attempt['reported_model_ids'], engine=args.engine,
                    live=bool(args.watch), started_at=attempt['started_at'], outcome=attempt['outcome'])
        # Keep zero-report games too, so we can tell how often a limitation was reported.
        atomic_json(args.results / 'feedback' / (object_digest(game) + '.json'), dict(game, feedback=feedback))
    except (OSError, ValueError, RecursionError) as error:
        print(f"{cell['id']}: could not save private feedback ({type(error).__name__})", file=sys.stderr)


def play_cell(cell, runtime, args, results, environment, *, prior_memory=None, prior_rounds_path=None, multi_map=False):
    if STOP.is_set():
        return None
    cell_dir = results / 'cells' / cell['id']
    cell_dir.mkdir(parents=True, exist_ok=True)
    with lock(cell_dir / '.lock'):
        control = control_for(cell, runtime, args, results, environment)
        # The informed seat may compare itself with this same game played by native QuantBot alone.
        benchmark_dir = (Path(load(args.control_cache / (control['cache_key'] + '.json'))['directory'])
                         if cell['cadence'] in INFORMED and not args.no_benchmark else None)
        journal = cell_dir / 'attempts.json'
        attempts = load(journal) if journal.exists() else []
        if first_resolved(attempts):
            return resolved_cell(cell, attempts, control, results)
        for _ in range(args.infrastructure_retries + 1):
            index = len(attempts) + 1
            directory = cell_dir / f'attempt-{index:04d}'
            # Reconcile a process that completed between score writing and journal commit.
            stopped = interrupted = directory.exists()
            if not stopped:
                directory.mkdir()
                atomic_json(directory / 'started.json', {'started_at': now()})
                command = loop_command(runtime, cell, directory, 'builder', args,
                                       prior_memory=prior_memory, prior_rounds_path=prior_rounds_path,
                                       benchmark_dir=benchmark_dir, multi_map=multi_map)
                launched = time.monotonic()
                try:
                    process = subprocess_game(command, directory, environment)
                except InterruptedError:
                    process = dict(returncode=None, wall_seconds=time.monotonic() - launched)
                    atomic_json(directory / 'process.json', process)
                    interrupted = True
                if (directory / 'closed').is_file():
                    CLOSED.set()
                    STOP.set()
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
                           reason=(public_reason(score.get('failure', {}).get('message'), results) if score else
                                   'Interrupted execution' if interrupted else last_words(directory, process, results)),
                           evidence=game_evidence(directory, results),
                           score_path=str((directory / 'score.json').relative_to(results)) if score else None,
                           reported_model_ids=models)
            attempts.append(attempt)
            atomic_json(journal, attempts)
            if outcome:
                save_feedback(cell, directory, attempt, args, runtime)
                return resolved_cell(cell, attempts, control, results)
            if stopped:
                continue  # The game an earlier run was playing when it was stopped: play it now.
            print(f"{cell['id']}: censored infrastructure attempt {index}; evidence retained", file=sys.stderr, flush=True)
            if STOP.is_set() or not retryable_infrastructure(score, process, interrupted):
                break
            if _ < args.infrastructure_retries:
                time.sleep(args.retry_delay)
        return None


def reflection_evidence(directory, results):
    return [evidence(directory / name, results) for name in
            ('reflection-input.json', 'reflection.json', 'memory-after.txt', 'command.json', 'process.json')
            if (directory / name).is_file()]


def reflect_round(cell, row, args, results, environment, prior_memory, prior_rounds_path, prior_attempt_dirs=(), *, multi_map=False):
    """Run (or resume) the same model's post-round self-assessment and memory update."""
    cell_dir = results / 'cells' / cell['id']
    reflection_dir = cell_dir / 'reflection'
    reflection_dir.mkdir(parents=True, exist_ok=True)
    receipt_path = reflection_dir / 'reflection.json'
    memory_path = reflection_dir / 'memory-after.txt'
    if not (receipt_path.is_file() and memory_path.is_file()):
        attempts = load(cell_dir / 'attempts.json')
        resolved = first_resolved(attempts)
        attempt_dir = (results / resolved['score_path']).parent
        loop_engine, base_url, api_key_env = _resolve_engine_call(args)
        reflect_engine = 'command' if args.engine == 'command' else loop_engine
        command = [
            *PYTHON, str(HARNESS_DIR / 'agent_seat_reflection.py'),
            '--attempt-dir', str(attempt_dir),
            '--output-dir', str(reflection_dir),
            '--round', str(cell['round']),
            '--total-rounds', str(cell['total_rounds']),
            '--deadline-seconds', str(cell['time_limit_seconds']),
            '--prior-rounds-json', str(prior_rounds_path),
            '--engine', reflect_engine,
            '--model', args.model,
            '--effort', args.effort,
            '--billing', args.billing,
            '--agent-timeout', str(args.agent_timeout),
        ]
        if base_url:
            command += ['--base-url', base_url]
        if api_key_env:
            command += ['--api-key-env', api_key_env]
        if multi_map:
            command.append('--multi-map')
        for prior_r, prior_dir in prior_attempt_dirs:
            command += ['--prior-attempt-dir', f'{prior_r}={prior_dir}']
        if prior_memory is not None:
            command += ['--prior-memory', str(prior_memory)]
        if args.engine == 'command':
            command += ['--command', args.command]
        if args.engine == 'minimax':
            command += ['--minimax-budget', str(args.spend_ledger)]
        if cell['cadence'] in INFORMED:
            command += ['--informed', str(INFORMED[cell['cadence']][0])]
        for retry in range(args.infrastructure_retries + 1):
            try:
                process = subprocess_game(command, reflection_dir, environment)
            except InterruptedError:
                return None, None
            if process['returncode'] == 0 and receipt_path.is_file() and memory_path.is_file():
                break
            print(f"{cell['id']}: reflection attempt {retry + 1} failed (rc={process['returncode']}); retaining logs",
                  file=sys.stderr, flush=True)
            if STOP.is_set() or retry >= args.infrastructure_retries:
                return None, None
            time.sleep(args.retry_delay)
    data = load(receipt_path)
    cost = data['cost_usd'] if args.billing == 'pay_per_use' else None
    block = dict(
        status=data['status'],
        diagnosis=data['diagnosis'],
        memory_sha256=data['memory_sha256'],
        model_calls=data['model_calls'],
        reply_failures=data['reply_failures'],
        cost_usd=cost,
        evidence=reflection_evidence(reflection_dir, results),
    )
    reported = sorted(set(row['reported_model_ids']) | set(data.get('reported_model_ids', [])))
    row['reported_model_ids'] = reported
    return block, memory_path


def reuse_finished(folders, cells, identity, results):
    """Games the same model already finished in another test, with this harness on this game: a player who
    played Lite has six of Medium's nine. They are copied with their evidence instead of played again."""
    def comparable(run):
        harness = {key: value for key, value in run['harness'].items() if key != 'game_order'}
        return dict(suite=run['suite'], game=run['game'], harness=harness)
    def finished(folder, cell):
        journal = folder / 'cells' / cell['id'] / 'attempts.json'
        return journal.is_file() and first_resolved(load(journal)) is not None
    folders = [folder for folder in folders if folder != results and (folder / 'run.json').is_file()
               and comparable(load(folder / 'run.json')['identity']) == comparable(identity)]
    for cell in cells:
        source = None if finished(results, cell) else next((folder for folder in folders if finished(folder, cell)), None)
        if source:
            target = results / 'cells' / cell['id']
            shutil.rmtree(target, ignore_errors=True)
            shutil.copytree(source / 'cells' / cell['id'], target, ignore=shutil.ignore_patterns('.lock'))
            print(f"{cell['id']:<48} already played", flush=True)


def print_survival_summary(survival):
    if not survival:
        return
    parts = []
    for r in survival['rounds']:
        if r['outcome'] == 'skipped_after_win':
            parts.append(f"R{r['round']} skipped")
        elif r['outcome'] == 'pending':
            parts.append(f"R{r['round']} pending")
        else:
            mins = (r['simulated_seconds'] or 0.0) / 60.0
            parts.append(f"R{r['round']} {shown(r['outcome'])} {mins:.1f}m")
    best = survival['best_outcome']
    if best == 'won':
        headline = f"WON in Round {survival['won_round']} ({survival['best_simulated_seconds']/60:.2f}min)"
    elif best == 'time_limit':
        headline = f"DRAW at {survival['deadline_seconds']/60:.0f}.00min (Round {survival['best_round']})"
    elif best == 'lost':
        headline = f"LOST at {survival['best_simulated_seconds']/60:.2f}/{survival['deadline_seconds']/60:.0f}min (best Round {survival['best_round']})"
    elif best == 'reply_failure':
        headline = (f"REPLY FAILED at {survival['best_simulated_seconds']/60:.2f}/{survival['deadline_seconds']/60:.0f}min "
                    f"(best Round {survival['best_round']})")
    else:
        headline = 'PENDING'
    print(f"Series best: {headline}")
    print('Rounds: ' + ' -> '.join(parts))
    if survival.get('control_best_outcome'):
        print(f"QuantBot Brutal benchmark: {shown(survival['control_best_outcome'])} "
              f"{survival['control_best_simulated_seconds']/60:.2f}min (Round {survival['control_best_round']})")


def filled_elsewhere(paths, cells, harness):
    """Cells of this tier that earlier runs of the same harness, model and effort already resolved.

    A cell counts only when its definition is identical in the earlier run's suite version, so a
    model fills in new tests without replaying old ones. The first resolved run of a cell counts."""
    wanted = {cell['id']: cell_definition(cell) for cell in cells}
    found = {}
    for path in paths:
        earlier = load(path)
        suite = earlier['suite']
        manifest_path = BENCHMARKS_DIR / (suite['version'] + '.json')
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


def harness_metadata(args, cells, tier_definition=None):
    adaptive = bool(tier_definition and tier_definition.get('adaptive_rounds'))
    configuration = dict(engine=args.engine, model=args.model, effort=args.effort,
                         command=args.command, schedules={cadence: harness_digest(cadence)
                                                         for cadence in sorted({cell['cadence'] for cell in cells})},
                         seconds=60, max_turns=3000, strategy='standing', observation_detail=6,
                         wake_policy='all', management_report=True, describe_match='new-cells-only',
                         billing=args.billing)
    if adaptive:
        configuration['adaptive_rounds'] = True
        configuration['reflection_sha256'] = sha256(HARNESS_DIR / 'agent_seat_reflection.py')
        if not tier_definition.get('stop_on_win'):
            configuration['multi_map'] = True
    if args.base_url:
        # The address of someone's own server is theirs; results are public.
        configuration['base_url'] = 'custom' if args.engine in ('server', 'ollama', 'lmstudio') else args.base_url
    informed = sorted({cell['cadence'] for cell in cells} & INFORMED.keys())
    if informed:
        revision = INFORMED[informed[-1]][0]
        configuration['informed'] = dict(revision=informed[-1], benchmark=not args.no_benchmark,
                                         fix_rounds=0 if args.watch else INFORMED_FIX_ROUNDS,
                                         army_orders=['attack'] if revision > 1 else ['attack', 'retreat', 'auto'])
    if args.watch:
        configuration['live'] = True
    if args.harness_file:
        metadata = load(args.harness_file)
        external = metadata.pop('configuration', {})
        if not isinstance(external, dict):
            raise ValueError('External harness configuration must be a JSON object')
        configuration['external'] = external
        if adaptive and not metadata.get('learns_across_games'):
            raise ValueError('Adaptive multi-round tiers require learns_across_games=true in --harness-file')
        # Validate the complete public block after adding runner-owned fields below.
    else:
        description = (
            'Shipped reference prompt, visible native state, management report, finite standing plans, '
            'and self-contained post-round reflection memory across sequential rounds (same model/engine/effort; '
            'no external memory server or hints). Observer route, cadence-v2, with reply-format correctness patch1.'
            if adaptive else
            'Shipped reference prompt, visible native state, management report and finite standing plans; '
            'no external tools, cross-game memory, coaching or post-game review. Observer route, frozen5311/core '
            'or cadence-v2/new cells, with reply-format correctness patch1.'
        )
        if informed:
            description = INFORMED[informed[-1]][1] + (REFLECTION if adaptive else '') + (LIVE if args.watch else '')
        name = 'agent-seat-informed' if informed else 'agent-seat-reference'
        if args.engine == 'command':
            name, description = 'own-program', "A player's own program, given what the reference seat shows a model."
            configuration['command'] = 'custom'  # It names files on their computer; results are public.
        metadata = dict(name=name, version='1.0.0',
                        repository='https://github.com/dunecity-project/dunecity', engine=args.engine,
                        model_id=args.model, thinking_effort=args.effort,
                        description=description,
                        learns_across_games=adaptive, human_in_the_loop=False)
    metadata['seat_route'] = 'observer'
    return harness_block(metadata, engine=args.engine, model_id=args.model,
                         thinking_effort=args.effort, configuration=configuration,
                         game_order=[cell['id'] for cell in cells])


def record_references(cells, runtime, args):
    """Play a tier's native reference games on the installed game: RESULTS/controls/CELL.json for each, which
    benchmarks/dune-bench/publish-controls.py turns into a new suite's published references."""
    def play(cell):
        return cell, control_for(cell, runtime, args, args.results, game_environment())
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for cell, control in pool.map(play, cells):
            print(f"{cell['id']:<48} {shown(control['outcome']):<14} {control['simulated_seconds']/60:6.2f}min  digest={control['digest']}", flush=True)
    atomic_json(args.results / 'runtime.json', game_block(runtime))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--suite', default='dune-bench', help='Suite id or explicit manifest path')
    parser.add_argument('--suite-version',
                        help="Suite manifest version (default: the result's or resumed run's own version, else the newest)")
    parser.add_argument('--tier', help="One of the manifest's tiers (default: the first of its player tests)")
    parser.add_argument('--fill-gaps', type=Path, nargs='+', default=[], metavar='RESULT',
                        help='Earlier result.json files of this harness, model and effort: play only the cells they did not resolve')
    parser.add_argument('--engine', choices=ALL_ENGINES, default=None,
                        help='Model provider: claude, codex, chatgpt, omp, openai, anthropic, gemini, openrouter, '
                             'xai, groq, deepseek, mistral, ollama, lmstudio, server, minimax, or command')
    parser.add_argument('--model', help='Exact model ID supported by the selected engine; required for play (unless --agent is used)')
    parser.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default=None)
    parser.add_argument('--base-url', help='Custom OpenAI-compatible base URL (for server, ollama, lmstudio, or openai)')
    parser.add_argument('--api-key-env', help='Environment variable holding the API key (default: provider standard)')
    parser.add_argument('--agent', metavar='ID',
                        help="Reuse a model profile configured in Dune City (Settings -> AI Models or `dunecity-agent add`)")
    parser.add_argument('--agent-config', type=Path, help='Path to Dune City Agents.ini (used with --agent)')
    parser.add_argument('--command', help='External harness command; {model} is replaced by the model id')
    parser.add_argument('--harness-file', type=Path, help='Public harness metadata JSON')
    parser.add_argument('--billing', choices=('subscription', 'pay_per_use', 'unreported'),
                        help='Cash-cost basis; defaults by provider (pay_per_use for hosted APIs, subscription for chatgpt)')
    parser.add_argument('--results', type=Path, help='Run directory; repeat this exact command to resume')
    parser.add_argument('--game', type=Path, help='The Dune City program to play on (default: the installed one)')
    parser.add_argument('--restart-changed', action='store_true',
                        help='Start over when the results directory holds a run of another game version, model or effort')
    parser.add_argument('--jobs', type=int, default=1, help='Concurrent cells; learning harnesses must use 1')
    parser.add_argument('--watch', metavar='NAME',
                        help='Play live, a category of its own: in a window at normal speed, without waiting for the '
                             'model, one game at a time, with this name for the AI')
    parser.add_argument('--watch-settings', type=Path, metavar='INI',
                        help="With --watch: that person's Dune City.ini, for their window, sound and language")
    parser.add_argument('--reuse', type=Path, nargs='+', default=[], metavar='RESULTS',
                        help='Results folders of other tests: games this model finished there on the same game and '
                             'harness are not played again')
    parser.add_argument('--references-only', action='store_true',
                        help='Only play the native reference games of the tier, or without --tier of the whole '
                             'suite; no model is asked. For recording a new suite')
    parser.add_argument('--infrastructure-retries', type=int, default=2, help='Availability/interruption replays per invocation; configuration errors require a corrected resume')
    parser.add_argument('--retry-delay', type=float, default=30)
    parser.add_argument('--agent-timeout', type=int, default=1800)
    parser.add_argument('--control-cache', type=Path)
    parser.add_argument('--spend-ledger', type=Path, help='Shared MiniMax accounting ledger; contains no API key')
    parser.add_argument('--no-benchmark', action='store_true',
                        help='Informed cells: do not show the model the native control game as a benchmark')
    parser.add_argument('--validate-result', type=Path, help='Validate an existing result and exit without building/playing')
    args = parser.parse_args()
    agent_env = {}
    if args.agent:
        if args.engine:
            parser.error('--agent already names the engine')
        profile, saved_key, agent_home = _load_agent_profile(args.agent, args.agent_config)
        args.engine = profile['provider']
        args.model = args.model or profile['model']  # --model: the exact id behind an alias such as sonnet
        if args.effort is None:
            args.effort = profile['effort']
        if profile.get('base_url'):
            args.base_url = profile['base_url']
        if profile.get('command'):
            args.command = profile['command']
        if args.engine == 'chatgpt':
            agent_env['DUNECITY_CHATGPT_HOME'] = str(agent_home)
        elif saved_key and args.engine in DIRECT_PROVIDERS:
            _, _, default_key_var, _ = DIRECT_PROVIDERS[args.engine]
            target_var = args.api_key_env or default_key_var or 'DUNE_BENCH_API_KEY'
            args.api_key_env = target_var
            if not os.environ.get(target_var):
                agent_env[target_var] = saved_key
    if args.engine is None:
        args.engine = 'minimax'
    if args.effort is None:
        args.effort = 'auto' if args.engine in DIRECT_PROVIDERS and args.engine != 'chatgpt' else 'low'
    if not args.validate_result and not args.references_only and not args.model:
        hints = {
            'minimax': 'MiniMax-M4, MiniMax-M3 or MiniMax-M3.1-Flash',
            'omp': 'an installed provider/model ID, for example openai-codex/gpt-6.1-sol',
            'claude': 'an installed Claude ID, for example claude-sonnet-5-5 or claude-opus-5-5',
            'codex': 'an exact ID from your configured Codex provider model catalogue',
            'antigravity': 'a model from `agy models`, for example gemini-4-neon-low or gemini-helium-low',
            'chatgpt': 'a model on your ChatGPT plan (sign in first with `dunecity-agent login chatgpt`)',
            'anthropic': 'an Anthropic model ID, with ANTHROPIC_API_KEY set',
            'openai': 'an OpenAI model ID, with OPENAI_API_KEY set',
            'gemini': 'a Gemini model ID (e.g. gemini-2.5-pro), with GEMINI_API_KEY set',
            'openrouter': 'an OpenRouter model ID (e.g. anthropic/claude-sonnet-4), with OPENROUTER_API_KEY set',
            'xai': 'an xAI model ID, with XAI_API_KEY set',
            'groq': 'a Groq model ID, with GROQ_API_KEY set',
            'deepseek': 'a DeepSeek model ID, with DEEPSEEK_API_KEY set',
            'mistral': 'a Mistral model ID, with MISTRAL_API_KEY set',
            'ollama': 'a local Ollama model name (e.g. qwen2.5:14b)',
            'lmstudio': 'a local LM Studio model ID',
            'server': 'a model ID on your --base-url server',
            'command': 'the exact model ID your external harness calls',
        }
        parser.error(f'--engine {args.engine} requires --model; supported IDs: {hints[args.engine]}')
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGINT, interrupted)
    if min(args.jobs, args.agent_timeout) < 1 or args.infrastructure_retries < 0 or args.retry_delay < 0:
        parser.error('Jobs/timeouts must be positive; retry count/delay nonnegative')
    if args.watch:
        args.jobs = 1
    if bool(args.command) != (args.engine == 'command'):
        parser.error('--engine command and --command must be used together')
    if args.engine == 'server' and not args.base_url:
        parser.error('--engine server requires --base-url')
    if args.billing is None:
        if args.engine == 'minimax':
            args.billing = 'pay_per_use'
        elif args.engine == 'antigravity':
            args.billing = 'subscription'
        elif args.engine in DIRECT_PROVIDERS:
            args.billing = DIRECT_PROVIDERS[args.engine][3]
        else:
            args.billing = 'unreported'
    if args.suite_version is None:
        args.suite_version = own_suite_version(args) or suite_versions(BENCHMARKS_DIR)[-1]
    manifest_path = (BENCHMARKS_DIR / (args.suite_version + '.json')
                     if args.suite == 'dune-bench' else Path(args.suite).resolve())
    manifest = load(manifest_path)
    args.suite_version = manifest['suite_version']
    if args.validate_result:
        validate_manifest(manifest)
        checked = load(args.validate_result)
        validate_result(checked, manifest)
        reject_local_paths(checked)
        if checked['suite']['manifest_sha256'] != sha256(manifest_path):
            raise ValueError('Result does not identify the exact manifest bytes')
        print('VALID ' + str(args.validate_result))
        print('Model:  ' + wld(cell['outcome'] for cell in checked['cells']))
        print('Native: ' + wld(cell['control']['outcome'] for cell in checked['cells'] if cell['control']['outcome']))
        if checked['summary'].get('survival'):
            print_survival_summary(checked['summary']['survival'])
        return 0
    every_game = args.references_only and args.tier is None
    args.tier = args.tier or manifest.get('player_tests', ['standard'])[0]
    if args.tier not in manifest['tiers']:
        parser.error(f"--tier must be one of: {', '.join(manifest['tiers'])}")
    tier_definition = manifest['tiers'][args.tier]
    cells = [cell for cell in manifest['cells'] if every_game or args.tier in cell['tiers']]
    filled = filled_elsewhere(args.fill_gaps, cells, harness_metadata(args, cells, tier_definition)) if args.fill_gaps else []
    if tier_definition.get('adaptive_rounds') and filled and len(filled) != len(cells):
        raise ValueError('Adaptive multi-round tiers cannot be partially gap-filled; run the full series')
    cells = [cell for cell in cells if cell['id'] not in {row['cell_id'] for row in filled}]
    if args.fill_gaps:
        print(f"Filling gaps: {len(filled)} cells already resolved elsewhere, {len(cells)} to play", flush=True)
    cache_root = Path(os.environ.get('XDG_CACHE_HOME', str(Path.home() / '.cache'))) / 'dune-bench'
    args.results = (args.results or Path.cwd() / 'dune-bench-results'
                    / (now().replace(':', '-') + '-' + uuid.uuid4().hex[:8])).resolve()
    args.control_cache = (args.control_cache or cache_root / 'controls').resolve()
    args.spend_ledger = (args.spend_ledger or args.results / 'spend.json').resolve()
    args.results.mkdir(parents=True, exist_ok=True)
    runtime = installed.describe(args.game or installed.find_game())
    if args.references_only:
        return record_references(cells, runtime, args)
    metadata = harness_metadata(args, cells, tier_definition)
    if metadata['learns_across_games'] and args.jobs != 1:
        parser.error('Cross-game learning requires serial declared game order (--jobs 1)')
    validate_manifest(manifest)
    environment = game_environment()
    environment.update(agent_env)
    environment['AGENT_SEAT_MODEL_CLOCK'] = str(args.results / '.subscription-clock')
    environment['AGENT_SEAT_MODEL_START_SPACING'] = '3'
    environment['DUNE_BENCH_MODEL_ID'] = args.model
    environment['DUNE_BENCH_THINKING_EFFORT'] = args.effort
    identity = dict(suite=dict(id=manifest['suite_id'], version=manifest['suite_version'], manifest_sha256=sha256(manifest_path)),
                    tier=args.tier, live=bool(args.watch), game=game_block(runtime),
                    harness=metadata)
    if filled:
        identity['filled_elsewhere'] = filled
    with lock(args.results / '.run.lock'):
        checkpoint = args.results / 'run.json'
        recorded = load(checkpoint) if checkpoint.exists() else None
        if recorded and recorded['identity'] != identity and args.restart_changed:
            print('The game, the model or the benchmark changed: starting over', flush=True)
            shutil.rmtree(args.results / 'cells', ignore_errors=True)
            recorded = None
        if recorded:
            if recorded['identity'] != identity:
                raise ValueError('Resume identity differs (suite, game or harness); choose a new result directory')
        else:
            recorded = dict(run_id=uuid.uuid4().hex, created_at=now(), identity=identity)
            atomic_json(checkpoint, recorded)
        reuse_finished([folder.resolve() for folder in args.reuse], cells, identity, args.results)
        if args.watch:
            own = args.watch_settings and args.watch_settings.is_file()
            (args.results / 'watch.ini').write_bytes(args.watch_settings.read_bytes() if own else b'')
        result = dict(schema_version=1, run_id=recorded['run_id'], created_at=recorded['created_at'],
                      **identity, status='partial', run_before_release=False, self_reported=True,
                      cells=[], pending_cells=[cell['id'] for cell in cells], pending_attempts=[],
                      summary=summarize([], len(cells), args.tier, gap_fill=bool(filled),
                                        tier_definition=tier_definition, tier_cells=cells),
                      notes=['Self-reported; digests establish matched execution, not remote attestation.',
                             'First resolved attempt scores; infrastructure cut-offs are retained and replayed.',
                             'Historical controls are context only; this run uses exact current binary/data controls.'])
        validate_document(result, 'result')
        completed = {}
        skipped_after_win = []
        def save():
            skipped_ids = {row['cell_id'] for row in skipped_after_win}
            result['cells'] = [completed[cell['id']] for cell in cells if cell['id'] in completed]
            if skipped_after_win:
                result['skipped_after_win'] = list(skipped_after_win)
            else:
                result.pop('skipped_after_win', None)
            result['pending_cells'] = [cell['id'] for cell in cells if cell['id'] not in completed and cell['id'] not in skipped_ids]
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
                                          gap_fill=bool(filled), tier_definition=tier_definition,
                                          tier_cells=cells, skipped_after_win=skipped_after_win)
            validate_result(result, manifest)
            atomic_json(args.results / 'result.json', result)
        save()
        futures = {}
        if tier_definition.get('adaptive_rounds'):
            won_in = {}
            prior_memory = {}
            prior_rounds = {}
            prior_attempts = {}
            stop_on_win = bool(tier_definition.get('stop_on_win'))
            multi_map = not stop_on_win
            for cell in cells:
                series_id = cell['series_id']
                if stop_on_win and series_id in won_in:
                    won_round, won_cell_id = won_in[series_id]
                    skipped_after_win.append(dict(
                        cell_id=cell['id'], series_id=series_id, round=cell['round'],
                        won_round=won_round, won_cell_id=won_cell_id))
                    print(f"{cell['id']:<48} skipped (won in Round {won_round})", flush=True)
                    save()
                    continue
                history = prior_rounds.setdefault(series_id, [])
                attempt_history = prior_attempts.setdefault(series_id, [])
                cell_dir = args.results / 'cells' / cell['id']
                cell_dir.mkdir(parents=True, exist_ok=True)
                prior_rounds_path = cell_dir / 'prior-rounds.json'
                atomic_json(prior_rounds_path, history)
                row = play_cell(cell, runtime, args, args.results, environment,
                                prior_memory=prior_memory.get(series_id),
                                prior_rounds_path=prior_rounds_path,
                                multi_map=multi_map)
                if row is None:
                    STOP.set()
                    save()
                    break
                completed[cell['id']] = row
                resolved_attempt = first_resolved(load(cell_dir / 'attempts.json'))
                resolved_dir = (args.results / resolved_attempt['score_path']).parent
                hist_entry = dict(round=cell['round'], outcome=row['outcome'],
                                  simulated_seconds=row['simulated_seconds'])
                if multi_map:
                    hist_entry.update(map=cell['map']['name'], house=cell['house'], difficulty=cell['difficulty'])
                history.append(hist_entry)
                print(f"{cell['id']:<48} {shown(row['outcome']):<14} {row['simulated_seconds']/60:6.2f}min  calls={row['model_calls']}  native={shown(row['control']['outcome'])}", flush=True)
                save()
                if stop_on_win and row['outcome'] == 'won':
                    won_in[series_id] = (cell['round'], cell['id'])
                    continue
                if cell['round'] < cell['total_rounds']:
                    after_rounds_path = cell_dir / 'rounds-after.json'
                    atomic_json(after_rounds_path, history)
                    reflection_block, memory_path = reflect_round(
                        cell, row, args, args.results, environment,
                        prior_memory.get(series_id), after_rounds_path,
                        prior_attempt_dirs=list(attempt_history),
                        multi_map=multi_map)
                    if reflection_block is None:
                        STOP.set()
                        save()
                        break
                    row['reflection'] = reflection_block
                    prior_memory[series_id] = memory_path
                    print(f"{cell['id']:<48} reflection={reflection_block['status']} calls={reflection_block['model_calls']}", flush=True)
                    save()
                attempt_history.append((cell['round'], resolved_dir))
        else:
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
        if result['summary'].get('survival'):
            print_survival_summary(result['summary']['survival'])
        if args.tier == 'smoke':
            print('Smoke checks native setup/agent effects only: not a ranked win rate.')
            if result['status'] == 'failed':
                print('Smoke failed: each setup cell needs a valid model reply and a completed building or produced army item.', file=sys.stderr)
                return 1
        if result['status'] != 'completed':
            if CLOSED.is_set():
                print('Stopped: the game window was closed', flush=True)
                return WINDOW_CLOSED
            print(f'Stopped: {stopped_because(result, args.results)}', flush=True)
            return 2
        return 0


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
