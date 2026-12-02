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


def invoke(args, state, directory):
    payload = json.dumps(state, separators=(',', ':'))
    prompt = INSTRUCTIONS + '\nSTATE:\n' + payload
    if args.command:
        command, stdin = shlex.split(args.command), payload
    else:
        command = (['claude', '-p', prompt, '--output-format', 'text'] if args.engine == 'claude'
                   else ['omp', '-p', '--no-tools', '--tools', '', '--no-session',
                         '--no-context-files', '--no-rules', '--no-skills', prompt])
        stdin = None
    turn = state['turn_id']
    stdout_path, stderr_path = directory / f'turn-{turn}.agent.json', directory / f'turn-{turn}.agent.stderr'
    with stdout_path.open('wb') as stdout, stderr_path.open('wb') as stderr:
        process = subprocess.Popen(command, stdin=subprocess.PIPE if stdin is not None else subprocess.DEVNULL,
                                   stdout=stdout, stderr=stderr, start_new_session=True)
        try:
            process.communicate(None if stdin is None else stdin.encode(), timeout=args.agent_timeout)
            if process.returncode:
                raise RuntimeError(f'Agent exited {process.returncode}; see {stderr_path}')
        finally:
            # Reap only this invocation, including descendants left by its launcher.
            try:
                os.killpg(process.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
    if stdout_path.stat().st_size > 65536:
        raise ValueError('Agent response exceeds 64 KiB')
    response = json.loads(stdout_path.read_text())
    if response.get('game_id') != state['game_id'] or response.get('turn_id') != turn:
        raise ValueError('Agent response has wrong game_id or turn_id')
    if not isinstance(response.get('orders'), list):
        raise ValueError('Agent must return an orders array')
    return response['orders']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    arguments(parser)
    parser.add_argument('--engine', choices=('omp', 'claude'), default='omp')
    parser.add_argument('--command', help='Alternative command (no shell): reads raw state JSON on stdin')
    parser.add_argument('--agent-timeout', type=int, default=120)
    parser.add_argument('--seconds', type=int, default=30)
    parser.add_argument('--max-turns', type=int, default=1000)
    args = parser.parse_args()
    if args.agent_timeout <= 0 or args.max_turns <= 0 or not 1 <= args.seconds <= 300:
        parser.error('positive timeouts/turn bound and seconds in 1..300 required')
    with game_from_args(args) as game:
        for _ in range(args.max_turns):
            state = game.get_state()
            if state['done']:
                break
            orders = invoke(args, state, game.results)
            receipts = game.send_orders(orders)
            state = game.advance(args.seconds)
            print(json.dumps({'turn_id': state['turn_id'], 'economy': state['economy'],
                              'results': receipts['results']}, separators=(',', ':')), flush=True)
        final = game.end_game()
        (game.results / 'score.json').write_text(json.dumps(final, indent=2) + '\n')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
