#!/usr/bin/env python3
"""Matched enemy-only anti-rush studies and exact zero-model transcript replay."""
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
ARMS = ('rush-spending', 'rush-delay', 'rush-spend-delay')
EVENTS = ('rush_army_spending', 'rush_upgrade_hold', 'rush_first_wave', 'rush_start_kit_guard', 'rush_first_wave_retry', 'rush_third_refinery')
ECONOMIC = {'Carryall', 'Harvester', 'MCV', 'Frigate', 'Sandworm'}
ECONOMIC_IDS = {27, 30, 31, 34, 38}  # data.h, same vanilla types as above.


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
    opening_peak = 0
    first_floor = None
    for sample in samples:
        if sample['seconds'] > 360:
            break
        value = army_value(sample['enemy_army'])
        opening_peak = max(opening_peak, value)
        if first_floor is None and value >= 2400:
            first_floor = sample['seconds']
    counts = {owner: Counter(), enemy: Counter()}
    waves = {owner: None, enemy: None}
    pending, born = {}, {}
    effects = Counter()
    commander = None
    first_scramble = first_hold = None
    damage = army_damage = orders_sent = 0
    early_damage = early_paid_damage = prewave_paid_damage = 0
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
                elif event == 'rush_first_wave':
                    commander = dict(seconds=cycle * .016, details=data)
                elif event == 'unit_produced':
                    key = (data['builder'], data['item'])
                    born[data['object']] = data['item']
                    if pending.get(key) and cycle > pending[key][0]:
                        pending[key].pop(0)
                        effects['army_orders_completed'] += 1
                    if first_hold is not None and first_hold < cycle <= 22500 and data['item'] not in ECONOMIC_IDS:
                        effects['military_births_after_hold'] += 1
                elif event in ('base_scramble', 'defence_response'):
                    sent = (data.get('sent', 0) + data.get('mission_corrected', 0)
                        if event == 'base_scramble' else data['dispatched'])
                    orders_sent += sent
                    if sent and first_scramble is None:
                        first_scramble = cycle
                elif event == 'combat_target_hit':
                    paid_unit = data.get('attacker') in born and born[data['attacker']] not in ECONOMIC_IDS
                    if cycle <= 22500:
                        early_damage += data.get('damage', 0)
                        if paid_unit:
                            early_paid_damage += data.get('damage', 0)
                            if waves[enemy] is None:
                                prewave_paid_damage += data.get('damage', 0)
                    if first_scramble is not None and cycle <= first_scramble + 7500:
                        damage += data.get('damage', 0)
                        if paid_unit:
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
        combat=dict(first_6m_damage=early_damage, first_6m_paid_unit_damage=early_paid_damage,
            pre_first_wave_paid_unit_damage=prewave_paid_damage),
        opening_army=dict(peak_observed=opening_peak, first_floor_observed_seconds=first_floor),
        first_wave_activation=commander,
        own_switch_activations=sum(counts[owner][e] for e in EVENTS),
        probe_sha256=summary['probeBinaryHash'], source=summary.get('sourceCommit'),
        model=score['run'].get('model'), tokens=score.get('scorecard', {}).get('tokens'),
        scripted_source=score['run'].get('scripted_source'), model_calls=score.get('scorecard', {}).get('agent_calls'),
        final_quantbot_army=army_value(score['enemy_army']), final_builder_army=army_value(score['army']))
    if save:
        (directory / 'anti-rush-measures.json').write_text(json.dumps(row, indent=2) + '\n')
    return row


def _index_off_baselines(directory):
    indexed = {}
    if directory is None:
        return indexed
    for path in sorted(directory.glob('ladder-*/score.json')):
        score = json.loads(path.read_text())
        run = score['run']
        if (score['house'] not in (0, 1) or run.get('engine') != 'minimax'
                or run.get('model') != 'MiniMax-M4' or run.get('enemy_style')
                or run['map'] != BASE or run['preset'] != 'builder'
                or run['partner_difficulty'] != run['enemy_difficulty']):
            continue
        if score.get('execution_status') != 'completed':
            raise RuntimeError(f'Cannot reuse incomplete baseline {path}')
        key = (run['enemy_difficulty'], 'harkonnen' if score['house'] == 0 else 'atreides',
               bool(run.get('swap_starts', False)))
        if key in indexed:
            raise RuntimeError(f'Ambiguous OFF baseline {key}')
        indexed[key] = path.parent
    return indexed


