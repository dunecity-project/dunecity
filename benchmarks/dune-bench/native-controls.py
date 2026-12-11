#!/usr/bin/env python3
"""Free native controls and controller-arrangement audits; never invokes a model or builds."""
import argparse
from collections import defaultdict
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
MODES = ('seat-none', 'all-ai')
sys.path.insert(0, str(ROOT / 'tools/dune-bench'))
from prepare import native_roster, observer_roster
from common import fighter_difficulty, scenario_sides, suite_versions


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(chunk)
    return value.hexdigest()


def save(path, value):
    Path(path).write_text(json.dumps(value, indent=2) + '\n')


def roster(cell):
    if scenario_sides(cell):
        return scenario_sides(cell)
    house = cell['house']
    other = 'atreides' if house == 'harkonnen' else 'harkonnen'
    sides = [f'{house}:1:qBot{cell["difficulty"].title()}',
             f'{other}:2:qBot{cell["difficulty"].title()}']
    if cell['start_slot']:
        sides.reverse()
    return ','.join(sides)


def map_arguments(cell, source):
    terrain = cell['map']
    if terrain['source'] != 'generated':
        path = source / terrain['source']
        if digest(path) != terrain['sha256']:
            raise ValueError(f'Authored map hash mismatch: {path}')
        return None, path
    kit = cell['starting_kit']
    return (f'size={terrain["size"]},base={kit["base"]},army={kit["army_selector"]},'
            f'city={kit["city_selector"]},seed={terrain["seed"]},tech={cell["tech"]},'
            f'credits={cell["credits"]},symmetric={int(terrain["symmetric"])}'), None


def telemetry(profile):
    """Measured snapshots only: never interpolate a missing four-minute sample."""
    houses = defaultdict(dict)
    for path in sorted(profile.glob('ai-decisions/*/events.jsonl')):
        with path.open() as stream:
            for line in stream:
                event = json.loads(line)
                if event['event'] != 'state_snapshot':
                    continue
                house = str(event['house'])
                data = event['data']
                seconds = event['cycle'] * 0.016
                row = houses[house]
                actual = data['actual']
                sample = dict(seconds=seconds, cycle=event['cycle'],
                              credits=data['state']['credits'],
                              refineries=actual.get('10', 0), harvesters=actual.get('31', 0),
                              spice_refined=data['economy']['harvested_spice_total'])
                row.setdefault('initial_observation', sample)
                if actual.get('10', 0):
                    row.setdefault('first_refinery_seen_seconds', seconds)
                if seconds <= 240:
                    row['near_four_minutes'] = sample
                row['last_observation'] = sample
    return dict(houses)


def native_log(path):
    checkpoints, final_houses = {}, {}
    scenario = None
    result = None
    proof = dict(observer_roster=[], observing=[], roster=[], finals=[])
    with path.open(errors='replace') as stream:
        for line in stream:
            match = re.search(r'PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+)', line)
            if match:
                checkpoints[match[1]] = str(int(match[2], 16))
                if re.search(r'\bfinal=1\b', line):
                    proof['finals'].append(dict(cycle=int(match[1]), digest=checkpoints[match[1]]))
            row = native_roster(line)
            if row is not None:
                proof['observer_roster'].append(row)
            match = re.search(r'SCENARIO_SETUP:[^\n]*\bobserving=(\d+)\b', line)
            if match:
                proof['observing'].append(int(match[1]))
            match = re.search(r'SCENARIO_ROSTER: house=(\d+) team=(\d+) players=([^\n]+)', line)
            if match:
                proof['roster'].append(dict(house=int(match[1]), team=int(match[2]), players=match[3].strip()))
            for marker in ('SCENARIO_RESULT:', 'SCENARIO_HOUSE:', 'CAMPAIGN_BALANCE_RESULT:'):
                if marker not in line:
                    continue
                fields = dict(re.findall(r'([a-z_]+)=([^\s]+)', line.split(marker, 1)[1]))
                if marker == 'SCENARIO_HOUSE:':
                    final_houses[fields['house']] = fields
                elif marker == 'SCENARIO_RESULT:':
                    scenario = fields
                else:
                    result = fields
    proof['termination'] = result
    return checkpoints, final_houses, scenario, result, proof


