#!/usr/bin/env python3
"""Bounded OFF/ON GarrisonHold acceptance through real Both controllers and native effects.

Stefan, 2026-11-29: "dont give up a level 3 density garrison. others u can give up". Hold keeps
only density-3 crews; density 1 and 2 lots release and are replaced under the ordinary rules. After
Stefan's "you will notice many r/i/c far behind enemy lines do not get evacuated still", Main had Hold
keep a density-3 lot only with a visible hostile within GarrisonHoldRadius (30 tiles); a lot of ours
farther away releases its crew unharmed, captured lots stay held.
Uses the configured production objects/assets, replacing main.cpp only. Records and checks the
actual immutable source through compilation and execution; native assertions prove core behavior.
"""
import argparse
from collections import Counter, defaultdict
import hashlib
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
from source_provenance import pinned_source_fingerprint, source_fingerprint

CORE_PATHS = (
    'include/dunecity/ZoneGarrisonPolicy.h',
    'include/structures/ZoneStructure.h',
    'src/structures/ZoneStructureGarrison.cpp',
    'src/units/InfantryBase.cpp',
    'src/units/UnitBase.cpp',
)
CASES = {'config_surface', 'inactive_guard_retry', 'quiet_default_off', 'quiet_on', 'replacement_off', 'replacement_on',
         'replacement_low_on', 'hold_radius_on', 'hold_radius_off', 'hold_radius_front_on', 'hold_radius_front_off',
         'hold_radius_flipflop',
         'destruction_on', 'permission_off', 'human_override',
         'grow_quiet', 'grow_hold_quiet', 'grow_contact', 'grow_shared_human'}


def fields(line):
    return {key: int(value) if re.fullmatch(r'-?\d+', value) else value
            for key, value in re.findall(r'(\w+)=([^\s]+)', line)}


def require(ok, why):
    if not ok:
        raise RuntimeError(why)


