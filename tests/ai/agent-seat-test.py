#!/usr/bin/env python3
"""Deterministic real-engine builder agent and bounded consumer-visible acceptance tests."""
import argparse
import json
import os
from pathlib import Path
import re
import selectors
import shlex
import subprocess
import sys
import tempfile
from agent_seat import Game, ROOT, native_launch


def scripted_orders(state):
    """Item-level decisions for every idle producer, never a hidden game-side build policy."""
    orders = []
    credits = state['economy']['credits']
    counts = {}
    for building in state['buildings']:
        counts[building['item']] = counts.get(building['item'], 0) + 1
    for builder in state['builders']:
        if not builder['idle']:
            continue
        options = [o for o in builder['options'] if not o['at_unit_cap'] and o['cost'] <= credits]
        if not options:
            continue
        yard = any('sites' in o for o in options)
        if yard:
            # Windtrap, refinery, light factory, barracks, then additional power. Refineries
            # only use the native valid-site suggestions, including real sand frontage.
            priorities = [18, 10, 7, 0, 18]
            desired = next((item for item in priorities if counts.get(item, 0) == 0), 18)
            options.sort(key=lambda o: (o['item'] != desired, o['cost']))
            choice = next((o for o in options if o.get('sites')), None)
            if choice:
                orders.append(dict(op='plan', builder=builder['id'], item=choice['item'], at=choice['sites'][0]))
                credits -= choice['cost']
                counts[choice['item']] = counts.get(choice['item'], 0) + 1
        else:
            options.sort(key=lambda o: (o['cost'], o['item']))
            choice = options[0]
            orders.append(dict(op='queue', builder=builder['id'], item=choice['item']))
            if 'Star' in builder['name']:
                orders.append(dict(op='dispatch', builder=builder['id']))
            credits -= choice['cost']
    for building in state['buildings']:
        if 'Research' in building['name'] and not state['research']['target'] and credits >= state['research']['next_cost']:
            orders.append(dict(op='research', builder=building['id']))
            break
    return orders


def check(value, message):
    if not value:
        raise AssertionError(message)


def cycle_case(build, results, probe_args=()):
    with Game(build, results / 'cycles', preset='none', minutes=1, seed=42, level=4, extra_args=probe_args) as game:
        initial = game.get_state()
        limit = game.request('get_capabilities')['advance_cycles_max']
        for parameters in (dict(cycles=0), dict(cycles=limit + 1), dict(cycles=1, seconds=1)):
            try:
                game.request('advance', **parameters)
            except ValueError:
                pass
            else:
                raise AssertionError('invalid cycle advance was accepted')
        unchanged = game.get_state()
        check((unchanged['cycle'], unchanged['digest']) == (initial['cycle'], initial['digest']),
              'rejected cycle advance changed the game')
        turn = game.turn_id
        advanced = game.advance_cycles(1)
        check(advanced['cycle'] == initial['cycle'] + 1, 'bounded advance overshot one native cycle')
        check(advanced['turn_id'] == turn + 1, 'cycle advance did not complete one turn')
        check(game.advance_cycles(1, turn_id=turn) == advanced, 'cycle retry advanced the game twice')
        check(game.get_state()['cycle'] == advanced['cycle'], 'retried advance changed the underlying native clock')
        final = game.end_game()
        return dict(cycles=final['cycle'] - initial['cycle'], digest=final['digest'])