def require_observer(outcome, cell, mode):
    proof = outcome['native_evidence']
    controlled = 0 if cell['house'] == 'harkonnen' else 1
    if mode == 'seat-none':
        observer_roster(proof['observer_roster'], house=controlled,
                        player_class='qBot' + fighter_difficulty(cell).capitalize(),
                        preset='none', game_id=outcome['game_id'])
    else:
        roster = proof['roster']
        if not proof['observing'] or set(proof['observing']) != {1} or len(roster) != 2 or \
                {row['house'] for row in roster} != {0, 1} or any('Human' in row['players'] for row in roster):
            raise RuntimeError('Ordinary native execution must prove a real observer and the two-house all-AI roster')
        if {row['team'] for row in roster} != {1, 2} or \
                next(row['team'] for row in roster if row['house'] == controlled) != 1:
            raise RuntimeError('Native roster does not match the controlled duel team')
    final = dict(cycle=outcome['cycle'], digest=outcome['digest'])
    if proof['finals'] != [final] or proof['termination'] is None or \
            int(proof['termination']['cycle']) != outcome['cycle']:
        raise RuntimeError('Native terminal digest/result must match the retained final state')


def run_seat(cell, directory, args, Game):
    skirmish, custom = map_arguments(cell, args.source_root)
    checkpoints = {}
    with Game(args.build_dir, directory, preset='none', seed=cell['game_seed'],
              minutes=cell['time_limit_seconds'] // 60, observer=True,
              mod='vanilla' if cell['mode'] == 'vanilla' else 'dunecity', fog=cell['fog'],
              house=cell['house'], partner_difficulty=fighter_difficulty(cell),
              enemy_difficulty=cell['difficulty'], swap_starts=bool(cell['start_slot']),
              scenario_sides=roster_without_swap(cell), skirmish=skirmish, custom_map=custom,
              game_options=args.source_root / cell['game_options']['path'] if 'game_options' in cell else None,
              timeout=args.timeout, extra_args=['--prebuilt-probe', str(args.prebuilt_probe)],
              loss_on_last_building=cell.get('loss_on_last_building', False),
              concrete_first=cell.get('concrete_first', False)) as game:
        save(directory / 'initial-state.json', game.state)
        capabilities = game.request('get_capabilities')
        rules = {key: capabilities[key] for key in ('plan_building_sites', 'quantbot_ai_plan_building')}
        save(directory / 'capabilities.json', rules)
        if rules['plan_building_sites'] is not True or rules['quantbot_ai_plan_building'] is not False:
            raise RuntimeError('Canonical controls require native geometry planning and forbid QuantBot AI planning')
        state = game.state
        first_yards = [building['at'] for building in state['buildings'] if building['item'] == 2]
        initial_positions = dict(construction_yards=first_yards, mcvs=state.get('mcvs', []))
        # Exact one-minute checkpoints permit ordinary/transport comparison without
        # changing game update order. Wakes may return before the requested cycle.
        target = 3750
        while not state['done']:
            left = target - state['cycle']
            state = game.advance_cycles(left)
            if not first_yards:
                first_yards = [building['at'] for building in state['buildings'] if building['item'] == 2]
            if state['cycle'] == target:
                checkpoints[str(target)] = state['digest']
                target += 3750
        # Save the actual native ACK before draining telemetry/postprocessing.
        # Older frozen helpers impose a separate short Game.end_game() wait.
        state = game.request('end_game')
        save(directory / 'final-state.json', state)
        game.process.wait(timeout=args.timeout)
        if game.process.returncode:
            raise RuntimeError(f'Native backend exited {game.process.returncode}; see {directory / "launcher.log"}')
    checkpoints[str(state['cycle'])] = state['digest']
    _, houses, _, _, proof = native_log(directory / 'game/run.log')
    return dict(outcome=state['outcome'], cycle=state['cycle'],
                simulated_seconds=state['seconds'], digest=state['digest'],
                checkpoints=checkpoints, game_id=state['game_id'], first_yards=first_yards,
                initial_positions=initial_positions, final_houses=houses,
                capabilities=rules, native_evidence=proof)


def roster_without_swap(cell):
    normal = dict(cell, start_slot=0)
    return roster(normal)


