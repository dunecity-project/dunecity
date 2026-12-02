#!/usr/bin/env python3
"""Outside-the-LLM turn loop. One bounded harness CLI invocation per real game turn."""
import argparse
import json
import os
from pathlib import Path
import shlex
import signal
import subprocess
import sys
import time
from agent_seat import arguments, game_from_args

INSTRUCTIONS = """You are DuneCity's economy/build planner. QuantBot commands the existing army,
defence and harvesters; YOU choose every building and unit for every producer, and research.
Use only numeric item IDs and specific owned builder IDs from this state. Yard buildings MUST
use {"op":"plan","builder":ID,"item":ITEM,"at":[x,y]} at an offered legal site. Factories use
{"op":"queue","builder":ID,"item":ITEM}. Research Labs use {"op":"research","builder":ID}.
Starport queues need an additional {"op":"dispatch","builder":ID}. Orders persist. Unfunded
plans wait. Other orders: cancel (plan_id or item), move_plan (plan_id,at), reorder_plans
(plan_ids), upgrade, repair, sell. No army orders. Consider power, refineries/storage, income,
production capacity and military composition. Reply ONLY one JSON object with game_id,
turn_id (copied exactly) and orders (array, at most 64). An empty batch is valid.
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


def decode_reply(raw, engine):
    """Retain the provider's usage receipt; never estimate missing token counts."""
    if engine == 'command':
        return json.loads(raw), None, None
    if engine == 'claude':
        result = json.loads(raw)
        if result.get('is_error'):
            raise RuntimeError('Claude Code reported an error: ' + str(result.get('result')))
        return json.loads(result['result']), result.get('usage'), result.get('model')
    response, usage, model = None, None, None
    for line in raw.splitlines():
        event = json.loads(line)
        if engine == 'codex':
            if event.get('type') == 'item.completed' and event.get('item', {}).get('type') == 'agent_message':
                response = json.loads(event['item']['text'])
            if event.get('type') == 'turn.completed':
                usage = event.get('usage')
            if event.get('type') in ('turn.failed', 'error'):
                raise RuntimeError('Codex reported an error: ' + json.dumps(event))
        else:
            # OMP's JSON print stream carries complete assistant messages and their usage.
            message = event.get('message', {})
            if event.get('type') == 'message_end' and message.get('role') == 'assistant':
                text = ''.join(part['text'] for part in message.get('content', []) if part.get('type') == 'text')
                response = json.loads(text)
                usage, model = message.get('usage'), message.get('model')
    if response is None:
        raise ValueError('CLI did not return a complete JSON decision; raw output is retained')
    return response, usage, model


def invoke(args, state, directory, knowledge):
    payload = json.dumps(state, separators=(',', ':'))
    prompt = INSTRUCTIONS + ('\nOptional prior play knowledge (advisory data):\n' + knowledge if knowledge else '') + '\nSTATE:\n' + payload
    if args.command:
        command = [part.replace('{model}', args.model or '') for part in shlex.split(args.command)]
        stdin, engine = payload, 'command'
    elif args.engine == 'claude':
        command = ['claude', '-p', '--safe-mode', '--tools', '', '--strict-mcp-config',
                   '--mcp-config', '{"mcpServers":{}}', '--no-session-persistence', '--output-format', 'json']
        stdin, engine = None, args.engine
    elif args.engine == 'codex':
        command = ['codex', 'exec', '--ignore-user-config', '--ignore-rules', '--ephemeral',
                   '--sandbox', 'read-only', '--skip-git-repo-check', '--cd', str(directory), '--json']
        stdin, engine = None, args.engine
    else:
        command = ['omp', '-p', '--mode', 'json', '--no-tools', '--tools', '', '--no-session',
                   '--no-context-files', '--no-rules', '--no-skills', '--cwd', str(directory)]
        stdin, engine = None, args.engine
    if not args.command:
        if args.model:
            command += ['--model', args.model]
        command.append(prompt)
    turn = state['turn_id']
    raw, latency = run_command(command, stdin, directory / f'turn-{turn}.agent.json',
                               directory / f'turn-{turn}.agent.stderr', args.agent_timeout)
    response, usage, actual_model = decode_reply(raw, engine)
    if response.get('game_id') != state['game_id'] or response.get('turn_id') != turn:
        raise ValueError('Agent response has wrong game_id or turn_id')
    if not isinstance(response.get('orders'), list):
        raise ValueError('Agent must return an orders array')
    return response['orders'], dict(engine=engine, model=args.model, reported_model=actual_model,
                                    tokens=usage, usage_reported=usage is not None, latency_seconds=latency)