def builder_case(build, results, probe_args=()):
    with Game(build, results / 'builder', minutes=2, seed=42, level=4, extra_args=probe_args) as game:
        initial = game.get_state()
        check(initial['match']['deadline_seconds'] == 120 and initial['match']['remaining_seconds'] == 120,
              'agent cannot see the actual simulation deadline before choosing an opening')
        idle = {b['id'] for b in initial['builders'] if b['idle']}
        check(idle, 'bundled map did not supply an idle producer')
        yard = next(b for b in initial['builders'] if any('sites' in o for o in b['options']))
        rejected = [dict(op='queue', builder=2147483647, item=42),
                    dict(op='plan', builder=yard['id'], item=18, at=[-1, -1]),
                    dict(op='queue', builder=yard['id'], item=18)]
        if initial['enemy_buildings']:
            rejected.append(dict(op='sell', builder=initial['enemy_buildings'][0]['id']))
        receipts = game.send_orders(rejected)
        check(all(not r['ok'] and r.get('reason') for r in receipts['results']), 'illegal orders lacked reasons')
        check(game.send_orders(rejected) == receipts, 'identical order retry changed receipts')
        turn = game.turn_id
        after_idle = game.advance(3)
        check(game.advance(3, turn_id=turn) == after_idle, 'advance retry ticked twice')
        check(game.send_orders(rejected, turn_id=turn) == receipts, 'old-turn order retry was not idempotent')
        check(after_idle['cycle'] > initial['cycle'], 'simulation did not advance')
        check(after_idle['match']['remaining_seconds'] == 120 - after_idle['seconds'],
              'remaining deadline did not track actual simulation time')
        check(all(b['idle'] and not b['queue'] for b in after_idle['builders'] if b['id'] in idle),
              'QuantBot queued an item into an idle agent-owned producer')
        check(after_idle['activation']['placed_buildings'] == 0, 'QuantBot placed a building while agent issued nothing')
        check(after_idle['partner']['build_orders'] == 0, 'QuantBot issued a build/production order')
        try:
            game.request('get_state', turn_id=game.turn_id + 1)
        except ValueError as error:
            check('turn_id' in str(error), 'future-turn rejection lost its reason')
        else:
            raise AssertionError('future turn accepted')
        accepted_plans = accepted_units = turns = 0
        first_plan = None
        original_sites = []
        edit_done = False
        planned_footprints = set()
        max_bytes = 0
        while not game.state['done'] and turns < 120:
            state = game.get_state()
            max_bytes = max(max_bytes, len(json.dumps(state, separators=(',', ':'))))
            if first_plan and not edit_done:
                current_yard = next(b for b in state['builders'] if b['id'] == first_plan['builder'])
                plans = current_yard['queue']
                if plans:
                    alternate = next((p for p in original_sites if p != plans[0]['at']), None)
                    orders = [dict(op='move_plan', builder=current_yard['id'], plan_id=plans[0]['plan_id'], at=alternate)] if alternate else []
                    edit_done = True
                else:
                    orders = scripted_orders(state)
            else:
                orders = scripted_orders(state)
            receipts = game.send_orders(orders)
            check(game.send_orders(orders) == receipts, 'retry duplicated a queued item')
            for order, receipt in zip(orders, receipts['results']):
                check(receipt['ok'], f'scripted legal order rejected: {order}: {receipt}')
                if order['op'] == 'plan':
                    accepted_plans += 1
                    planned_footprints.add((order['item'], *order['at']))
                    if first_plan is None:
                        first_plan = order
                        producer = next(b for b in state['builders'] if b['id'] == order['builder'])
                        original_sites = next(o['sites'] for o in producer['options'] if o['item'] == order['item'])
                if order['op'] == 'queue':
                    accepted_units += 1
                if order['op'] == 'move_plan':
                    check(receipt.get('replacement_plans'), 'move did not create real native replacement plans')
                    item = next(p['item'] for b in state['builders'] if b['id'] == order['builder']
                                for p in b['queue'] if p['plan_id'] == order['plan_id'])
                    planned_footprints.add((item, *order['at']))
            game.advance(1 if first_plan and not edit_done else 30)
            turns += 1
            check(game.state['partner']['build_orders'] == 0, 'QuantBot issued agent-owned build/production order')
        final = game.end_game()
        check(turns >= 2, 'agent did not receive multiple turns')
        check(accepted_plans > 0 and final['activation']['placed_buildings'] > 0, 'agent plans never became actual buildings')
        matched = sum((b['item'], *b['at']) in planned_footprints for b in final['buildings'])
        check(matched > 0, 'no agent-chosen item was actually placed at its planned coordinates')
        check(accepted_units > 0, 'scripted agent never chose a factory/barracks unit')
        check(final['economy']['military_spent'] > 0 and final['economy']['army_value_built'] > 0,
              'military production never paid for and completed a real unit')
        check(edit_done, 'plan edit path was not exercised')
        check(final['economy']['harvester_seconds'] > 0, 'harvester exposure observer did not activate')
        throughput = final['economy']['spice_per_harvester_minute']
        check(throughput is not None and abs(throughput * final['economy']['harvester_seconds'] / 60
                                           - final['economy']['spice_delivered']) < 0.001,
              'per-harvester throughput does not reconcile to actual delivered spice')
        from agent_seat_report import ManagementReport
        report = ManagementReport(initial).render(final)
        events = final['management']['events']
        check(any(e['event'] == 'delivery_departed' for e in events), 'real delivery departure exclusion never activated')
        check(any(e['event'] == 'added' and e['harvester'] for e in events), 'free refinery harvester was never observed')
        check('Carryall built/lost' not in report and 'Harvester built/lost' not in report,
              'delivery Carryall departure or free harvester was misreported as a paid build/combat loss')
        log = [json.loads(line) for line in (game.results / 'turns.jsonl').read_text().splitlines()]
        check(any(r['kind'] == 'state' and r['data']['cycle'] > initial['cycle'] for r in log), 'turn log lacks observed game states')
        check(any(r['kind'] == 'orders' for r in log), 'turn log lacks orders')
        return dict(turns=turns, accepted_plans=accepted_plans, accepted_units=accepted_units,
                    placed_buildings=final['activation']['placed_buildings'],
                    quantbot_build_orders=final['partner']['build_orders'], max_state_bytes=max_bytes,
                    economy=final['economy'], digest=final['digest'])