def run_game(args, arm, difficulty, house, swapped, *, specification=BASE, tag=''):
    seed = 42 if house == 'harkonnen' else 43
    name = f'{tag}{arm}-{difficulty}-{seed}-{house}' + ('-swapped' if swapped else '')
    directory = args.results / name
    if (directory / 'score.json').exists():
        row = measure(directory, save=True)
        if row['status'] != 'completed':
            raise RuntimeError(f'{name}: preserved incomplete game is not a scored result')
        return row
    if args.phase == 'models' and arm == 'off':
        baseline = args.off_baselines.get((difficulty, house, swapped))
        if baseline is not None:
            row = measure(baseline)
            if row['own_switch_activations'] or any(row['activation'].values()):
                raise AssertionError('An OFF baseline activated an anti-rush switch')
            row['baseline_reused'] = True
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


def recording(args, house, swapped):
    key = (house, swapped)
    if not hasattr(args, '_recordings'):
        args._recordings = {}
    if key in args._recordings:
        return args._recordings[key]
    owner = 0 if house == 'harkonnen' else 1
    candidates = []
    for path in args.recordings.glob('ladder-hard-*/score.json'):
        score = json.loads(path.read_text())
        setup = score['run']
        if (score['house'] == owner and setup['enemy_difficulty'] == 'hard'
                and setup['partner_difficulty'] == 'hard' and setup['map'] == BASE
                and setup.get('swap_starts', False) == swapped and setup['preset'] == 'builder'
                and setup['seed'] == (42 if house == 'harkonnen' else 43)):
            candidates.append((path.parent, score))
    if len(candidates) != 1:
        raise RuntimeError(f'expected one recorded Hard build for {key}, got {len(candidates)}')
    original, score = candidates[0]
    events, identities = [], {}
    cycle, pending = 0, None
    with (original / 'turns.jsonl').open() as source:
        for line in source:
            row = json.loads(line)
            data = row['data']
            if row['kind'] in ('state', 'observed', 'end'):
                cycle = data['cycle']
                events.append(dict(kind='checkpoint', cycle=cycle, digest=data['digest'], outcome=data['outcome']))
                for building in data['buildings']:
                    identities[building['id']] = (building['item'], tuple(building['at']))
            elif row['kind'] == 'orders':
                pending = dict(kind='orders', cycle=cycle, orders=data['orders'])
            elif row['kind'] == 'results':
                if pending is None:
                    raise AssertionError('recorded results have no orders')
                pending['expected'] = data['results']
                events.append(pending)
                pending = None
    if pending is not None:
        raise AssertionError('recording has orders without results')
    args._recordings[key] = original, score, events, identities
    return args._recordings[key]