def run_plain(cell, directory, args, native_launch):
    skirmish, custom = map_arguments(cell, args.source_root)
    command = [sys.executable, str(args.source_root / 'scenarios/harness/run-campaign-balance.py'),
               '--build-dir', str(args.build_dir), '--prebuilt-probe', str(args.prebuilt_probe),
               '--output-dir', str(directory / 'game'), '--headless-assets', '--local-spectator',
               '--scenario', '--scenario-sides', roster(cell), '--house', cell['house'],
               '--partner-difficulty', cell['difficulty'], '--enemy-difficulty', cell['difficulty'],
               '--seed', str(cell['game_seed']), '--minutes', str(cell['time_limit_seconds'] // 60),
               '--mod', 'vanilla' if cell['mode'] == 'vanilla' else 'dunecity',
               '--wall-timeout', str(args.timeout)]
    command += ['--skirmish', skirmish] if skirmish else ['--custom-map', str(custom)]
    # Ordinary native observer: no agent-seat transport or AGENT_SEAT environment.
    env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
    env.update(BALANCE_LOCAL_SPECTATOR='1', BALANCE_DIGEST_CYCLES='3750')
    save(directory / 'command.json', command)
    with native_launch(args.build_dir, directory), (directory / 'launcher.log').open('w') as log:
        subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT,
                       check=True, timeout=args.timeout + 30)
    checkpoints, houses, scenario, result, proof = native_log(directory / 'game/run.log')
    if scenario is None or result is None:
        raise RuntimeError(f'Missing native result: {directory / "game/run.log"}')
    cycle = int(scenario['cycle'])
    winner = int(scenario['winner_team'])
    outcome = 'time_limit' if winner == 0 else 'won' if winner == 1 else 'lost'
    return dict(outcome=outcome, cycle=cycle, simulated_seconds=cycle * 0.016,
                digest=checkpoints[str(cycle)], checkpoints=checkpoints,
                winner_team=winner, final_houses=houses,
                native_outcome=scenario['outcome'], native_evidence=proof)


