#!/usr/bin/env python3
"""Small matched subscription-only seat experiments, sharing one immutable native runtime."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[2]


def available_memory():
    raw = subprocess.check_output(['vm_stat'], text=True)
    size = int(re.search(r'page size of (\d+)', raw)[1])
    counts = dict((key, int(value)) for key, value in re.findall(r'^(Pages [\w ]+):\s+(\d+)\.', raw, re.M))
    return size * sum(counts.get(key, 0) for key in ('Pages free', 'Pages inactive', 'Pages speculative'))


def result_row(directory):
    score = json.loads((directory / 'score.json').read_text())
    card, fight = score['scorecard'], score['scorecard']['fighting']
    return dict(game=directory.name, game_id=score['game_id'], outcome=score['outcome'],
                house=score['house'], status=score['execution_status'], minutes=card['game_seconds'] / 60,
                income=card['income_per_game_minute'], army_built=card['army_value_built'],
                army_lost=card['army_value_lost'], fighting=fight, calls=card['agent_calls'],
                difficulty=score['run']['enemy_difficulty'], seed=score['run']['seed'],
                learning=score['run']['learning'], preset=score['run']['preset'],
                map=score['run']['map'], swap_starts=score['run']['swap_starts'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', type=Path, required=True, help='Immutable build/, probe.app/ and mod-cache/ directory')
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--playbook-dir', type=Path, required=True)
    parser.add_argument('--frozen-playbook-dir', type=Path, help='Read held-out advice here; reviews still update --playbook-dir')
    parser.add_argument('--phase', choices=('ladder', 'learning', 'transfer'), required=True)
    parser.add_argument('--difficulties', default='easy,medium,hard,brutal')
    parser.add_argument('--seeds', default='42,43')
    parser.add_argument('--skirmish', default='size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1')
    parser.add_argument('--custom-map', type=Path)
    parser.add_argument('--house', choices=('harkonnen', 'atreides'), default='harkonnen',
                        help='Controlled faction; counterbalance this separately from starting positions')
    parser.add_argument('--swap-starts', action='store_true')
    parser.add_argument('--minutes', type=int, default=30)
    parser.add_argument('--build-sha', required=True)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex', 'minimax'), default='omp')
    parser.add_argument('--model', default='openai-codex/gpt-6.1-sol')
    parser.add_argument('--minimax-budget', type=Path)
    parser.add_argument('--prebuilt-probe', type=Path, help='Use this pinned probe with the immutable runtime assets')
    parser.add_argument('--max-turns', type=int, default=3000)
    parser.add_argument('--scenario-sides', help='Explicit house:team:qBotDifficulty roster for multi-house maps')
    parser.add_argument('--agent-timeout', type=int, default=1800, help='Bound one provider-advised subscription backoff while native game stays paused')
    parser.add_argument('--model-start-spacing', type=float, default=10, help='Shared seconds between subscription request starts')
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    runtime = args.runtime.resolve()
    env = dict(os.environ, DUNECITY_HEADLESS_MOD_CACHE=str(runtime / 'mod-cache'), AGENT_SEAT_CONCURRENCY_LIMIT='1',
               AGENT_SEAT_MODEL_CLOCK=str(args.playbook_dir.resolve() / '.subscription-call-clock'),
               AGENT_SEAT_MODEL_START_SPACING=str(args.model_start_spacing))
    samples, stop = [], threading.Event()

    def sample():
        while not stop.is_set():
            samples.append(dict(time=time.time(), available_bytes=available_memory()))
            stop.wait(5)

    monitor = threading.Thread(target=sample, daemon=True)
    monitor.start()
    rows = []

    def play(difficulty, seed, arm, snapshot=None):
        if available_memory() < 2 * 1024 ** 3:
            raise RuntimeError('Do not admit a new game below the 2 GiB interactive reserve')
        name = f'{args.phase}-{difficulty}-{seed}-{arm}' + ('-swapped' if args.swap_starts else '')
        directory = args.results / name
        if directory.exists():
            raise ValueError('Refusing to overwrite existing game evidence: ' + str(directory))
        command = [sys.executable, str(ROOT / 'tests/ai/agent-seat-loop.py'),
                   '--build-dir', str(runtime / 'build'), '--prebuilt-probe', str(args.prebuilt_probe.resolve() if args.prebuilt_probe else runtime / 'probe.app/Contents/MacOS/balance-probe'),
                   '--results', str(directory), '--minutes', str(args.minutes), '--seed', str(seed),
                   '--agent-timeout', str(args.agent_timeout),
                   '--house', args.house,
                   '--partner-difficulty', difficulty, '--enemy-difficulty', difficulty,
                   '--build-sha', args.build_sha, '--playbook-dir', str(args.playbook_dir),
                   '--learning', 'on' if arm == 'on' else 'off', '--preset', 'none' if arm == 'control' else 'builder',
                   '--engine', args.engine, '--model', args.model, '--max-turns', str(args.max_turns)]
        command += ['--custom-map', str(args.custom_map.resolve())] if args.custom_map else ['--skirmish', args.skirmish]
        if args.phase != 'ladder':
            command.append('--describe-match')
        if snapshot is not None and arm == 'on':
            command += ['--playbook-input', str(snapshot)]
        if args.swap_starts:
            command.append('--swap-starts')
        if args.minimax_budget:
            command += ['--minimax-budget', str(args.minimax_budget.resolve())]
        if args.scenario_sides:
            command += ['--scenario-sides', args.scenario_sides]
        with (args.results / (name + '.log')).open('w') as log:
            done = subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT)
        # The game score remains evidence even if its separate post-game review failed.
        if (directory / 'score.json').exists():
            row = result_row(directory)
            row['command_returncode'] = done.returncode
            (directory / 'command.json').write_text(json.dumps(command, indent=2) + '\n')
            print(json.dumps(row), flush=True)
        else:
            raise RuntimeError('Game produced no score: ' + name)
        if done.returncode or row['status'] != 'completed' or row['outcome'] not in ('won', 'lost', 'time_limit'):
            raise RuntimeError('Game/review failed or ended without elimination/deadline: ' + name)
        return row

    try:
        with ThreadPoolExecutor(max_workers=1) as pool:
            if args.phase == 'ladder':
                jobs = [(difficulty, seed, arm) for arm in ('agent', 'control')
                        for difficulty in args.difficulties.split(',') for seed in map(int, args.seeds.split(','))]
                futures = [pool.submit(play, *job) for job in jobs]
                rows = [future.result() for future in futures]
                (args.results / 'ladder-rows.json').write_text(json.dumps(rows, indent=2) + '\n')
            else:
                from agent_seat_playbook import load_prompt
                for difficulty in args.difficulties.split(','):
                    for seed in map(int, args.seeds.split(',')):
                        setup = dict(mod='vanilla', map=args.custom_map.name if args.custom_map else args.skirmish,
                                     enemy_difficulty=difficulty)
                        snapshot = args.results / f'{args.phase}-{difficulty}-{seed}.playbook.txt'
                        snapshot.write_text(load_prompt(args.frozen_playbook_dir or args.playbook_dir, setup))
                        futures = [pool.submit(play, difficulty, seed, arm, snapshot) for arm in ('on', 'off')]
                        rows.extend(future.result() for future in futures)
                        (args.results / f'{args.phase}-rows.json').write_text(json.dumps(rows, indent=2) + '\n')
    finally:
        stop.set()
        monitor.join()
        (args.results / f'{args.phase}-memory.json').write_text(json.dumps(samples, indent=2) + '\n')
    print(json.dumps(dict(phase=args.phase, games=len(rows), minimum_available_bytes=min(s['available_bytes'] for s in samples))), flush=True)


if __name__ == '__main__':
    main()