def run_scripted(args, arm, difficulty, house, swapped):
    original, source_score, events, identities = recording(args, house, swapped)
    setup = source_score['run']
    name = f'{arm}-{difficulty}-{setup["seed"]}-{house}' + ('-swapped' if swapped else '')
    directory = args.results / name
    if (directory / 'score.json').exists():
        return measure(directory, save=True)
    if directory.exists() and any(directory.iterdir()):
        raise RuntimeError(f'{directory}: preserve incomplete scripted game; do not overwrite it')
    directory.mkdir(parents=True, exist_ok=True)
    native_args = dict(preset='builder', seed=setup['seed'], minutes=args.minutes,
        mod=setup['mod'], level=setup['level'], fog=setup['fog'], skirmish=setup['map'], house=house,
        partner_difficulty=difficulty, enemy_difficulty=difficulty, swap_starts=swapped,
        enemy_style=None if arm == 'off' else arm, extra_args=['--prebuilt-probe', str(args.prebuilt_probe)])
    exact = arm == 'off' and difficulty == 'hard'
    plan_ids, checkpoints, batches, skipped = {}, 0, 0, 0
    with Game(args.build_dir, directory, **native_args) as game, (directory / 'scripted-orders.jsonl').open('w') as receipts:
        limit = game.request('get_capabilities')['advance_cycles_max']

        def advance_to(target):
            while game.state['cycle'] < target and not game.state['done']:
                current = game.state['cycle']
                milestone = next((m for m in (7500, 15000, 22500) if m > current), target)
                stop = min(target, milestone, current + limit)
                result = game.advance_cycles(stop - current)
                if not current < result['cycle'] <= stop:
                    raise AssertionError('native cycle bound was not honored')

        for event in events:
            advance_to(event['cycle'])
            if game.state['cycle'] != event['cycle']:
                if exact:
                    raise AssertionError('scripted OFF ended before its recorded checkpoint')
                break
            if event['kind'] == 'checkpoint':
                state = game.get_state()
                if exact and (state['digest'], state['outcome']) != (event['digest'], event['outcome']):
                    raise AssertionError(f'scripted OFF changed at cycle {event["cycle"]}')
                checkpoints += 1
                continue
            if game.state['done']:
                break
            state = game.get_state()
            current_buildings = {(b['item'], tuple(b['at'])): b['id'] for b in state['buildings']}
            orders, indices, omitted = [], [], []
            for index, original_order in enumerate(event['orders']):
                order = dict(original_order)
                builder = current_buildings.get(identities.get(order['builder']))
                if builder is None:
                    omitted.append(dict(index=index, reason='recorded producer no longer exists'))
                    continue
                order['builder'] = builder
                if order['op'] == 'move_plan':
                    if order['plan_id'] not in plan_ids:
                        omitted.append(dict(index=index, reason='recorded placement was not accepted'))
                        continue
                    order['plan_id'] = plan_ids[order['plan_id']]
                orders.append(order)
                indices.append(index)
            actual = game.send_orders(orders)['results']
            for index, result in zip(indices, actual):
                expected = event['expected'][index]
                if exact and result != expected:
                    raise AssertionError(f'scripted OFF order receipt changed at batch {batches}, index {index}')
                if expected.get('plan_id') is not None and result.get('plan_id') is not None:
                    plan_ids[expected['plan_id']] = result['plan_id']
            if exact and any(event['expected'][entry['index']]['ok'] for entry in omitted):
                raise AssertionError('scripted OFF lost an originally accepted producer or placement')
            skipped += len(omitted)
            receipts.write(json.dumps(dict(cycle=event['cycle'], source_orders=event['orders'],
                orders=orders, results=actual, omitted=omitted)) + '\n')
            batches += 1
        if exact:
            state = game.get_state()
            if any(state[key] != source_score[key] for key in ('cycle', 'digest', 'outcome')):
                raise AssertionError('scripted OFF did not reproduce the recorded terminal game')
        else:
            advance_to(args.minutes * 3750)
        final = game.end_game()
    final['execution_status'] = 'completed'
    final['run'] = dict(setup, minutes=args.minutes, partner_difficulty=difficulty, enemy_difficulty=difficulty,
        enemy_style=None if arm == 'off' else arm, scripted_source=str(original), engine='recorded-build',
        model='recorded-build/no-model', build_sha=args.sha, build_dir=str(args.build_dir),
        prebuilt_probe=str(args.prebuilt_probe), learning='off')
    final['scorecard'] = dict(agent_calls=0, tokens=None)
    (directory / 'score.json').write_text(json.dumps(final, indent=2) + '\n')
    proof = dict(source=str(original), exact_off=exact, checkpoints=checkpoints, order_batches=batches,
        skipped_orders=skipped, model_calls=0)
    (directory / 'scripted-proof.json').write_text(json.dumps(proof, indent=2) + '\n')
    row = measure(directory, save=True)
    if row['own_switch_activations']:
        raise AssertionError('scripted builder received enemy-only switches')
    if arm != 'off':
        marker = f'HOUSE_STYLE: house={1 if house == "harkonnen" else 0} style={arm} bots=1'
        if marker not in (directory / 'game/run.log').read_text(errors='replace'):
            raise AssertionError('Native game did not acknowledge the scripted enemy-only overlay')
    print(json.dumps(dict(directory=str(directory), arm=arm, difficulty=difficulty, outcome=row['outcome'],
        activation=row['activation'], effects=row['effects'], proof=proof)), flush=True)
    return row