def repair_case(build, results, probe_args=()):
    from agent_seat_report import ManagementReport
    with Game(build, results / 'repair', minutes=3, seed=42, credit_floor=5, extra_args=probe_args) as game:
        windtrap = None
        while not game.state['done']:
            state = game.state
            windtrap = next((b for b in state['buildings'] if b['item'] == 18), None)
            if windtrap and 0 < state['economy']['credits'] < 5:
                break
            yard = next(b for b in state['builders'] if any('sites' in o for o in b['options']))
            item = 10 if windtrap else 18
            option = next(o for o in yard['options'] if o['item'] == item)
            orders = [dict(op='plan', builder=yard['id'], item=item, at=option['sites'][0])] if yard['idle'] and option['sites'] else []
            check(all(r['ok'] for r in game.send_orders(orders)['results']), 'repair fixture build was refused')
            game.advance(30)
        check(windtrap and 0 < game.state['economy']['credits'] < 5, 'repair fixture never reached the native 5-credit boundary')
        before = game.state
        report = ManagementReport(before)
        orders = [dict(op='repair', builder=windtrap['id'])]
        receipt = game.send_orders(orders)
        check(receipt['results'][0]['ok'], 'native repair request was refused')
        report.ordered(before, orders, receipt['results'])
        after = game.advance(1)
        text = report.render(after)
        check(any(e['event'] == 'repair_stopped' for e in after['management']['events']),
              'native low-cash repair stop was not observed')
        check('stopped: credits fell below native repair minimum (5)' in text and 'repair: in progress' not in text,
              'stopped native repair was falsely reported as productive')
        game.end_game()
        return dict(seconds=after['seconds'], report=text)


def control_case(build, results, probe_args=()):
    with Game(build, results / 'none', preset='none', minutes=1, seed=43, extra_args=probe_args) as game:
        while not game.state['done']:
            game.advance(30)
        final = game.end_game()
        command = list(game.command)
        command[command.index('--output-dir') + 1] = str(results / 'plain')
        env = dict(game.env, AGENT_SEAT_PLAIN_CONTROL='1')
        env.pop('AGENT_SEAT_READ_FD', None)
        env.pop('AGENT_SEAT_WRITE_FD', None)
        with native_launch(build, results/'plain'), (results / 'plain-launcher.log').open('w') as log:
            subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
        text = (results / 'plain/run.log').read_text()
        matches = re.findall(r'PROBE_DIGEST: cycle=(\d+) digest=([0-9a-f]+) final=1', text)
        check(len(matches) == 1, 'plain QuantBot lacks final digest')
        cycle, digest = matches[0]
        check(int(cycle) == final['cycle'] and int(digest, 16) == int(final['digest']),
              f'none changed plain QuantBot digest: none={final["digest"]} plain={digest}')
        return dict(cycle=final['cycle'], digest=final['digest'], plain_digest=digest)


