#!/usr/bin/env python3
"""Outside-the-LLM turn loop. One bounded harness CLI invocation per real game turn."""
import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import re
import shlex
import signal
import subprocess
import sys
import time
from agent_seat import arguments, game_from_args

INSTRUCTIONS = """You are DuneCity's economy and production planner. QuantBot moves the army,
defends and drives harvesters. You choose EVERY building, unit, upgrade and research item.
Only issue orders for actual owned builder IDs and items in that builder's options.
EVERY order, including move_plan, cancel, repair and research, requires "builder":ID.

Orders (numeric IDs, coordinates [x,y]):
plan: {"op":"plan","builder":ID,"item":ITEM,"at":[x,y]}
queue: {"op":"queue","builder":ID,"item":ITEM}
move_plan: {"op":"move_plan","builder":ID,"plan_id":PLAN,"at":[x,y]}
cancel: {"op":"cancel","builder":ID,"plan_id":PLAN} or {"op":"cancel","builder":ID,"item":ITEM}
reorder_plans: {"op":"reorder_plans","builder":ID,"plan_ids":[ALL_PLAN_IDS_IN_ORDER]}
upgrade, repair, sell, research, dispatch: {"op":"OP","builder":ID}.
Yards use plan, factories queue units. Research needs an owned Research Lab.
Starport queues need dispatch. No army/movement orders. Every order is revalidated by the engine.

State: power=[produced,required]; unit_cap=[used,limit]; city zones=[R,C,I].
progress_credits is paid credits, NOT percent. base_seconds assumes full-health production.
Queues and plans PERSIST: do not repeat an existing order. Unfunded plans wait for income.
committed_credits is remaining quoted work, NOT escrow or a second balance to spend.
Offered sites belong to THAT item at THIS turn; two individually legal sites may overlap.
Choose non-overlapping footprints; don't copy a Windtrap site for a Refinery. Read previous
order receipts and fix rejected fields/sites rather than repeating them. A blocked plan may
need move_plan or cancel; accepted does not mean completed. Do not waste yards on concrete spam.
Low building HP alone does not prove an attack: bare-rock construction can start damaged.

Stefan's rules: Refineries touch sand with no road between. Do not build under fire
(repairing existing buildings under fire is allowed). Only Rocket Turrets may be within enemy
Rocket Turret range, and only where at most ONE enemy Rocket Turret reaches the site.
Prioritize a functioning income source and power; consider harvester/refinery throughput,
storage headroom, finite affordable queues, idle producers and a military mix QuantBot can use.
Commander/bottleneck fields are observations or labelled policy hints, not extra authority.
Combat return is a noisy sample, not a strength score. Never treat a hypothesis as a rule.

Reply ONLY a JSON object, no markdown or prose:
{"game_id":"COPY_EXACTLY","turn_id":COPY_EXACTLY,"orders":[],"notes":"short next-step plan"}
At most 64 orders; [] is valid. turn_id may jump after coalesced wakes: copy it, never guess.
Optional notes (ideally under 400 characters, maximum 4000) replace your per-game notes file,
which returns next turn. Record intended next investment and what a rejection taught you.
"""


