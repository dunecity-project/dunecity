#!/usr/bin/env python3
"""Continue Stefan's save notattacking-20261130 (2026-11-30 01:11) through the committed engine: does every AI attack?

Stefan, playing the Air build f6035f7 (protocol 252) with his Air dev switches: "the ai isn't attacking ... big
buildups of units and not doing anything with them"; "they all just not moving. even if they stuck they should be
able to get a carryall to move them"; "well blue attacked - purple hasn't". The save travels as a frozen
--game-options [Research Lab Save] input (SHA256 and GzipBase64); no private save is committed to the repository.
It pins the Air mod revision 87ad8bd9, already archived under tests/saves/data/workshop/revisions (see
tests/ai/police-cluster-save.py), and every QuantBot plays by his Air dev switches
(tests/ai/play-styles/air-dev-not-attacking.ini, StrikeStaging on).

The strike-staging save probe (tests/ai/strike-staging-save-probe.inc, BALANCE_STRIKE_STAGING_SAVE) logs every
whole-army wave a QuantBot house launches and, every 30 s, its army, its strike state and a census of its ground
units (attack modes, units stalled 30 s, boxed in, waiting for or riding a Carryall, and its Carryalls). Per house
the report gives the time to its first launch, the launches with the units and value they sent, the strike size
it waited for, its STRIKE_STAGING decisions and its attack deferrals by reason (the AI decision log).

An arm passes when StrikeStaging runs in every QuantBot house and every QuantBot house alive at the load launches
a wave within --first-launch-s of game time (default 240 s: the three-minute longest gather plus a minute). Run
the same harness on a commit before and after a fix (--label names the arm).
"""
import argparse
import base64
import configparser
import csv
import gzip
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from collections import Counter, defaultdict
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, probe_binary, require_free_space, restore_fixture_revisions, scratch_dir  # noqa: E402

KEY = ('arm',)
FIELDS = KEY + ('sha256', 'houses', 'launched_houses', 'waves', 'units_sent', 'value_sent', 'lifted', 'wall_s', 'error')
STYLE = 'air-dev-not-attacking'
CYCLE_MS = 16       # GAMESPEED_DEFAULT: one game cycle is 16 game milliseconds


def read(path):
    if not path.exists():
        return []
    with path.open(newline='') as handle:
        return list(csv.DictReader(handle))


def schedule(args):
    return [(args.label,)]


def build_probe(args, scratch):
    probe = scratch / 'probe'
    if not args.rebuild:
        try:
            binary = probe_binary(probe)
            if binary.exists():
                return binary
        except OSError:
            pass
    shutil.rmtree(probe, ignore_errors=True)
    subprocess.run([sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
                    '--output-dir', str(probe), '--duel-map-size', '64', '--duel-map-seed', '1',
                    '--duel-sides', 'atreides:box,harkonnen:box', '--local-spectator', '--enemy-difficulty', 'hard',
                    '--partner-difficulty', 'hard', '--minutes', '1', '--capture-mib', '256'],
                   cwd=root, check=True, capture_output=True, text=True)
    shutil.rmtree(probe / 'profile', ignore_errors=True)
    return probe_binary(probe)


def records(lines, marker):
    return [json.loads(line.split(marker, 1)[1]) for line in lines if marker in line]


def number(text):
    try:
        return int(text)
    except ValueError:
        return text


def strike_events(lines):
    """The bot's own STRIKE_STAGING lines (event=hold, strike, scored), in log order, as dicts."""
    events = []
    for line in lines:
        if 'STRIKE_STAGING:' not in line:
            continue
        fields = {k: number(v) for k, v in (part.split('=', 1) for part in line.split('STRIKE_STAGING:', 1)[1].split()
                                            if '=' in part)}
        if 'event' in fields and 'house' in fields:
            events.append(fields)
    return events


def decisions(out):
    """Per house: attack_deferred reasons of the AI decision log."""
    deferred = defaultdict(Counter)
    for trace in (out / 'profile').rglob('events.jsonl'):
        with trace.open(errors='replace') as handle:
            for line in handle:
                if '"attack_deferred"' not in line:
                    continue
                try:
                    row = json.loads(line)
                except ValueError:
                    continue
                deferred[str(row.get('house'))][row.get('data', {}).get('reason', '?')] += 1
    return {h: dict(c) for h, c in deferred.items()}


