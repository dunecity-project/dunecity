#!/usr/bin/env python3
"""Continue Stefan's save "group" (2026-11-29) with StrikeStaging off and on, through the committed engine.

Stefan: "the ai needs to monitor the success of its assaults. if it is unsuccessful at a certain assault
size it needs to use a larger assault force next time, up until it gets to a large percentage of total
mlimit. it needs to pool existing units as well as newly built units into this attack squad." Both arms
use his Air dev switches; 'off' keeps the shipped launch rule, 'on' adds StrikeStaging at its defaults
(StrikeStagingGrowth 1.5, StrikeStagingMaxPercent 70). The frozen --game-options transport uses the
existing [Research Lab Save] SHA256/GzipBase64 input; no private save is committed to the repository.

With the switch on (docs/formations.md "Strike staging"), every QuantBot house must run it, the pool must
hold for its size (activation), strikes must leave and be scored, and every scored strike must size the
next one exactly: after a failure StrikeStagingGrowth times its size, whatever value left with it (Main,
2026-11-30: "grow gradually"), never above the cap (StrikeStagingMaxPercent of the military value limit); after a success the
same size, and 10% off after the second in a row, never below the readiness. A house's next strike
gathers for the size its last scored strike set (within that launch's readiness and cap), only one
strike is out at a time, at least one failed strike must be followed by a larger one, and units built
after the load must join the pool (stand at its point or leave in a strike). With the switch off no
house runs it and no STRIKE_STAGING line appears. The report compares OFF and ON per house: kills,
enemy structures destroyed and losses over the continuation.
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
sys.path.insert(0, str(root / 'tests/menu'))
from probe_fixture import file_hash  # noqa: E402

KEY = ('arm',)
FIELDS = KEY + ('sha256', 'probe_hash', 'waves', 'strikes', 'scored', 'failures', 'escalations', 'cap_houses',
                'pool_joined', 'new_members', 'wall_s', 'error')
ARMS = ('off', 'on')
DECAY_STREAK, DECAY_PERCENT = 2, 90      # ForceConcentrationPolicy kStrikeDecayStreak / kStrikeDecayPercent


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


def expected_next(event, streak_before):
    """ForceConcentrationPolicy::nextStrikeSize for a scored line: (size, streak)."""
    start, cap = event['start'], max(event['start'], event['cap'])
    current = min(max(event['size'], start), cap)
    if not event['success']:
        return min(cap, current * max(100, event['growth']) // 100), 0
    streak = max(0, streak_before) + 1
    if streak < DECAY_STREAK:
        return current, streak
    return max(start, current * DECAY_PERCENT // 100), 0


def assess(arm, samples, waves, events):
    """(passed, notes, counts) for one arm."""
    notes, passed = [], True
    counts = {'strikes': 0, 'scored': 0, 'failures': 0, 'escalations': 0, 'cap_houses': '', 'pool_joined': 0,
              'new_members': 0}
    by_house = defaultdict(list)
    for row in samples:
        by_house[row['house']].append(row)
    waves_by = defaultdict(list)
    for wave in waves:
        waves_by[wave['house']].append(wave)
    events_by = defaultdict(list)
    for event in events:
        events_by[event['house']].append(event)
    for house in sorted(by_house):
        series, launched = by_house[house], waves_by.get(house, [])
        first, last = series[0], series[-1]
        notes.append(f'house={house} team={first["team"]} difficulty={first["difficulty"]} limit={first["limit"]} '
                     f'army={first["army_value"]}->{last["army_value"]} ground={first["ground_value"]}->{last["ground_value"]} '
                     f'garrisoned={first["garrisoned_value"]}->{last["garrisoned_value"]} waves={len(launched)} '
                     f'wave_values={[w["value"] for w in launched]} releases={[w["release"] for w in launched]} '
                     f'kill_value={last["kill_value"] - first["kill_value"]} loss_value={last["loss_value"] - first["loss_value"]} '
                     f'structures_destroyed={last["structures_destroyed"] - first["structures_destroyed"]}')
    if arm == 'off':
        if any(row['strike_staging'] for row in samples):
            notes.append('FAIL StrikeStaging is active with the switch off')
            passed = False
        if events:
            notes.append(f'FAIL {len(events)} STRIKE_STAGING lines with the switch off')
            passed = False
        return passed, notes, counts
    if any(not row['strike_staging'] for row in samples):
        notes.append('FAIL StrikeStaging is not active in every QuantBot house')
        passed = False
    cap_houses = []
    for house in sorted(by_house):
        streak = by_house[house][0]['strike_streak']
        pending = None          # the size the next strike must gather for (the last scored next)
        out = False             # a strike of this house is out (left, not yet scored)
        failed_size = None      # the size of the last failed strike, until the next strike leaves
        ladder = []
        for event in events_by.get(house, []):
            kind = event['event']
            if kind == 'strike':
                counts['strikes'] += 1
                if out:
                    notes.append(f'FAIL house={house} strike at cycle {event["cycle"]} left while its last strike was out')
                    passed = False
                cap = max(event['start'], event['cap'])
                if event['size'] > cap:
                    notes.append(f'FAIL house={house} strike size {event["size"]} above the cap {cap}')
                    passed = False
                if pending is not None:
                    want = min(max(pending, event['start']), cap)
                    if event['size'] != want:
                        notes.append(f'FAIL house={house} strike at cycle {event["cycle"]} gathered for {event["size"]}, '
                                     f'not the scored size {pending} (readiness {event["start"]}, cap {cap}: {want})')
                        passed = False
                if failed_size is not None and (event['size'] > failed_size or event['size'] == cap):
                    counts['escalations'] += 1
                failed_size = None
                if event['size'] == cap:
                    cap_houses.append(house)
                ladder.append(f'strike@{event["cycle"]}:size={event["size"]},value={event["value"]},{event["reason"]}')
                out = True
            elif kind == 'scored':
                counts['scored'] += 1
                want, want_streak = expected_next(event, streak)
                if event['next'] != want or event['streak'] != want_streak:
                    notes.append(f'FAIL house={house} scored at cycle {event["cycle"]}: next={event["next"]} '
                                 f'streak={event["streak"]}, the rule gives {want} / {want_streak} ({event})')
                    passed = False
                if event['next'] > max(event['start'], event['cap']):
                    notes.append(f'FAIL house={house} next size {event["next"]} above the cap {event["cap"]}')
                    passed = False
                if not event['success']:
                    counts['failures'] += 1
                    failed_size = min(max(event['size'], event['start']), max(event['start'], event['cap']))
                if event['next'] == max(event['start'], event['cap']):
                    cap_houses.append(house)
                streak, pending, out = event['streak'], event['next'], False
                ladder.append(f'scored:{event["end"]},success={event["success"]},destroyed={event["destroyed"]},'
                              f'losses={event["losses"]},reached={event["reached"]},next={event["next"]}')
        notes.append(f'house={house} strikes: ' + ' | '.join(ladder) if ladder else f'house={house} strikes: none')
    counts['cap_houses'] = ' '.join(str(house) for house in sorted(set(cap_houses)))
    last = {}
    for row in samples:
        last[row['house']] = row
    counts['pool_joined'] = sum(row['pool_joined'] for row in last.values())
    counts['new_members'] = sum(wave.get('new_members', 0) for wave in waves)
    if not any(event['event'] == 'hold' for event in events):
        notes.append('FAIL StrikeStaging never held the pool for its size: no activation')
        passed = False
    if not counts['strikes']:
        notes.append('FAIL no QuantBot house launched a staged strike')
        passed = False
    if not counts['scored']:
        notes.append('FAIL no strike was scored')
        passed = False
    if not counts['escalations']:
        notes.append('FAIL no failed strike was followed by a larger one: the size never escalated')
        passed = False
    if counts['pool_joined'] == 0 and counts['new_members'] == 0:
        notes.append('FAIL no unit built after the load joined the pool or left in a strike')
        passed = False
    notes.append(f'strikes={counts["strikes"]} scored={counts["scored"]} failures={counts["failures"]} '
                 f'escalations={counts["escalations"]} cap_reached_houses=[{counts["cap_houses"]}] '
                 f'pool_joined={counts["pool_joined"]} new_members_launched={counts["new_members"]} '
                 f'survivors_rejoined={sum(row["rejoined"] for row in last.values())}')
    return passed, notes, counts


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
    saved = out / 'strike-staging-save.dls'
    saved.write_bytes(data)
    source_profile = out / 'fixture-profile'
    restore_fixture_revisions(source_profile, [saved])
    run = out / 'run'
    env = dict(os.environ, BALANCE_STRIKE_STAGING_SAVE='1')
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', args.build_dir,
               '--prebuilt-probe', str(binary), '--output-dir', str(run), '--load-save', str(saved),
               '--save-profile', str(source_profile), '--mod', 'dunecity', '--minutes', str(args.minutes),
               '--wall-timeout', str(args.wall_timeout), '--path-workers', '1', '--capture-mib', str(args.capture_mib),
               '--scenario-style', 'air-dev-strike-staging-' + arm]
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
    events = strike_events(lines)
    if samples:
        ok, notes, counts = assess(arm, samples, waves, events)
    else:
        ok, notes, counts = False, ['FAIL no STRIKE_STAGING_SAVE samples'], {}
    summary = {'arm': arm, 'samples': samples, 'waves': waves, 'strike_events': events,
               'deferred': decisions(run), 'notes': notes}
    (results / (arm + '-summary.json')).write_text(json.dumps(summary, indent=2) + '\n')
    passed = process.returncode == 0 and ok and any('outcome=strike_staging_save' in line for line in lines)
    row = {'arm': arm, 'sha256': digest, 'probe_hash': file_hash(binary), 'waves': len(waves),
           'wall_s': round(time.time() - started, 2),
           'error': '' if passed else ('rc=' + str(process.returncode) if process.returncode else 'assertion')}
    row.update({k: counts.get(k, '') for k in FIELDS if k in counts})
    path = results / 'games.csv'
    exists = path.exists()
    with path.open('a', newline='') as handle:
        writer = csv.DictWriter(handle, fieldnames=FIELDS)
        if not exists:
            writer.writeheader()
        writer.writerow(row)
    finish_game(scratch, out, not passed)
    return row


def house_totals(summary):
    """{house: (kill_value, structures_destroyed, loss_value)} over the continuation."""
    series = defaultdict(list)
    for row in summary['samples']:
        series[row['house']].append(row)
    return {house: tuple(rows[-1][k] - rows[0][k] for k in ('kill_value', 'structures_destroyed', 'loss_value'))
            for house, rows in series.items()}


def compare(results):
    """OFF against ON per house: kills, enemy structures destroyed and losses; ON is worse in a house
    when it is worse on at least two of the three (fewer kills, fewer structures, more losses)."""
    paths = {arm: results / (arm + '-summary.json') for arm in ARMS}
    if not all(path.exists() for path in paths.values()):
        return
    off, on = (house_totals(json.loads(paths[arm].read_text())) for arm in ARMS)
    print('OFF vs ON per house (kills / structures destroyed / losses over the continuation):')
    worse = 0
    houses = sorted(set(off) & set(on))
    for house in houses:
        (k0, s0, l0), (k1, s1, l1) = off[house], on[house]
        score = (k1 < k0) + (s1 < s0) + (l1 > l0)
        better = (k1 > k0) + (s1 > s0) + (l1 < l0)
        verdict = 'worse' if score >= 2 else 'better' if better >= 2 else 'mixed'
        worse += verdict == 'worse'
        print(f'  house={house} kills {k0} -> {k1} ({k1 - k0:+d}), structures {s0} -> {s1} ({s1 - s0:+d}), '
              f'losses {l0} -> {l1} ({l1 - l0:+d}): ON {verdict}')
    if houses:
        print(f'  ON is worse in {worse} of {len(houses)} houses' + (': WORSE IN MOST HOUSES' if worse * 2 > len(houses) else ''))


def report(args):
    results = Path(args.results)
    games = read(results / 'games.csv')
    failed = [row for row in games if row['error']]
    print('StrikeStaging save continuations: %d passed, %d failed; probe hashes %s'
          % (len(games) - len(failed), len(failed), sorted({row['probe_hash'] for row in games})))
    for row in games:
        print('%s: sha256=%s waves=%s strikes=%s scored=%s failures=%s escalations=%s cap_houses=[%s] pool_joined=%s '
              'new_members=%s wall=%ss error=%s' % (
                  row['arm'], row['sha256'], row['waves'], row.get('strikes', ''), row.get('scored', ''),
                  row.get('failures', ''), row.get('escalations', ''), row.get('cap_houses', ''),
                  row.get('pool_joined', ''), row.get('new_members', ''), row['wall_s'], row['error'] or 'none'))
        summary = results / (row['arm'] + '-summary.json')
        if summary.exists():
            data = json.loads(summary.read_text())
            for note in data['notes']:
                print('  ' + note)
            for house, reasons in sorted(data['deferred'].items()):
                print('  attack_deferred house=%s %s' % (house, json.dumps(reasons, sort_keys=True)))
    compare(results)
    return bool(failed)


def run(args):
    require_free_space()
    with scratch_dir('strike-staging-save', args.scratch) as scratch:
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
parser.add_argument('--arms', nargs='+', choices=ARMS, default=list(ARMS))
parser.add_argument('--minutes', type=int, default=30)
parser.add_argument('--wall-timeout', type=int, default=3600)
parser.add_argument('--capture-mib', type=int, default=512)
parser.add_argument('--scratch', type=Path)
parser.add_argument('--rebuild', action='store_true')
parser.add_argument('--report', action='store_true')
args = parser.parse_args()
sys.exit(report(args) if args.report else run(args))