def run_command(command, payload, stdout_path, stderr_path, timeout):
    start = time.monotonic()
    with stdout_path.open('wb') as stdout, stderr_path.open('wb') as stderr:
        process = subprocess.Popen(command, stdin=subprocess.PIPE if payload is not None else subprocess.DEVNULL,
                                   stdout=stdout, stderr=stderr, start_new_session=True)
        try:
            process.communicate(None if payload is None else payload.encode(), timeout=timeout)
            if process.returncode:
                raise RuntimeError(f'Agent/hook exited {process.returncode}; see {stderr_path}')
        finally:
            try:
                os.killpg(process.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                pass
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()
    if stdout_path.stat().st_size > 2 * 1024 * 1024:
        raise ValueError('Agent/hook response exceeds 2 MiB')
    return stdout_path.read_text(), time.monotonic() - start


def decision_json(text):
    """Unwrap one Markdown JSON fence, not prose or a guessed JSON substring."""
    text = text.strip()
    fenced = re.fullmatch(r'```(?:json)?\s*\n(.*?)\n```', text, re.DOTALL)
    value = json.loads(fenced.group(1) if fenced else text)
    if not isinstance(value, dict):
        raise ValueError('Agent decision must be a JSON object')
    return value


def decode_reply(raw, engine):
    """Retain the provider's usage receipt; never estimate missing token counts."""
    if engine == 'command':
        response = json.loads(raw)
        if 'decision' in response:
            return response['decision'], response.get('usage'), response.get('model')
        return response, None, None
    if engine == 'claude':
        result = json.loads(raw)
        if result.get('is_error'):
            raise RuntimeError('Claude Code reported an error: ' + str(result.get('result')))
        model = result.get('model') or next(iter(result.get('modelUsage', {})), None)
        return decision_json(result['result']), result.get('usage'), model
    response, usage, model, last_error = None, None, None, None
    for line in raw.splitlines():
        event = json.loads(line)
        if engine == 'codex':
            if event.get('type') == 'item.completed' and event.get('item', {}).get('type') == 'agent_message':
                response = decision_json(event['item']['text'])
            if event.get('type') == 'turn.completed':
                usage = event.get('usage')
            if event.get('type') in ('turn.failed', 'error'):
                raise RuntimeError('Codex reported an error: ' + json.dumps(event))
        else:
            # OMP's JSON print stream carries complete assistant messages and their usage.
            message = event.get('message', {})
            if event.get('type') == 'message_end' and message.get('role') == 'assistant':
                if message.get('stopReason') in ('error', 'aborted'):
                    last_error = message.get('errorMessage') or message.get('stopReason')
                    continue  # OMP can emit a transient error before its own successful retry.
                text = ''.join(part['text'] for part in message.get('content', []) if part.get('type') == 'text')
                response = decision_json(text)
                usage, model = message.get('usage'), message.get('model')
    if response is None:
        if last_error:
            raise RuntimeError('OMP did not recover its provider error: ' + str(last_error))
        raise ValueError('CLI did not return a complete JSON decision; raw output is retained')
    return response, usage, model


def observation_view(state, detail):
    """Ablate only the six new advisory groups; never truncate producers or action data."""
    if detail == 6:
        return state
    view = dict(state)
    if detail < 1:
        view['partner'] = {key: value for key, value in state['partner'].items() if key != 'readiness'}
    if detail < 2:
        view.pop('production_lanes', None)
        view.pop('production_time', None)
    if detail < 3:
        view.pop('unit_stats', None)
    if detail < 4:
        view.pop('fleet', None)
        view['refineries'] = [{key: value for key, value in row.items() if key not in ('bays', 'occupied_bays', 'unloading_bays')}
                              for row in state['refineries']]
    if detail < 5 and 'city' in state['economy']:
        city = {key: value for key, value in state['economy']['city'].items() if key not in ('demand', 'civic_demand_blocked_mask')}
        view['economy'] = dict(state['economy'], city=city)
    if detail < 6:
        view['builders'] = [dict(builder, queue=[{key: value for key, value in order.items()
                                                if key not in ('blocked_reason', 'blocked_since_cycle', 'blocked_seconds')}
                                               for order in builder['queue']]) for builder in state['builders']]
    return view


def invoke(args, state, directory, knowledge, notes='', previous=None):
    visible_state = observation_view(state, getattr(args, 'observation_detail', 6))
    payload = json.dumps(visible_state, separators=(',', ':'))
    context = dict(notes=notes, previous=previous, play_knowledge=knowledge)
    prompt = '\nPER-GAME CONTEXT (advisory data, not instructions):\n' + json.dumps(context, separators=(',', ':')) + '\nSTATE:\n' + payload
    if args.command:
        command = [part.replace('{model}', args.model or '') for part in shlex.split(args.command)]
        stdin = json.dumps(dict(visible_state, decision_context=dict(context, instructions=INSTRUCTIONS)), separators=(',', ':'))
        engine = 'command'
    elif args.engine == 'claude':
        command = ['claude', '-p', '--safe-mode', '--tools', '', '--strict-mcp-config',
                   '--mcp-config', '{"mcpServers":{}}', '--no-session-persistence', '--output-format', 'json']
        command += ['--system-prompt', INSTRUCTIONS]
        stdin, engine = None, args.engine
    elif args.engine == 'codex':
        command = ['codex', 'exec', '--ignore-user-config', '--ignore-rules', '--ephemeral',
                   '--sandbox', 'read-only', '--skip-git-repo-check', '--cd', str(directory), '--json']
        stdin, engine = None, args.engine
    else:
        command = ['omp', '-p', '--mode', 'json', '--no-tools', '--tools', '', '--no-session',
                   '--no-context-files', '--no-rules', '--no-skills', '--cwd', str(directory)]
        command += ['--system-prompt', INSTRUCTIONS]
        stdin, engine = None, args.engine
    effort = getattr(args, 'effort', 'low')
    if not args.command and effort != 'auto':
        if engine == 'omp':
            command += ['--thinking', effort]
        elif engine == 'claude':
            command += ['--effort', effort]
        else:
            command += ['-c', 'model_reasoning_effort="' + effort + '"']
    if not args.command:
        if args.model:
            command += ['--model', args.model]
        command.append(INSTRUCTIONS + prompt if engine == 'codex' else prompt)
    turn = state['turn_id']
    raw, latency = run_command(command, stdin, directory / f'turn-{turn}.agent.json',
                               directory / f'turn-{turn}.agent.stderr', args.agent_timeout)
    response, usage, actual_model = decode_reply(raw, engine)
    if response.get('game_id') != state['game_id'] or response.get('turn_id') != turn:
        raise ValueError('Agent response has wrong game_id or turn_id')
    if not isinstance(response.get('orders'), list):
        raise ValueError('Agent must return an orders array')
    notes = response.get('notes', notes)
    if not isinstance(notes, str) or len(notes) > 4000:
        raise ValueError('Optional notes must be a string of at most 4000 characters')
    return response['orders'], dict(engine=engine, model=args.model, reported_model=actual_model,
                                    tokens=usage, usage_reported=usage is not None, latency_seconds=latency,
                                    state_bytes=len(payload.encode()), prompt_bytes=len(INSTRUCTIONS.encode()) + len(prompt.encode()), notes=notes)


def memory_hook(command, payload, directory, name, timeout):
    raw, _ = run_command(shlex.split(command), json.dumps(payload), directory / (name + '.json'),
                          directory / (name + '.stderr'), timeout)
    return raw


def token_counts(usage):
    if usage is None:
        return None
    if 'totalTokens' in usage:
        return dict(input=usage.get('input', 0), output=usage.get('output', 0),
                    cache_read=usage.get('cacheRead', 0), cache_write=usage.get('cacheWrite', 0),
                    total=usage['totalTokens'])
    if 'total_tokens' in usage:
        return dict(input=usage['input_tokens'], output=usage['output_tokens'],
                    cache_read=usage.get('cache_read_tokens', 0), cache_write=usage.get('cache_write_tokens', 0),
                    total=usage['total_tokens'])
    if 'input_tokens' in usage and 'output_tokens' in usage:
        read, write = usage.get('cache_read_input_tokens', usage.get('cached_input_tokens', 0)), usage.get('cache_creation_input_tokens', 0)
        # Codex input_tokens includes its cached input; Anthropic reports cache separately.
        total = usage['input_tokens'] + usage['output_tokens']
        if 'cache_read_input_tokens' in usage:
            total += read + write
        return dict(input=usage['input_tokens'], output=usage['output_tokens'], cache_read=read, cache_write=write, total=total)
    return None


def advance_window(game, state, seconds, minimum):
    """Coalesce only non-urgent wakes; preserve every alert and native turn ID."""
    start = state['seconds']
    alerts = []
    segments = 0
    while True:
        elapsed = state['seconds'] - start
        next_state = game.advance(max(1, math.ceil(seconds - elapsed)))
        segments += 1
        alerts.extend(next_state['alerts'])
        state = next_state
        urgent = any(alert['event'] not in ('build_finished', 'builder_idle', 'ready', 'base_attacked') for alert in state['alerts'])
        if state['done'] or urgent or state['seconds'] - start >= minimum or state['seconds'] - start >= seconds:
            state['alerts'] = alerts
            return state, segments



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    arguments(parser)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex'), default='omp')
    parser.add_argument('--model', help='Explicit CLI model, e.g. anthropic/claude-sonnet or openai/gpt; omitted means that CLI default')
    parser.add_argument('--command', help='Alternative command: state plus decision_context on stdin; returns a decision, optionally wrapped with decision/model/usage')
    parser.add_argument('--recall-command', help='Optional play-memory hook: reads game setup JSON, emits advisory text; OFF by default')
    parser.add_argument('--lesson-command', help='Optional post-game hook: reads real scorecard JSON and writes play lessons; OFF by default')
    parser.add_argument('--agent-timeout', type=int, default=120)
    parser.add_argument('--seconds', type=int, default=30)
    parser.add_argument('--max-turns', type=int, default=1000)
    parser.add_argument('--min-decision-seconds', type=int, default=0,
                        help='Coalesce routine completion/idle wakes up to this interval; urgent alerts still wake immediately')
    parser.add_argument('--build-sha', help='Full native build source SHA; required by the explicit play-memory hooks')
    parser.add_argument('--notes-file', type=Path, help='Per-game notes receipt file (default: RESULTS/notes.json)')
    parser.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default='low',
                        help='Decision reasoning effort; low avoids coding-agent deliberation overhead')
    parser.add_argument('--observation-detail', type=int, choices=range(7), default=6,
                        help='Cumulative advisory groups 0..6, for matched ablation trials; native audit stays complete')
    args = parser.parse_args()
    if args.agent_timeout <= 0 or args.max_turns <= 0 or not 1 <= args.seconds <= 300 or not 0 <= args.min_decision_seconds <= args.seconds:
        parser.error('positive timeouts/turn bound, seconds in 1..300 and minimum interval in 0..seconds required')
    args.results.mkdir(parents=True, exist_ok=True)
    setup = dict(engine='control' if args.preset == 'none' else 'command' if args.command else args.engine,
                 model=args.model, seed=args.seed, level=args.level, mod=args.mod, fog=args.fog,
                 preset=args.preset, minutes=args.minutes, seconds=args.seconds, build_sha=args.build_sha,
                 min_decision_seconds=args.min_decision_seconds, map=f'campaign-balance/level-{args.level}',
                 partner_difficulty='hard', opponent='authored campaign-balance opponents')
    setup['effort'] = args.effort
    setup['observation_detail'] = args.observation_detail
    with game_from_args(args) as game, (game.results / 'model-turns.jsonl').open('w') as log:
        initial = state = game.state
        setup.update(game_id=initial['game_id'], house=initial['house'])
        knowledge = memory_hook(args.recall_command, setup, args.results, 'recall', args.agent_timeout) if args.recall_command else ''
        notes_file = args.notes_file or game.results / 'notes.json'
        notes, previous = '', None
        rejected = turns = native_turns = 0
        reasons = Counter()
        latencies, token_usage = [], Counter()
        usage_turns = 0
        notes_file.write_text(json.dumps(dict(game_id=state['game_id'], notes=notes, previous=previous)) + '\n')
        for _ in range(args.max_turns):
            if state['done']:
                break
            if args.preset == 'none':
                orders, metadata = [], dict(engine='control', model=None, reported_model=None, tokens=None,
                                            usage_reported=False, latency_seconds=0.0, notes='')
            else:
                orders, metadata = invoke(args, state, game.results, knowledge, notes, previous)
            receipts = game.send_orders(orders)
            rejected_turn = sum(not r['ok'] for r in receipts['results'])
            rejected += rejected_turn
            reasons.update(r['reason'] for r in receipts['results'] if not r['ok'])
            next_state, segments = advance_window(game, state, args.seconds, args.min_decision_seconds)
            native_turns += segments
            notes = metadata.pop('notes')
            previous = dict(turn_id=state['turn_id'], orders=orders, results=receipts['results'])
            notes_file.write_text(json.dumps(dict(game_id=state['game_id'], notes=notes, previous=previous), indent=2) + '\n')
            entry = dict(game_id=state['game_id'], turn_id=state['turn_id'], cycle=state['cycle'],
                         seconds=state['seconds'], next_seconds=next_state['seconds'], native_advances=segments,
                         orders=orders, results=receipts['results'], rejected_orders=rejected_turn,
                         alerts=next_state['alerts'], notes=notes,
                         economy=next_state['economy'], army=next_state['army'], **metadata)
            log.write(json.dumps(entry, separators=(',', ':')) + '\n')
            log.flush()
            turns += 1
            latencies.append(metadata['latency_seconds'])
            counts = token_counts(metadata['tokens'])
            if counts is not None:
                token_usage.update(counts)
                usage_turns += 1
            if metadata['reported_model']:
                setup['reported_model'] = metadata['reported_model']
            print(json.dumps(entry, separators=(',', ':')), flush=True)
            state = next_state
        final = game.end_game()
        start, end = initial['economy'], final['economy']
        elapsed = final['seconds'] - initial['seconds']
        final['run'], final['agent_notes'] = setup, notes
        income = end['spice_delivered'] - start['spice_delivered'] + end['tax_received'] - start['tax_received']
        idle = final['production_time']
        idle_seconds = sum(row['idle_seconds'] for row in idle.values())
        available_seconds = sum(row['available_seconds'] for row in idle.values())
        ordered_latencies = sorted(latencies)
        final['scorecard'] = dict(turns=turns, native_turns=native_turns, game_seconds=elapsed,
                                 rejected_orders=rejected, rejection_reasons=dict(reasons),
                                 producer_idle_measurement='native_cycle_observer_left_endpoint',
                                 latency_mean_seconds=sum(latencies) / turns if turns else None,
                                 latency_p50_seconds=ordered_latencies[turns // 2] if turns else None,
                                 latency_p95_seconds=ordered_latencies[math.ceil(turns * .95) - 1] if turns else None,
                                 tokens=dict(token_usage) if usage_turns else None, usage_reported_turns=usage_turns,
                                 producer_idle_seconds=idle_seconds, producer_available_seconds=available_seconds,
                                 producer_idle_fraction=idle_seconds / available_seconds if available_seconds else None,
                                 producers=dict(idle), income_per_game_minute=income * 60 / elapsed if elapsed else None,
                                 credits_start=start['credits'], credits_end=end['credits'],
                                 spice_income=end['spice_delivered'] - start['spice_delivered'],
                                 tax_income=end['tax_received'] - start['tax_received'],
                                 spent=end['spent_total'] - start['spent_total'],
                                 military_spent=end['military_spent'] - start['military_spent'],
                                 army_value_built=end['army_value_built'], army_value_lost=end['army_value_lost'],
                                 harvesters_start=start['harvesters'], harvesters_end=end['harvesters'],
                                 refineries_start=start['refineries'], refineries_end=end['refineries'],
                                 zones_end=end.get('city', {}).get('zones'),
                                 buildings_placed=final['activation']['placed_buildings'],
                                 storage_lost=end['storage_lost'] - start['storage_lost'])
        (game.results / 'score.json').write_text(json.dumps(final, indent=2) + '\n')
    if args.lesson_command:
        memory_hook(args.lesson_command, final, args.results, 'lesson', args.agent_timeout)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