def mcp_case(build, results, probe_args=()):
    command = [sys.executable, str(ROOT / 'tests/ai/agent-seat-mcp.py'), '--build-dir', str(build), '--results', str(results / 'mcp'), *probe_args]
    with (results / 'mcp.stderr').open('w') as stderr:
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=stderr, text=True)
        selector = selectors.DefaultSelector()
        selector.register(process.stdout, selectors.EVENT_READ)
        sequence = 0
        def rpc(method, params=None):
            nonlocal sequence
            sequence += 1
            process.stdin.write(json.dumps(dict(jsonrpc='2.0', id=sequence, method=method, params=params or {})) + '\n')
            process.stdin.flush()
            check(selector.select(120), 'MCP response timed out')
            response = json.loads(process.stdout.readline())
            check('result' in response, f'MCP error: {response}')
            return response['result']
        def call(name, args):
            result = rpc('tools/call', dict(name=name, arguments=args))
            return json.loads(result['content'][0]['text'])
        try:
            rpc('initialize', dict(protocolVersion='2024-11-05', capabilities={}, clientInfo={'name': 'acceptance', 'version': '1'}))
            check({t['name'] for t in rpc('tools/list')['tools']} == {'new_game', 'get_state', 'send_orders', 'advance', 'end_game'}, 'MCP tools missing')
            options = dict(request_id='control', preset='builder', minutes=1)
            state = call('new_game', options)
            check(call('new_game', options) == state, 'MCP new_game retry created a second game')
            ids = dict(game_id=state['game_id'], turn_id=state['turn_id'])
            check(call('get_state', ids)['cycle'] == state['cycle'], 'MCP state advanced time')
            receipts = call('send_orders', dict(ids, orders=[dict(op='queue', builder=2147483647, item=42)]))
            check(receipts['results'][0].get('reason'), 'MCP omitted engine rejection reason')
            next_state = call('advance', dict(ids, seconds=1))
            check(next_state['cycle'] > state['cycle'], 'MCP did not drive real simulation')
            call('end_game', dict(game_id=state['game_id'], turn_id=next_state['turn_id']))
        finally:
            process.stdin.close()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            selector.close()
        check(process.returncode == 0, 'MCP server did not close cleanly')


def repeat_case(build, results, probe_args=()):
    with Game(build, results / 'repeat', minutes=5, seed=42, level=4, extra_args=probe_args) as game:
        producer = None
        while not game.state['done']:
            producer = next((b for b in game.state['builders'] if any(o.get('supports_repeat') for o in b['options'])), None)
            if producer:
                break
            game.send_orders([o for o in scripted_orders(game.state) if o['op'] == 'plan'])
            game.advance(30)
        check(producer is not None, 'repeat fixture never built an eligible producer')
        option = min((o for o in producer['options'] if o['supports_repeat'] and not o['at_unit_cap']), key=lambda o: o['cost'])
        item, builder = option['item'], producer['id']
        yard = next(b for b in game.state['builders'] if any(o.get('sites') for o in b['options']))
        refinery = next(o for o in yard['options'] if o['item'] == 10)
        plan = [dict(op='plan', builder=yard['id'], item=10, at=refinery['sites'][-1])]
        check(game.send_orders(plan)['results'][0]['ok'], 'power-deficit fixture refinery was refused')
        while not game.state['done'] and game.state['economy']['refineries'] < 2:
            game.advance(15)
        check(game.state['economy']['refineries'] == 2 and
              game.state['economy']['power'][0] < game.state['economy']['power'][1],
              'repeat fixture did not activate a real power deficit')
        wrong = game.send_orders([dict(op='repeat', builder=builder, item=item, enabled=1)])
        check(not wrong['results'][0]['ok'], 'nonboolean repeat setting was accepted')
        game.advance(1)
        orders = [dict(op='repeat', builder=builder, item=item, enabled=True)]
        receipt = game.send_orders(orders)
        check(receipt['results'][0]['ok'] and receipt['results'][0]['repeating'], 'native repeat was not enabled')
        check(game.send_orders(orders) == receipt, 'repeat retry changed its original receipt')
        built_under_power_deficit = False
        while not game.state['done'] and game.state['economy']['army_value_built'] < 2 * option['cost']:
            game.advance(15)
            economy = game.state['economy']
            built_under_power_deficit |= economy['army_value_built'] > 0 and economy['power'][0] < economy['power'][1]
        check(game.state['economy']['army_value_built'] >= 2 * option['cost'],
              'one repeat order did not produce at least two real units')
        check(built_under_power_deficit, 'real unit production did not continue through the power deficit')
        check(all(lane['bottleneck'] != 'power' for lane in game.state['production_lanes'].values()),
              'observer falsely labelled power as a production block while units were actually being built')
        game.advance(1)
        current = next(b for b in game.state['builders'] if b['id'] == builder)
        stop = [dict(op='repeat', builder=builder, item=item, enabled=False)]
        if current['queue']:
            stop.append(dict(op='cancel', builder=builder, item=item))
        check(all(r['ok'] for r in game.send_orders(stop)['results']), 'repeat stop/cancel failed')
        before = game.state['economy']['army_value_built']
        if not game.state['done']:
            game.advance(60)
        check(game.state['economy']['army_value_built'] == before, 'disabled repeat manufactured another unit')
        final = game.end_game()
        return dict(item=item, army_value_built=final['economy']['army_value_built'],
                    built_under_power_deficit=built_under_power_deficit)


