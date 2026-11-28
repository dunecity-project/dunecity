#!/usr/bin/env python3
"""Continue Stefan's save "2" (2026-11-29) with InfantryCap off and on, through the committed engine.

Stefan: "troopers most of the men, no other units being built". Both arms use his Air dev switches;
'on' adds InfantryCap ("cap troopers at 25% of army"). The frozen --game-options transport uses the
existing [Research Lab Save] SHA256/GzipBase64 input; no private save is committed to the repository.
For every QuantBot house that starts above the cap, the 'on' arm must build other military units
within --minutes and buy no infantry while it stays above the cap. 'off' is reported as the control,
with the order sources that drive its infantry buying.
"""
import argparse
import base64
import configparser
import csv
import gzip
import hashlib
import json
import os
import re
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
FIELDS = KEY + ('sha256', 'wall_s', 'error')
CAP_BPS = 2500


def read(path):
    if not path.exists():
        return []
    with path.open(newline='') as handle:
        return list(csv.DictReader(handle))


def schedule(args):
    return [(arm,) for arm in args.arms]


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


def samples(lines):
    rows = []
    for line in lines:
        if 'INFANTRY_CAP_SAVE:' in line:
            rows.append(json.loads(line.split('INFANTRY_CAP_SAVE:', 1)[1]))
    return rows


def drivers(lines):
    """Infantry men ordered by house and source: the engine's INFANTRY_ORDER line, attributed to the
    garrison controller's front/capture-reserve training or levy when it logged the same order."""
    orders = Counter()
    sources = defaultdict(Counter)
    for line in lines:
        if 'INFANTRY_ORDER:' in line and ' ai=1 ' in line:
            fields = dict(re.findall(r'(\w+)=(-?\d+)', line.split('INFANTRY_ORDER:', 1)[1]))
            orders[fields['house']] += int(fields['men'])
        elif 'ZONE_GARRISON: event=front_train' in line:
            fields = dict(re.findall(r'(\w+)=(-?\d+)', line))
            men, reserve = int(fields['men']), min(int(fields['men']), int(fields.get('capture_need', 0)))
            sources[fields['house']]['capture_reserve'] += reserve
            sources[fields['house']]['front_garrison'] += men - reserve
        elif 'ZONE_GARRISON: event=levy_train' in line:
            fields = dict(re.findall(r'(\w+)=(-?\d+)', line))
            sources[fields['house']]['levy'] += int(fields['men'])
    for house, men in orders.items():
        sources[house]['build_pass'] = men - sum(sources[house].values())
    return {house: dict(counter) for house, counter in sources.items()}


def assess(arm, rows):
    """(passed, notes) for one arm's samples."""
    by_house = defaultdict(list)
    for row in rows:
        by_house[row['house']].append(row)
    notes, passed = [], True
    over = [h for h, series in by_house.items() if series[0]['phase'] == 'loaded' and series[0]['infantry_bps'] > CAP_BPS]
    for house in sorted(by_house):
        series = by_house[house]
        first, last = series[0], series[-1]
        notes.append(f'house={house} start_bps={first["infantry_bps"]} end_bps={last["infantry_bps"]} '
                     f'ordered_infantry={last["ordered_infantry"]} built_infantry={last["built_infantry"]} '
                     f'built_other={last["built_other"]} blocked={last["blocked"]} '
                     f'troopers={first["troopers"]}->{last["troopers"]} occupants={first["occupants"]}->{last["occupants"]}')
        if arm != 'on':
            continue
        # Every new infantry order left the house at or below the cap; the cap never removes men.
        if last['cap_violations']:
            notes.append(f'FAIL house={house} placed {last["cap_violations"]} infantry orders above the cap')
            passed = False
        if house in over and last['built_other'] < 1:
            notes.append(f'FAIL house={house} started above the cap and built no other military unit')
            passed = False
    if arm == 'on' and not over:
        notes.append('FAIL no QuantBot house started above the cap: the save no longer reproduces')
        passed = False
    if arm == 'on' and not any(row['blocked'] > 0 for row in rows):
        notes.append('FAIL InfantryCap never refused an order: no activation')
        passed = False
    return passed, notes


def play(args, scratch, binary, key):
    arm, = key
    if not args.game_options:
        raise ValueError('Playing an exact save requires the frozen --game-options input')
    packed = configparser.ConfigParser(interpolation=None)
    packed.read(args.game_options)
    data = gzip.decompress(base64.b64decode(packed['Research Lab Save']['GzipBase64'], validate=True))
    digest = hashlib.sha256(data).hexdigest()
    if digest != packed['Research Lab Save']['SHA256']:
        raise RuntimeError('Frozen save checksum mismatch')
    out = scratch / arm
    out.mkdir(parents=True, exist_ok=True)
    saved = out / 'infantry-cap-save.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_INFANTRY_CAP_SAVE='1')
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', str(args.minutes),
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib),
               '--scenario-style', 'air-dev-infantry-cap-' + arm]
    started = time.time()
    process = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True)
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    log = run / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    if log.exists():
        shutil.copyfile(log, results / (arm + '.log'))
    (results / (arm + '-runner.log')).write_text(process.stdout + process.stderr)
    rows = samples(lines)
    ok, notes = assess(arm, rows) if rows else (False, ['FAIL no INFANTRY_CAP_SAVE samples'])
    summary = {'arm': arm, 'samples': rows, 'drivers': drivers(lines), 'notes': notes}
    (results / (arm + '-summary.json')).write_text(json.dumps(summary, indent=2) + '\n')
    passed = process.returncode == 0 and ok and any('outcome=infantry_cap_save' in line for line in lines)
    row = {'arm': arm, 'sha256': digest, 'wall_s': round(time.time() - started, 2),
           'error': '' if passed else ('rc=' + str(process.returncode) if process.returncode else 'assertion')}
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
    print('InfantryCap save continuations: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    for row in games:
        print('%s: sha256=%s wall=%ss error=%s' % (row['arm'], row['sha256'], row['wall_s'], row['error'] or 'none'))
        summary = results / (row['arm'] + '-summary.json')
        if summary.exists():
            data = json.loads(summary.read_text())
            for note in data['notes']:
                print('  ' + note)
            for house, sources in sorted(data['drivers'].items()):
                print('  infantry men ordered house=%s %s' % (house, json.dumps(sources, sort_keys=True)))
    return bool(failed)


def run(args):
    require_free_space()
    with scratch_dir('infantry-cap-save', args.scratch) as scratch:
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
parser.add_argument('--arms', nargs='+', choices=('off', 'on'), default=['off', 'on'])
parser.add_argument('--minutes', type=int, default=5)
parser.add_argument('--wall-timeout', type=int, default=1800)
parser.add_argument('--capture-mib', type=int, default=512)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
sys.exit(report(args) if args.report else run(args))
