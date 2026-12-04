#!/usr/bin/env python3
"""Bounded real-engine acceptance for two external builders and observer parity."""
import argparse
import importlib.util
import json
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

from agent_seat import ROOT, VersusGame

_observer_spec = importlib.util.spec_from_file_location('seat_observer_acceptance', ROOT / 'tests/ai/agent-seat-observer-test.py')
observer_acceptance = importlib.util.module_from_spec(_observer_spec)
_observer_spec.loader.exec_module(observer_acceptance)
FIXTURE = observer_acceptance.FIXTURE
CYCLE_SAMPLES = (0, 3750)


def check(value, message):
    if not value:
        raise AssertionError(message)


def parity_case(build, results, probe_args, *, custom=False):
    name = 'both-none' + ('-cy' if custom else '-medium')
    kwargs = dict(preset='none', opponent_preset='none', minutes=30, seed=43, house='atreides',
                  partner_difficulty='hard', enemy_difficulty='hard', extra_args=probe_args)
    if custom:
        kwargs['custom_map'] = ROOT / 'data/maps/singleplayer/2P - 64x64 - Duality.ini'
    else:
        kwargs['skirmish'] = FIXTURE
    with observer_acceptance.digest_interval(), VersusGame(build, results / name, **kwargs) as game:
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
        plain = observer_acceptance.ordinary_control(game, results / (name + '-ordinary'), [int(cycle) for cycle in samples])
    check(samples == plain, f'{name} changed ordinary all-AI gameplay: seat={samples}, ordinary={plain}')
    return dict(fixture=name, checkpoints=samples, ordinary_checkpoints=plain, match=True,
                terminal_cycle=final['cycle'], terminal_outcome=final['outcome'])


def ownership_case(build, results, probe_args):
    with VersusGame(build, results / 'ownership', preset='builder', opponent_preset='builder',
                    minutes=1, seed=42, skirmish=FIXTURE,
                    partner_difficulty='hard', enemy_difficulty='hard', extra_args=probe_args) as game:
        initial = game.state
        seats = initial['seats']
        check(len({seat['game_id'] for seat in seats}) == 2, 'model seat identities were not isolated')
        check(all(seat['cycle'] == initial['cycle'] and seat['turn_id'] == initial['turn_id'] for seat in seats),
              'initial model views did not share one decision point')
        primary, opponent = seats
        before = initial['digest']
        malformed = [dict(house=primary['house'], orders=[dict(op='sell', builder=primary['buildings'][0]['id'])])]
        try:
            game.send_orders(malformed)
        except ValueError:
            pass
        else:
            raise AssertionError('one-side batch was accepted without collecting the opponent')
        check(game.get_state()['digest'] == before, 'rejected incomplete round applied a partial batch')
        attacks = [dict(house=seat['house'], orders=[
            dict(op='sell', builder=other['buildings'][0]['id']),
            dict(op='queue', builder=seat['builders'][0]['id'], item='invalid'),
            dict(op='unknown', builder=seat['builders'][0]['id'])])
            for seat, other in ((primary, opponent), (opponent, primary))]
        receipt = game.send_orders(attacks)
        check(all(not result['ok'] for row in receipt['seats'] for result in row['results']),
              'illegal orders gained authority or were not returned as per-order rejections')
        check(game.get_state()['digest'] == before, 'cross-house rejected orders mutated the world')
        check(game.send_orders(attacks) == receipt, 'paired submission replay changed its receipt')
        try:
            game.send_orders([dict(house=seat['house'], orders=[]) for seat in seats])
        except ValueError:
            pass
        else:
            raise AssertionError('changed replay of a submitted round was accepted')
        check(receipt['application_order'] == [seat['house'] for seat in seats], 'even round did not use primary-first order')
        old_turn = game.turn_id
        advanced = game.advance_cycles(1)
        check(advanced['cycle'] == 1 and game.advance_cycles(1, turn_id=old_turn) == advanced,
              'paired advance replay advanced the world twice')
        check(all(seat['cycle'] == 1 and seat['turn_id'] == game.turn_id for seat in advanced['seats']),
              'advance did not return simultaneous views')
        batches = [dict(house=seat['house'], orders=observer_acceptance.scripted_orders(seat))
                   for seat in advanced['seats']]
        receipt = game.send_orders(batches)
        check(receipt['application_order'] == [seat['house'] for seat in reversed(seats)],
              'odd round retained a permanent first-seat privilege')
        for batch, row in zip(batches, receipt['seats']):
            check(row['house'] == batch['house'], 'receipt attached to the wrong model')
            check(batch['orders'] and all(result['ok'] for result in row['results']),
                  f'own native commands failed after removing idle human: {row}')
        queued = game.get_state()
        check(queued['cycle'] == advanced['cycle'], 'order execution advanced simulation during collection')
        check(all(any(builder['queue'] for builder in seat['builders']) for seat in queued['seats']),
              'both builders did not actually gain their own native production queues')
        game.advance_cycles(1)
        game.advance_cycles(1)
        after_skips = game.send_orders([dict(house=seat['house'], orders=[]) for seat in seats])
        check(after_skips['application_order'] == [seat['house'] for seat in seats],
              'skipped coalescing advances broke alternating submission priority')
        while not game.state['done']:
            game.advance(30)
        final = game.end_game()
        check(all(seat['partner']['build_orders'] == 0 for seat in final['seats']), 'QuantBot issued model-owned builds')
        check(all(seat['activation']['placed_buildings'] > 0 for seat in final['seats']),
              'both model-owned placement plans did not become actual owned buildings')
        check(all(seat['economy']['army_value_built'] > 0 for seat in final['seats']),
              'both model-authorized production queues did not create actual combat units')
        return dict(application_order=receipt['application_order'], digest=final['digest'],
                    placed_buildings=[seat['activation']['placed_buildings'] for seat in final['seats']],
                    army_built=[seat['economy']['army_value_built'] for seat in final['seats']])


