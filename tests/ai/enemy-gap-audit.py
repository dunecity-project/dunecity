#!/usr/bin/env python3
"""How close the AI cities of an exact save build to each other (Stefan, 2026-11-29: "penalise a little like
pollution for building near enemy buildings. but you can build next to enemy buildings see the save noman.
they dont build near each other but turrets cant target buildings anyway so they should be fine to").

--game-options is a frozen save INI ([Land Value Save] SHA256 and GzipBase64 keys, written by --freeze; the
queue carries its bytes, so Stefan's save is never committed). Each arm loads the save headless and logs
(tests/ai/enemy-gap-audit.inc): ENEMY_GAP_ABLATION and ENEMY_GAP_CENSUS at the load (which safety input keeps
each AI's zone and building sites away from enemy buildings), then plays --extra-minutes with ENEMY_GAP rows
every 2 minutes and one ENEMY_GAP_PLACED line per building placed. Arm 'off' plays the shipped defaults, any
other arm is a QuantBot play style for every house (tests/ai/play-styles/<arm>.ini), e.g.
enemy-proximity-soft-penalty.
"""
import argparse
import base64
import configparser
import csv
import gzip
import hashlib
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, probe_binary, require_free_space, restore_fixture_revisions, scratch_dir  # noqa: E402

KEY = ('arm',)
FIELDS = KEY + ('sha256', 'extra_minutes', 'wall_s', 'error')
MARKERS = ('ENEMY_GAP_RULES:', 'ENEMY_GAP:', 'ENEMY_GAP_ABLATION:', 'ENEMY_GAP_CENSUS:', 'ENEMY_GAP_PLACED:',
           'ENEMY_PROXIMITY:', 'AI_PLACED:', 'HOUSE_STYLE:')
LINE_FIELDS = ('arm', 'marker', 'fields')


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


def kv(text):
    return dict(part.split('=', 1) for part in text.split() if '=' in part)


def schedule(args):
    return [(arm,) for arm in args.arms]


def frozen_save(args):
    packed = configparser.ConfigParser(interpolation=None)
    packed.read(args.game_options)
    data = gzip.decompress(base64.b64decode(packed['Land Value Save']['GzipBase64'], validate=True))
    digest = hashlib.sha256(data).hexdigest()
    if digest != packed['Land Value Save']['SHA256']:
        raise RuntimeError('Frozen save checksum mismatch')
    return data, digest


def freeze(save, output):
    data = Path(save).read_bytes()
    packed = configparser.ConfigParser(interpolation=None)
    packed['Land Value Save'] = {'SHA256': hashlib.sha256(data).hexdigest(),
                                 'GzipBase64': base64.b64encode(gzip.compress(data, mtime=0)).decode()}
    with open(output, 'w') as handle:
        packed.write(handle)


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


def play(args, scratch, binary, key):
    arm, = key
    if not args.game_options:
        raise ValueError('Auditing an exact save requires the frozen --game-options input')
    out = scratch / arm
    out.mkdir(parents=True, exist_ok=True)
    data, digest = frozen_save(args)
    saved = out / 'audit.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_ENEMY_GAP_AUDIT='1', BALANCE_ENEMY_GAP_AUDIT_EXTRA=str(args.extra_minutes))
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', '1440',
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib)]
    if arm != 'off':
        command += ['--scenario-style', arm]
    started = time.time()
    process = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True)
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    log = run / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    (results / (arm + '-runner.log')).write_text(process.stdout[-20000:] + process.stderr[-20000:])
    rows = []
    for line in lines:
        for marker in MARKERS:
            if marker in line:
                rows.append({'arm': arm, 'marker': marker[:-1], 'fields': line.split(marker, 1)[1].strip()})
                break
    if rows:
        append(results / 'lines.csv', LINE_FIELDS, rows)
    passed = process.returncode == 0 and any(r['marker'] == 'ENEMY_GAP' and 'phase=end' in r['fields'] for r in rows)
    if not passed and log.exists():
        with log.open('rb') as source, gzip.open(results / (arm + '-run.log.gz'), 'wb') as dest:
            shutil.copyfileobj(source, dest)
    row = {'arm': arm, 'sha256': digest, 'extra_minutes': args.extra_minutes,
           'wall_s': round(time.time() - started, 2), 'error': '' if passed else 'rc=' + str(process.returncode)}
    append(results / 'games.csv', FIELDS, [row])
    finish_game(scratch, out, not passed)
    return row


def report(args):
    results = Path(args.results)
    games = read(results / 'games.csv')
    failed = [row for row in games if row['error']]
    print('Enemy gap audit: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    lines = read(results / 'lines.csv')
    for row in lines:
        if row['marker'] in ('ENEMY_GAP_RULES', 'ENEMY_GAP_ABLATION', 'ENEMY_GAP_CENSUS'):
            print('%-30s %-20s %s' % (row['arm'], row['marker'], row['fields']))
    for row in lines:
        if row['marker'] == 'ENEMY_GAP' and ('phase=loaded' in row['fields'] or 'phase=end' in row['fields']):
            print('%-30s %s' % (row['arm'], row['fields']))
    for arm in sorted({row['arm'] for row in lines}):
        placed = [kv(r['fields']) for r in lines if r['arm'] == arm and r['marker'] == 'ENEMY_GAP_PLACED']
        touching = sum(1 for p in placed if p.get('gap') == '1')
        into = sum(1 for p in placed if p.get('into_gap') == '1')
        zones = sum(1 for p in placed if p.get('into_gap') == '1' and p.get('zone') == '1')
        proximity = [r for r in lines if r['arm'] == arm and r['marker'] == 'ENEMY_PROXIMITY']
        reach = sum(1 for r in proximity if 'in_turret_reach=1' in r['fields'])
        print('%-30s placed=%d touching_enemy=%d into_gap=%d zones_into_gap=%d enemy_proximity_events=%d in_turret_reach=%d'
              % (arm, len(placed), touching, into, zones, len(proximity), reach))
    return bool(failed)


def run(args):
    require_free_space()
    with scratch_dir('enemy-gap-audit', args.scratch) as scratch:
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
parser.add_argument('--freeze', nargs=2, metavar=('SAVE', 'INI'), help='Write the frozen --game-options INI for SAVE')
parser.add_argument('--arms', nargs='*', default=['off', 'enemy-proximity-soft-penalty'])
parser.add_argument('--extra-minutes', type=int, default=10)
parser.add_argument('--wall-timeout', type=int, default=5400)
parser.add_argument('--capture-mib', type=int, default=256)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
if args.freeze:
    freeze(*args.freeze)
    raise SystemExit(0)
if not args.results:
    parser.error('--results is required')
if args.report:
    raise SystemExit(report(args))
raise SystemExit(run(args))
