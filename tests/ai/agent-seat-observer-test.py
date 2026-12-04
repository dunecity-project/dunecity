#!/usr/bin/env python3
"""Real-engine observer parity and deterministic old/new builder comparison."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from agent_seat import Game, ROOT, native_launch

FIXTURE = 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
COMMANDER_FIELDS = ('posture', 'attack_timer_cycles', 'rally', 'military_value', 'military_budget', 'readiness')


def check(value, message):
    if not value:
        raise AssertionError(message)


@contextmanager
def digest_interval():
    old = os.environ.get('BALANCE_DIGEST_CYCLES')
    os.environ['BALANCE_DIGEST_CYCLES'] = '3750'
    try:
        yield
    finally:
        if old is None:
            os.environ.pop('BALANCE_DIGEST_CYCLES', None)
        else:
            os.environ['BALANCE_DIGEST_CYCLES'] = old


def options(probe_args, *, observer=True, preset='none', custom=False):
    values = dict(observer=observer, preset=preset, seed=43, minutes=30, house='atreides',
                  partner_difficulty='hard', enemy_difficulty='hard', extra_args=probe_args)
    if custom:
        values['custom_map'] = ROOT / 'data/maps/singleplayer/2P - 64x64 - Duality.ini'
    else:
        values['skirmish'] = FIXTURE
    return values


def rule_snapshot(game):
    capabilities = game.request('get_capabilities')
    rules = {key: capabilities[key] for key in ('plan_building_sites', 'quantbot_ai_plan_building')}
    check(not rules['quantbot_ai_plan_building'], 'canonical observer fixture unexpectedly enabled QuantBot AI planning')
    return rules


def advance_to(game, cycle):
    while game.state['cycle'] < cycle and not game.state['done']:
        game.advance_cycles(min(cycle - game.state['cycle'], 18750))
    check(game.state['cycle'] == cycle, 'native game ended before the requested checkpoint')
    return game.state


def ordinary_control(game, destination, checkpoints):
    command = list(game.command)
    command[command.index('--output-dir') + 1] = str(destination)
    command[command.index('--wall-timeout') + 1] = '120'
    index = command.index('--agent-seat')
    del command[index:index + 2]
    env = {key: value for key, value in game.env.items() if not key.startswith('AGENT_SEAT_')}
    env.update(BALANCE_LOCAL_SPECTATOR='1', BALANCE_DIGEST_CYCLES='3750')
    with native_launch(command[command.index('--build-dir') + 1], destination), destination.with_suffix('.log').open('w') as log:
        subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    samples = {int(cycle): str(int(digest, 16)) for cycle, digest in re.findall(
        r'PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+)', (destination / 'run.log').read_text())}
    check(all(cycle in samples for cycle in checkpoints), 'ordinary all-AI omitted a matching checkpoint')
    return {str(cycle): samples[cycle] for cycle in checkpoints}


def parity_case(build, results, probe_args, *, custom=False):
    name = 'cy' if custom else 'ready-medium'
    with digest_interval(), Game(build, results / name, **options(probe_args, custom=custom)) as game:
        rules = rule_snapshot(game)
        samples = {'0': str(game.state['digest'])}
        state = advance_to(game, 3750)
        samples['3750'] = str(state['digest'])
        while not game.state['done']:
            game.advance(300)
        final = game.end_game()
        samples[str(final['cycle'])] = str(final['digest'])
        ordinary = ordinary_control(game, results / (name + '-ordinary'), [int(cycle) for cycle in samples])
    check(samples == ordinary, f'{name}: observer none changed detached all-AI: {samples} != {ordinary}')
    return dict(fixture=name, checkpoints=samples, ordinary_checkpoints=ordinary, match=True, rules=rules,
                terminal_cycle=final['cycle'], terminal_outcome=final['outcome'])


def scripted_orders(state):
    """Fixed item decisions from owned legal options, never concrete fallback spam."""
    credits, orders = state['economy']['credits'], []
    for builder in state['builders']:
        if not builder['idle']:
            continue
        choices = [option for option in builder['options'] if not option['at_unit_cap'] and option['cost'] <= credits]
        if any('sites' in option for option in choices):
            choice = next((option for option in choices if option['item'] == 18 and option.get('sites')), None)
            if choice:
                orders.append(dict(op='plan', builder=builder['id'], item=choice['item'], at=choice['sites'][0]))
        else:
            choice = min((option for option in choices if option.get('supports_repeat')), key=lambda option: (option['cost'], option['item']), default=None)
            if choice:
                orders.append(dict(op='queue', builder=builder['id'], item=choice['item']))
        if choice:
            credits -= choice['cost']
    return orders


def sample(state, phase):
    return dict(cycle=state['cycle'], phase=phase, digest=state['digest'],
                commander={key: state['partner'][key] for key in COMMANDER_FIELDS},
                credits=state['economy']['credits'], army_value_built=state['economy']['army_value_built'],
                placed_buildings=state['activation']['placed_buildings'])


def builder_trace(build, results, probe_args, *, observer):
    route = 'observer' if observer else 'idle-human'
    trace, orders_count = [], 0
    with Game(build, results / route, **options(probe_args, observer=observer, preset='builder')) as game:
        rules = rule_snapshot(game)
        while not game.state['done']:
            state = game.state
            trace.append(sample(state, 'decision'))
            orders = scripted_orders(state)
            receipt = game.send_orders(orders)
            check(all(row['ok'] for row in receipt['results']), f'{route}: deterministic legal order rejected: {receipt}')
            orders_count += len(orders)
            if state['cycle'] == 0:
                trace.append(sample(game.get_state(), 'after-orders'))
                for cycle in range(1, 17):
                    trace.append(sample(advance_to(game, cycle), 'opening'))
            target = min(112500, state['cycle'] + 3750)
            while game.state['cycle'] < target and not game.state['done']:
                game.advance_cycles(target - game.state['cycle'])
        final = game.end_game()
        trace.append(sample(final, 'terminal'))
    check(final['activation']['placed_buildings'] > 0, f'{route}: scripted real buildings never completed')
    check(final['economy']['army_value_built'] > 0, f'{route}: scripted combat production never completed')
    result = dict(route=route, outcome=final['outcome'], cycle=final['cycle'], digest=final['digest'], rules=rules,
                  orders=orders_count, placed_buildings=final['activation']['placed_buildings'],
                  army_value_built=final['economy']['army_value_built'], trace=trace)
    (results / (route + '.json')).write_text(json.dumps(result, indent=2) + '\n')
    return result


def compare_builders(build, results, probe_args):
    old = builder_trace(build, results, probe_args, observer=False)
    new = builder_trace(build, results, probe_args, observer=True)
    left = {(row['cycle'], row['phase']): row for row in old['trace']}
    right = {(row['cycle'], row['phase']): row for row in new['trace']}
    shared = sorted(left.keys() & right.keys(), key=lambda key: (key[0], key[1] != 'decision', key[1]))
    def difference(field):
        key = next((key for key in shared if left[key][field] != right[key][field]), None)
        return dict(cycle=key[0], phase=key[1], idle_human=left[key][field], observer=right[key][field]) if key else None
    return dict(fixture=FIXTURE, seed=43, house='atreides', decision_seconds=60,
                first_observed_world_divergence=difference('digest'),
                first_observed_commander_divergence=difference('commander'),
                sampling='Initial and post-order cycle0; every native cycle1..16; then60-second decisions and native ends. Later first differences are sample bounds, not exact first mutation cycles.',
                idle_human={key: value for key, value in old.items() if key != 'trace'},
                observer={key: value for key, value in new.items() if key != 'trace'})


def cli_case(build, results, probe_args):
    directory = results / 'observer-cli'
    command = [sys.executable, str(ROOT / 'tests/ai/agent-seat-loop.py'), '--build-dir', str(build), *probe_args,
               '--results', str(directory), '--observer', '--preset', 'none', '--minutes', '1',
               '--seconds', '60', '--min-decision-wall-seconds', '0', '--max-turns', '8',
               '--house', 'atreides', '--partner-difficulty', 'hard', '--enemy-difficulty', 'hard', '--skirmish', FIXTURE]
    with (results / 'observer-cli.log').open('w') as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    score = json.loads((directory / 'score.json').read_text())
    check(score['outcome'] == 'time_limit' and score['scorecard']['agent_calls'] == 0, 'observer CLI did not run a real no-model control')
    return dict(cycle=score['cycle'], digest=score['digest'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--compare-builder', action='store_true')
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    results = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    probe_args = ['--prebuilt-probe', str(args.prebuilt_probe)] if args.prebuilt_probe else []
    if not probe_args:
        with Game(args.build_dir, results / 'prepare', **options((), preset='none')) as game:
            game.end_game()
        pointer = results / 'prepare/game/balance-probe-path.txt'
        binary = Path(pointer.read_text().strip()) if pointer.exists() else results / 'prepare/game/balance-probe.app/Contents/MacOS/balance-probe'
        check(binary.is_file(), 'private observer probe was not retained')
        probe_args = ['--prebuilt-probe', str(binary)]
    if args.compare_builder:
        result = compare_builders(args.build_dir, results, probe_args)
    else:
        result = dict(cy=parity_case(args.build_dir, results, probe_args, custom=True),
                      ready_medium=parity_case(args.build_dir, results, probe_args),
                      cli=cli_case(args.build_dir, results, probe_args))
    (results / 'observer-result.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(dict(results=str(results), **result)), flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
