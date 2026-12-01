#!/usr/bin/env python3
"""Assert real QuantBot frontier coverage, moving garrisons and discounted WOR supply headlessly."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
sys.path.insert(0, str(root / 'tests/menu'))
from probe_profile import (NATIVE_TARGET, discard_profile_assets, native_build_commands,
                           native_probe_binary, native_probe_includes, require_free_space, scratch_dir)
from probe_process import processes, run

EXPECTED = (
    'geometry_policy', 'off', 'east_option', 'west_configured', 'diagonal', 'concave',
    'separate_clusters', 'front_movement', 'unknown_enemy', 'blocked', 'hospital', 'no_idle',
    'capacity', 'repair_exemption', 'shortage_squads', 'capture_reserve', 'capture_reserve_hold',
    'capture_observation_clear', 'capture_observation_unit_guard',
    'capture_observation_turret_guard', 'capture_observation_far',
    'attacking_exemption', 'defending_exemption', 'human_shared', 'houses_front',
)
FRONTAGE = ('east_option', 'west_configured', 'diagonal', 'concave', 'separate_clusters')
STATUS_FIELDS = {
    'house', 'enabled', 'zones', 'front', 'occupied', 'accessible', 'damaged', 'blocked',
    'troopers_front', 'troopers_rear', 'troopers_free', 'troopers_combat', 'troopers_reserved',
    'pending', 'capacity', 'enemy_unseen', 'cycle',
}


def fields(line):
    result = {}
    for key, value in re.findall(r'(\w+)=([^\s]+)', line):
        result[key] = int(value) if re.fullmatch(r'-?\d+', value) else value
    return result


def inspect_log(text, returncode, out):
    cases = {}
    active = None
    errors = []
    sequence = []
    for line in text.splitlines():
        if 'FRONT_LINE_GARRISON_' in line:
            print(line[line.index('FRONT_LINE_GARRISON_'):], flush=True)
        if 'FRONT_LINE_GARRISON_CASE:' in line:
            record = fields(line)
            name = record.get('name')
            if record.get('begin') == 1:
                if active is not None or name in cases:
                    errors.append('Overlapping or duplicate assertion case: ' + str(name))
                active = name
                sequence.append(name)
                cases[name] = {'passed': False, 'events': Counter(), 'entries': [], 'orders': [],
                               'status': [], 'rules': [], 'deliveries': [], 'supply_orders': [],
                               'supply_deliveries': [], 'measures': []}
            else:
                if active != name:
                    errors.append('Unmatched assertion case completion: ' + str(name))
                if name in cases:
                    cases[name]['passed'] = record.get('pass') == 1
                active = None
            continue
        if active is None:
            continue
        case = cases[active]
        record = fields(line)
        if 'ZONE_FRONT_STATUS:' in line:
            case['status'].append(record)
        elif 'ZONE_GARRISON_RULES:' in line:
            case['rules'].append(record)
        elif 'ZONE_GARRISON:' in line:
            event = record.get('event')
            case['events'][event] += 1
            if event == 'entered':
                case['entries'].append(record)
            elif event in ('order', 'front_train', 'capture_reserved', 'capture_dispatched'):
                case['orders'].append(record)
        elif 'INFANTRY_ORDER:' in line:
            case['supply_orders'].append(record)
        elif 'INFANTRY_DELIVERY:' in line:
            case['supply_deliveries'].append(record)
        elif 'FRONT_LINE_GARRISON_DELIVERY:' in line:
            case['deliveries'].append(record)
        elif 'FRONT_LINE_GARRISON_' in line:
            case['measures'].append(record)
    if returncode:
        errors.append('Real-engine probe exited ' + str(returncode))
    if tuple(sequence) != EXPECTED or active is not None:
        errors.append('Assertion inventory did not complete exactly once: ' + repr(sequence))
    if text.count('FRONT_LINE_GARRISON_PASS:') != 1 or 'FRONT_LINE_GARRISON_FAIL:' in text:
        errors.append('Real-engine acceptance assertions failed or final pass marker is missing')
    for name in EXPECTED:
        if not cases.get(name, {}).get('passed'):
            errors.append(name + ': missing successful real-engine assertion')

    def require(ok, why):
        if not ok:
            errors.append(why)

    for name, case in cases.items():
        for status in case['status']:
            require(STATUS_FIELDS <= status.keys(), name + ': production diagnostic omitted exclusion/resource counters')
        if name not in ('geometry_policy', 'off'):
            require(bool(case['status']), name + ': production frontline status never activated')
        if name != 'geometry_policy':
            require(bool(case['rules']), name + ': effective production switch startup record missing')

    if 'off' in cases:
        case = cases['off']
        require(not case['events']['order'] and not case['events']['entered']
                and not case['events']['front_train'], 'OFF control issued orders, entered garrisons or funded frontline troops')
        require(any(row.get('city') == 1 and row.get('rule') == 0 and row.get('configured_front') == 0
                    and row.get('front') == 0 and row.get('garrison') == 0 for row in case['rules']),
                'OFF control did not report the effective disabled switches')
    for name in FRONTAGE:
        if name not in cases:
            continue
        case = cases[name]
        require(case['events']['order'] > 0 and case['events']['entered'] > 0,
                name + ': no issued AND completed normal AI garrison orders')
        require(any(row.get('front', 0) > 4 and row.get('occupied', 0) > 4 for row in case['status']),
                name + ': production status never observed more than four occupied frontage zones')
        measures = [row for row in case['measures'] if row.get('name') == name and 'eligible' in row]
        require(any(row.get('front', 0) > 4 and row.get('occupied') == row.get('front')
                    and row.get('eligible', 0) > 0 and row.get('troopers_front', 0) * 100 >= row.get('eligible', 0) * 80
                    and row.get('capacity', 0) >= row.get('eligible', 0) for row in measures),
                name + ': independent actual-unit observation did not prove all-front coverage and 80% Trooper preference')
    if 'east_option' in cases:
        case = cases['east_option']
        require(any(row.get('rule') == 1 and row.get('configured_front') == 0 and row.get('front') == 1
                    and row.get('squads') == 0 and row.get('infantry_mix') == 0 for row in case['rules']),
                'Permission did not enable frontier garrisons independently of raw squad/mix flags')
        require(any(row.get('enemy_observer') == 1 and row.get('after', 0) >= 16
                    and row.get('after', 0) > row.get('before', 0) for row in case['measures']),
                'Actual enemy-observer frame did not expose the occupied lot sandbags')
        for image in ('enemy-front-empty.png', 'enemy-front-held.png'):
            require((out / image).is_file(), 'Real-renderer evidence missing: ' + image)
    if 'west_configured' in cases:
        require(any(row.get('rule') == 1 and row.get('configured_front') == 1 and row.get('front') == 1
                    for row in cases['west_configured']['rules']),
                'Configured ZoneFrontGarrison did not activate under the match permission')
    if 'front_movement' in cases:
        case = cases['front_movement']
        for kind in ('placement', 'ownership', 'captured_rear'):
            require(any(row.get('kind') == kind and row.get('moved', 0) > 0 and row.get('pass') == 1
                        for row in case['measures']), 'No actual old-garrison transfer after real ' + kind + ' movement')
        placements = [row for row in case['measures'] if row.get('kind') == 'placement']
        require(any(row.get('moved', 0) > 0 and row.get('moved', 0) + row.get('died', -1) == row.get('original')
                    and row.get('recorded_losses') == row.get('died') for row in placements),
                'Old-garrison transfer omitted surviving units or unaccounted deaths')
        require(any(row.get('kind') == 'captured_rear' and row.get('retained') == 1 and row.get('owned') == 1
                    and row.get('moved', 0) > 0 and row.get('moved', 0) + row.get('died', -1) == row.get('original')
                    for row in case['measures']), 'Captured rear kept reserves or lost its ownership-holding Soldier')
        require(case['events']['release'] > 0, 'Moving frontier never completed a real old-garrison release')
    for name, counter in (('unknown_enemy', 'enemy_unseen'), ('blocked', 'blocked')):
        if name not in cases:
            continue
        case = cases[name]
        require(any(row.get(counter, 0) > 0 for row in case['status']), name + ': production never counted the exclusion')
        require(not case['events']['order'] and not case['events']['entered'], name + ': impossible/unknown frontage received orders or occupants')
    if 'hospital' in cases:
        case = cases['hospital']
        require(any(row.get('capacity') == 0 and row.get('supplied') == 3 and row.get('pass') == 1
                    for row in case['measures']), 'Hospital exclusion lacked three actual ready Troopers')
        require(any(row.get('zones', 0) > 0 and row.get('front') == 0 for row in case['status'])
                and not case['events']['order'] and not case['events']['entered'],
                'The AI targeted or entered a zero-capacity Hospital')
    if 'no_idle' in cases:
        case = cases['no_idle']
        require(any(row.get('front', 0) > 0 and row.get('accessible', 0) > 0 and row.get('occupied') == 0
                    and row.get('troopers_free') == 0 and row.get('pending') == 0 for row in case['status']),
                'No-idle-infantry shortage was not explicitly accounted for')
    if 'repair_exemption' in cases:
        require(any(row.get('troopers_reserved', 0) > 0 for row in cases['repair_exemption']['status']),
                'Damaged/repair-reserved Troopers were not explicitly counted')
    for name, kind in (('attacking_exemption', 'attack'), ('defending_exemption', 'defence')):
        if name in cases:
            require(any(row.get('kind') == kind and row.get('real_claim') == 1 and row.get('protected_samples', 0) > 0
                        for row in cases[name]['measures']), name + ': actual AI combat claim protection did not activate')
    if 'capacity' in cases:
        case = cases['capacity']
        require(any(row.get('capacity', 0) > 0 and row.get('supplied', 0) > row.get('capacity', 0)
                    and row.get('occupied') == row.get('capacity') and row.get('limited') == 2
                    for row in case['measures']), 'Capacity-limited actual surplus was not disclosed')
        require(any(row.get('troopers_front', 0) == row.get('capacity', -1) and row.get('troopers_free', 0) > 0
                    for row in case['status']), 'Production did not distinguish full frontage capacity from idle surplus')
    if 'human_shared' in cases:
        case = cases['human_shared']
        require(not case['events']['release'] and any(row.get('retained', 0) > 0 and row.get('released') == 0
                    for row in case['measures']), 'Human-shared house garrisons were not retained')
    if 'houses_front' in cases:
        # Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
        case = cases['houses_front']
        proof = [row for row in case['measures'] if 'own_houses' in row and 'enemy_houses' in row]
        require(len(proof) == 1 and proof[0].get('houses_capacity') == 0 and proof[0].get('front_capacity') == 1
                and proof[0].get('occupied') == 1 and proof[0].get('limited') == proof[0].get('supplied', 0) - 1
                and proof[0].get('samples', 0) > 0 and proof[0].get('pass') == 1,
                'houses_front: the lot behind density-0 houses was not filled to its live capacity of one')
        houses = {proof[0].get('own_houses'), proof[0].get('enemy_houses')} if len(proof) == 1 else set()
        # Main's rule: a density-0 enemy house can still be captured; its capturer takes ownership and
        # stands outside (garrison 0). A capture order (the zone is still the enemy's) is valid; a
        # garrison order (the zone is ours) or an entry into houses never is.
        require(case['events']['order'] > 0 and case['events']['entered'] > 0
                and not any(row.get('zone') in houses and row.get('zone_house') == row.get('house')
                            for row in case['orders'])
                and not any(row.get('zone') in houses for row in case['entries']),
                'houses_front: houses received a garrison order or occupant')
        require(any(row.get('front') == 1 and row.get('capacity') == 1 for row in case['status']),
                'houses_front: production counted houses as frontage or garrison capacity')
    if 'shortage_squads' in cases:
        case = cases['shortage_squads']
        supply = [row for row in case['measures'] if 'wor' in row and 'delivered_inside' in row]
        require(len(supply) == 1, 'Missing unique actual discounted WOR supply result')
        if len(supply) == 1:
            row = supply[0]
            wor, item, price = row['wor'], row['squad_item'], row['price']
            require(row.get('men') == 3 and row.get('delivered_inside') == 3 and price == 200
                    and row.get('paid') == price, 'Discounted squad was not actually paid and put inside frontline buildings')
            require(any(order.get('event') == 'front_train' and order.get('wor') == wor
                        and order.get('item') == item and order.get('men') == 3 and order.get('price') == price
                        for order in case['orders']), 'No real frontline shortage purchase through the normal QuantBot path')
            require(any(order.get('builder') == wor and order.get('item') == item and order.get('men') == 3
                        and order.get('price') == price and order.get('squad_offered') == 1 and order.get('ai') == 1
                        for order in case['supply_orders']), 'WOR never accepted the AI discounted three-man order')
            require(any(delivery.get('builder') == wor and delivery.get('item') == item
                        and delivery.get('men') == 3 and delivery.get('expected') == 3 and delivery.get('price') == price
                        for delivery in case['supply_deliveries']), 'WOR never actually delivered the paid squad')
            delivered = {entry['unit'] for entry in case['deliveries'] if entry.get('builder') == wor and entry.get('squad_item') == item}
            entered = {entry['unit'] for entry in case['entries']}
            require(len(delivered) == 3 and delivered <= entered,
                    'The specific factory-delivered men did not complete their real garrison entries')
    for name, hold in (('capture_reserve', 0), ('capture_reserve_hold', 1)):
        if name not in cases:
            continue
        case = cases[name]
        proof = [row for row in case['measures'] if 'enemy_zone' in row and 'missions' in row]
        require(len(proof) == 1 and proof[0].get('hold') == hold
                and proof[0].get('originals', 0) > 0 and proof[0].get('retained') == proof[0].get('originals')
                and proof[0].get('missions', 0) > 0 and proof[0].get('arrivals', 0) > 0
                and proof[0].get('owned') == 1 and proof[0].get('pass') == 1,
                name + ': no physical capture with every original front occupant retained')
        reserve = [row for row in case['orders'] if row.get('event') == 'capture_reserved' and row.get('item') == 44]
        require(bool(reserve) and any(row.get('unit') in {entry.get('unit') for entry in case['entries']}
                                     for row in reserve), name + ': no real reserved Trooper order and matching entry')
        require(any(row.get('event') == 'front_train' and row.get('capture_need', 0) > 0
                    for row in case['orders']), name + ': a full front never funded its field capture reserve')
    for name in ('capture_observation_clear', 'capture_observation_unit_guard',
                 'capture_observation_turret_guard', 'capture_observation_far'):
        if name not in cases:
            continue
        case = cases[name]
        proof = [row for row in case['measures'] if 'eligible' in row and 'unit' in row and 'zone' in row]
        require(len(proof) == 1, name + ': missing unique native capture observation')
        if len(proof) != 1:
            continue
        row = proof[0]
        requests = [order for order in case['orders'] if order.get('event') == 'order'
                    and order.get('unit') == row['unit'] and order.get('zone') == row['zone']]
        dispatched = [order for order in case['orders'] if order.get('event') == 'capture_dispatched'
                      and order.get('unit') == row['unit'] and order.get('zone') == row['zone']]
        require(len(requests) == 1 and len(dispatched) == 1 and requests[0].get('why') == 'chain'
                and dispatched[0].get('why') == 'chain', name + ': named Chain dispatch was relabelled or not confirmed')
        if len(dispatched) != 1:
            continue
        actual = dispatched[0]
        require(actual.get('raid_eligible') == row['eligible']
                and actual.get('raid_distance10') == row['distance10'],
                name + ': original Raid eligibility or physical distance observation is wrong')
        if name == 'capture_observation_clear':
            require(actual.get('raid_in_range') == 1 and actual.get('raid_unit_guarded') == 0
                    and actual.get('raid_turret_guarded') == 0 and row.get('entered') == 1 and row.get('owned') == 1
                    and any(entry.get('unit') == row['unit'] and entry.get('zone') == row['zone']
                            and entry.get('taken') == 1 for entry in case['entries']),
                    name + ': eligible Chain did not physically enter and capture its undefended target')
        elif name == 'capture_observation_unit_guard':
            require(actual.get('raid_in_range') == 1 and actual.get('raid_unit_guarded') == 1,
                    name + ': nearby live hostile infantry was not counted as a guard')
        elif name == 'capture_observation_turret_guard':
            require(actual.get('raid_in_range') == 1 and actual.get('raid_unit_guarded') == 0
                    and actual.get('raid_turret_guarded') == 1,
                    name + ': observed enemy Rocket Turret was not counted as a guard')
        else:
            require(actual.get('raid_in_range') == 0 and actual.get('raid_distance10') == 250,
                    name + ': a real 25-tile Chain order qualified for the original 24-tile Raid radius')

    report = {'cases': cases, 'errors': errors, 'returncode': returncode,
              'map': '2P - 51x31 - 1v1 - Habbanya-Autumn.ini'}
    (out / 'assertions.json').write_text(json.dumps(report, indent=2, sort_keys=True) + '\n', encoding='utf-8')
    if errors:
        raise RuntimeError('\n'.join(errors) + '\nEvidence: ' + str(out / 'run.log'))
    print('Front-line garrison: all 25 real-engine assertion cases passed. Evidence: ' + str(out), flush=True)


processes.install_signal_handlers()
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path, required=True)
args = parser.parse_args()
build, out = args.build_dir.resolve(), args.output_dir.resolve()
out.mkdir(parents=True, exist_ok=True)
require_free_space()
run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
commands = native_build_commands(build)
main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
if main.count(needle) != 1:
    raise RuntimeError('Main menu entry changed; update the assertion injection point')
main = main.replace(needle, 'int menuResult = runFrontLineGarrisonProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))',
                    'if(false && shouldPlayIntro && (bFirstInit==true))')
position = main.index('int main(')
includes = ''.join('#include "' + path.as_posix() + '"\n' for path in native_probe_includes(root))
includes += '#include "' + str(root / 'tests/ai/front-line-garrison-probe.inc') + '"\n'
source, obj = out / 'front-line-garrison-main.cpp', out / 'front-line-garrison-main.o'
source.write_text(main[:position] + includes + main[position:], encoding='utf-8')
cc = shlex.split(next(line for line in commands if ' -c ' in line and '/src/main.cpp' in line))
for option in ('-include', '-MT', '-MF'):
    if option in cc:
        index = cc.index(option)
        del cc[index:index + 2]
for option in ('-MD', '-MMD'):
    if option in cc:
        cc.remove(option)
cc[cc.index('-o') + 1] = str(obj)
cc[cc.index('-c') + 1] = str(source)
cc.extend(['-fno-access-control', '-DFRONT_LINE_GARRISON_MAP_PATH="'
           + str(root / 'data/maps/multiplayer/2P - 51x31 - 1v1 - Habbanya-Autumn.ini') + '"'])
binary = native_probe_binary(build, out, 'front-line-garrison-probe')
link = shlex.split(next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
link = [str(obj) if arg.endswith('/main.cpp.o') else arg for arg in link]
with (out / 'build.log').open('w') as log:
    run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)

with scratch_dir('front-line-garrison-probe') as scratch:
    profile = scratch / 'profile'
    profile.mkdir()
    (profile / 'Dune City.ini').write_text(
        '[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
        'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
        'Player Name = Frontline enemy observer\n', encoding='utf-8')
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1',
               FRONT_LINE_GARRISON_OUT=str(out))
    env.pop('DUNECITY_TEST_GARRISON_EVACUATE_PERCENT', None)
    with (out / 'run.log').open('w') as log:
        done = run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env,
                   stdout=log, stderr=subprocess.STDOUT, timeout=240)
    try:
        inspect_log((out / 'run.log').read_text(errors='replace'), done.returncode, out)
    finally:
        discard_profile_assets(profile)
