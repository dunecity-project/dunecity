#!/usr/bin/env python3
"""Bounded real-engine InfantryBeachhead probe (Stefan, 2026-11-29: "you can use infantry to capture
enemy buildings on different rock formations and use them as a beachhead to grow a base of rocket
turrets and other buildings to capture the terrain").

Reuses the configured production build's objects/assets, replacing only main.cpp. A real Both QuantBot
plays a city map with its base rock, a separate rock islet holding an enemy zone, and the enemy's rock.
Switch on: its own passes capture the islet lot and build a Rocket Turret there (turret first) within
five game minutes, for a house lot (captured from outside) and a density-2 lot (garrisoned). Switch off:
no mission, nothing built on the islet. A lot under an enemy turret and a lot on the bot's own rock are
no targets, and a campaign controller never acts. The crew's way (bh225 air-1v3: the whole crew died on
its way in 110 of 167 missions): no crew walks a straight way under an enemy Gun Turret's fire, or goes
hurt below 75%, and each goes once the turret is destroyed or the Troopers are healed; a crew killed on
its way ends its mission with why=crew_killed and each member's fate.
"""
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

CASES = ('on_house', 'on_garrison', 'off', 'guarded', 'connected', 'way_under_fire', 'hurt_crew', 'crew_killed',
         'campaign_gate')
ON = ('on_house', 'on_garrison')
NO_CYCLE = 4294967295
BOUND_CYCLES = 300 * 1000 // 16
BOT_HOUSE = 0  # HOUSE_HARKONNEN


def fields(line):
    return {key: int(value) if re.fullmatch(r'-?\d+', value) else value
            for key, value in re.findall(r'(\w+)=([^\s]+)', line)}


def inspect_log(text, returncode, out):
    cases, results, extra, events = [], {}, {}, {name: [] for name in CASES}
    states = {name: [] for name in CASES}
    pending_events, pending_states = [], []
    for line in text.splitlines():
        for marker in ('INFANTRY_BEACHHEAD_CASE:', 'INFANTRY_BEACHHEAD_FAIL:', 'INFANTRY_BEACHHEAD_RESULT:',
                       'INFANTRY_BEACHHEAD_PASS:', 'INFANTRY_BEACHHEAD_WAY:', 'INFANTRY_BEACHHEAD_FIT:',
                       'INFANTRY_BEACHHEAD:', 'INFANTRY_BEACHHEAD_STATE:'):
            if marker in line:
                line = line[line.index(marker):]
                break
        else:
            continue
        record = fields(line)
        if line.startswith('INFANTRY_BEACHHEAD:'):
            pending_events.append(record)
            continue
        if line.startswith('INFANTRY_BEACHHEAD_STATE:'):
            pending_states.append(record)
            continue
        print(line, flush=True)
        if line.startswith('INFANTRY_BEACHHEAD_RESULT:'):
            results[record['name']] = record
        elif line.startswith(('INFANTRY_BEACHHEAD_WAY:', 'INFANTRY_BEACHHEAD_FIT:')):
            extra[record['name']] = record
        elif line.startswith(('INFANTRY_BEACHHEAD_CASE:', 'INFANTRY_BEACHHEAD_FAIL:')):
            cases.append(record)
            # The engine lines since the previous case marker are this case's (each case is its own game).
            if record['name'] in events:
                events[record['name']] = pending_events
                states[record['name']] = pending_states
            pending_events, pending_states = [], []
    (out / 'observations.json').write_text(json.dumps(
        {'returncode': returncode, 'cases': cases, 'results': results, 'extra': extra, 'events': events,
         'states': {name: rows[-3:] for name, rows in states.items()}}, indent=2) + '\n', encoding='utf-8')
    if returncode != 0 or 'INFANTRY_BEACHHEAD_FAIL:' in text or text.count('INFANTRY_BEACHHEAD_PASS:') != 1:
        raise RuntimeError('Native infantry beachhead assertions failed: ' + str(out / 'run.log'))
    if Counter(case['name'] for case in cases) != Counter(CASES) or any(case['pass'] != 1 for case in cases):
        raise RuntimeError('Missing, duplicate or unsuccessful case markers')
    if set(results) != set(CASES):
        raise RuntimeError('Missing case observations')
    for name in ON:
        row, lines = results[name], events[name]
        if any(row[key] == NO_CYCLE for key in ('order', 'capture', 'first_turret_order', 'turret')):
            raise RuntimeError(name + ': no order, capture, turret order or standing turret')
        if not row['order'] <= row['capture'] <= row['first_turret_order'] <= row['turret']:
            raise RuntimeError(name + ': order, capture, turret order and turret out of sequence')
        if row['turret'] - row['start'] > BOUND_CYCLES or row['islet_turrets'] < 1 or row['turrets_placed'] < 1:
            raise RuntimeError(name + ': no beachhead Rocket Turret on the islet within five game minutes')
        if row['first_zone_order'] != NO_CYCLE and row['first_zone_order'] < row['first_turret_order']:
            raise RuntimeError(name + ': a zone was ordered before the first Rocket Turret')
        seen = Counter(line['event'] for line in lines if line.get('house') == BOT_HOUSE)
        for event in ('order', 'captured', 'made', 'turret_ordered', 'turret_placed'):
            if seen[event] < 1:
                raise RuntimeError(f'{name}: no INFANTRY_BEACHHEAD event={event} match-log line')
    off = results['off']
    if off['end'] - off['start'] < max(results[name]['turret'] - results[name]['start'] for name in ON):
        raise RuntimeError('off: the switched-off game was shorter than a switched-on game needed')
    if events['off'] or off['orders'] or off['turrets_ordered'] or off['islet_turrets'] or off['islet_built']:
        raise RuntimeError('off: the switched-off bot acted on a beachhead')
    if not any(state.get('house') == BOT_HOUSE and state.get('switch') == 0 for state in states['off']):
        raise RuntimeError('off: no INFANTRY_BEACHHEAD_STATE line for the switched-off house')
    for name in ('guarded', 'connected'):
        if results[name]['orders'] or any(line.get('event') == 'order' for line in events[name]):
            raise RuntimeError(name + ': a crew was sent at a lot that is no beachhead target')
    if results['campaign_gate']['campaign'] != 0:
        raise RuntimeError('campaign_gate: the switch acted for a campaign controller')
    # The crew's way and fitness: refused while under fire or hurt, sent once clear or healed.
    for name, key, refusal, idle, since in (('way_under_fire', 'INFANTRY_BEACHHEAD_WAY', 'refused_way',
                                              'orders_under_fire', 'cleared'),
                                             ('hurt_crew', 'INFANTRY_BEACHHEAD_FIT', 'crew_unfit', 'orders_hurt',
                                              'healed')):
        row = extra.get(name)
        if row is None:
            raise RuntimeError(f'{name}: no {key} line')
        if row[refusal] < 1 or row[idle] != 0:
            raise RuntimeError(f'{name}: not refused ({refusal}={row[refusal]}, {idle}={row[idle]})')
        orders = [line['cycle'] for line in events[name] if line.get('event') == 'order' and line.get('house') == BOT_HOUSE]
        if row['order'] == NO_CYCLE or row['order'] < row[since] or not orders or min(orders) < row[since]:
            raise RuntimeError(f'{name}: the crew was not sent only after the way was clear or the crew fit')
    if extra['way_under_fire']['capture'] == NO_CYCLE:
        raise RuntimeError('way_under_fire: the lot was not captured once the way was clear')
    killed = [line for line in events['crew_killed'] if line.get('event') == 'abandoned' and line.get('house') == BOT_HOUSE]
    if len(killed) != 1 or killed[0].get('why') != 'crew_killed' or killed[0].get('fate0') != 'killed' \
            or killed[0].get('fate1') not in ('killed', 'none'):
        raise RuntimeError('crew_killed: no single abandoned line with why=crew_killed and killed members: '
                           + json.dumps(killed))
    for name in ON:
        row = results[name]
        print(f'INFANTRY_BEACHHEAD_NUMBERS: name={name} order_s={(row["order"] - row["start"]) * 16 / 1000:.1f} '
              f'capture_s={(row["capture"] - row["start"]) * 16 / 1000:.1f} '
              f'turret_s={(row["turret"] - row["start"]) * 16 / 1000:.1f} islet_turrets={row["islet_turrets"]} '
              f'zones_ordered={row["zones_ordered"]}', flush=True)