def replay(args):
    original = args.replay.resolve()
    score = json.loads((original / 'score.json').read_text())
    setup = score['run']
    kwargs = dict(preset=setup['preset'], seed=setup['seed'], minutes=setup['minutes'],
        mod=setup['mod'], level=setup['level'], fog=setup['fog'], skirmish=setup['map'],
        house='harkonnen' if score['house'] == 0 else 'atreides',
        partner_difficulty=setup['partner_difficulty'], enemy_difficulty=setup['enemy_difficulty'],
        swap_starts=setup.get('swap_starts', False),
        enemy_style=args.replay_enemy_style if args.replay_enemy_style is not None else setup.get('enemy_style'),
        extra_args=['--prebuilt-probe', str(args.prebuilt_probe)])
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
                        raise AssertionError(f'Recorded order receipts changed at batch {orders}')
                elif row['kind'] in ('state', 'observed', 'end'):
                    if expected['turn_id'] > game.state['turn_id']:
                        delta = expected['cycle'] - game.state['cycle']
                        actual = game.advance_cycles(max(1, delta))
                    elif row['kind'] == 'end':
                        actual = game.end_game()
                    else:
                        actual = game.get_state()
                    for key in ('cycle', 'digest', 'outcome', 'turn_id'):
                        if actual[key] != expected[key]:
                            raise AssertionError(f'Replay checkpoint {checkpoints} changed {key}: {actual[key]} != {expected[key]}')
                    checkpoints += 1
        if any(game.state[key] != score[key] for key in ('cycle', 'digest', 'outcome', 'turn_id')):
            raise AssertionError('Replay did not reproduce its terminal score')
    proof = dict(original=str(original), checkpoints=checkpoints, order_batches=orders, model_calls=0,
        cycle=score['cycle'], digest=score['digest'], outcome=score['outcome'],
        probe_sha256=hashlib.sha256(args.prebuilt_probe.read_bytes()).hexdigest(), enemy_style=kwargs['enemy_style'])
    (args.results / 'replay-proof.json').write_text(json.dumps(proof, indent=2) + '\n')
    print(json.dumps(proof), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--phase', choices=('native', 'scripted', 'models', 'ordinary', 'replay', 'report'), required=True)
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
    parser.add_argument('--replay-enemy-style', help='Apply a different enemy overlay while retaining every exact replay assertion')
    parser.add_argument('--recordings', type=Path, help='Read-only M4 ladder directory for recorded Hard build orders')
    parser.add_argument('--off-baseline-root', type=Path, help='Read-only completed M4 OFF ladder with matching setup')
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
    if args.phase == 'scripted' and not args.recordings:
        parser.error('scripted rush needs --recordings')
    if args.phase == 'models':
        if not args.ledger or not args.ledger.is_file():
            parser.error('paid work needs an existing task-local accounting ledger')
        args.api_key = subprocess.check_output(['agent-op', 'read', 'op://Agent-Operator/platform.minimax.io API Key/credential'], text=True).strip()
        if not args.api_key:
            raise RuntimeError('MiniMax key unavailable')
        args.off_baselines = _index_off_baselines(args.off_baseline_root)
    rows = []
    try:
        for difficulty in args.difficulties:
            for arm in args.arms:
                for house in args.houses:
                    for start in args.starts:
                        setups = [('army5000-', BASE.replace('army=0', 'army=3')),
                                  ('fortress-', BASE.replace('base=medium', 'base=fortress'))] if args.phase == 'ordinary' else [('', BASE)]
                        for tag, specification in setups:
                            rows.append(run_scripted(args, arm, difficulty, house, start == 'swapped')
                                if args.phase == 'scripted' else run_game(args, arm, difficulty, house, start == 'swapped',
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