def standing_decision(state):
    producers = [b for b in state['builders'] if any(o.get('supports_repeat') for o in b['options'])]
    plans = []
    existing = {p['builder'] for p in state.get('decision_context', {}).get('standing_plans') or []}
    for producer in producers:
        if producer['id'] not in existing:
            choice = min((o for o in producer['options'] if o.get('supports_repeat') and not o['at_unit_cap']), key=lambda o: o['cost'])
            plans.append(dict(builder=producer['id'], orders=[dict(op='queue', item=choice['item'], count=10)]))
    orders = [] if producers else [o for o in scripted_orders(state) if o['op'] == 'plan']
    return dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=orders, standing_plan=plans)


def prepare_probe(build, results):
    print('AGENT_SEAT_PREPARING_PROBE', flush=True)
    preparation = subprocess.run(
        [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
         '--build-dir', str(build), '--output-dir', str(results / 'prepare'),
         '--build-only', '--headless-assets', '--agent-seat', 'builder', '--mod', 'vanilla'],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    (results / 'prepare.log').write_text(preparation.stdout)
    preparation.check_returncode()
    probe = Path(preparation.stdout.splitlines()[-1])
    print('AGENT_SEAT_PREPARED ' + str(probe), flush=True)
    return probe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path)
    probe = parser.add_mutually_exclusive_group()
    probe.add_argument('--prebuilt-probe', type=Path)
    probe.add_argument('--fixture-dir', type=Path, help='Prepared native fixture; runtime never builds a missing fixture')
    parser.add_argument('--prepare-only', action='store_true', help='Prepare and publish the native fixture without running cases')
    parser.add_argument('--results', type=Path)
    parser.add_argument('--decide', action='store_true')
    parser.add_argument('--decide-standing', action='store_true')
    parser.add_argument('--decide-correction', action='store_true')
    args = parser.parse_args()
    if args.decide_standing:
        print(json.dumps(standing_decision(json.load(sys.stdin))))
        return 0
    if args.decide_correction:
        state = json.load(sys.stdin)
        game_id = state['game_id'] if 'format_correction' in state['decision_context'] else state['game_id'][:-1]
        print(json.dumps(dict(game_id=game_id, turn_id=state['turn_id'], orders=scripted_orders(state))))
        return 0
    if args.decide:
        state = json.load(sys.stdin)
        print(json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=scripted_orders(state))))
        return 0
    if not args.build_dir or not args.results:
        parser.error('--build-dir and --results required')
    if args.prepare_only and not args.fixture_dir:
        parser.error('--prepare-only requires --fixture-dir')
    if not args.prepare_only:
        subprocess.run([sys.executable, str(ROOT / 'tests/ai/agent-seat-report-test.py')], check=True)
    args.results.mkdir(parents=True, exist_ok=True)
    results = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    if args.fixture_dir and not args.prepare_only:
        args.prebuilt_probe = Path(json.loads((args.fixture_dir / 'probe.json').read_text())['probe'])
    elif not args.prebuilt_probe:
        args.prebuilt_probe = prepare_probe(args.build_dir, results)
    if args.prepare_only:
        args.fixture_dir.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(mode='w', dir=args.fixture_dir, prefix='.probe-', delete=False) as manifest:
            json.dump(dict(probe=str(args.prebuilt_probe)), manifest)
            manifest.write('\n')
        Path(manifest.name).replace(args.fixture_dir / 'probe.json')
        print('AGENT_SEAT_FIXTURE_READY ' + str(args.fixture_dir / 'probe.json'), flush=True)
        return 0
    print('AGENT_SEAT_RUNTIME_PHASE', flush=True)
    probe_args = ['--prebuilt-probe', str(args.prebuilt_probe)]
    summary = dict(builder=builder_case(args.build_dir, results, probe_args),
                   control=control_case(args.build_dir, results, probe_args),
                   repair=repair_case(args.build_dir, results, probe_args),
                   repeat=repeat_case(args.build_dir, results, probe_args),
                   cycles=cycle_case(args.build_dir, results, probe_args))
    mcp_case(args.build_dir, results, probe_args)
    # Exercise the outside process loop, not just the client: one deterministic child per turn.
    loop = [sys.executable, str(ROOT / 'tests/ai/agent-seat-loop.py'), '--build-dir', str(args.build_dir), *probe_args,
            '--results', str(results / 'loop'), '--minutes', '1', '--max-turns', '4', '--seconds', '2',
            '--min-decision-wall-seconds', '0',
            '--command', shlex.join([sys.executable, str(Path(__file__).resolve()), '--decide'])]
    with (results / 'loop.log').open('w') as log:
        subprocess.run(loop, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    score = json.loads((results / 'loop/score.json').read_text())
    check(score['turn_id'] == 4 and score['cycle'] > 0, 'outside CLI loop did not take four real turns')
    model_turns = [json.loads(line) for line in (results / 'loop/model-turns.jsonl').read_text().splitlines()]
    check(len(model_turns) == 4 and all(t['latency_seconds'] >= 0 for t in model_turns), 'loop omitted decision latency receipts')
    check(all(not t['usage_reported'] and t['tokens'] is None for t in model_turns), 'scripted turns fabricated provider token usage')
    check(score['scorecard']['turns'] == 4, 'scorecard did not cover the real played turns')
    corrected = list(loop)
    corrected[corrected.index(str(results / 'loop'))] = str(results / 'corrected')
    corrected[-1] = shlex.join([sys.executable, str(Path(__file__).resolve()), '--decide-correction'])
    with (results / 'corrected.log').open('w') as log:
        subprocess.run(corrected, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    score = json.loads((results / 'corrected/score.json').read_text())
    check(score['turn_id'] == 4 and score['scorecard']['agent_calls'] == 8,
          'identity correction advanced/submitted twice or hid corrected CLI calls')
    standing = [sys.executable, str(ROOT / 'tests/ai/agent-seat-loop.py'), '--build-dir', str(args.build_dir), *probe_args,
                '--results', str(results / 'standing'), '--minutes', '3', '--seconds', '120',
                '--min-decision-seconds', '120', '--max-turns', '16', '--strategy', 'standing',
                '--min-decision-wall-seconds', '0',
                '--skirmish', 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1',
                '--command', shlex.join([sys.executable, str(Path(__file__).resolve()), '--decide-standing'])]
    with (results / 'standing.log').open('w') as log:
        subprocess.run(standing, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    score = json.loads((results / 'standing/score.json').read_text())
    rows = [json.loads(line) for line in (results / 'standing/model-turns.jsonl').read_text().splitlines()]
    check(score['scorecard']['automatic_orders'] >= 2 and score['economy']['army_value_built'] >= 400,
          'standing orders did not automatically fund and build multiple real units')
    check(any(batch['orders'] for row in rows for batch in row['automatic_batches']),
          'no standing order executed between model decisions')
    report = (results / 'standing/report.md').read_text()
    check('## Turn ' in report and '## End-of-game summary' in report and 'completed' in report,
          'readable management report omitted real turn progress or final summary')
    check(all('management_report' in row for row in rows), 'model turn receipts omitted the exact management report')
    (results / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print('AGENT_SEAT_PASS ' + json.dumps(summary, sort_keys=True))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