def retained_outcome(directory, end_directory, cell_id):
    saved = directory / 'native-outcome.json'
    if saved.is_file():
        return json.loads(saved.read_text())
    if end_directory is None:
        raise ValueError('Missing native outcome: provide --recovery-end-dir with the verbatim recorded end ACK')
    initial_path = directory / 'initial-state.json'
    initial_bytes = initial_path.read_bytes()
    initial = json.loads(initial_bytes)
    end_path = end_directory / (cell_id + '.raw-end.json')
    end_bytes = end_path.read_bytes()
    event = json.loads(end_bytes)
    end = event['data']
    if event['kind'] != 'end' or not end['done'] or event['game_id'] != initial['game_id'] or end['game_id'] != initial['game_id']:
        raise RuntimeError('Recovery requires the actual completed native end ACK for this exact game')
    save(directory / 'recovered-final-state.json', end)
    return dict(outcome=end['outcome'], cycle=end['cycle'], simulated_seconds=end['seconds'],
                digest=end['digest'], checkpoints={str(end['cycle']): end['digest']},
                game_id=end['game_id'], first_yards=None,
                initial_positions=dict(construction_yards=[b['at'] for b in initial['buildings'] if b['item'] == 2],
                                       mcvs=initial.get('mcvs', [])), wall_seconds=None,
                recovered_end_ack=dict(source=str(end_path), record_kind='end',
                    record_sha256=hashlib.sha256(end_bytes).hexdigest(),
                    initial_state_sha256=hashlib.sha256(initial_bytes).hexdigest(),
                    limitations='Shutdown timing and first-deployed-yard samples were not saved; no values are inferred.'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', type=Path,
                        default=Path(__file__).with_name(suite_versions(Path(__file__).parent)[-1] + '.json'))
    parser.add_argument('--cell', action='append', help='Exact cell ID; repeat to choose several')
    parser.add_argument('--modes', default='seat-none', help=','.join(MODES))
    parser.add_argument('--source-root', type=Path, default=ROOT)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path, required=True)
    parser.add_argument('--runtime-receipt', type=Path, required=True)
    parser.add_argument('--source-sha', required=True, help='Actual native build source, not a later checkout HEAD')
    parser.add_argument('--collector-source-sha', help='Immutable collector code commit; separate from the native runtime source')
    parser.add_argument('--data-sha256', help='Runtime receipt data hash, if recorded; never guessed')
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--timeout', type=int, default=1800, help='Per native transport/ordinary-game wall bound')
    parser.add_argument('--collect-only', action='store_true',
                        help='Recover a retained native outcome/end ACK without replaying a game')
    parser.add_argument('--recovery-end-dir', type=Path,
                        help='Directory of verbatim CELL.raw-end.json exports from native kind=end trace records')
    parser.add_argument('--admission-fd', type=int,
                        help='Inherited, held worker game-slot lock descriptor; alternative to the Mac shared policy')
    args = parser.parse_args()
    modes = args.modes.split(',')
    if not modes or any(mode not in MODES for mode in modes):
        parser.error('--modes must select ' + ','.join(MODES))
    for field in ('source_root', 'build_dir', 'prebuilt_probe', 'runtime_receipt', 'results', 'manifest'):
        setattr(args, field, getattr(args, field).resolve())
    policy = args.build_dir.parent.parent / 'agent-seat-admission.json'
    if not args.collect_only:
        if args.admission_fd is not None:
            if args.admission_fd < 3 or not stat.S_ISREG(os.fstat(args.admission_fd).st_mode):
                parser.error('--admission-fd must be an inherited worker slot-lock file descriptor')
            fcntl.flock(args.admission_fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        elif not policy.is_file():
            parser.error(f'Shared native admission policy or held worker slot required: {policy}')
    receipt = json.loads(args.runtime_receipt.read_text())
    if receipt['source_sha'] != args.source_sha:
        parser.error('--source-sha must match the prepared runtime receipt')
    if receipt['binary_sha256'] != digest(args.prebuilt_probe):
        parser.error('--prebuilt-probe must match the prepared runtime receipt')
    if args.data_sha256 is None:
        args.data_sha256 = receipt.get('data_sha256')
    if receipt.get('mod_cache'):
        os.environ['DUNECITY_HEADLESS_MOD_CACHE'] = receipt['mod_cache']
    sys.path.insert(0, str(args.source_root / 'scenarios/harness'))
    from agent_seat import Game, native_launch
    cells = json.loads(args.manifest.read_text())['cells']
    if args.cell:
        selected = set(args.cell)
        cells = [cell for cell in cells if cell['id'] in selected]
        missing = selected - {cell['id'] for cell in cells}
        if missing:
            parser.error('Unknown cells: ' + ','.join(sorted(missing)))
    if any(cell['time_limit_seconds'] % 60 for cell in cells):
        parser.error('The existing Game control accepts whole-minute deadlines')
    # An ordinary arm must pass through the same admission gate as a seat game.
    os.environ.pop('AGENT_SEAT_PLAIN_CONTROL', None)
    identity = dict(source_sha=args.source_sha, binary_sha256=digest(args.prebuilt_probe),
                    data_sha256=args.data_sha256, runtime_receipt=str(args.runtime_receipt),
                    runtime_receipt_sha256=digest(args.runtime_receipt),
                    driver_sha256=digest(__file__), manifest_sha256=digest(args.manifest),
                    source_root=str(args.source_root), collector_source_sha=args.collector_source_sha,
                    seat_route='observer')
    args.results.mkdir(parents=True, exist_ok=True)
    for cell in cells:
        for mode in modes:
            directory = args.results / cell['id'] / mode
            # Never overwrite or rerun a resolved attempt implicitly.
            if (directory / 'native-control.json').exists():
                raise FileExistsError(f'Resolved control already exists: {directory}')
            if args.collect_only:
                outcome = retained_outcome(directory, args.recovery_end_dir, cell['id'])
                _, houses, _, _, proof = native_log(directory / 'game/run.log')
                outcome['final_houses'] = houses
                outcome['native_evidence'] = proof
                # The earlier collector never queried capabilities. Do not invent
                # a per-case capability observation when recovering its native result.
                capability_path = directory / 'capabilities.json'
                outcome['capabilities'] = json.loads(capability_path.read_text()) if capability_path.is_file() else None
            else:
                directory.mkdir(parents=True, exist_ok=False)
                save(directory / 'cell.json', cell)
                started = time.monotonic()
                outcome = run_seat(cell, directory, args, Game) if mode == 'seat-none' else run_plain(
                    cell, directory, args, native_launch)
                outcome['wall_seconds'] = time.monotonic() - started
                save(directory / 'native-outcome.json', outcome)
            summary_path = directory / 'game/summary.json'
            summary = json.loads(summary_path.read_text())
            if summary['probeBinaryHash'] != identity['binary_sha256']:
                raise RuntimeError('Executed probe differs from the pinned native binary')
            require_observer(outcome, cell, mode)
            result = dict(schema_version=1, cell_id=cell['id'], mode=mode, cell=cell,
                          seat_route='observer',
                          provenance=identity, native_summary_source_sha=summary.get('sourceCommit'),
                          native_source_fingerprint_sha256=summary.get('sourceFingerprint'),
                          native_summary_sha256=digest(summary_path),
                          native_log_sha256=digest(directory / 'game/run.log'),
                          income_counter='state_snapshot.economy.harvested_spice_total',
                          model_calls=0, cost_usd=0,
                          houses=telemetry(directory / 'game/profile'), **outcome)
            save(directory / 'native-control.json', result)
            print(json.dumps(dict(cell_id=cell['id'], mode=mode, outcome=result['outcome'],
                                  seconds=result['simulated_seconds'], evidence=str(directory))), flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
