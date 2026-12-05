#!/usr/bin/env python3
"""Legitimate, research-only early rusher; never canonical benchmark evidence.

The controller receives only its native player JSON. Both-house minute counters
are collected separately from run.log AFTER the game; they never guide orders.
Legacy cases build and pay for their cohorts. Explicit fixed-cohort cases instead
use the isolated native test-script fixture: six units at200s, or ten at330/390s,
beside the rusher's own original MCV. These artificial pressure controls are never
canonical evidence. Only the declared units are granted: no credits, terrain,
health, fog or upgrades are changed. Every departure is witnessed in subsequent
native positions; all attack targets must still be currently visible.
"""
import argparse
from dataclasses import dataclass
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import sys


@dataclass
class BuildingPlan:
    item: int
    at: list
    cost: int
    phase: str = 'foundations'


class ScriptedRusher:
    def __init__(self, force_units=6, wave_count=1, fixed_cohorts=False):
        # The original study still requires 4–8 in its manifest. The explicitly
        # requested escalation studies 8–12 and 12–16, with a real second cohort.
        if not 4 <= force_units <= 16 or wave_count not in (1, 2):
            raise ValueError('Expected 4–16 units and one or two raiding cohorts')
        self.force_units = force_units
        self.wave_count = wave_count
        self.bounded_waves = force_units > 8 or wave_count > 1
        if fixed_cohorts and (force_units, wave_count) not in ((6, 1), (10, 2)):
            raise ValueError('Fixed pressure requires six once or ten twice')
        self.fixed_cohorts = fixed_cohorts
        self.plan = None
        self.anchor = None
        self.scout = None
        self.wave = None
        self.waves = []
        self.dispatched = set()
        self.intents = {}
        self.foundations = []

    @staticmethod
    def option(builder, item):
        return next((o for o in builder['options'] if o['item'] == item), None)

    def unit_order(self, order, output):
        intent = tuple((key, tuple(value) if isinstance(value, list) else value)
                       for key, value in sorted(order.items()))
        if self.intents.get(order['unit']) != intent:
            output.append(order)
            self.intents[order['unit']] = intent

    def observe_wave_motion(self, state):
        if not self.waves or all(len(w['native_departed_units']) == len(w['units']) for w in self.waves):
            return
        units = {unit['id']: unit for unit in state['scripted_rusher']['units']}
        for wave in self.waves:
            departed = set(wave['native_departed_units'])
            for object_id in wave['units']:
                unit = units.get(object_id)
                if unit is None or object_id in departed:
                    continue
                origin = wave['launch_positions'][str(object_id)]
                if max(abs(unit['at'][0]-origin[0]), abs(unit['at'][1]-origin[1])) >= 4:
                    departed.add(object_id)
            wave['native_departed_units'] = sorted(departed)

    def construction_orders(self, state, orders):
        buildings = state['buildings']
        yards = [b for b in state['builders'] if b['item'] == 2]
        mcvs = state.get('mcvs', [])
        available = max(0, state['economy']['credits'] - state['committed_credits'])
        if not yards:
            if mcvs and mcvs[0]['can_deploy']:
                orders.append(dict(op='deploy', unit=mcvs[0]['id']))
            elif mcvs:
                raise RuntimeError('The measured MCV fixture must have a legal native deployment site')
            return available
        yard = yards[0]
        if self.plan and self.plan.phase == 'building':
            completed = next((b for b in buildings if b['item'] == self.plan.item and b['at'] == self.plan.at), None)
            if completed:
                self.foundations.append(dict(item=completed['item'], at=completed['at'],
                                             observed_cycle=state['cycle'], hp=completed['hp'],
                                             max_hp=completed['max_hp']))
                self.plan = None
        if yard['idle']:
            if self.plan and self.plan.phase == 'foundations':
                orders.append(dict(op='plan', builder=yard['id'], item=self.plan.item, at=self.plan.at))
                self.plan.phase = 'building'
                available = max(0, available - self.plan.cost)
            elif self.plan is None:
                goal = next((item for item in (18, 10, 7) if not any(b['item'] == item for b in buildings)), None)
                if goal is None and self.bounded_waves and sum(b['item'] == 10 for b in buildings) < 2:
                    goal = 10
                if goal is None and state['economy']['power'][0] < state['economy']['power'][1]:
                    goal = 18
                option = self.option(yard, goal) if goal is not None else None
                if option and option['sites']:
                    slab = next((o for o in yard['options'] if o['name'].casefold() in ('concrete', 'slab1')), None)
                    if slab is None:
                        raise RuntimeError('A fully founded opening requires the native single-slab option')
                    w, h = option['size']
                    cost = option['cost'] + w * h * slab['cost']
                    if available >= cost:
                        x, y = option['sites'][0]
                        self.plan = BuildingPlan(goal, [x, y], option['cost'])
                        for yy in range(y, y+h):
                            for xx in range(x, x+w):
                                orders.append(dict(op='plan', builder=yard['id'], item=slab['item'], at=[xx, yy]))
                        available -= w * h * slab['cost']
        if self.plan and self.plan.phase == 'foundations':
            available = max(0, available - self.plan.cost)
        return available

    def orders(self, state):
        view = state['scripted_rusher']
        if view['research_only'] is not True or state['partner']['ownership']['army.control'] != 'test-script':
            raise RuntimeError('The distinct native test-script authority is required')
        self.observe_wave_motion(state)
        orders = []
        if self.anchor is None:
            self.anchor = list((state.get('mcvs', []) or [b for b in state['buildings'] if b['item'] == 2])[0]['at'])
        if self.fixed_cohorts:
            spec = view['fixture_cohort_spec']
            if spec['units'] != self.force_units:
                raise RuntimeError('Native fixed-cohort specification differs from the declared recipe')
            next_wave = len(view['fixture_grants'])
            if next_wave < self.wave_count and state['seconds'] >= spec['seconds'][next_wave]:
                orders.append(dict(op='test_cohort', wave=next_wave))
        # Fixed cohorts leave construction to the existing native builder rather
        # than racing its concrete reservations with a second economic planner.
        available = max(0, state['economy']['credits'] - state['committed_credits']) if self.fixed_cohorts \
            else self.construction_orders(state, orders)
        troops = [u for u in view['units'] if u['military']]
        if self.fixed_cohorts:
            controlled = {unit for grant in view['fixture_grants'] for unit in grant['units']}
            troops = [unit for unit in troops if unit['id'] in controlled]
        if self.scout is None and troops:
            self.scout = min(u['id'] for u in troops)
        fresh = [unit for unit in troops if unit['id'] not in self.dispatched]
        if self.fixed_cohorts:
            grants = view['fixture_grants']
            wanted = set(grants[len(self.waves)]['units']) if len(self.waves) < len(grants) else set()
            fresh = [unit for unit in troops if unit['id'] in wanted]
            if wanted and len(fresh) != self.force_units:
                raise RuntimeError('A granted cohort was lost before its first native observation; pressure is void')
        if len(self.waves) < self.wave_count and len(fresh) >= self.force_units:
            members = sorted(fresh, key=lambda u: u['id'])[:self.force_units]
            wave = dict(cycle=state['cycle'], seconds=state['seconds'],
                        units=[u['id'] for u in members], value=sum(u['value'] for u in members),
                        launch_positions={str(u['id']): u['at'] for u in members},
                        native_departed_units=[])
            self.waves.append(wave)
            self.dispatched.update(wave['units'])
            if self.wave is None:
                self.wave = wave
        # Existing ready-base factories may work in parallel. Escalations stop
        # optional training after the declared cohorts; worker recovery remains.
        for factory in (() if self.fixed_cohorts else state['builders']):
            if factory['item'] not in (4, 7) or not factory['idle']:
                continue
            if factory['item'] == 4 and not state['harvesters']:
                option = self.option(factory, 31)
            elif self.fixed_cohorts or (self.bounded_waves and len(self.waves) >= self.wave_count):
                continue
            else:
                preferred = (36, 43, 42) if factory['item'] == 7 else (41,)
                option = next((o for item in preferred for o in factory['options']
                               if o['item'] == item and not o['at_unit_cap']), None)
            if option and option['cost'] <= available:
                orders.append(dict(op='queue', builder=factory['id'], item=option['item']))
                available -= option['cost']
        width, height = state['map']
        goal = [width - 1 - self.anchor[0], height - 1 - self.anchor[1]]
        frontier = view['visible_frontier']
        destination = min(frontier, key=lambda p: (abs(p['at'][0]-goal[0])+abs(p['at'][1]-goal[1]),
                                                  p['at'][1], p['at'][0]))['at'] if frontier else None
        enemy_units = [u for u in view['enemy_units'] if u['item'] not in (27, 30, 35, 38)]
        enemy_unit_ids = {u['id'] for u in enemy_units}
        enemies = state['enemy_buildings'] + enemy_units
        for unit in troops:
            waiting = unit['id'] not in self.dispatched if self.bounded_waves else self.wave is None
            if waiting and unit['id'] != self.scout:
                self.unit_order(dict(op='hold', unit=unit['id']), orders)
                continue
            # Scout orders do not use remembered or hidden enemy coordinates.
            # A gathered force prioritises a seen worker, then visible defenders,
            # then production. Every target is revalidated by the native backend.
            if enemies and self.wave is not None:
                target = min(enemies, key=lambda e: (0 if e['item'] in (31, 59) else 1 if e['id'] in enemy_unit_ids else 2 if e['item'] in (2, 4, 7) else 3,
                                                     abs(e['at'][0]-unit['at'][0])+abs(e['at'][1]-unit['at'][1]), e['id']))
                self.unit_order(dict(op='attack', unit=unit['id'], target=target['id']), orders)
            elif destination is not None:
                self.unit_order(dict(op='move', unit=unit['id'], at=destination), orders)
        return orders


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, value):
    Path(path).write_text(json.dumps(value, indent=2) + '\n')


