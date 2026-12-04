#!/usr/bin/env python3
"""Matched enemy-only anti-rush studies and exact zero-model OFF transcript replay."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from agent_seat import Game, ROOT

BASE = 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
ARMS = ('rush-spending', 'rush-delay', 'rush-seed', 'rush-mix', 'rush-all')
EVENTS = ('rush_army_spending', 'rush_upgrade_hold', 'rush_economy_seed', 'rush_basic_mix')
ECONOMIC = {'Carryall', 'Harvester', 'MCV', 'Frigate', 'Sandworm'}
ECONOMIC_IDS = {27, 30, 31, 34, 38}  # data.h, same vanilla types as above.
BASIC_IDS = {36, 41, 42, 43}  # Quad, Tank, Trike, Raider Trike.


def army_value(army):
    return sum(row['value'] for row in army.values() if row['name'] not in ECONOMIC)


def states(directory):
    with (directory / 'turns.jsonl').open() as source:
        for line in source:
            row = json.loads(line)
            if row['kind'] in ('state', 'observed', 'end'):
                yield row['data']


def measure(directory, *, save=False):
    score = json.loads((directory / 'score.json').read_text())
    owner = score['house']
    enemy = 1 if owner == 0 else 0
    samples = list(states(directory))
    curves = {}
    for minute in (2, 4, 6):
        before = [s for s in samples if s['seconds'] <= minute * 60]
        sample = before[-1] if before else samples[0]
        curves[str(minute)] = dict(seconds=sample['seconds'], age_seconds=minute * 60 - sample['seconds'],
            completed=score['seconds'] >= minute * 60, builder_army=army_value(sample['army']),
            quantbot_army=army_value(sample['enemy_army']))
    counts = {owner: Counter(), enemy: Counter()}
    waves = {owner: None, enemy: None}
    pending, born = {}, {}
    effects = Counter()
    first_scramble = first_hold = first_mix = first_seed = None
    damage = army_damage = orders_sent = 0
    for path in sorted((directory / 'game/profile').rglob('events.jsonl')):
        with path.open() as source:
            for line in source:
                row = json.loads(line)
                house, event = row.get('house'), row.get('event')
                if house not in counts:
                    continue
                counts[house][event] += 1
                data, cycle = row.get('data', {}), row.get('cycle', 0)
                if event == 'ground_hunt' and waves[house] is None:
                    waves[house] = dict(seconds=cycle * .016, details=data)
                if house != enemy:
                    continue
                if event == EVENTS[0]:
                    pending.setdefault((data['builder'], data['item']), []).append(cycle)
                elif event == EVENTS[1] and first_hold is None:
                    first_hold = cycle
                elif event == EVENTS[2] and first_seed is None:
                    first_seed = cycle
                elif event == EVENTS[3] and first_mix is None:
                    first_mix = cycle
                elif event == 'unit_produced':
                    key = (data['builder'], data['item'])
                    born[data['object']] = data['item']
                    if pending.get(key) and cycle > pending[key][0]:
                        pending[key].pop(0)
                        effects['army_orders_completed'] += 1
                    if first_hold is not None and first_hold < cycle <= 22500 and data['item'] not in ECONOMIC_IDS:
                        effects['military_births_after_hold'] += 1
                    if first_mix is not None and first_mix < cycle <= 22500 and data['item'] in BASIC_IDS:
                        effects['basic_births_after_mix'] += 1
                elif event == 'object_built' and data.get('item') == 10 and first_seed is not None and cycle > first_seed:
                    effects['seed_refineries_stood'] += 1
                elif event == 'base_scramble':
                    sent = data.get('sent', 0) + data.get('mission_corrected', 0)
                    orders_sent += sent
                    if sent and first_scramble is None:
                        first_scramble = cycle
                elif event == 'combat_target_hit' and first_scramble is not None and cycle <= first_scramble + 7500:
                    damage += data.get('damage', 0)
                    if data.get('attacker') in born and born[data['attacker']] not in ECONOMIC_IDS:
                        army_damage += data.get('damage', 0)
    summary = json.loads((directory / 'game/summary.json').read_text())
    row = dict(directory=str(directory), arm=score['run'].get('enemy_style') or 'off',
        difficulty=score['run']['enemy_difficulty'], builder_house=owner, seed=score['run']['seed'],
        swapped=score['run'].get('swap_starts', False), map=score['run']['map'],
        preset=score['run']['preset'], outcome=score['outcome'], status=score.get('execution_status'),
        seconds=score['seconds'], curves=curves, quantbot_first_wave=waves[enemy], builder_first_wave=waves[owner],
        activation={event: counts[enemy][event] for event in EVENTS}, effects=dict(effects),
        defence=dict(orders=orders_sent, first_seconds=first_scramble * .016 if first_scramble is not None else None,
            following_120s_damage=damage, following_120s_new_army_damage=army_damage),
        own_switch_activations=sum(counts[owner][e] for e in EVENTS),
        probe_sha256=summary['probeBinaryHash'], source=summary.get('sourceCommit'),
        model=score['run'].get('model'), tokens=score.get('scorecard', {}).get('tokens'),
        final_quantbot_army=army_value(score['enemy_army']), final_builder_army=army_value(score['army']))
    if save:
        (directory / 'anti-rush-measures.json').write_text(json.dumps(row, indent=2) + '\n')
    return row


def run_game(args, arm, difficulty, house, swapped, *, specification=BASE, tag=''):
    seed = 42 if house == 'harkonnen' else 43
    name = f'{tag}{arm}-{difficulty}-{seed}-{house}' + ('-swapped' if swapped else '')
    directory = args.results / name
    if (directory / 'score.json').exists():
        row = measure(directory, save=True)
        if row['status'] != 'completed':
            raise RuntimeError(f'{name}: preserved incomplete game is not a scored result')
        return row
    command = [sys.executable, str(ROOT / 'tests/ai/agent-seat-loop.py'),
        '--build-dir', str(args.build_dir), '--prebuilt-probe', str(args.prebuilt_probe),
        '--results', str(directory), '--house', house, '--minutes', str(args.minutes), '--seed', str(seed),
        '--partner-difficulty', difficulty, '--enemy-difficulty', difficulty, '--build-sha', args.sha,
        '--learning', 'off', '--agent-timeout', '1800', '--skirmish', specification]
    if swapped:
        command.append('--swap-starts')
    if arm != 'off':
        command += ['--enemy-style', arm]
    environment = dict(os.environ)
    environment.pop('MINIMAX_API_KEY', None)
    if args.phase == 'models':
        command += ['--engine', 'minimax', '--model', 'MiniMax-M4', '--minimax-budget', str(args.ledger)]
        environment['MINIMAX_API_KEY'] = args.api_key
    else:
        command += ['--preset', 'none']
    directory.mkdir(parents=True, exist_ok=True)
    (directory / 'command.json').write_text(json.dumps(command, indent=2) + '\n')
    with (directory / 'loop.log').open('w') as output:
        result = subprocess.run(command, env=environment, stdout=output, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(f'{name}: loop exited {result.returncode}; see {directory / "loop.log"}')
    row = measure(directory, save=True)
    if row['own_switch_activations']:
        raise AssertionError('Enemy-only treatment leaked onto the builder commander')
    if arm != 'off':
        log = (directory / 'game/run.log').read_text(errors='replace')
        marker = f'HOUSE_STYLE: house={1 if house == "harkonnen" else 0} style={arm} bots=1'
        if marker not in log:
            raise AssertionError('Native game did not acknowledge the enemy-only overlay')
    print(json.dumps({key: row[key] for key in ('directory', 'arm', 'difficulty', 'outcome', 'seconds', 'activation', 'effects')}), flush=True)
    return row


def replay(args):
    original = args.replay.resolve()
    score = json.loads((original / 'score.json').read_text())
    setup = score['run']
    kwargs = dict(preset=setup['preset'], seed=setup['seed'], minutes=setup['minutes'],
        mod=setup['mod'], level=setup['level'], fog=setup['fog'], skirmish=setup['map'],
        house='harkonnen' if score['house'] == 0 else 'atreides',
        partner_difficulty=setup['partner_difficulty'], enemy_difficulty=setup['enemy_difficulty'],
        swap_starts=setup.get('swap_starts', False), extra_args=['--prebuilt-probe', str(args.prebuilt_probe)])
    checkpoints = orders = 0
    with Game(args.build_dir, args.results, **kwargs) as game:
        with (original / 'turns.jsonl').open() as source:
            for line in source:
                row = json.loads(line)
                expected = row['data']
                if row['kind'] == 'orders':
                    actual = game.send_orders(expected['orders'])
                    orders += 1
                elif row['kind'] == 'results':
                    if actual['results'] != expected['results']:
                        raise AssertionError(f'OFF order receipts changed at batch {orders}')
                elif row['kind'] in ('state', 'observed', 'end'):
                    if expected['turn_id'] > game.state['turn_id']:
                        delta = expected['cycle'] - game.state['cycle']
                        actual = game.advance(max(1, (delta * 16 + 999) // 1000))
                    elif row['kind'] == 'end':
                        actual = game.end_game()
                    else:
                        actual = game.get_state()
                    for key in ('cycle', 'digest', 'outcome', 'turn_id'):
                        if actual[key] != expected[key]:
                            raise AssertionError(f'OFF replay checkpoint {checkpoints} changed {key}: {actual[key]} != {expected[key]}')
                    checkpoints += 1
        if any(game.state[key] != score[key] for key in ('cycle', 'digest', 'outcome', 'turn_id')):
            raise AssertionError('OFF replay did not reproduce its terminal score')
    proof = dict(original=str(original), checkpoints=checkpoints, order_batches=orders, model_calls=0,
        cycle=score['cycle'], digest=score['digest'], outcome=score['outcome'],
        probe_sha256=hashlib.sha256(args.prebuilt_probe.read_bytes()).hexdigest())
    (args.results / 'replay-proof.json').write_text(json.dumps(proof, indent=2) + '\n')
    print(json.dumps(proof), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--phase', choices=('native', 'models', 'ordinary', 'replay', 'report'), required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--sha')
    parser.add_argument('--arms', nargs='+', default=list(ARMS))
    parser.add_argument('--difficulties', nargs='+', default=['hard', 'brutal', 'medium'])
    parser.add_argument('--houses', nargs='+', default=['harkonnen', 'atreides'])
    parser.add_argument('--starts', nargs='+', choices=('normal', 'swapped'), default=['normal', 'swapped'])
    parser.add_argument('--minutes', type=int, default=30)
    parser.add_argument('--ledger', type=Path)
    parser.add_argument('--replay', type=Path)
    parser.add_argument('--sparse', action='store_true', help='Four balanced Hard/Brutal games per standalone arm')
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    if args.phase == 'report':
        rows = [measure(p.parent, save=True) for p in sorted(args.results.rglob('score.json'))]
        (args.results / 'rows.json').write_text(json.dumps(rows, indent=2) + '\n')
        print(json.dumps(dict(games=len(rows))))
        return
    if not args.build_dir or not args.prebuilt_probe:
        parser.error('native execution needs --build-dir and --prebuilt-probe')
    if args.phase == 'replay':
        if not args.replay:
            parser.error('replay needs an original --replay game directory')
        replay(args)
        return
    if args.phase == 'models':
        if not args.ledger or not args.ledger.is_file():
            parser.error('paid work needs an existing task-local ledger with its authorized limit')
        if json.loads(args.ledger.read_text())['limit_nusd'] > 5_000_000_000:
            parser.error('this study is authorized for at most USD 5')
        args.api_key = subprocess.check_output(['agent-op', 'read', 'op://Agent-Operator/platform.minimax.io API Key/credential'], text=True).strip()
        if not args.api_key:
            raise RuntimeError('MiniMax key unavailable')
    rows = []
    try:
        for difficulty in args.difficulties:
            for arm in args.arms:
                for house in args.houses:
                    for start in args.starts:
                        if args.sparse and arm not in ('rush-all', 'off') and (
                                difficulty == 'medium' or (start == 'swapped') != (difficulty == 'brutal')):
                            continue
                        setups = [('army5000-', BASE.replace('army=0', 'army=3')),
                                  ('fortress-', BASE.replace('base=medium', 'base=fortress'))] if args.phase == 'ordinary' else [('', BASE)]
                        for tag, specification in setups:
                            rows.append(run_game(args, arm, difficulty, house, start == 'swapped',
                                specification=specification, tag=tag))
                            (args.results / 'rows.json').write_text(json.dumps(rows, indent=2) + '\n')
    except Exception as error:
        (args.results / 'study-failure.json').write_text(json.dumps(dict(error=str(error)), indent=2) + '\n')
        raise
    finally:
        if hasattr(args, 'api_key'):
            del args.api_key


if __name__ == '__main__':
    main()