def seconds(cycles):
    return round(cycles * CYCLE_MS / 1000)


def assess(samples, waves, census, events, deferred, first_launch_s):
    """(passed, notes, counts, houses) for one arm."""
    notes, passed = [], True
    by_house, census_by, waves_by, events_by = (defaultdict(list) for _ in range(4))
    for row in samples:
        by_house[row['house']].append(row)
    for row in census:
        census_by[row['house']].append(row)
    for wave in waves:
        waves_by[wave['house']].append(wave)
    for event in events:
        events_by[event['house']].append(event)
    houses = {}
    for house in sorted(by_house):
        series, units, launched = by_house[house], census_by.get(house, []), waves_by.get(house, [])
        first, last = series[0], series[-1]
        loaded = units[0] if units else {}
        final = units[-1] if units else {}
        first_s = seconds(launched[0]['elapsed']) if launched else None
        held_s = seconds(first['cycle'] - first['gate_since']) if first['gate_since'] else 0
        row = {
            'house': house, 'first_launch_s': first_s, 'launches': len(launched),
            'units_sent': sum(w['members'] for w in launched), 'value_sent': sum(w['value'] for w in launched),
            'releases': [w['release'] for w in launched],
            'army_loaded': first['army_value'], 'army_end': last['army_value'], 'limit': first['limit'],
            'ground_units_loaded': first['ground_units'], 'ground_units_end': last['ground_units'],
            'idle_loaded': first['idle_value'], 'idle_end': last['idle_value'],
            'staged_loaded': first['staged_value'], 'strike_size_loaded': first['strike_size'],
            'strike_out_loaded': first['strike_out'], 'held_at_load_s': held_s,
            'stalled_30s_loaded': loaded.get('stalled_30s'),
            'stalled_30s_max': max((u['stalled_30s'] for u in units), default=None),
            'boxed_in_loaded': loaded.get('boxed_in'), 'carryall_requested_loaded': loaded.get('carryall_requested'),
            'carryalls_loaded': loaded.get('carryalls'), 'carryalls_free_loaded': loaded.get('carryalls_free'),
            'lifted': final.get('lifted'),
            'strike_events': [dict({k: e[k] for k in ('event', 'cycle') if k in e},
                                   **{k: e[k] for k in ('reason', 'size', 'next', 'value', 'gathered', 'available',
                                                        'members', 'success') if k in e})
                              for e in events_by.get(house, [])],
            'deferred': deferred.get(str(house), {}),
        }
        houses[house] = row
        notes.append(f'house={house} first_launch_s={first_s} launches={len(launched)} units_sent={row["units_sent"]} '
                     f'value_sent={row["value_sent"]} releases={row["releases"]} army={row["army_loaded"]}->{row["army_end"]} '
                     f'limit={row["limit"]} ground_units={row["ground_units_loaded"]}->{row["ground_units_end"]} '
                     f'idle={row["idle_loaded"]}->{row["idle_end"]} strike_size_loaded={row["strike_size_loaded"]} '
                     f'strike_out_loaded={row["strike_out_loaded"]} held_at_load_s={held_s} '
                     f'staged_loaded={row["staged_loaded"]} stalled_30s={row["stalled_30s_loaded"]}/max {row["stalled_30s_max"]} '
                     f'boxed_in={row["boxed_in_loaded"]} carryall_requested={row["carryall_requested_loaded"]} '
                     f'carryalls={row["carryalls_loaded"]} free={row["carryalls_free_loaded"]} lifted={row["lifted"]}')
        if not first['strike_staging']:
            notes.append(f'FAIL house={house} StrikeStaging is off: the save no longer reproduces')
            passed = False
        if first_s is None or first_s > first_launch_s:
            notes.append(f'FAIL house={house} launched no wave within {first_launch_s} s '
                         f'(first: {first_s if first_s is not None else "none"} s; strike size {first["strike_size"]}, '
                         f'idle army {first["idle_value"]}, strike out {first["strike_out"]})')
            passed = False
    counts = {'houses': len(houses), 'launched_houses': sum(1 for h in houses.values() if h['launches']),
              'waves': len(waves), 'units_sent': sum(h['units_sent'] for h in houses.values()),
              'value_sent': sum(h['value_sent'] for h in houses.values()),
              'lifted': sum(h['lifted'] or 0 for h in houses.values())}
    return passed, notes, counts, houses