def _native_outcome(summary, actor_house, terminal):
    # A fixed-cohort actor is houseless locally: global observer game.won is
    # not its result. Score the actor's real native team, never that API flag.
    finals = [row for row in summary['final'] if row['event'] == 'game_summary']
    if len(finals) != 1 or finals[0]['cycle'] != terminal['cycle']:
        raise RuntimeError('Native game summary does not match the terminal cycle')
    data = finals[0]['data']
    actor_team = data['houses'][str(actor_house)]['team']
    surviving = {house['team'] for house in data['houses'].values() if house['alive']}
    winner = data['winner_team']
    if winner <= 0 and len(surviving) == 1:
        winner = next(iter(surviving))
    if winner > 0:
        return 'won' if winner == actor_team else 'lost'
    if not surviving:
        return 'draw'
    if terminal['outcome'] not in ('time_limit', 'ended'):
        raise RuntimeError('API claims a result without native team-elimination evidence')
    return terminal['outcome']


def run(runtime_path, case_path, results):
    runtime = json.loads(runtime_path.read_text())
    case = json.loads(case_path.read_text())
    source = Path(runtime['frozen_source'])
    probe = Path(runtime['probe'])
    if digest(probe) != runtime['probe_sha256'] or digest(case['fixture']) != case['fixture_sha256']:
        raise RuntimeError('Immutable native runtime or fixture changed')
    if results.exists():
        raise FileExistsError('No implicit replay: ' + str(results))
    results.mkdir(parents=True)
    for key in ('MINIMAX_API_KEY', 'BALANCE_HOUSE_STYLES', 'BALANCE_PLAY_STYLE',
                'BALANCE_SCENARIO_STYLE', 'DUNECITY_HEADLESS_MOD_CACHE'):
        os.environ.pop(key, None)
    os.environ['BALANCE_GAME_OPTIONS'] = case['options']
    os.environ['BALANCE_DUNECITY_AUDIT'] = '1'
    target = case['house']
    rusher = 'atreides' if target == 'harkonnen' else 'harkonnen'
    target_id = 0 if target == 'harkonnen' else 1
    rusher_id = 1 - target_id
    mapping = {}
    if case.get('style_file'):
        reference = os.path.relpath(Path(case['style_file']).with_suffix(''), source/'tests/ai/play-styles')
        mapping[str(target_id)] = reference
    if case.get('script_side_style_file'):
        support = Path(case['script_side_style_file'])
        if digest(support) != case['script_side_style_sha256']:
            raise RuntimeError('Pinned script-side support profile changed')
        mapping[str(rusher_id)] = os.path.relpath(support.with_suffix(''), source/'tests/ai/play-styles')
    if mapping:
        os.environ['BALANCE_HOUSE_STYLES'] = ','.join(key + '=' + value for key, value in mapping.items())
    fixed_cohorts = bool(case.get('fixed_cohorts'))
    if fixed_cohorts:
        os.environ['AGENT_SEAT_TEST_COHORT_UNITS'] = str(case['force_units'])
    else:
        os.environ.pop('AGENT_SEAT_TEST_COHORT_UNITS', None)
    sys.path.insert(0, str(source/'tests/ai'))
    from agent_seat import Game
    spec = importlib.util.spec_from_file_location('rusher_native_proof', source/'benchmarks/dune-bench/native-controls.py')
    controls = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(controls)
    controller = ScriptedRusher(case.get('force_units', 6), case.get('wave_count', 1), fixed_cohorts)
    checkpoints = {}
    initial = None
    with Game(Path(runtime['build_dir']), results/'native', preset='scripted-rusher',
              fog=True, credit_floor=0, seed=case['seed'], minutes=case['minutes'],
              mod='dunecity', house=rusher, partner_difficulty=case['difficulty'],
              enemy_difficulty=case['difficulty'], swap_starts=bool(case['start_slot']),
              scenario_sides=target+':1:qBot'+case['difficulty'].title()+','+rusher+':2:qBot'+case['difficulty'].title(),
              custom_map=case['fixture'], timeout=300,
              extra_args=['--prebuilt-probe', str(probe)], compact_log=True) as game:
        state = initial = game.state
        save(results/'initial-state.json', initial)
        expected = case['expected_initial']
        actual = dict(mcvs=len(initial.get('mcvs', [])), structures=len(initial['buildings']),
                      harvesters=len(initial['harvesters']), military_value=initial['management']['army_value'])
        if actual != expected or initial['fog'] is not True or initial['house'] != rusher_id:
            raise RuntimeError('Wrong actual native start/control: ' + repr(actual))
        if fixed_cohorts and (initial['scripted_rusher']['controller_count'] != 2
                             or initial['scripted_rusher']['live_player_count'] != 2):
            raise RuntimeError('The fixed pressure changed the ordinary two-controller context')
        next_minute = 3750
        with (results/'script-orders.jsonl').open('w') as transcript:
            while not state['done']:
                orders = controller.orders(state)
                if orders:
                    reply = game.send_orders(orders)
                    transcript.write(json.dumps(dict(cycle=state['cycle'], orders=orders, reply=reply)) + '\n')
                    transcript.flush()
                    if not all(row['ok'] for row in reply['results']):
                        raise RuntimeError('A scripted order was rejected; this game is not a result: ' + repr(reply))
                step = 1 if any(order['op'] == 'test_cohort' for order in orders) else 312
                state = game.advance_cycles(min(step, next_minute-game.state['cycle']))
                if state['cycle'] == next_minute:
                    checkpoints[str(next_minute)] = state['digest']
                    next_minute += 3750
            controller.observe_wave_motion(state)
            state = game.request('end_game')
            save(results/'final-state.json', state)
            game.process.wait(timeout=300)
            if game.process.returncode:
                raise RuntimeError('Native process failed after its terminal ACK')
    _, _, _, termination, proof = controls.native_log(results/'native/game/run.log')
    final = dict(cycle=state['cycle'], digest=state['digest'])
    if proof['finals'] != [final] or termination is None or int(termination['cycle']) != state['cycle']:
        raise RuntimeError('Native final digest and termination do not match the retained ACK')
    # Canonical observer-roster records are intentionally absent in this
    # non-observer mode. Prove the distinct native authority, not a wrong
    # expectation that a human/script preset emits an observer attestation.
    expected_roles = dict((name, 'quantbot' if fixed_cohorts else 'agent') for name in
                          ('construction.items', 'construction.placement', 'production.queues', 'research'))
    expected_roles.update({'economy.harvester_movement': 'quantbot',
                           'army.control': 'test-script', 'defence': 'quantbot'})
    authority = dict(preset=initial['partner']['preset'], ownership=initial['partner']['ownership'],
                     research_only=initial['scripted_rusher']['research_only'])
    if authority != dict(preset='scripted-rusher', ownership=expected_roles, research_only=True):
        raise RuntimeError('The distinct native test-script authority was not proved')
    if state['game_id'] != initial['game_id']:
        raise RuntimeError('Initial and terminal native sessions differ')
    text = (results/'native/game/run.log').read_text()
    ack = re.findall(r'HOUSE_STYLE: house=(\d+) style=(\S+) bots=(\d+)', text)
    if sorted(ack) != sorted((house, style, '1') for house, style in mapping.items()):
        raise RuntimeError('Actual baseline per-house style acknowledgement differs')
    outcome = _native_outcome(json.loads((results/'native/game/summary.json').read_text()), rusher_id, state)
    summary = dict(research_only=True, canonical_benchmark=False, case=case, native_source=runtime['source'],
                   probe_sha256=runtime['probe_sha256'], driver_sha256=digest(__file__), model_calls=0,
                   cost_usd=0, credit_floor=0, initial_native=actual, first_scripted_wave=controller.wave,
                   scripted_waves=controller.waves,
                   army_source='fixed test-fixture grant' if fixed_cohorts else 'paid native production',
                   fixture_grants=state['scripted_rusher'].get('fixture_grants', []),
                   founded_buildings=controller.foundations, native_evidence=proof, checkpoints=checkpoints,
                   terminal=dict(cycle=state['cycle'], seconds=state['seconds'], rusher_outcome=outcome,
                                 api_outcome=state['outcome'], outcome_source='native_game_summary',
                                 digest=state['digest']), target_house=target_id,
                   native_authority=authority, native_directory=str(results/'native'))
    save(results/'result.json', summary)
    print('SCRIPTED_RUSH_RESEARCH_COMPLETE', case['id'], outcome, state['seconds'],
          'wave=' + repr(controller.wave), 'MODEL_CALLS0', flush=True)
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('runtime', 'case', 'results'):
        parser.add_argument('--' + name, type=Path, required=True)
    arguments = parser.parse_args()
    run(arguments.runtime, arguments.case, arguments.results)
