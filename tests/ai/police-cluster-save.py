#!/usr/bin/env python3
"""Continue Stefan's save police-20261129 (2026-11-29) through the committed engine and count police.

Stefan: "it seems to plan but not think about what is already being planned to be built so it builds 5
police in same spot". The save travels as a frozen --game-options [Research Lab Save] input (SHA256 and
GzipBase64); no private save is committed to the repository. Its Air mod revision 87ad8bd9 is archived
under tests/saves/data/workshop/revisions, and every QuantBot plays by his Air dev switches
(tests/ai/play-styles/air-dev-police-cluster.ini: AiPlanBuilding, AiParallelYards and the rest on).

For every QuantBot house the probe (tests/ai/police-cluster-save-probe.inc) reports police stations
standing, ordered and planned at load, every minute and after --minutes, and logs every station site
that appears during the run (ordered, planned or placed). A site in the same or a neighbouring 6-tile
police block as another of the house's stations is a new cluster: the arm fails on any. AiPlanBuilding
must be active and plan buildings in the run, or the arm proves nothing and fails too. Run the same
harness on a commit before and after a fix (--label names the arm).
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
from collections import defaultdict
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, probe_binary, require_free_space, restore_fixture_revisions, scratch_dir  # noqa: E402

KEY = ('arm',)
FIELDS = KEY + ('sha256', 'wall_s', 'error')
STYLE = 'air-dev-police-cluster'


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


def samples(lines):
    return [json.loads(line.split('POLICE_CLUSTER_SAVE:', 1)[1]) for line in lines if 'POLICE_CLUSTER_SAVE:' in line]


def sites(lines):
    rows = []
    for line in lines:
        if 'POLICE_CLUSTER_SAVE_SITE:' in line:
            text = line.split('POLICE_CLUSTER_SAVE_SITE:', 1)[1]
            rows.append({key: (int(value) if re.fullmatch(r'-?\d+', value) else value)
                         for key, value in re.findall(r'(\w+)=(\S+)', text)})
    return rows


def plan_events(lines):
    """AI_PLAN events by house, for activation: the AI really planned buildings in this run."""
    counts = defaultdict(lambda: defaultdict(int))
    for line in lines:
        if 'AI_PLAN:' in line:
            fields = dict(re.findall(r'(\w+)=(\S+)', line.split('AI_PLAN:', 1)[1]))
            counts[fields.get('house', '?')][fields.get('event', '?')] += 1
    return {house: dict(events) for house, events in counts.items()}


def assess(rows, new_sites, plans):
    """(passed, notes) for one arm."""
    by_house = defaultdict(list)
    for row in rows:
        by_house[row['house']].append(row)
    notes, passed = [], True
    for house in sorted(by_house):
        series = by_house[house]
        first, last = series[0], series[-1]
        notes.append(f'house={house} plan_active={first["plan_active"]} '
                     f'standing={first["standing"]}->{last["standing"]} queued={first["queued"]}->{last["queued"]} '
                     f'planned={first["planned"]}->{last["planned"]} sited={first["sited"]}->{last["sited"]} '
                     f'pairs={first["pairs"]}->{last["pairs"]} largest={first["largest"]}->{last["largest"]} '
                     f'added={last["added"]} new_clusters={last["new_clusters"]} '
                     f'plans={json.dumps(plans.get(str(house), {}), sort_keys=True)}')
        if last['new_clusters']:
            passed = False
            for site in new_sites:
                if site['house'] == house and site['cluster']:
                    notes.append(f'FAIL house={house} new police {site["state"]} at x={site["x"]} y={site["y"]} '
                                 f'beside {site["near_state"]} x={site["near_x"]} y={site["near_y"]} cycle={site["cycle"]}')
    if not any(row['plan_active'] for row in rows):
        notes.append('FAIL AiPlanBuilding is active for no QuantBot house: the save no longer reproduces')
        passed = False
    if not any(events.get('planned', 0) for events in plans.values()):
        notes.append('FAIL no AI house planned a building: no activation')
        passed = False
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
    saved = out / 'police-cluster-save.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_POLICE_CLUSTER_SAVE='1')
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
    rows, new_sites, plans = samples(lines), sites(lines), plan_events(lines)
    ok, notes = assess(rows, new_sites, plans) if rows else (False, ['FAIL no POLICE_CLUSTER_SAVE samples'])
    summary = {'arm': arm, 'samples': rows, 'sites': new_sites, 'plans': plans, 'notes': notes}
    (results / (arm + '-summary.json')).write_text(json.dumps(summary, indent=2) + '\n')
    passed = process.returncode == 0 and ok and any('outcome=police_cluster_save' in line for line in lines)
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
    print('Police cluster save continuations: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    for row in games:
        print('%s: sha256=%s wall=%ss error=%s' % (row['arm'], row['sha256'], row['wall_s'], row['error'] or 'none'))
        summary = results / (row['arm'] + '-summary.json')
        if summary.exists():
            for note in json.loads(summary.read_text())['notes']:
                print('  ' + note)
    return bool(failed)


def run(args):
    require_free_space()
    with scratch_dir('police-cluster-save', args.scratch) as scratch:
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
parser.add_argument('--wall-timeout', type=int, default=3600)
parser.add_argument('--capture-mib', type=int, default=512)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
sys.exit(report(args) if args.report else run(args))
