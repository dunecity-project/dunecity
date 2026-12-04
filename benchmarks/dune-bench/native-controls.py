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


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(chunk)
    return value.hexdigest()


def save(path, value):
    Path(path).write_text(json.dumps(value, indent=2) + '\n')


def roster(cell):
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
    with path.open(errors='replace') as stream:
        for line in stream:
            match = re.search(r'PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+)', line)
            if match:
                checkpoints[match[1]] = str(int(match[2], 16))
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
    return checkpoints, final_houses, scenario, result


def run_seat(cell, directory, args, Game):
    skirmish, custom = map_arguments(cell, args.source_root)
    checkpoints = {}
    with Game(args.build_dir, directory, preset='none', seed=cell['game_seed'],
              minutes=cell['time_limit_seconds'] // 60, observer=True,
              mod='vanilla' if cell['mode'] == 'vanilla' else 'dunecity', fog=cell['fog'],
              house=cell['house'], partner_difficulty=cell['difficulty'],
              enemy_difficulty=cell['difficulty'], swap_starts=bool(cell['start_slot']),
              scenario_sides=roster_without_swap(cell), skirmish=skirmish, custom_map=custom,
              timeout=args.timeout, extra_args=['--prebuilt-probe', str(args.prebuilt_probe)]) as game:
        save(directory / 'initial-state.json', game.state)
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
        state = game.end_game()
        save(directory / 'final-state.json', state)
    checkpoints[str(state['cycle'])] = state['digest']
    _, houses, _, _ = native_log(directory / 'game/run.log')
    return dict(outcome=state['outcome'], cycle=state['cycle'],
                simulated_seconds=state['seconds'], digest=state['digest'],
                checkpoints=checkpoints, game_id=state['game_id'], first_yards=first_yards,
                initial_positions=initial_positions, final_houses=houses)


def roster_without_swap(cell):
    normal = dict(cell, start_slot=0)
    return roster(normal)


def run_plain(cell, directory, args, native_launch):
    skirmish, custom = map_arguments(cell, args.source_root)
    command = [sys.executable, str(args.source_root / 'tests/ai/run-campaign-balance.py'),
               '--build-dir', str(args.build_dir), '--prebuilt-probe', str(args.prebuilt_probe),
               '--output-dir', str(directory / 'game'), '--headless-assets', '--agent-seat', 'none',
               '--local-spectator',
               '--scenario', '--scenario-sides', roster(cell), '--house', cell['house'],
               '--partner-difficulty', cell['difficulty'], '--enemy-difficulty', cell['difficulty'],
               '--seed', str(cell['game_seed']), '--minutes', str(cell['time_limit_seconds'] // 60),
               '--mod', 'vanilla' if cell['mode'] == 'vanilla' else 'dunecity',
               '--wall-timeout', str(args.timeout)]
    command += ['--skirmish', skirmish] if skirmish else ['--custom-map', str(custom)]
    # Same real observer arrangement, but uninterrupted ordinary execution:
    # no transport and no external decisions. Never reintroduce an idle human.
    env = dict(os.environ, AGENT_SEAT_PRESET='none', AGENT_SEAT_PLAIN_CONTROL='1',
               AGENT_SEAT_OBSERVER='1', AGENT_SEAT_FOG=str(int(cell['fog'])))
    for key in ('AGENT_SEAT_READ_FD', 'AGENT_SEAT_WRITE_FD', 'AGENT_SEAT_GAME_ID', 'AGENT_SEAT_LOG'):
        env.pop(key, None)
    save(directory / 'command.json', command)
    with native_launch(args.build_dir, directory), (directory / 'launcher.log').open('w') as log:
        subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT,
                       check=True, timeout=args.timeout + 30)
    checkpoints, houses, scenario, result = native_log(directory / 'game/run.log')
    if scenario is None or result is None:
        raise RuntimeError(f'Missing native result: {directory / "game/run.log"}')
    cycle = int(scenario['cycle'])
    winner = int(scenario['winner_team'])
    outcome = 'time_limit' if winner == 0 else 'won' if winner == 1 else 'lost'
    return dict(outcome=outcome, cycle=cycle, simulated_seconds=cycle * 0.016,
                digest=checkpoints[str(cycle)], checkpoints=checkpoints,
                winner_team=winner, final_houses=houses,
                native_outcome=scenario['outcome'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', type=Path, default=Path(__file__).with_name('1.0.0.json'))
    parser.add_argument('--cell', action='append', help='Exact cell ID; repeat to choose several')
    parser.add_argument('--modes', default='seat-none', help=','.join(MODES))
    parser.add_argument('--source-root', type=Path, default=ROOT)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path, required=True)
    parser.add_argument('--runtime-receipt', type=Path, required=True)
    parser.add_argument('--source-sha', required=True, help='Actual native build source, not a later checkout HEAD')
    parser.add_argument('--data-sha256', help='Runtime receipt data hash, if recorded; never guessed')
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--timeout', type=int, default=1800, help='Per native transport/ordinary-game wall bound')
    parser.add_argument('--collect-only', action='store_true',
                        help='Summarize retained native-outcome.json without replaying a game')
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
    sys.path.insert(0, str(args.source_root / 'tests/ai'))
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
                    source_root=str(args.source_root), seat_route='observer')
    args.results.mkdir(parents=True, exist_ok=True)
    for cell in cells:
        for mode in modes:
            directory = args.results / cell['id'] / mode
            # Never overwrite or rerun a resolved attempt implicitly.
            if (directory / 'native-control.json').exists():
                raise FileExistsError(f'Resolved control already exists: {directory}')
            if args.collect_only:
                outcome = json.loads((directory / 'native-outcome.json').read_text())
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
            controllers = outcome['final_houses']
            if not controllers or any('HumanPlayer' in house['players'] for house in controllers.values()):
                raise RuntimeError('Canonical controls require observed all-AI houses, never an idle human')
            result = dict(schema_version=1, cell_id=cell['id'], mode=mode, cell=cell,
                          seat_route='observer',
                          provenance=identity, native_summary_source_sha=summary.get('sourceCommit'),
                          native_source_fingerprint_sha256=summary.get('sourceFingerprint'),
                          native_summary_sha256=digest(summary_path),
                          income_counter='state_snapshot.economy.harvested_spice_total',
                          model_calls=0, cost_usd=0,
                          houses=telemetry(directory / 'game/profile'), **outcome)
            save(directory / 'native-control.json', result)
            print(json.dumps(dict(cell_id=cell['id'], mode=mode, outcome=result['outcome'],
                                  seconds=result['simulated_seconds'], evidence=str(directory))), flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