def scripted_match(build, results, probe_args):
    directory = results / 'scripted-match'
    builder = shlex.join([sys.executable, str(Path(__file__).resolve()), '--decide'])
    command = [sys.executable, str(ROOT / 'tests/ai/agent-seat-versus.py'), '--build-dir', str(build),
               *probe_args, '--results', str(directory), '--minutes', '1', '--skirmish', FIXTURE,
               '--partner-difficulty', 'hard', '--enemy-difficulty', 'hard', '--command', builder,
               '--opponent-command', builder, '--seconds', '15', '--min-decision-seconds', '15',
               '--min-decision-wall-seconds', '0', '--max-turns', '100']
    with (results / 'scripted-match.log').open('w') as log:
        subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    score = json.loads((directory / 'score.json').read_text())
    check(score['execution_status'] == 'completed', 'scripted match did not finish successfully')
    check(score['outcome'] == 'time_limit', 'short scripted match did not score the actual native deadline')
    check(all(seat['calls'] > 0 for seat in score['seats']), 'runner did not call both deterministic builders')
    check(all(seat['points'] == .5 for seat in score['seats']), 'time limit was not a half-point each')
    check(all(seat['cost_usd'] is None for seat in score['seats']), 'scripted calls invented provider usage/cost')
    return dict(outcome=score['outcome'], calls=[seat['calls'] for seat in score['seats']],
                points=[seat['points'] for seat in score['seats']])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--results', type=Path)
    parser.add_argument('--decide', action='store_true')
    args = parser.parse_args()
    if args.decide:
        state = json.load(sys.stdin)
        print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'],
                              orders=observer_acceptance.scripted_orders(state))))
        return 0
    if not args.build_dir or not args.results:
        parser.error('--build-dir and --results required')
    args.results.mkdir(parents=True, exist_ok=True)
    results = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    probe_args = ['--prebuilt-probe', str(args.prebuilt_probe)] if args.prebuilt_probe else []
    if not probe_args:
        # The first ordinary consumer compiles the private hooks once; all subsequent
        # probes use that exact executable instead of recompiling or sharing a mutable app.
        with VersusGame(args.build_dir, results / 'prepare', preset='none', opponent_preset='none',
                        minutes=1, skirmish=FIXTURE, partner_difficulty='hard', enemy_difficulty='hard') as game:
            game.end_game()
        pointer = results / 'prepare/game/balance-probe-path.txt'
        binary = Path(pointer.read_text().strip()) if pointer.exists() else results / 'prepare/game/balance-probe.app/Contents/MacOS/balance-probe'
        check(binary.is_file(), 'prepared private native probe was not retained')
        probe_args = ['--prebuilt-probe', str(binary)]
    summary = dict(both_none_medium=parity_case(args.build_dir, results, probe_args),
                   both_none_cy=parity_case(args.build_dir, results, probe_args, custom=True),
                   ownership=ownership_case(args.build_dir, results, probe_args),
                   scripted=scripted_match(args.build_dir, results, probe_args))
    (results / 'acceptance.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(dict(results=str(results), **summary)), flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
