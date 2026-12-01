#!/usr/bin/env python3
"""Continue Stefan's 'place by sand' save through the real AI path.

Stefan, 2026-11-30: "building placement algorithm look at current logs and save 'place by sand' -
refineries don't need road between them and the sand - save space place BY THE FUCKING SAND".
Require observed placement overall and the sand/road/safety rule for EVERY new refinery. A house
with no legal safe edge must not be forced inland: the independent exhaustive audit must show zero
at its ready placement attempts and at the end. A separate labelled --rebel-positive fixture gives
Rebels a legal edge and paid material, and requires its actual AI placement; it is NOT the unchanged
save continuation. Watch pending plans for self-paving and recheck the new buildings' final frontage.
The private save travels as frozen --game-options SHA256/GzipBase64, never as a committed save.
The pre-fix control runs the same sand/road assertions.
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
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, probe_binary, require_free_space, restore_fixture_revisions, scratch_dir

KEY = ('arm',)
FIELDS = KEY + ('sha256', 'wall_s', 'error')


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


def assess(sites, houses, enumerations, finals, self_blocks, positive):
    notes, passed = [], True
    if not houses:
        return False, ['FAIL no AI house census']
    if not any(not site['loaded'] for site in sites):
        passed = False
        notes.append('FAIL no AI house actually placed a refinery')
    if self_blocks:
        passed = False
        notes.append('FAIL self-paved refinery plans: ' + json.dumps(self_blocks, sort_keys=True))
    if positive and not any(row['phase'] == 'positive_given_edge' and row['legal'] > 0 for row in enumerations):
        passed = False
        notes.append('FAIL positive fixture did not independently prove its given edge legal')
    for house in houses:
        h = house['house']
        before = [s for s in sites if s['house'] == h and s['loaded']]
        added = [s for s in sites if s['house'] == h and not s['loaded']]
        notes.append(f'house={h} existing={len(before)} next={len(added)} '
                     f'before_sand_gaps={[s["sand_gap"] for s in before]} '
                     f'before_road_tiles={[s["roads"] for s in before]} '
                     f'after_sand_gaps={[s["sand_gap"] for s in added]} '
                     f'after_road_tiles={[s["roads"] for s in added]}')
        notes.append(f'house={h} independently_enumerated_legal_sites={house["legal_sites"]} credits={house["credits"]}')
        if house['added'] != len(added):
            passed = False
            notes.append(f'FAIL house={h} placement census disagrees')
        if not added:
            audits = [row for row in enumerations if row['house'] == h]
            zero_edge = (house['legal_sites'] == 0
                         and any(row['phase'] == 'finished' and row['legal'] == 0 for row in audits)
                         and not any(row['phase'] == 'ready' and row['legal'] > 0 for row in audits))
            if positive or not zero_edge:
                passed = False
                notes.append(f'FAIL house={h} did not place despite a legal edge, or lacks an independent zero-site proof')
            else:
                notes.append(f'house={h} no-build: independently zero legal safe edges; no inland fallback')
            notes.extend('  rejection counts: ' + json.dumps(row, sort_keys=True) for row in audits)
        for site in added:
            if (site['sand_gap'] != 0 or not site['sand_tiles'] or site['sand_side_roads']
                    or site['roads'] == 0 or site['site_threat'] > 0 or site['rocket_banned']):
                passed = False
                notes.append('FAIL ' + json.dumps(site, sort_keys=True))
    for site in finals:
        if site['sand_gap'] != 0 or not site['sand_tiles'] or site['sand_side_roads']:
            passed = False
            notes.append('FAIL later construction blocked refinery frontage: ' + json.dumps(site, sort_keys=True))
    return passed, notes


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
    saved = out / 'place-by-sand.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_REFINERY_SAND_SAVE='1')
    if args.rebel_positive:
        env['BALANCE_REFINERY_SAND_POSITIVE'] = '1'
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', str(args.minutes),
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib)]
    started = time.time()
    process = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True)
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    log = run / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    if log.exists():
        shutil.copyfile(log, results / (arm + '.log'))
    (results / (arm + '-runner.log')).write_text(process.stdout + process.stderr)
    sites, houses, enumerations, finals, self_blocks = [], [], [], [], []
    for line in lines:
        if 'REFINERY_SAND_SITE:' in line:
            sites.append(json.loads(line.split('REFINERY_SAND_SITE:', 1)[1]))
        if 'REFINERY_SAND_HOUSE:' in line:
            houses.append({k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)})
        if 'REFINERY_SAND_ENUM:' in line:
            enumerations.append(json.loads(line.split('REFINERY_SAND_ENUM:', 1)[1]))
        if 'REFINERY_SAND_FINAL:' in line:
            finals.append(json.loads(line.split('REFINERY_SAND_FINAL:', 1)[1]))
        if 'REFINERY_SAND_SELF_BLOCK:' in line:
            self_blocks.append({k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)})
    ok, notes = assess(sites, houses, enumerations, finals, self_blocks, args.rebel_positive)
    summary = {'arm': arm, 'sha256': digest, 'sites': sites, 'houses': houses, 'notes': notes,
               'enumerations': enumerations, 'finals': finals, 'self_blocks': self_blocks,
               'positive_fixture': args.rebel_positive}
    (results / (arm + '-summary.json')).write_text(json.dumps(summary, indent=2) + '\n')
    passed = process.returncode == 0 and ok and any('outcome=refinery_sand_save' in line for line in lines)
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
    print('Refinery by sand save continuations: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    for row in games:
        print('%s: sha256=%s wall=%ss error=%s' % (row['arm'], row['sha256'], row['wall_s'], row['error'] or 'none'))
        summary = results / (row['arm'] + '-summary.json')
        if summary.exists():
            for note in json.loads(summary.read_text())['notes']:
                print('  ' + note)
    return bool(failed) or not games


def run(args):
    require_free_space()
    with scratch_dir('refinery-sand-save', args.scratch) as scratch:
        binary = build_probe(args, scratch)
        done = {row['arm'] for row in read(Path(args.results) / 'games.csv') if not row['error']}
        for key in schedule(args):
            if key[0] not in done:
                play(args, scratch, binary, key)
    return report(args)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', default=str(root / 'build-int'))
parser.add_argument('--results', required=True)
parser.add_argument('--game-options', help='Frozen private save input; required for play, not probe preparation')
parser.add_argument('--label', default='continue')
parser.add_argument('--minutes', type=int, default=20)
parser.add_argument('--wall-timeout', type=int, default=600)
parser.add_argument('--capture-mib', type=int, default=256)
parser.add_argument('--rebel-positive', action='store_true', help='Separate given-edge/material positive fixture, not the unchanged save')
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
sys.exit(report(args) if args.report else run(args))