def play(args, scratch, binary, key):
    arm, = key
    if not args.game_options:
        raise ValueError('Playing the exact save requires the frozen --game-options input')
    packed = configparser.ConfigParser(interpolation=None)
    packed.read(args.game_options)
    data = gzip.decompress(base64.b64decode(packed['Research Lab Save']['GzipBase64'], validate=True))
    digest = hashlib.sha256(data).hexdigest()
    if digest != packed['Research Lab Save']['SHA256']:
        raise RuntimeError('Frozen save checksum mismatch')
    out = scratch / arm
    out.mkdir(parents=True, exist_ok=True)
    saved = out / 'not-attacking-save.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_STRIKE_STAGING_SAVE='1')
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', str(args.minutes),
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib),
               '--scenario-style', STYLE]
    started = time.time()
    process = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True)
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    log = run / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    if log.exists():
        shutil.copyfile(log, results / (arm + '.log'))
    (results / (arm + '-runner.log')).write_text(process.stdout + process.stderr)
    samples = records(lines, 'STRIKE_STAGING_SAVE:')
    waves = records(lines, 'STRIKE_STAGING_SAVE_WAVE:')
    census = records(lines, 'STRIKE_STAGING_SAVE_UNITS:')
    events, deferred = strike_events(lines), decisions(run)
    if samples:
        ok, notes, counts, houses = assess(samples, waves, census, events, deferred, args.first_launch_s)
    else:
        ok, notes, counts, houses = False, ['FAIL no STRIKE_STAGING_SAVE samples'], {}, {}
    summary = {'arm': arm, 'houses': houses, 'samples': samples, 'waves': waves, 'census': census,
               'strike_events': events, 'deferred': deferred, 'notes': notes}
    (results / (arm + '-summary.json')).write_text(json.dumps(summary, indent=2) + '\n')
    passed = process.returncode == 0 and ok and any('outcome=strike_staging_save' in line for line in lines)
    row = {'arm': arm, 'sha256': digest, 'wall_s': round(time.time() - started, 2),
           'error': '' if passed else ('rc=' + str(process.returncode) if process.returncode else 'assertion')}
    row.update(counts)
    path = results / 'games.csv'
    exists = path.exists()
    with path.open('a', newline='') as handle:
        writer = csv.DictWriter(handle, fieldnames=FIELDS)
        if not exists:
            writer.writeheader()
        writer.writerow(row)
    finish_game(scratch, out, not passed)
    return row


def report(args):
    results = Path(args.results)
    games = read(results / 'games.csv')
    failed = [row for row in games if row['error']]
    print('Not-attacking save continuations: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    for row in games:
        print('%s: sha256=%s houses=%s launched_houses=%s waves=%s units_sent=%s value_sent=%s lifted=%s wall=%ss error=%s'
              % (row['arm'], row['sha256'], row['houses'], row['launched_houses'], row['waves'], row['units_sent'],
                 row['value_sent'], row['lifted'], row['wall_s'], row['error'] or 'none'))
        summary = results / (row['arm'] + '-summary.json')
        if summary.exists():
            for note in json.loads(summary.read_text())['notes']:
                print('  ' + note)
    return bool(failed)


def run(args):
    require_free_space()
    with scratch_dir('not-attacking-save', args.scratch) as scratch:
        binary = build_probe(args, scratch)
        done = {row['arm'] for row in read(Path(args.results) / 'games.csv') if not row['error']}
        for key in schedule(args):
            if key[0] not in done:
                play(args, scratch, binary, key)
    return report(args)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', default=str(root / 'build-int'))
parser.add_argument('--results', required=True)
parser.add_argument('--game-options', help='Frozen save input; required for play, not shared probe preparation')
parser.add_argument('--label', default='continue', help='Arm name in the results (e.g. base, fix)')
parser.add_argument('--minutes', type=int, default=10)
parser.add_argument('--first-launch-s', type=int, default=240,
                    help='Game seconds within which every QuantBot house must launch a wave')
parser.add_argument('--wall-timeout', type=int, default=3600)
parser.add_argument('--capture-mib', type=int, default=512)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
sys.exit(report(args) if args.report else run(args))