def inspect_log(text, returncode, out, provenance):
    cases, results, units, configs, summaries, begins, saves, retries = [], [], [], [], [], [], [], []
    native = defaultdict(list)
    active = None
    for line in text.splitlines():
        if 'GARRISON_HOLD_' in line:
            line = line[line.index('GARRISON_HOLD_'):]
            print(line, flush=True)
            row = fields(line)
            if line.startswith('GARRISON_HOLD_BEGIN:'):
                active = row['name']
                begins.append(row)
            elif line.startswith('GARRISON_HOLD_CASE:'):
                cases.append(row)
                active = None
            elif line.startswith('GARRISON_HOLD_RESULT:'):
                results.append(row)
                active = None
            elif line.startswith('GARRISON_HOLD_UNIT:'):
                units.append(row)
            elif line.startswith('GARRISON_HOLD_CONFIG:'):
                configs.append(row)
                active = None
            elif line.startswith('GARRISON_HOLD_SAVE:'):
                saves.append(row)
            elif line.startswith('GARRISON_HOLD_RETRY:'):
                retries.append(row)
            elif line.startswith('GARRISON_HOLD_PASS:'):
                summaries.append(row)
            elif line.startswith('GARRISON_HOLD_FAIL:'):
                active = None
        elif active and 'ZONE_GARRISON:' in line:
            native[active].append(fields(line[line.index('ZONE_GARRISON:'):]))
    (out / 'observations.json').write_text(json.dumps({
        'returncode': returncode, 'sourceCommit': provenance['sourceCommit'],
        'sourceFingerprint': provenance['sourceFingerprint'], 'begins': begins,
        'cases': cases, 'results': results, 'units': units, 'config': configs,
        'native_events': native, 'summaries': summaries, 'saves': saves, 'mode_retries': retries,
    }, indent=2) + '\n', encoding='utf-8')
    require(returncode == 0 and 'GARRISON_HOLD_FAIL:' not in text
            and len(summaries) == 1 and summaries[0] == {'cases': len(CASES), 'failures': 0},
            'Native Hold assertions failed: ' + str(out / 'run.log'))
    require(Counter(row['name'] for row in begins) == Counter(CASES)
            and Counter(row['name'] for row in cases) == Counter(CASES)
            and all(row['pass'] == 1 for row in cases), 'Missing, duplicate or unsuccessful case markers')
    require(Counter(row['name'] for row in results) == Counter(CASES - {'config_surface', 'inactive_guard_retry'}),
            'Missing or duplicate native effect observations')
    require(len(retries) == 1 and retries[0]['name'] == 'inactive_guard_retry'
            and retries[0]['infantry'] == retries[0]['retained'] == 2
            and retries[0]['passes'] == retries[0]['cycles'] == 512
            and retries[0]['initial_rejected'] == 1 and retries[0]['rejected'] == retries[0]['guard_traces'] == 0
            and retries[0]['active_accepted'] == retries[0]['logging_levels'] == retries[0]['long_payload'] == 1,
            'Inactive guard rejection was not witnessed, repeatedly retried, or live diagnostics changed')
    require(len(configs) == 1 and configs[0] == {
        'code_default': 0, 'shipped_default': 0, 'saved_on': 1, 'loaded_on': 1,
        'overlay_independent': 1, 'off_hash_unchanged': 1, 'on_hash_changed': 1,
        'grow_code_default': 0, 'grow_shipped_default': 0, 'grow_saved_on': 1, 'grow_loaded_on': 1,
        'grow_hash_changed': 1, 'radius_code_default': 30, 'radius_shipped_default': 30, 'radius_saved': 24,
        'radius_loaded': 24, 'radius_off_hash_unchanged': 1, 'radius_on_hash_changed': 1,
    }, 'Default/load/save/per-house/hash exposure did not activate')
    result = {row['name']: row for row in results}
    original_ids = {}
    for name, row in result.items():
        require(row['both'] == 1 and row['permission'] == int(name != 'permission_off'),
                name + ': controller or core permission differs')
        require(row['hold'] == int(name not in {'quiet_default_off', 'replacement_off', 'grow_quiet', 'hold_radius_off',
                                                'hold_radius_front_off'}),
                name + ': treatment was silently supplied by bundled tactics')
        require(row.get('grow', 0) == int(name.startswith('grow_') or name.startswith('hold_radius_')),
                name + ': GrowRelease treatment differs')
        if name == 'permission_off':
            continue
        phases = {phase: [unit for unit in units if unit['name'] == name and unit['phase'] == phase]
                  for phase in ('onset', 'end')}
        onset = {unit['id'] for unit in phases['onset']}
        ending = {unit['id'] for unit in phases['end']}
        require(len(phases['onset']) == len(phases['end']) == len(onset) == row['originals']
                and onset == ending and len(onset) > 0, name + ': original live IDs were lost/duplicated')
        require(all(unit['live'] == unit['hidden'] == unit['inside'] == 1 and unit['active'] == 0
                    for unit in phases['onset']), name + ': setup did not physically hide every original')
        require(sum(unit['inside'] for unit in phases['end']) == row['retained'],
                name + ': end occupancy does not account the original IDs')
        original_ids[name] = onset
        if name != 'destruction_on':
            require(all(unit['live'] == 1 for unit in phases['end']), name + ': original unit died/disappeared')
        if name == 'replacement_on':
            require(all(unit['inside'] == unit['hidden'] == 1 and unit['active'] == 0
                        for unit in phases['end']), name + ': original ID was not retained in real shelter')
        if name in {'quiet_default_off', 'human_override'}:
            require(all(unit['active'] == 1 and unit['inside'] == unit['hidden'] == 0
                        for unit in phases['end']), name + ': released originals are not actually on map')

    def events(name, event):
        return [row for row in native[name] if row.get('event') == event]

    # Stefan: "dont give up a level 3 density garrison. others u can give up". Every Hold guard
    # activation in every case is at density 3; Hold-protected treatments are density 3.
    blocked_rows = [(name, row) for name in native for row in native[name] if row.get('event') == 'hold_blocked']
    require(all(row['density'] == 3 for name, row in blocked_rows),
            'GarrisonHold blocked an order below density 3: ' + repr(blocked_rows))
    require(all(result[name]['density'] == 3
                for name in ('replacement_off', 'replacement_on', 'hold_radius_on', 'hold_radius_off', 'destruction_on',
                             'human_override'))
            and result['replacement_low_on']['density'] == 2, 'Declared Hold treatment densities differ')
    for name in ('replacement_on', 'destruction_on', 'permission_off'):
        require(not events(name, 'release') and not [row for row in events(name, 'exit') if not row['destroyed']],
                name + ': unauthorized ordinary evacuation of a density-3 lot while Hold was ON')
    require(not any(events(name, 'hold_far_release') for name in native
                    if name not in {'hold_radius_on', 'hold_radius_front_on', 'hold_radius_flipflop'}),
            'GarrisonHoldRadius released a lot outside hold_radius_on/hold_radius_front_on/hold_radius_flipflop')
    off, on = result['quiet_default_off'], result['quiet_on']
    for row in (off, on):
        require((row['low_density'], row['mid_density'], row['top_density']) == (1, 2, 3)
                and min(row['low_originals'], row['mid_originals'], row['top_originals']) > 0
                and row['originals'] == row['low_originals'] + row['mid_originals'] + row['top_originals']
                and row['ai_passes'] >= 8 and row['cycles'] > 0,
                row['name'] + ': quiet lots lost their declared densities or ran too few real controller passes')
    require(all(off[lot + '_departures'] == off[lot + '_originals'] for lot in ('low', 'mid', 'top'))
            and off['retained'] == 0 and off['top_release'] >= 0,
            'quiet_default_off: OFF did not release every quiet lot')
    require(on['low_departures'] == on['low_originals'] and on['mid_departures'] == on['mid_originals']
            and on['top_departures'] == 0 and on['retained'] == on['top_originals'] and on['top_release'] == -1,
            'quiet_on: Hold did not release density 1 and 2 and keep density 3')
    require(on['low_release'] == off['low_release'] >= 0 and on['mid_release'] == off['mid_release'] >= 0,
            'Hold changed when the ordinary quiet release emptied the density 1 and 2 lots')
    top_ids = {unit['id'] for unit in units if unit['name'] == 'quiet_on' and unit['zone'] == on['top']}
    require(len(top_ids) == on['top_originals'] and all(unit['inside'] == unit['hidden'] == 1 and unit['active'] == 0
                                                        for unit in units if unit['name'] == 'quiet_on'
                                                        and unit['phase'] == 'end' and unit['id'] in top_ids),
            'quiet_on: a density-3 original was not retained in real shelter')
    require(all(unit['active'] == 1 and unit['inside'] == unit['hidden'] == 0
                for unit in units if unit['name'] == 'quiet_on' and unit['phase'] == 'end'
                and unit['id'] not in top_ids), 'quiet_on: released density 1/2 originals are not actually on map')
    for row, lots in ((off, ('low', 'mid', 'top')), (on, ('low', 'mid'))):
        zones = {row[lot]: row[lot + '_originals'] for lot in lots}
        released = Counter()
        for event in events(row['name'], 'release'):
            released[event['zone']] += event['deployed']
        exits = Counter()
        for event in events(row['name'], 'exit'):
            require(event['destroyed'] == 0, row['name'] + ': a quiet lot was destroyed')
            exits[event['zone']] += event['deployed']
        require(released == Counter(zones) and exits == Counter(zones),
                row['name'] + ': the ordinary quiet release did not empty exactly the expected lots')
    require(not events('quiet_default_off', 'hold_blocked'), 'quiet_default_off: Hold guard active while OFF')
    blocked = events('quiet_on', 'hold_blocked')
    require(blocked and all(row['why'] == 'quiet_release' and row['zone'] == on['top'] and row['blocked_total'] > 0
                            for row in blocked),
            'quiet_on: no density-3 production guard activation, or one at a lower lot')
    blocked = events('replacement_on', 'hold_blocked')
    require(any(row['why'] == 'soldier_replacement' and row['zone'] == result['replacement_on']['zone']
                and row['blocked_total'] > 0 for row in blocked),
            'replacement_on: no actual density-3 production guard activation (zero-exposure experiment)')

    on = result['replacement_on']
    require(on['departures'] == on['candidate_inside'] == 0 and on['retained'] == on['originals']
            and on['ai_passes'] >= 8, 'replacement_on: Hold did not keep the full density-3 shelter whole')
    for name in ('replacement_off', 'replacement_low_on'):
        row = result[name]
        require(row['departures'] == row['candidate_inside'] == 1 and row['retained'] == row['originals'] - 1
                and row['originals'] >= 2 and row['ai_passes'] >= 1,
                name + ': full-Soldier replacement did not activate')
        exits = events(name, 'exit')
        require(len(exits) == 1 and exits[0]['zone'] == row['zone'] and exits[0]['destroyed'] == 0
                and exits[0]['deployed'] == 1 and exits[0]['remaining'] == row['originals'] - 1,
                name + ': full-Soldier replacement did not really eject exactly one original')
        require(not events(name, 'hold_blocked'), name + ': Hold guard activated outside density 3')
    require(all(result[name]['free_troopers'] > 0 and result[name]['threat_distance_raw'] > 0
                and result[name]['threat_firing'] == 0
                for name in ('replacement_off', 'replacement_on', 'replacement_low_on')),
            'Full-Soldier replacement lacked an effective paired opportunity')

    # GarrisonHoldRadius (Main, after Stefan's "you will notice many r/i/c far behind enemy lines do not get
    # evacuated still"): this replaces far_density3_kept, whose distant density-3 crews Hold kept for five
    # minutes. Far own lots now release unharmed within 60 s; near and captured lots keep their crews.
    fixed = 1 << 32
    for name in ('hold_radius_on', 'hold_radius_off'):
        row = result[name]
        require(row['radius'] == 30 and row['originals'] == 14 and row['city_frozen'] == row['units_hp_unchanged'] == 1
                and 12 * fixed < row['near_distance_max_raw'] <= 30 * fixed and row['far_distance_min_raw'] > 30 * fixed
                and row['cycles_per_second'] > 0
                and row['cycles'] >= row['cycles_per_second'] * row['observed_seconds']
                and row['far_b_health_raw'] * 100 == row['max_health'] * 10 * fixed
                and row['near_c_health_raw'] * 100 == row['max_health'] * 10 * fixed
                and row['near_d_health_raw'] == fixed,
                name + ': near/far geometry, health exposures or real-controller exposure differ')
        onset = {unit['id']: unit for unit in units if unit['name'] == name and unit['phase'] == 'onset'}
        ending = [unit for unit in units if unit['name'] == name and unit['phase'] == 'end']
        require(all(unit['health_raw'] == onset[unit['id']]['health_raw'] for unit in ending),
                name + ': an original lost HP')
        exits = events(name, 'exit')
        require(all(event['destroyed'] == event['hurt'] == event['killed'] == 0 for event in exits)
                and not events(name, 'grow_release'), name + ': an exit hurt an original or GrowRelease acted')
        released = sorted(zone for zone in (row['far_a'], row['far_b'], row['captured'])
                          if any(event['zone'] == zone for event in exits))
        left = {unit['id'] for unit in ending if unit['inside'] == 0}
        require(all(unit['active'] == 1 and unit['hidden'] == 0 for unit in ending if unit['id'] in left)
                and all(unit['active'] == 0 and unit['hidden'] == 1 for unit in ending if unit['id'] not in left),
                name + ': an original is neither in shelter nor on the map')
        if name == 'hold_radius_on':
            far = sorted([row['far_a'], row['far_b']])
            cutoff = 60 * row['cycles_per_second']
            require(row['retained'] == 8 and row['departures'] == 6 and row['captured_occupants'] == 2
                    and 0 <= row['far_a_release'] <= cutoff and 0 <= row['far_b_release'] <= cutoff
                    and row['observed_seconds'] >= 305 and row['ai_passes'] >= 40,
                    name + ': far density-3 lots did not release within 60 s, or near/captured crews left')
            require(sorted(event['zone'] for event in events(name, 'hold_far_release')) == far
                    and all(event['density'] == 3 and event['deployed'] == 3 and event['remaining'] == 0
                            and event['radius'] == 30 for event in events(name, 'hold_far_release'))
                    and sorted(event['zone'] for event in events(name, 'release')) == far and released == far
                    and sorted(event['zone'] for event in exits) == far,
                    name + ': exactly the two far lots did not release through GarrisonHoldRadius')
            require({unit['zone'] for unit in ending if unit['id'] in left} == set(far),
                    name + ': an original left a near or captured lot')
            blocked = events(name, 'hold_blocked')
            require(blocked and all(event['zone'] == row['captured'] and event['density'] == 3 for event in blocked),
                    name + ': the captured density-3 lot was not kept by Hold')
            require(any(event['why'] == 'density3' and event['zone'] in (row['near_c'], row['near_d'])
                        for event in events(name, 'grow_kept')), name + ': no near density-3 lot was kept')
        else:
            require(row['retained'] == 13 and row['departures'] == 1 and row['captured_occupants'] == 1
                    and row['far_a_release'] == row['far_b_release'] == -1
                    and row['observed_seconds'] >= 60 and row['ai_passes'] >= 8,
                    name + ': OFF did not keep every own density-3 crew and release the captured lot to one')
            require(not events(name, 'hold_far_release') and not events(name, 'hold_blocked')
                    and [event['zone'] for event in events(name, 'release')] == [row['captured']]
                    and released == [row['captured']] and len(exits) == 1 and exits[0]['deployed'] == 1,
                    name + ': OFF changed: a radius release, a Hold guard, or another lot released')

    # Main: "front lots are held only if they're really near the enemy" (an enemy building or visible hostile
    # unit within 30 tiles), and "the front fill must skip such lots".
    for name in ('hold_radius_front_on', 'hold_radius_front_off'):
        row = result[name]
        far = {row['far_full'], row['far_empty']}
        front_orders = [event['zone'] for event in events(name, 'order') if event.get('why') == 'front']
        exits = events(name, 'exit')
        require(row['near_filled'] == 1 and row['near_empty'] in front_orders and row['ai_passes'] >= 8
                and all(int(gap) > 12 * fixed and int(gap) <= 30 * fixed for gap in str(row['near_gap_raw']).split(','))
                and all(int(gap) > 30 * fixed for gap in str(row['far_gap_raw']).split(','))
                and all(event['destroyed'] == event['hurt'] == event['killed'] == 0 for event in exits),
                name + ': near front lot was not filled, geometry differs, or an exit hurt an original')
        if name == 'hold_radius_front_on':
            require(row['retained'] == 3 and row['departures'] == 3
                    and 0 <= row['far_release'] <= 60 * result['hold_radius_on']['cycles_per_second']
                    and row['far_orders'] == 0 and row['far_filled'] == 0 and row['far_empty_occupants'] == 0
                    and not far & set(front_orders),
                    name + ': the far front lot was not released within 60 s, or the front fill sent men to a far lot')
            require([event['zone'] for event in events(name, 'hold_far_release')] == [row['far_full']]
                    and [event['zone'] for event in events(name, 'release')] == [row['far_full']]
                    and [event['zone'] for event in exits] == [row['far_full']],
                    name + ': exactly the far full front lot did not release through GarrisonHoldRadius')
        else:
            require(row['retained'] == 6 and row['departures'] == 0 and row['far_release'] == -1
                    and row['far_filled'] == 1 and row['far_empty'] in front_orders
                    and not events(name, 'hold_far_release') and not events(name, 'release') and not exits,
                    name + ': OFF changed: the far lots stopped being front lots')
    # Main: "release when nothing is within 30 tiles (as now), but the front fill / re-garrison of that lot
    # only resumes when an enemy is within 25 tiles", with "an enemy oscillating between 27 and 33 tiles: at
    # most one release and no refill".
    row = result['hold_radius_flipflop']
    gaps = [int(gap) for gap in str(row['distances_raw']).split(',')]
    orders = [event for event in events('hold_radius_flipflop', 'order') if event.get('zone') == row['zone']]
    exits = events('hold_radius_flipflop', 'exit')
    require(row['phases'] == len(gaps) == 7
            and all(gap > 30 * fixed for gap in gaps[0:6:2]) and all(25 * fixed < gap <= 30 * fixed for gap in gaps[1:6:2])
            and gaps[6] <= 25 * fixed and row['ai_passes'] >= 40,
            'hold_radius_flipflop: oscillation geometry differs or too few real controller passes')
    require(row['releases'] == 1 and row['refills'] == 0 and row['oscillation_orders'] == 0
            and [event['zone'] for event in events('hold_radius_flipflop', 'hold_far_release')] == [row['zone']]
            and [event['zone'] for event in events('hold_radius_flipflop', 'release')] == [row['zone']]
            and len(exits) == 1 and exits[0]['deployed'] == 3
            and exits[0]['destroyed'] == exits[0]['hurt'] == exits[0]['killed'] == 0,
            'hold_radius_flipflop: the lot on the radius line released more than once, unharmed release missing, '
            'or it was refilled while the enemy stayed beyond 25 tiles')
    require(row['refilled_at'] >= 0 and row['occupants'] > 0 and orders
            and all(event.get('why') == 'front' for event in orders)
            and min(event['cycle'] for event in orders) - exits[0]['cycle']
            >= 60 * result['hold_radius_on']['cycles_per_second'],
            'hold_radius_flipflop: the front fill did not resume once the enemy came within 25 tiles')
    row = result['destruction_on']
    exits = events('destruction_on', 'exit')
    require(len(exits) == 1 and exits[0]['zone'] == row['zone'] and exits[0]['destroyed'] == 1
            and exits[0]['occupants'] == row['originals'] == row['deployed'] + row['killed']
            and exits[0]['deployed'] == row['deployed'] == 2 and exits[0]['killed'] == row['killed'] == 1
            and exits[0]['remaining'] == row['retained'] == 0 and exits[0]['hurt'] > 0 and row['explosions'] > 0,
            'Native destruction did not completely account living, injured and killed originals')
    dead = {unit['id'] for unit in units if unit['name'] == 'destruction_on' and unit['phase'] == 'end' and unit['live'] == 0}
    casualties = {event['unit'] for event in events('destruction_on', 'casualty') if event.get('cause') == 'collapse'}
    require(dead == casualties and len(dead) == row['killed'], 'Destruction casualty IDs lack native collapse evidence')
    row = result['permission_off']
    require(row['configured_tactics'] == 6 and row['capture_commands'] == 2 and row['entries'] == 0
            and row['damage_raw'] > 0 and row['ai_passes'] > 0 and row['cycles'] > 0
            and not events('permission_off', 'entered'),
            'Global permission OFF was bypassed or normal native effects never activated')
    require(result['human_override']['human_commands'] == 1
            and result['human_override']['departures'] == result['human_override']['originals'],
            'Hold suppressed explicit human authority')

    # GarrisonGrowRelease: exactly the quiet own lots below density 3 empty, with Hold on too: Hold
    # keeps only density 3, which GrowRelease keeps as well, so the two never conflict.
    def ending(name):
        return sorted((unit['id'], unit['inside']) for unit in units if unit['name'] == name and unit['phase'] == 'end')

    for name in ('grow_quiet', 'grow_hold_quiet'):
        row = result[name]
        grown = events(name, 'grow_release')
        # Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
        # the full density-2 mid lot's crew is two.
        require(sorted((event['zone'], event['crew'], event['deployed'], event['remaining']) for event in grown)
                == sorted([(row['low'], 1, 1, 0), (row['mid'], 2, 2, 0)])
                and all(event['quiet_cycles'] >= row['window'] and event['density'] < 3 for event in grown),
                name + ': GrowRelease did not empty exactly the quiet lots below density 3')
        exits = events(name, 'exit')
        require(not events(name, 'release') and sorted(event['zone'] for event in exits) == sorted([row['low'], row['mid']])
                and all(event['destroyed'] == 0 for event in exits), name + ': an exit other than the growth releases')
        require(not events(name, 'hold_blocked'), name + ': Hold blocked an order GrowRelease owns')
        require(any(event['why'] == 'density3' and event['zone'] == row['top'] for event in events(name, 'grow_kept')),
                name + ': no native density-3 hold event')
        require(row['resting_low'] == 1 and row['resting_mid'] == 2 and row['retained'] == 3
                and row['captured_original'] >= 0 and row['captured_owner'] != row['captured_original'],
                name + ': resting crews, kept crews or captured ownership differ')
        proofs = [save for save in saves if save['name'] == name]
        require([save['phase'] for save in proofs] == ['mid_quiet', 'resting']
                and all(save['restored'] == save['legacy_empty'] == 1 and save['legacy_version'] == 9909
                        and save['version'] >= 9910 and save['tail_bytes'] > 0 for save in proofs),
                name + ': save round trip or 9909 legacy proof missing')
    off, on = result['grow_quiet'], result['grow_hold_quiet']
    require(all(off[key] == on[key] for key in ('low_quiet', 'mid_quiet', 'low_release', 'mid_release'))
            and ending('grow_quiet') == ending('grow_hold_quiet'), 'Hold changed which lots GrowRelease emptied, or when')
    row = result['grow_contact']
    grown = events('grow_contact', 'grow_release')
    returns = [event for event in events('grow_contact', 'order')
               if event.get('why') == 'grow_return' and event['zone'] == row['far']]
    require([event['zone'] for event in grown] == [row['far'], row['far']] and not events('grow_contact', 'hold_blocked')
            and not events('grow_contact', 'release') and len(returns) >= 2 and row['refill_suppressed'] > 0
            and row['building_gap'] == 12 and row['far_back'] > 0 and row['ordered'] >= row['contact'] > 0
            and row['kept_cycles'] >= row['window'] and row['second_release'] - row['contact_end'] >= row['window']
            and row['tank_ordered'] >= row['tank_contact'] >= row['second_release'] and row['tank_occupants'] > 0
            and any(row['contact'] <= event['cycle'] <= row['ordered'] for event in returns)
            and any(row['tank_contact'] <= event['cycle'] <= row['tank_ordered'] for event in returns),
            'grow_contact: harmless or armed contact did not keep, return or restart the quiet window')
    row = result['grow_shared_human']
    require(not events('grow_shared_human', 'grow_release') and not events('grow_shared_human', 'release')
            and row['departures'] == row['originals'] and row['ai_passes'] >= 8,
            'grow_shared_human: GrowRelease acted for a human house or blocked its Evacuate')
    print('GARRISON_GROW_NUMBERS: quiet_releases=%d hold_releases=%d density3_holds=%d contact_returns=%d '
          'refill_suppressed=%d return_delay_cycles=%d' % (
              len(events('grow_quiet', 'grow_release')), len(events('grow_hold_quiet', 'grow_release')),
              result['grow_hold_quiet']['density3_holds'], len(returns), result['grow_contact']['refill_suppressed'],
              result['grow_contact']['ordered'] - result['grow_contact']['contact']), flush=True)
    on, off = result['hold_radius_on'], result['hold_radius_off']
    print('GARRISON_HOLD_NUMBERS: quiet_off_exits=%d quiet_on_low_mid_exits=%d quiet_on_density3_retained=%d '
          'quiet_on_passes=%d replacement_off_exits=1 replacement_low_on_exits=1 replacement_on_exits=0 '
          'radius_far_released=%d radius_far_release_cycles=%d,%d radius_near_captured_retained=%d '
          'radius_observed_seconds=%d radius_off_retained=%d destruction_living=2 destruction_killed=1 '
          'permission_off_entries=0' % (
              result['quiet_default_off']['departures'], result['quiet_on']['departures'],
              result['quiet_on']['retained'], result['quiet_on']['ai_passes'], on['departures'],
              on['far_a_release'], on['far_b_release'], on['retained'], on['observed_seconds'], off['retained']),
          flush=True)


