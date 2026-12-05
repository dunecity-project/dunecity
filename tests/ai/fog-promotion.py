#!/usr/bin/env python3
"""Ordinary four-map FogHonestSightings mirrors; outcomes are evidence, not assertions.
Each selected map/mod/difficulty/faction plays both physical starts, fog +/- and flag +/-.
The research CTest matrix selects all 384 games. --smoke is only a short harness check.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

RUNNER = ROOT / 'tests/ai/run-campaign-balance.py'
STYLE = 'fog-honest-sightings'
CANDIDATES = {'harkonnen': (0, 42), 'atreides': (1, 43)}
STARTS = ('player1', 'player2')
MODES = ('vanilla', 'dunecity')
# Authored files frozen by the map-balance audit, with its ordinary game caps.
MAPS = {
    'bottle-neck': ('Bottle Neck', '2P - 64x64 - Bottle Neck.ini', 30,
                    '0e9a31124f8d26d753b0868b95f8d76b49b8ee8c2be2e3a775616a1676eb20af'),
    'habbanya-sanjeev': ('Habbanya-Sanjeev', '2P - 51x31 - 1v1 - Habbanya-Sanjeev.ini', 30,
                        '9f92afcb492781f533da60c498e2dbc60fa9a12854b21feef2fdd5138d84f97a'),
    'ergun-sahij': ('Ergun-Sahij', '2P - 128x64 - 1v1 - Ergun-Sahij.ini', 60,
                   '8a70939a9582f2d73e9fac6a5cbdf8ada1d91bb5ab4c590eedb651fc0f4ff1a6'),
    'habbanya-penny-revised': ('Habbanya-Penny Revised', '2P - 128x128 - 1v1 - Habbanya-Penny Revised.ini', 60,
                              '09b2ec302cf37b9f552b01dffbc673a2c80324c4c447616df5cd4fccbc06b7c8'),
}
MARKERS = dict(setup='SCENARIO_SETUP: ', result='SCENARIO_RESULT: ', houses='SCENARIO_HOUSE: ',
               configs='SCENARIO_AI_CONFIG: ', styles='HOUSE_STYLE: ', play_styles='PLAY_STYLE: ',
               authority='FOG_PROMOTION_END: ', sections='INIMapLoader: player setup ', digests='PROBE_DIGEST: ')


def emit(kind, row):
    print(f'FOG_PROMOTION_{kind}: ' + json.dumps(row, sort_keys=True, separators=(',', ':')), flush=True)


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def read_game(directory):
    game = {key: [] for key in MARKERS}
    text = (directory / 'run.log').read_text(errors='replace')
    require(not any(s in text for s in ('AI telemetry disabled after write failure', 'AI telemetry unavailable')),
            'AI telemetry failed')
    for line in text.splitlines():
        for key, marker in MARKERS.items():
            if marker in line:
                game[key].append(dict(p.split('=', 1) for p in line.split(marker, 1)[1].split() if '=' in p))
                break
    for key in ('houses', 'configs', 'styles', 'play_styles', 'authority', 'sections'):
        index = 'resolvedHouse' if key == 'sections' else 'house'
        game[key] = {int(f[index]): f for f in game[key]}
    for key in ('setup', 'result'):
        require(len(game[key]) == 1, f'Expected one native {key}')
        game[key] = game[key][0]
    require(len(game['digests']) > 1 and sum(f.get('final') == '1' for f in game['digests']) == 1
            and game['digests'][-1].get('final') == '1', 'Missing sampled/final digests')
    game['final_digest'] = game['digests'].pop()['digest']
    game['summary'] = json.loads((directory / 'summary.json').read_text())
    traces = list((directory / 'profile').rglob('events.jsonl'))
    require(len(traces) == 1, 'Expected one native decision log')
    game['activity'] = {kind: {} for kind in ('fog_honest_sightings', 'fog_honest_knowledge')}
    with traces[0].open() as stream:
        for line in stream:
            if not any(kind in line for kind in game['activity']):
                continue
            event = json.loads(line)
            kind, data = event['event'], event.get('data', {})
            if kind not in game['activity'] or (kind == 'fog_honest_knowledge' and data['site'] != 'tactical_grid'):
                continue
            counter = game['activity'][kind].setdefault(event['house'], dict(events=0, rejected=0))
            counter['events'] += 1
            counter['rejected'] += data['rejected']
    return game


class Promotion:
    def __init__(self, args, scratch, probe, key, mod, difficulty, candidate):
        self.args, self.scratch, self.probe = args, scratch, probe
        name, filename, cap, expected_hash = MAPS[key]
        path = 'data/maps/multiplayer/' + filename
        require(sha256(ROOT / path) == expected_hash, f'Authored map changed: {path}')
        self.candidate = CANDIDATES[candidate][0]
        self.base = dict(map=name, map_path=path, mod=mod, difficulty=difficulty,
                         candidate_house=candidate.title(), seed=CANDIDATES[candidate][1], cap_minutes=5 if args.smoke else cap)
        self.id = f'{key}-{mod}-{difficulty}-{candidate}{CANDIDATES[candidate][1]}'
        self.probe_hash = sha256(probe)
        self.options = {}
        for fog in (True, False):
            self.options[fog] = scratch / f'fog-{int(fog)}.ini'
            self.options[fog].write_text('[Game Options]\nFog of War=%s\n' % ('true' if fog else 'false'))
        emit('IDENTITY', dict(cell=self.id, probe_sha256=self.probe_hash, map_sha256=expected_hash, smoke=args.smoke,
                              runner_sha256=sha256(__file__), observer_sha256=sha256(ROOT / 'tests/ai/fog-promotion-observer.inc'),
                              style_sha256=sha256(ROOT / 'tests/ai/play-styles' / f'{STYLE}.ini')))

    def play(self, start, order, fog, arm, minutes):
        unknown = dict(native_authority=dict(samples=None, peak_missions=None, peak_held_locks=None))
        row = dict(self.base, id=f'{self.id}-{start}-fog{int(fog)}-{"on" if arm else "off"}',
                   candidate_start=start.title(), fog=fog, FogHonestSightings=arm, cap_minutes=minutes,
                   lobby_order=order, outcome=None, winner_team=None, final_digest=None, digest_samples=0,
                   candidate=unknown, opponent=unknown, problems=[], error=None)
        directory = self.scratch / row['id']
        log_path = self.scratch / (row['id'] + '.log')
        game = None
        try:
            require(order is not None, 'Physical start resolution failed')
            player = 'qBot' + row['difficulty'].title()
            names = ('harkonnen', 'atreides') if self.candidate == 0 else ('atreides', 'harkonnen')
            sides = [f'{name}:{team}:{player}' for team, name in enumerate(names, 1)]
            env = {k: v for k, v in os.environ.items() if not k.startswith(('BALANCE_', 'AGENT_SEAT_'))}
            env['BALANCE_FOG_PROMOTION_OBSERVER'] = '1'
            if arm:
                env['BALANCE_HOUSE_STYLES'] = f'{self.candidate}={STYLE}'
            command = [sys.executable, str(RUNNER), '--build-dir', str(self.args.build_dir), '--prebuilt-probe', str(self.probe),
                       '--output-dir', str(directory), '--headless-assets', '--scenario', '--local-spectator',
                       '--scenario-sides', ','.join(reversed(sides) if order else sides), '--house', names[0],
                       '--partner-difficulty', row['difficulty'], '--enemy-difficulty', row['difficulty'],
                       '--seed', str(row['seed']), '--minutes', str(minutes), '--wall-timeout', '1800',
                       '--mod', row['mod'], '--custom-map', str(ROOT / row['map_path']), '--game-options', str(self.options[fog])]
            with log_path.open('w') as log:
                subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                               check=True, timeout=2400)
            game = read_game(directory)
            setup, result, summary = game['setup'], game['result'], game['summary']
            metadata = summary['metadata']
            winner = int(result['winner_team'])
            row.update(outcome={0: 'time_limit', 1: 'won', 2: 'lost', -1: 'draw'}[winner], winner_team=winner,
                       final_digest=game['final_digest'], digest_samples=len(game['digests']), setup=setup,
                       end_cycle=int(result['cycle']))
            row['provenance'] = {k: summary[k] for k in ('sourceCommit', 'workingTreeModified', 'probeBinaryHash', 'sourceFingerprint')}
            require(summary['probeBinaryHash'] == self.probe_hash, 'Game ran a different probe')
            require(setup['observing'] == '1' and int(setup['seed']) == row['seed'] == metadata['seed'], 'Wrong observer/seed')
            city = row['mod'] == 'dunecity'
            require(metadata['mod'].lower() == row['mod'] and metadata['options']['fog_of_war'] == fog
                    and metadata['city_sim'] == city and setup['city_sim'] == str(int(city)), 'Wrong effective mod/fog/city setup')
            require(set(game['houses']) == {0, 1} and all(game['houses'][h]['players'] == player
                    and game['houses'][h]['team'] == str(1 if h == self.candidate else 2) for h in (0, 1)), 'Wrong native roster')
            if start in STARTS:
                require(game['sections'][self.candidate]['section'] == start
                        and game['sections'][1 - self.candidate]['section'] == STARTS[1 - STARTS.index(start)], 'Wrong physical starts')
            for key in ('styles', 'play_styles'):
                require({h: f['style'] for h, f in game[key].items()} == ({self.candidate: STYLE} if arm else {}), 'Style escaped candidate')
            for h, label in ((self.candidate, 'candidate'), (1 - self.candidate, 'opponent')):
                config = game['configs'][h]['config_hash']
                require((config != setup['config_hash']) == (arm and h == self.candidate), 'Wrong per-house config')
                native = game['authority'][h]
                authority = dict(samples=int(native['mission_samples']), peak_missions=int(native['mission_peak']),
                                 peak_held_locks=int(native['mission_held_peak']))
                tactical = game['activity']['fog_honest_knowledge'].get(h, dict(events=0, rejected=0))
                knowledge = dict(samples=tactical['events'], rejected_queries=tactical['rejected'])
                rejections = game['activity']['fog_honest_sightings'].get(h, dict(events=0, rejected=0))
                row[label] = dict(game['houses'][h], section=game['sections'][h]['section'], config_hash=config,
                                  native_authority=authority, tactical_knowledge=knowledge, fog_honest=rejections)
                active = fog and arm and h == self.candidate
                require(authority['samples'] > 0 and (authority['peak_missions'] > 0) == active, 'Native authority activation/scope failed')
                require((knowledge['samples'] > 0) == active and (active or rejections['events'] == 0), 'Tactical/rejection scope failed')
            require(result['mode'] == 'match' and result['outcome'] in ('decided', 'time_limit'), 'No complete match result')
            require(result['outcome'] != 'time_limit' or int(result['cycle']) == minutes * 3750, 'Premature time limit')
        except Exception as failure:  # Every game failure is evidence and fails the run.
            row['error'] = f'{type(failure).__name__}: {failure}'
            row['problems'].append(row['error'])
        finish_game(self.scratch, directory, bool(row['problems']))
        if not row['problems']:
            log_path.unlink()
        return row, game

    def run(self):
        orders, problems = {}, []
        for fog in (True, False):
            setup, game = self.play('setup', 0, fog, False, 1)
            section = game['sections'].get(self.candidate, {}).get('section') if game else None
            orders[fog] = section if not setup['error'] and section in STARTS else None
            emit('START', dict(cell=self.id, fog=fog, order0_candidate_section=orders[fog], error=setup['error']))
            problems.extend(setup['problems'])
        for start in STARTS[:1] if self.args.smoke else STARTS:
            pair = dict(self.base, id=f'{self.id}-{start}', candidate_start=start.title())
            for fog in (True, False):
                games = []
                for arm in (False, True):
                    order = int(orders[fog] != start) if orders[fog] else None
                    row, game = self.play(start, order, fog, arm, self.base['cap_minutes'])
                    emit('GAME', row)
                    problems.extend(f'{row["id"]}: {p}' for p in row['problems'])
                    games.append(None if row['error'] else game)
                off, on = games
                identical = off is not None and on is not None and off['digests'] == on['digests'] and off['final_digest'] == on['final_digest']
                pair[f'fog{int(fog)}'] = dict(complete=off is not None and on is not None, identical=identical)
                if not fog and not identical:
                    problems.append(f'{pair["id"]}: fog-OFF sampled/final equality failed')
            emit('CELL', pair)
        return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--map', choices=sorted(MAPS))
    parser.add_argument('--mode', dest='mod', choices=MODES)
    parser.add_argument('--difficulty', choices=('medium', 'hard', 'brutal'))
    parser.add_argument('--candidate', choices=sorted(CANDIDATES))
    parser.add_argument('--smoke', action='store_true', help='Harness only: Hard Harkonnen42, Sanjeev, both mods, Player1, five minutes')
    args = parser.parse_args()
    selected = (args.map, args.mod, args.difficulty, args.candidate)
    if (args.smoke and any(selected)) or (not args.smoke and not all(selected)):
        parser.error('Select --map/--mode/--difficulty/--candidate, or --smoke alone')
    cells = [('habbanya-sanjeev', mod, 'hard', 'harkonnen') for mod in MODES] if args.smoke else [selected]
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    with scratch_dir('fog-promotion') as scratch:
        probe = args.prebuilt_probe
        if probe is None:
            prepare = scratch / 'prepare'
            subprocess.run([sys.executable, str(RUNNER), '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                            '--build-only', '--headless-assets'], check=True)
            probe = prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin' else Path(
                (prepare / 'balance-probe-path.txt').read_text().strip())
        problems = []
        for cell in cells:
            problems.extend(Promotion(args, scratch, probe.resolve(), *cell).run())
        (args.results / 'problems.json').write_text(json.dumps(problems, indent=1) + '\n')
        emit('FAIL' if problems else 'PASS', dict(games=len(cells) * (4 if args.smoke else 8),
                                                smoke=args.smoke, promotion_evidence=not args.smoke, problems=problems))
        sys.exit(bool(problems))


if __name__ == '__main__':
    main()
