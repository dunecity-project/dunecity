#!/usr/bin/env python3
"""Ordinary-game digest controls and fixed builder decisions used by Dune Bench Versus."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from contextlib import contextmanager
from agent_seat import ROOT, VersusGame, native_launch

FIXTURE = 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1'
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
CYCLE_SAMPLES = (0, 3750)
def parity_case(build, results, probe_args, *, custom=False):
    name = 'both-none' + ('-cy' if custom else '-medium')
    kwargs = dict(preset='none', opponent_preset='none', minutes=30, seed=43, house='atreides',
                  partner_difficulty='hard', enemy_difficulty='hard', extra_args=probe_args)
    if custom:
        kwargs['custom_map'] = ROOT / 'data/maps/skirmish/Classic/2P - 64x64 - Duality.ini'
    else:
        kwargs['skirmish'] = FIXTURE
    with digest_interval(), VersusGame(build, results / name, **kwargs) as game:
        initial = game.state
        check(initial['cycle'] == 0, 'control did not begin at ordinary cycle zero')
        samples = {'0': str(initial['digest'])}
        for target in CYCLE_SAMPLES[1:]:
            while game.state['cycle'] < target:
                game.advance_cycles(target - game.state['cycle'])
            check(game.state['cycle'] == target, 'seat advanced beyond exact parity checkpoint')
            samples[str(target)] = str(game.state['digest'])
        while not game.state['done']:
            game.advance(300)
        samples[str(game.state['cycle'])] = str(game.state['digest'])
        final = game.end_game()
        check(all(seat['partner']['build_orders'] > 0 for seat in final['seats']),
              'none/none did not leave both actual builders with QuantBot')
        plain = ordinary_control(game, results / (name + '-ordinary'), [int(cycle) for cycle in samples])
    check(samples == plain, f'{name} changed ordinary all-AI gameplay: seat={samples}, ordinary={plain}')
    return dict(fixture=name, checkpoints=samples, ordinary_checkpoints=plain, match=True,
                terminal_cycle=final['cycle'], terminal_outcome=final['outcome'])

if __name__ == '__main__':
    if sys.argv[1:] != ['--decide']:
        raise SystemExit('Use --decide to read one builder state from stdin')
    state=json.load(sys.stdin)
    print(json.dumps(dict(game_id=state['game_id'],turn_id=state['turn_id'],orders=scripted_orders(state))))