processes.install_signal_handlers()
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path, required=True)
parser.add_argument('--wall-timeout', type=int, default=180)
args = parser.parse_args()
build, out = args.build_dir.resolve(), args.output_dir.resolve()
out.mkdir(parents=True, exist_ok=True)
require_free_space()
source_commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip()
source_identity = pinned_source_fingerprint(root, source_commit)
require(source_fingerprint(root, build, out) == source_identity,
        'Live Hold source differs from its immutable commit')
core_hashes = {path: hashlib.sha256((root / path).read_bytes()).hexdigest() for path in CORE_PATHS}
inputs = list(CORE_PATHS) + [
    'include/players/QuantBotConfig.h', 'src/players/QuantBotConfig.cpp',
    'src/players/QuantBot.cpp', 'src/players/QuantBotGarrison.cpp',
    'include/players/QuantBot.h', 'src/players/QuantBotSaveLoad.cpp', 'include/Definitions.h',
    'config/QuantBot Config.ini.default', 'tests/ai/genome-registry.json',
    'tests/ai/garrison-hold-probe.inc', 'tests/ai/run-garrison-hold-probe.py',
]
provenance = {'sourceCommit': source_commit, 'sourceFingerprint': source_identity, 'core_hashes': core_hashes,
              'inputs': {path: hashlib.sha256((root / path).read_bytes()).hexdigest() for path in inputs},
              'build_dir': str(build), 'wall_timeout': args.wall_timeout}
