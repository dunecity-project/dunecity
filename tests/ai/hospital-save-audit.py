#!/usr/bin/env python3
"""Hospitals and wounded infantry in an exact save, read by the game itself (Stefan, 2026-11-29:
"just saved hospital save on mba. the infantry are not getting healed").

--game-options is a frozen save INI ([Hospital Save] SHA256 and GzipBase64; the queue carries its bytes,
no private save is committed). Each arm loads the save headless with the dummy driver
(tests/ai/hospital-save-audit.inc) and logs, at the load, every game minute and the end: per house the
match rules, its Hospitals (roster/drawn, claims, patients, healed count) and its wounded infantry by
state (trip stage, garrisoned, carried, or the first test of the seek rule that keeps a soldier where it
is), with one row per Hospital and per wounded soldier at the load and the end. Arms: 'natural' plays on
with the AI; 'repair' gives every wounded soldier on the map its owner's Repair order; 'walkin'
right-clicks its nearest own Hospital; 'moveto' moves it onto that Hospital. The engine's own
HOSPITAL_CARE trip events (sent, healed, ended and why) are kept in events.csv.
"""
import argparse
import base64
import configparser
import csv
import gzip
import hashlib
import json
import os
import subprocess
import sys
import time
from collections import Counter
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, probe_binary, require_free_space, restore_fixture_revisions, scratch_dir  # noqa: E402

KEY = ('arm',)
ARMS = ('natural', 'repair', 'walkin', 'moveto')
FIELDS = KEY + ('sha256', 'minutes', 'wall_s', 'error')
JSON_FIELDS = ('arm', 'kind', 'json')
EVENT_FIELDS = ('arm', 'event', 'house', 'object', 'item', 'hp', 'max_hp', 'hospital', 'why', 'cycle')
PREFIXES = {'HOSPITAL_SAVE_AUDIT:': 'audit', 'HOSPITAL_SAVE_HOSPITAL:': 'hospital', 'HOSPITAL_SAVE_UNIT:': 'unit',
            'HOSPITAL_SAVE_ORDERED:': 'ordered', 'HOSPITAL_SAVE_ORDERED_UNIT:': 'ordered_unit'}


def read(path):
    if not path.exists():
        return []
    with path.open(newline='') as handle:
        return list(csv.DictReader(handle))


def append(path, fields, rows):
    exists = path.exists()
    with path.open('a', newline='') as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        if not exists:
            writer.writeheader()
        writer.writerows(rows)


def schedule(args):
    return [(arm,) for arm in args.arms]


def frozen_save(args):
    packed = configparser.ConfigParser(interpolation=None)
    packed.read(args.game_options)
    data = gzip.decompress(base64.b64decode(packed['Hospital Save']['GzipBase64'], validate=True))
    digest = hashlib.sha256(data).hexdigest()
    if digest != packed['Hospital Save']['SHA256']:
        raise RuntimeError('Frozen save checksum mismatch')
    return data, digest


def build_probe(args, scratch):
    probe = scratch / 'probe'
    if not args.rebuild:
        try:
            binary = probe_binary(probe)
            if binary.exists():
                return binary
        except OSError:
            pass
    subprocess.run([sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
                    '--output-dir', str(probe), '--duel-map-size', '64', '--duel-map-seed', '1',
                    '--duel-sides', 'atreides:box,harkonnen:box', '--local-spectator', '--enemy-difficulty', 'hard',
                    '--partner-difficulty', 'hard', '--minutes', '1', '--capture-mib', '256'],
                   cwd=root, check=True, capture_output=True, text=True)
    return probe_binary(probe)