processes.install_signal_handlers()
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path, required=True)
parser.add_argument('--wall-timeout', type=int, default=900)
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
main = main.replace(needle, 'int menuResult = runInfantryBeachheadProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))',
                    'if(false && shouldPlayIntro && (bFirstInit==true))')
position = main.index('int main(')
includes = ''.join('#include "' + path.as_posix() + '"\n' for path in native_probe_includes(root))
includes += '#include "' + str(root / 'tests/ai/infantry-beachhead-probe.inc') + '"\n'
source, obj = out / 'infantry-beachhead-main.cpp', out / 'infantry-beachhead-main.o'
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
cc.append('-fno-access-control')
binary = native_probe_binary(build, out, 'infantry-beachhead-probe')
link = shlex.split(next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
main_objects = [i for i, argument in enumerate(link) if argument.endswith('/main.cpp.o')]
if len(main_objects) != 1:
    raise RuntimeError('Production link does not contain exactly one main object')
link[main_objects[0]] = str(obj)
with (out / 'build.log').open('w') as log:
    run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)

with scratch_dir('infantry-beachhead-probe') as scratch:
    profile = scratch / 'profile'
    profile.mkdir()
    (profile / 'Dune City.ini').write_text(
        '[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
        'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
        'Player Name = Beachhead observer\n', encoding='utf-8')
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1')
    try:
        try:
            with (out / 'run.log').open('w') as log:
                done = run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env,
                           stdout=log, stderr=subprocess.STDOUT, timeout=args.wall_timeout)
        except subprocess.TimeoutExpired:
            # Show how far the cases got before the wall clock ran out.
            for line in (out / 'run.log').read_text(errors='replace').splitlines():
                if 'INFANTRY_BEACHHEAD_' in line:
                    print(line[line.index('INFANTRY_BEACHHEAD_'):], flush=True)
            raise
        inspect_log((out / 'run.log').read_text(errors='replace'), done.returncode, out)
    finally:
        discard_profile_assets(profile)
print('Infantry beachhead probe passed. Evidence: ' + str(out), flush=True)