(out / 'provenance.json').write_text(json.dumps(provenance, indent=2) + '\n', encoding='utf-8')
print(f'GARRISON_HOLD_AUTHORITY: commit={source_commit} files={len(CORE_PATHS)} source_pinned=1', flush=True)
run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
commands = native_build_commands(build)
main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
require(main.count(needle) == 1, 'Main menu assertion injection point changed')
main = main.replace(needle, 'int menuResult = runGarrisonHoldProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))',
                    'if(false && shouldPlayIntro && (bFirstInit==true))')
position = main.index('int main(')
includes = ''.join('#include "' + path.as_posix() + '"\n' for path in native_probe_includes(root))
includes += '#include "' + str(root / 'tests/ai/garrison-hold-probe.inc') + '"\n'
source, obj = out / 'garrison-hold-main.cpp', out / 'garrison-hold-main.o'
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
binary = native_probe_binary(build, out, 'garrison-hold-probe')
link = shlex.split(next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
main_objects = [index for index, argument in enumerate(link) if argument.endswith('/main.cpp.o')]
require(len(main_objects) == 1, 'Production link must contain exactly one main object')
link[main_objects[0]] = str(obj)
provenance.update(compile_command=cc, link_command=link)
with (out / 'build.log').open('w') as log:
    run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
require(source_fingerprint(root, build, out) == source_identity
        and subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip() == source_commit,
        'Source changed while compiling the native Hold probe')
provenance['binary_sha256'] = hashlib.sha256(binary.read_bytes()).hexdigest()
(out / 'provenance.json').write_text(json.dumps(provenance, indent=2) + '\n', encoding='utf-8')
for hold, grow, style in ((0, 0, 'garrison-hold-off.ini'), (1, 0, 'garrison-hold-on.ini'),
                          (0, 1, 'garrison-grow-on.ini'), (1, 1, 'garrison-hold-grow-on.ini')):
    (out / style).write_text('[Force Concentration]\nGarrisonHold=%d\nGarrisonGrowRelease=%d\n' % (hold, grow),
                             encoding='utf-8')
with scratch_dir('garrison-hold-probe') as scratch:
    profile = scratch / 'profile'
    profile.mkdir()
    (profile / 'Dune City.ini').write_text(
        '[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
        'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
        'Player Name = Hold observer\n', encoding='utf-8')
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1',
               GARRISON_HOLD_OUT=str(out))
    env.pop('DUNECITY_TEST_GARRISON_EVACUATE_PERCENT', None)
    try:
        with (out / 'run.log').open('w') as log:
            done = run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env,
                       stdout=log, stderr=subprocess.STDOUT, timeout=args.wall_timeout)
        require(source_fingerprint(root, build, out) == source_identity
                and subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip() == source_commit,
                'Source changed while executing the native Hold probe')
        inspect_log((out / 'run.log').read_text(errors='replace'), done.returncode, out, provenance)
    finally:
        discard_profile_assets(profile)
print('Garrison Hold activation passed. Evidence: ' + str(out), flush=True)