def play(args, scratch, binary, key):
    arm, = key
    if not args.game_options:
        raise ValueError('Auditing an exact save requires the frozen --game-options input')
    out = scratch / arm
    out.mkdir(parents=True, exist_ok=True)
    data, digest = frozen_save(args)
    saved = out / 'hospital.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_HOSPITAL_SAVE_AUDIT=arm, BALANCE_HOSPITAL_SAVE_AUDIT_MINUTES=str(args.minutes))
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', '1440',
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib)]
    started = time.time()
    process = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True)
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    log = run / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    (results / (arm + '-runner.log')).write_text(process.stdout[-20000:] + process.stderr[-20000:])
    rows, events = [], []
    for line in lines:
        for prefix, kind in PREFIXES.items():
            if prefix in line:
                rows.append({'arm': arm, 'kind': kind, 'json': line.split(prefix, 1)[1].strip()})
                break
        else:
            if 'HOSPITAL_CARE: ' in line:
                fields = dict(p.split('=', 1) for p in line.split('HOSPITAL_CARE: ', 1)[1].split() if '=' in p)
                events.append(dict({f: fields.get(f, '') for f in EVENT_FIELDS}, arm=arm))
    if rows:
        append(results / 'audit.csv', JSON_FIELDS, rows)
    if events:
        append(results / 'events.csv', EVENT_FIELDS, events)
    ended = any(r['kind'] == 'audit' and json.loads(r['json'])['phase'] == 'end' for r in rows)
    passed = process.returncode == 0 and ended
    row = {'arm': arm, 'sha256': digest, 'minutes': args.minutes, 'wall_s': round(time.time() - started, 2),
           'error': '' if passed else 'rc=' + str(process.returncode)}
    append(results / 'games.csv', FIELDS, [row])
    finish_game(scratch, out, not passed)
    return row


def report(args):
    results = Path(args.results)
    games = read(results / 'games.csv')
    failed = [row for row in games if row['error']]
    print('Hospital save audit: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    for row in read(results / 'audit.csv'):
        data = json.loads(row['json'])
        if row['kind'] == 'audit' and data['phase'] in ('loaded', 'end'):
            print('%-8s %-7s m%-7.2f h%d %s rules=%d/%d infantry=%d wounded=%d below40=%d hospitals=%d/%d claims=%d '
                  'patients=%d healed=%d bed_hp=%d/%d bands=%s band_states=%s trips=%s' % (
                      row['arm'], data['phase'], data['minute'], data['house'], data['players'], data['hospital_care'],
                      data['seek_rule'], data['infantry'], data['wounded'], data['below_seek_health'],
                      data['hospitals_rostered'], data['hospitals_drawn'], data['claims'], data['patients'],
                      data['healed_total'], data['bed_hp_gained'], data['bed_cycles'], data['bands'], data['band_states'],
                      data['trips']))
        elif row['kind'] == 'ordered' and data['phase'] == 'end':
            print('%-8s ordered=%d ever_trip=%d ever_bed=%d full=%d dead=%d states=%s band_outcomes=%s' % (
                row['arm'], data['ordered'], data['ever_trip'], data['ever_bed'], data['full'], data['dead'], data['states'],
                data['band_outcomes']))
    events = Counter((row['arm'], row['house'], row['event'], row['why']) for row in read(results / 'events.csv'))
    for (arm, house, event, why), n in sorted(events.items()):
        print('%-8s h%s %s %s: %d' % (arm, house, event, why, n))
    return bool(failed)


def run(args):
    require_free_space()
    with scratch_dir('hospital-save-audit', args.scratch) as scratch:
        binary = build_probe(args, scratch)
        done = {row['arm'] for row in read(Path(args.results) / 'games.csv') if not row['error']}
        for key in schedule(args):
            if key[0] not in done:
                play(args, scratch, binary, key)
    return report(args)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', default=str(root / 'build-int'))
parser.add_argument('--results')
parser.add_argument('--game-options', help='Frozen save input; required for play, not shared probe compilation')
parser.add_argument('--arms', nargs='*', default=list(ARMS), choices=ARMS)
parser.add_argument('--minutes', type=int, default=10, help='Game minutes played on after the load')
parser.add_argument('--wall-timeout', type=int, default=5400)
parser.add_argument('--capture-mib', type=int, default=256)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
if not args.results:
    parser.error('--results is required')
if args.report:
    raise SystemExit(report(args))
raise SystemExit(run(args))
