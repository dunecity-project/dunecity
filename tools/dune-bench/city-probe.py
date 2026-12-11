#!/usr/bin/env python3
"""Bounded, model-free city diagnostics using an already prepared agent_seat.Game.

This never prepares a probe. Exit zero means the diagnostic completed, not that
city or fog is admitted to Dune Bench. Results are private audit evidence.
"""
import argparse
from collections import Counter
import hashlib
import importlib
import json
import os
from pathlib import Path
import sys
import time


def sha256(path):
    digest = hashlib.sha256()
    buffer = bytearray(128 * 1024)
    view = memoryview(buffer)
    with path.open('rb') as stream:
        while count := stream.readinto(buffer):
            digest.update(view[:count])
    return digest.hexdigest()


def save(path, value):
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + '\n')


def snapshot(state):
    return dict(seconds=state['seconds'], cycle=state['cycle'], outcome=state['outcome'],
                economy=state['economy'], activation=state['activation'],
                buildings=dict(Counter(b['name'] for b in state['buildings'])),
                army=state['army'], partner=state['partner'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime-source', required=True, type=Path,
                        help='Immutable source paired with the prepared runtime, not mutable staging')
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--prebuilt-probe', required=True, type=Path)
    parser.add_argument('--runtime-manifest', required=True, type=Path)
    parser.add_argument('--results', required=True, type=Path, help='A new evidence directory')
    parser.add_argument('--mod', choices=('vanilla', 'dunecity'), default='dunecity')
    parser.add_argument('--preset', choices=('none', 'builder'), default='none')
    parser.add_argument('--city', type=int, choices=range(5), default=1)
    parser.add_argument('--minutes', type=int, choices=range(1, 31), default=1)
    parser.add_argument('--seed', type=int, default=42)
    parser.add_argument('--map-seed', type=int, default=7301)
    parser.add_argument('--house', choices=('harkonnen', 'atreides'), default='harkonnen')
    parser.add_argument('--partner-difficulty', choices=('medium', 'hard', 'brutal'), default='hard')
    parser.add_argument('--enemy-difficulty', choices=('easy', 'medium', 'hard', 'brutal'), default='easy')
    parser.add_argument('--swap-starts', action='store_true')
    parser.add_argument('--fog', action='store_true', help='Diagnostic only; not a fair-fog claim')
    parser.add_argument('--audit-orders', action='store_true', help='Exercise advertised owned city plans/production')
    parser.add_argument('--wall-seconds', type=int, choices=range(1, 181), default=120)
    parser.add_argument('--max-advances', type=int, choices=range(1, 10001), default=2000)
    args = parser.parse_args()
    if args.audit_orders and args.preset != 'builder':
        parser.error('--audit-orders requires --preset builder')
    for field in ('runtime_source', 'build_dir', 'prebuilt_probe', 'runtime_manifest', 'results'):
        setattr(args, field, getattr(args, field).resolve())
    for path in (args.runtime_source / 'scenarios/harness/agent_seat.py', args.prebuilt_probe, args.runtime_manifest):
        if not path.is_file():
            parser.error(f'Required prepared runtime input does not exist: {path}')
    args.results.mkdir(parents=True, exist_ok=False)
    sys.dont_write_bytecode = True
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    sys.path.insert(0, str(args.runtime_source / 'scenarios/harness'))
    Game = importlib.import_module('agent_seat').Game
    spec = (f'size=64,base=medium,army=0,city={args.city},seed={args.map_seed},'
            'tech=9,credits=3000,symmetric=1')
    save(args.results / 'provenance.json', dict(
        command=[sys.executable, *sys.argv],
        settings={**{key: str(value) if isinstance(value, Path) else value
                     for key, value in vars(args).items()}, 'skirmish': spec},
        runtime_manifest=str(args.runtime_manifest), runtime_manifest_sha256=sha256(args.runtime_manifest),
        probe_sha256=sha256(args.prebuilt_probe),
        driver_sha256=sha256(Path(__file__).resolve()),
        source_files_sha256={name: sha256(args.runtime_source / name)
                             for name in ('scenarios/harness/agent_seat.py', 'src/players/AgentSeat.cpp',
                                          'scenarios/harness/scenario-match.inc')},
        model_calls=0, cost_usd=0))
    requested = time.monotonic()
    advances, observations, receipts = 0, [], []

    def advance(game, seconds):
        nonlocal advances
        if advances >= args.max_advances or time.monotonic() - started >= args.wall_seconds:
            raise TimeoutError('Native diagnostic exceeded its explicit wall/advance bound')
        before = game.state['cycle']
        state = game.advance(seconds)
        if state['cycle'] <= before:
            raise RuntimeError('Native simulation did not advance')
        advances += 1
        observations.append(dict(seconds=state['seconds'], outcome=state['outcome'],
                                 city=state['economy'].get('city'), tax_received=state['economy']['tax_received'],
                                 placed=state['activation']['placed_buildings'],
                                 military_built=state['economy']['army_value_built']))
        return state

    def submit(game, label, orders):
        receipt = game.send_orders(orders)
        receipts.append(dict(label=label, at_seconds=game.state['seconds'], orders=orders, **receipt))
        return receipt

    with Game(args.build_dir, args.results / 'native', preset=args.preset, seed=args.seed,
              minutes=args.minutes, mod=args.mod, level=9, fog=args.fog,
              timeout=min(30, args.wall_seconds), skirmish=spec, house=args.house,
              partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
              swap_starts=args.swap_starts,
              extra_args=('--prebuilt-probe', str(args.prebuilt_probe))) as game:
        started = time.monotonic()
        initial = game.state
        save(args.results / 'initial.json', initial)
        if args.audit_orders:
            yard = next(b for b in game.state['builders'] if any('sites' in o for o in b['options']))
            option = next(o for o in yard['options'] if o.get('sites'))
            invalid = [dict(op='plan', builder=yard['id'], item=option['item'], at=[-1, -1]),
                       dict(op='city_set_tax_rate', builder=yard['id'], rate=3),
                       dict(op='city_set_budget', builder=yard['id'], police_percent=50),
                       dict(op='city_bulldoze', builder=yard['id'], at=yard['at'])]
            if game.state['enemy_buildings']:
                invalid.append(dict(op='sell', builder=game.state['enemy_buildings'][0]['id']))
            submit(game, 'negative_authority_and_unexposed_city_actions', invalid)
            advance(game, 1)
            # Refresh sites after every native order; never reuse an occupied suggestion.
            for kind in ('road', 'residential', 'commercial', 'industrial'):
                choice = next(((b, o) for b in game.state['builders'] for o in b['options']
                               if kind in o['name'].lower() and o.get('sites')), None)
                if choice is None or game.state['done']:
                    receipts.append(dict(label=kind, advertised_with_site=False))
                    continue
                builder, option = choice
                submit(game, kind, [dict(op='plan', builder=builder['id'], item=option['item'], at=option['sites'][0])])
                advance(game, 2)
            choice = next(((b, o) for b in game.state['builders'] for o in b['options']
                           if 'sites' not in o and not o['at_unit_cap']
                           and not any(word in o['name'].lower() for word in ('harvester', 'carryall', 'mcv'))), None)
            if choice and not game.state['done']:
                builder, option = choice
                orders = [dict(op='queue', builder=builder['id'], item=option['item'])]
                if builder.get('shipment_awaits_dispatch'):
                    orders.append(dict(op='dispatch', builder=builder['id']))
                submit(game, 'production', orders)
                advance(game, 2)
        while not game.state['done']:
            advance(game, 60)
        final = game.end_game()
        save(args.results / 'final.json', final)
        native_command = game.command
    for receipt in receipts:
        if receipt.get('label') in ('road', 'residential', 'commercial', 'industrial') and receipt.get('orders'):
            order = receipt['orders'][0]
            receipt['building_row_observed_at_plan'] = any(
                b['item'] == order['item'] and b['at'] == order['at'] for b in final['buildings'])
            # Roads mutate tile flags, so queue acceptance/removal cannot prove a road's effect.
    checks = dict(simulation_advanced=final['cycle'] > initial['cycle'],
                  expected_city_sim=(('city' in final['economy']) == (args.mod == 'dunecity')))
    if args.audit_orders:
        checks['invalid_and_unexposed_orders_rejected'] = all(
            not r['ok'] and r.get('reason') for r in receipts[0]['results'])
        checks['advertised_orders_accepted'] = all(
            r['ok'] for receipt in receipts[1:] for r in receipt.get('results', []))
        checks['no_quantbot_build_orders_in_builder_seat'] = final['partner']['build_orders'] == 0
    summary = dict(diagnostic_complete=True, fair_city_benchmark=False, fair_fog_benchmark=False,
                   checks=checks, native_command=native_command, advances=advances,
                   wall_seconds=time.monotonic() - requested,
                   admission_and_startup_seconds=started - requested,
                   simulation_wall_seconds=time.monotonic() - started, model_calls=0, cost_usd=0,
                   initial=snapshot(initial), final=snapshot(final), receipts=receipts, observations=observations)
    # Path arguments are serialized only in provenance, never passed to a model.
    save(args.results / 'summary.json', summary)
    print(json.dumps(dict(results=str(args.results), outcome=final['outcome'],
                          seconds=final['seconds'], checks=checks, model_calls=0)))
    return 0 if all(checks.values()) else 1


if __name__ == '__main__':
    raise SystemExit(main())
