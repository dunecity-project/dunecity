#!/usr/bin/env python3
"""Continue Stefan's stale save (2026-11-29, build 191) with PlaneSpam off and on, through the committed engine.

Stefan: "revert planes so that they take no build time so you can spam them when you have excess money.
see stale save on mba. the ai cant break the gridlock. the mass assaults will help but also mass
airplanes will too". Every arm uses his Air dev switches; 'on' adds PlaneSpam; 'on-repeat' plays 'on'
again (its numbers must equal 'on': same probe, same save). The frozen --game-options transport carries
the save as a [Research Lab Save] SHA256/GzipBase64 input; no private save is committed. Its Air mod
revision 95bbf1b9 is archived under tests/saves/data/workshop/revisions.

Asserted: 'on' buys planes with PlaneSpam within --spam-minutes of the load, never more than ten in
the air a house, and 'off' never does. Reported, with the comparison asserted by the report: buildings
destroyed by planes (bombs and crashes) and every house's buildings lost, 'on' against 'off'.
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
CYCLES_PER_SECOND = 62.5   # MILLI2CYCLES: one game cycle is 16 ms at the default speed
MAX_PLANES = 10
OPENING_CYCLE = 37500      # CityAircraft::kPlaneOpeningCycles: no AI plane purchase from savings before ten minutes
UNIT_NAMES = None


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


def fields(line, marker):
    return dict(part.split('=', 1) for part in line.split(marker, 1)[1].split() if '=' in part)


def unit_names():
    """Unit type names as UNIT_ECONOMY writes them (tests/ai/unit-economy-report.py)."""
    global UNIT_NAMES
    if UNIT_NAMES is None:
        text = (root / 'tests/ai/unit-economy-report.py').read_text()
        block = text.split('UNIT_NAMES = {', 1)[1].split('}', 1)[0]
        UNIT_NAMES = set(re.findall(r"'([^']+)'", block))
    return UNIT_NAMES


def measure(lines):
    """Per house and in total: planes bought (and by PlaneSpam), the first PlaneSpam purchase after the
    load, the most planes in the air at a purchase, buildings destroyed by planes, buildings lost, and the
    minutes PlaneSpam was held back by its economy gates (CITY_PLANE_SPAM_HELD, at most one a minute)."""
    loaded_cycle = None
    houses = defaultdict(Counter)
    first_spam, peak, first_after_opening = {}, defaultdict(int), {}
    loaded, ended = {}, {}
    for line in lines:
        if 'UNIT_ECONOMY:' in line:
            data = fields(line, 'UNIT_ECONOMY:')
            target = loaded if data.get('phase') == 'loaded' else ended if data.get('phase') == 'probe_end' else None
            if target is not None:
                target[(data['house'], data['name'])] = data
                if data.get('phase') == 'loaded' and loaded_cycle is None:
                    loaded_cycle = int(data['cycle'])
        elif 'CITY_PLANE_SPAM:' in line:
            data = fields(line, 'CITY_PLANE_SPAM:')
            houses[data['house']]['spam_bought'] += int(data['bought'])
            houses[data['house']]['spam_passes'] += 1
            first_spam.setdefault(data['house'], int(data['cycle']))
            peak[data['house']] = max(peak[data['house']], int(data['planes']))
        elif 'CITY_PLANE_BOUGHT:' in line:
            data = fields(line, 'CITY_PLANE_BOUGHT:')
            houses[data['house']]['bought'] += 1
            if int(data['cycle']) >= OPENING_CYCLE:
                first_after_opening.setdefault(data['house'], int(data['cycle']))
        elif 'CITY_PLANE_SPAM_HELD:' in line:
            data = fields(line, 'CITY_PLANE_SPAM_HELD:')
            houses[data['house']]['held_' + data['reason']] += 1
        elif 'CITY_PLANE_LEGACY_BUILD_LAUNCHED:' in line:
            houses[fields(line, 'CITY_PLANE_LEGACY_BUILD_LAUNCHED:')['house']]['legacy_launched'] += 1
        elif 'CITY_PLANE_KILL:' in line or 'CITY_PLANE_CRASH_KILL:' in line:
            marker = 'CITY_PLANE_KILL:' if 'CITY_PLANE_KILL:' in line else 'CITY_PLANE_CRASH_KILL:'
            data = fields(line, marker)
            houses[data['house']]['plane_building_kills'] += 1
            houses[data['target_house']]['buildings_lost_to_planes'] += 1
    units = unit_names()
    for (house, name), end in ended.items():
        if name in units:
            continue
        start = loaded.get((house, name), {})
        houses[house]['buildings_lost'] += int(end.get('lost', 0)) - int(start.get('lost', 0))
    start = loaded_cycle or 0
    result = {'loaded_cycle': loaded_cycle, 'houses': {}}
    total = Counter()
    for house in sorted(houses):
        row = dict(houses[house])
        if house in first_spam:
            row['first_spam_s'] = round((first_spam[house] - start) / CYCLES_PER_SECOND, 1)
            row['peak_planes'] = peak[house]
        if house in first_after_opening:
            # Seconds from the ten-minute mark (or the load, if later) to its first plane bought.
            row['first_buy_after_opening_s'] = round(
                (first_after_opening[house] - max(OPENING_CYCLE, start)) / CYCLES_PER_SECOND, 1)
        result['houses'][house] = row
        total.update(houses[house])
    result['total'] = dict(total)
    result['first_spam_s'] = min((r['first_spam_s'] for r in result['houses'].values() if 'first_spam_s' in r),
                                 default=None)
    result['peak_planes'] = max(peak.values(), default=0)
    return result


def assess(arm, summary, args):
    total = summary['total']
    notes, passed = [], True
    if summary['loaded_cycle'] is None:
        return False, ['FAIL no UNIT_ECONOMY loaded rows: the save did not load']
    notes.append('bought=%d spam_bought=%d legacy_launched=%d plane_building_kills=%d buildings_lost=%d first_spam_s=%s'
                 ' peak_planes=%d held=%s' % (total.get('bought', 0), total.get('spam_bought', 0),
                                              total.get('legacy_launched', 0), total.get('plane_building_kills', 0),
                                              total.get('buildings_lost', 0), summary['first_spam_s'],
                                              summary['peak_planes'],
                                              {k[5:]: v for k, v in sorted(total.items()) if k.startswith('held_')}))
    if arm == 'off' and total.get('spam_bought', 0):
        notes.append('FAIL PlaneSpam off bought %d planes as PlaneSpam' % total['spam_bought'])
        passed = False
    if arm != 'off':
        if not total.get('spam_bought', 0):
            notes.append('FAIL PlaneSpam on bought no planes: no activation')
            passed = False
        elif summary['first_spam_s'] > args.spam_minutes * 60:
            notes.append('FAIL the first PlaneSpam purchase came %.0f s after the load' % summary['first_spam_s'])
            passed = False
        if summary['peak_planes'] > MAX_PLANES:
            notes.append('FAIL a house had %d planes in the air' % summary['peak_planes'])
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
    saved = out / 'plane-spam-save.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    style = 'air-dev-plane-spam-' + ('off' if arm == 'off' else 'on')
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', str(args.minutes),
               '--minutes-after-load',
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib),
               '--scenario-style', style]
    started = time.time()
    process = subprocess.run(command, cwd=root, capture_output=True, text=True)
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    log = run / 'run.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    if log.exists():
        shutil.copyfile(log, results / (arm + '.log'))
    (results / (arm + '-runner.log')).write_text(process.stdout + process.stderr)
    summary = measure(lines)
    ok, notes = assess(arm, summary, args)
    summary.update(arm=arm, notes=notes)
    (results / (arm + '-summary.json')).write_text(json.dumps(summary, indent=2, sort_keys=True) + '\n')
    passed = process.returncode == 0 and ok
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
    print('PlaneSpam save continuations: %d passed, %d failed' % (len(games) - len(failed), len(failed)))
    summaries = {}
    for row in games:
        print('%s: sha256=%s wall=%ss error=%s' % (row['arm'], row['sha256'], row['wall_s'], row['error'] or 'none'))
        path = results / (row['arm'] + '-summary.json')
        if path.exists():
            summaries[row['arm']] = json.loads(path.read_text())
            for note in summaries[row['arm']]['notes']:
                print('  ' + note)
            for house, data in sorted(summaries[row['arm']]['houses'].items()):
                print('  house=%s %s' % (house, json.dumps(data, sort_keys=True)))
    compared = False
    if 'off' in summaries and 'on' in summaries:
        off, on = summaries['off']['total'], summaries['on']['total']
        for field in ('plane_building_kills', 'buildings_lost'):
            print('%s: off=%d on=%d' % (field, off.get(field, 0), on.get(field, 0)))
        compared = on.get('plane_building_kills', 0) > off.get('plane_building_kills', 0) \
            and on.get('buildings_lost', 0) > off.get('buildings_lost', 0)
        print('COMPARISON %s: PlaneSpam on destroyed more buildings with planes and every house lost more'
              % ('PASS' if compared else 'FAIL'))
        if 'on-repeat' in summaries:
            same = summaries['on-repeat']['houses'] == summaries['on']['houses']
            print('REPEAT %s: on-repeat %s on' % ('PASS' if same else 'FAIL', 'equals' if same else 'differs from'))
            compared = compared and same
    return bool(failed) or not compared


def run(args):
    require_free_space()
    with scratch_dir('plane-spam-save', args.scratch) as scratch:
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
parser.add_argument('--arms', nargs='+', choices=('off', 'on', 'on-repeat'), default=['off', 'on', 'on-repeat'])
parser.add_argument('--minutes', type=int, default=6)
parser.add_argument('--spam-minutes', type=int, default=3, help='PlaneSpam must first buy within this many minutes')
parser.add_argument('--wall-timeout', type=int, default=2400)
parser.add_argument('--capture-mib', type=int, default=512)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
sys.exit(report(args) if args.report else run(args))