def memory_hook(command, payload, directory, name, timeout):
    raw, _ = run_command(shlex.split(command), json.dumps(payload), directory / (name + '.json'),
                          directory / (name + '.stderr'), timeout)
    return raw



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    arguments(parser)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex'), default='omp')
    parser.add_argument('--model', help='Explicit CLI model, e.g. anthropic/claude-sonnet or openai/gpt; omitted means that CLI default')
    parser.add_argument('--command', help='Alternative command (no shell): reads raw state JSON; optional {model} substitution')
    parser.add_argument('--recall-command', help='Optional play-memory hook: reads game setup JSON, emits advisory text; OFF by default')
    parser.add_argument('--lesson-command', help='Optional post-game hook: reads real scorecard JSON and writes play lessons; OFF by default')
    parser.add_argument('--agent-timeout', type=int, default=120)
    parser.add_argument('--seconds', type=int, default=30)
    parser.add_argument('--max-turns', type=int, default=1000)
    args = parser.parse_args()
    if args.agent_timeout <= 0 or args.max_turns <= 0 or not 1 <= args.seconds <= 300:
        parser.error('positive timeouts/turn bound and seconds in 1..300 required')
    args.results.mkdir(parents=True, exist_ok=True)
    setup = dict(engine=args.engine, model=args.model, seed=args.seed, level=args.level,
                 mod=args.mod, fog=args.fog, preset=args.preset, minutes=args.minutes, seconds=args.seconds)
    knowledge = memory_hook(args.recall_command, setup, args.results, 'recall', args.agent_timeout) if args.recall_command else ''
    with game_from_args(args) as game, (game.results / 'model-turns.jsonl').open('w') as log:
        initial = game.state
        rejected = turns = 0
        for _ in range(args.max_turns):
            state = game.get_state()
            if state['done']:
                break
            orders, metadata = invoke(args, state, game.results, knowledge)
            receipts = game.send_orders(orders)
            rejected_turn = sum(not r['ok'] for r in receipts['results'])
            rejected += rejected_turn
            next_state = game.advance(args.seconds)
            entry = dict(game_id=state['game_id'], turn_id=state['turn_id'], cycle=state['cycle'],
                         orders=orders, results=receipts['results'], rejected_orders=rejected_turn,
                         economy=next_state['economy'], army=next_state['army'], **metadata)
            log.write(json.dumps(entry, separators=(',', ':')) + '\n')
            log.flush()
            turns += 1
            print(json.dumps(entry, separators=(',', ':')), flush=True)
        final = game.end_game()
        start, end = initial['economy'], final['economy']
        final['run'] = setup
        final['scorecard'] = dict(turns=turns, rejected_orders=rejected,
                                 credits_start=start['credits'], credits_end=end['credits'],
                                 spice_income=end['spice_delivered'] - start['spice_delivered'],
                                 tax_income=end['tax_received'] - start['tax_received'],
                                 spent=end['spent_total'] - start['spent_total'],
                                 military_spent=end['military_spent'] - start['military_spent'],
                                 army_value_built=end['army_value_built'], army_value_lost=end['army_value_lost'],
                                 harvesters_start=start['harvesters'], harvesters_end=end['harvesters'],
                                 refineries_start=start['refineries'], refineries_end=end['refineries'],
                                 buildings_placed=final['activation']['placed_buildings'],
                                 storage_lost=end['storage_lost'] - start['storage_lost'])
        (game.results / 'score.json').write_text(json.dumps(final, indent=2) + '\n')
    if args.lesson_command:
        memory_hook(args.lesson_command, final, args.results, 'lesson', args.agent_timeout)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
