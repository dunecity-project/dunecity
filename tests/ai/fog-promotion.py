#!/usr/bin/env python3
"""FogHonestSightings promotion: ordinary all-QuantBot mirrors on the four fair authored maps.

A cell (map, mode, difficulty, candidate house with its seed, candidate physical start) plays four
complete games from one seed and start: fog ON with the candidate's FogHonestSightings OFF and ON,
and fog OFF with it OFF and ON. Every game is the map-balance audit's ordinary detached recipe
(run-campaign-balance.py --scenario --local-spectator --custom-map): authored credits, tech and
kits, shipped defaults and the audit cap, a time limit being nobody's win. Only the candidate
house's switch changes (play style fog-honest-sightings); its opponent always plays the shipped
defaults. Whichever lobby order gives the candidate the requested start is resolved from a one-minute
setup game before any measured game and checked in every game.

Rows on stdout: FOG_PROMOTION_IDENTITY, FOG_PROMOTION_START, one FOG_PROMOTION_GAME per game and one
FOG_PROMOTION_CELL per cell. A game's directory, profile and AI decision log are deleted as soon as
its row is written; a failed game keeps bounded evidence (probe_profile.finish_game). The run fails on
any harness or product invariant: a failed game, a wrong roster, start or starting state, the switch
outside the candidate, rejections with the switch or fog off, a fog-OFF digest change, or a DuneCity
game whose city simulation does not run. Outcomes are evidence, never assertions.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

RUNNER = ROOT / 'tests/ai/run-campaign-balance.py'
STYLE = 'fog-honest-sightings'
TECH = 8
CYCLES_PER_MINUTE = 3750
CYCLE_SECONDS = 0.016
WALL_SECONDS = 1800  # the audit recipe's per-game wall limit
HOUSE_IDS = {'harkonnen': 0, 'atreides': 1}
CANDIDATES = (('harkonnen', 42), ('atreides', 43))
STARTS = ('player1', 'player2')
DIFFICULTIES = ('medium', 'hard', 'brutal')
MODES = ('vanilla', 'dunecity')
# Frozen in outputs/quantbot-fog-promotion-20261205 (inputs.json, fair-map-identities.json).
MAPS = {
    'bottle-neck': dict(name='Bottle Neck', path='data/maps/multiplayer/2P - 64x64 - Bottle Neck.ini',
                        sha256='0e9a31124f8d26d753b0868b95f8d76b49b8ee8c2be2e3a775616a1676eb20af',
                        credits=1500, minutes=30),
    'habbanya-sanjeev': dict(name='Habbanya-Sanjeev', path='data/maps/multiplayer/2P - 51x31 - 1v1 - Habbanya-Sanjeev.ini',
                             sha256='9f92afcb492781f533da60c498e2dbc60fa9a12854b21feef2fdd5138d84f97a',
                             credits=2000, minutes=30),
    'ergun-sahij': dict(name='Ergun-Sahij', path='data/maps/multiplayer/2P - 128x64 - 1v1 - Ergun-Sahij.ini',
                        sha256='8a70939a9582f2d73e9fac6a5cbdf8ada1d91bb5ab4c590eedb651fc0f4ff1a6',
                        credits=2000, minutes=60),
    'habbanya-penny-revised': dict(name='Habbanya-Penny Revised',
                                   path='data/maps/multiplayer/2P - 128x128 - 1v1 - Habbanya-Penny Revised.ini',
                                   sha256='09b2ec302cf37b9f552b01dffbc673a2c80324c4c447616df5cd4fccbc06b7c8',
                                   credits=2000, minutes=60),
}
TRACE_EVENTS = ('fog_honest_sightings', 'fog_honest_knowledge', 'attack_deferred', 'ground_hunt', 'capture_limit')


def emit(kind, row):
    print(f'FOG_PROMOTION_{kind}: ' + json.dumps(row, sort_keys=True, separators=(',', ':')), flush=True)


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1 << 20), b''):
            digest.update(block)
    return digest.hexdigest()


def fields(text):
    return dict(part.split('=', 1) for part in text.split() if '=' in part)


def seconds(cycle):
    return None if cycle is None else round(cycle * CYCLE_SECONDS, 3)


def read_log(directory):
    """The ordinary scenario lines and this harness's read-only observer lines of one game."""
    game = dict(sections={}, roster={}, configs={}, styles={}, play_styles={}, kits={}, income4={}, waves={},
                ends={}, houses={}, city={}, digests=[], final_digest=None, result=None, setup=None, loop_ms=None,
                capture_limited=False, telemetry_failed=False, telemetry=None)
    markers = {
        'INIMapLoader: player setup ': lambda f: game['sections'].__setitem__(int(f['resolvedHouse']), f['section']),
        'SCENARIO_SETUP: ': lambda f: game.__setitem__('setup', f),
        'SCENARIO_ROSTER: ': lambda f: game['roster'].__setitem__(int(f['house']), f),
        'SCENARIO_AI_CONFIG: ': lambda f: game['configs'].__setitem__(int(f['house']), f['config_hash']),
        'HOUSE_STYLE: ': lambda f: game['styles'].__setitem__(int(f['house']), f),
        'PLAY_STYLE: ': lambda f: game['play_styles'].__setitem__(int(f['house']), f['style']),
        'FOG_PROMOTION_KIT: ': lambda f: game['kits'].__setitem__(int(f['house']), f),
        'FOG_PROMOTION_INCOME4: ': lambda f: game['income4'].__setitem__(int(f['house']), int(f['harvested'])),
        'FOG_PROMOTION_FIRST_WAVE: ': lambda f: game['waves'].__setitem__(int(f['house']), f),
        'FOG_PROMOTION_END: ': lambda f: game['ends'].__setitem__(int(f['house']), f),
        'FOG_PROMOTION_CITY: ': lambda f: game['city'].__setitem__(f['phase'], f),
        'SCENARIO_HOUSE: ': lambda f: game['houses'].__setitem__(int(f['house']), f),
        'SCENARIO_RESULT: ': lambda f: game.__setitem__('result', f),
        'PROBE_TIMING: ': lambda f: game.__setitem__('loop_ms', int(f['loop_ms'])),
    }
    for line in (directory / 'run.log').read_text(errors='replace').splitlines():
        if 'AI telemetry reached its session byte limit' in line:
            game['capture_limited'] = True
        if 'AI telemetry disabled after write failure' in line or 'AI telemetry unavailable' in line:
            game['telemetry_failed'] = True
        index = line.find('PROBE_DIGEST: ')
        if index >= 0:
            f = fields(line[index + len('PROBE_DIGEST: '):])
            if f.get('final') == '1':
                game['final_digest'] = f['digest']
            else:
                game['digests'].append((int(f['cycle']), f['digest']))
            continue
        for marker, store in markers.items():
            index = line.find(marker)
            if index >= 0:
                store(fields(line[index + len(marker):]))
                break
    traces = sorted((directory / 'profile').rglob('events.jsonl'))
    if len(traces) != 1:
        raise RuntimeError(f'Expected one AI decision log, found {len(traces)}')
    game['telemetry'] = traces[0]
    summary = json.loads((directory / 'summary.json').read_text())
    game['provenance'] = {key: summary.get(key) for key in
                          ('sourceCommit', 'workingTreeModified', 'probeBinaryHash', 'sourceFingerprint')}
    return game


def read_trace(path):
    """Per-house fog rejections by site, attack deferrals and ground hunts from the real decision log."""
    fog, knowledge, deferrals, hunts, limited = {}, {}, {}, {}, False
    with path.open(errors='replace') as stream:
        for line in stream:
            if not any(event in line for event in TRACE_EVENTS):
                continue
            row = json.loads(line)
            event, house, data = row['event'], row['house'], row.get('data', {})
            if event == 'capture_limit':
                limited = True
            elif event == 'fog_honest_sightings':
                entry = fog.setdefault(house, dict(events=0, rejected=0, sites={}))
                site = entry['sites'].setdefault(data['site'], dict(events=0, rejected=0))
                for target in (entry, site):
                    target['events'] += 1
                    target['rejected'] += data['rejected']
            elif event == 'fog_honest_knowledge' and data.get('site') == 'tactical_grid':
                entry = knowledge.setdefault(house, dict(samples=0, rejected_queries=0, fresh_threat_samples=0,
                                                         remembered_threat_samples=0, known_base_samples=0))
                entry['samples'] += 1
                entry['rejected_queries'] += data['rejected']
                entry['fresh_threat_samples'] += data['fresh_threats']
                entry['remembered_threat_samples'] += data['remembered_threats']
                entry['known_base_samples'] += data['known_bases']
            elif event == 'attack_deferred':
                deferrals.setdefault(house, []).append((row['cycle'], data.get('reason', '?')))
            elif event == 'ground_hunt':
                hunts.setdefault(house, []).append((row['cycle'], data.get('members'), data.get('value')))
    return dict(fog=fog, knowledge=knowledge, deferrals=deferrals, hunts=hunts,
                capture_limited=limited, bytes=path.stat().st_size)


def counts(reasons):
    result = {}
    for reason in reasons:
        result[reason] = result.get(reason, 0) + 1
    return dict(sorted(result.items()))


class Promotion:
    def __init__(self, args, scratch, probe):
        self.args, self.scratch, self.probe, self.probe_sha256 = args, scratch, probe, sha256(probe)
        self.logs = scratch / 'logs'
        self.logs.mkdir()
        self.options = {}
        for fog in (True, False):
            path = scratch / f'fog-{int(fog)}.ini'
            path.write_text('[Game Options]\nFog of War=%s\n' % ('true' if fog else 'false'))
            self.options[fog] = path
        self.problems, self.games, self.provenance = [], 0, None

    def command(self, cell, order, fog, minutes, directory):
        candidate, difficulty = cell['candidate'], cell['difficulty']
        other = 'atreides' if candidate == 'harkonnen' else 'harkonnen'
        player_class = 'qBot' + difficulty.title()
        sides = [f'{candidate}:1:{player_class}', f'{other}:2:{player_class}']
        if order:
            sides.reverse()
        return [sys.executable, str(RUNNER), '--build-dir', str(self.args.build_dir), '--prebuilt-probe', str(self.probe),
                '--output-dir', str(directory), '--headless-assets', '--scenario', '--scenario-sides', ','.join(sides),
                '--local-spectator', '--house', candidate, '--partner-difficulty', difficulty,
                '--enemy-difficulty', difficulty, '--seed', str(cell['seed']), '--minutes', str(minutes),
                '--wall-timeout', str(WALL_SECONDS), '--mod', cell['mode'],
                '--custom-map', str(ROOT / MAPS[cell['map']]['path']), '--game-options', str(self.options[fog])]

    def play(self, label, cell, order, fog, arm, minutes):
        """One ordinary game: (game, error). The run directory is gone once this returns."""
        directory, log_path = self.scratch / label, self.logs / f'{label}.log'
        env = {key: value for key, value in os.environ.items() if not key.startswith(('BALANCE_', 'AGENT_SEAT_'))}
        env['BALANCE_FOG_PROMOTION_OBSERVER'] = '1'
        if arm:
            env['BALANCE_HOUSE_STYLES'] = f'{HOUSE_IDS[cell["candidate"]]}={STYLE}'
        started = time.monotonic()
        game, error = None, None
        try:
            with log_path.open('w') as log:
                subprocess.run(self.command(cell, order, fog, minutes, directory), env=env, stdout=log,
                               stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, check=True,
                               timeout=WALL_SECONDS + 600)
            game = read_log(directory)
            if game['result'] is None or game['final_digest'] is None:
                raise RuntimeError('the game wrote no SCENARIO_RESULT or final digest')
            game['trace'] = read_trace(game['telemetry'])
        except Exception as failure:  # noqa: BLE001 - every failure is recorded and fails the run
            tail = log_path.read_text(errors='replace').splitlines()[-12:] if log_path.is_file() else []
            error = f'{type(failure).__name__}: {failure}; ' + ' | '.join(tail)
        game_wall = round(time.monotonic() - started, 1)
        finish_game(self.scratch, directory, error is not None)
        if error is None:
            log_path.unlink()
            game['wall_seconds'] = game_wall
        return game, error

    def resolve(self, cell):
        """Lobby order per fog setting giving the candidate each physical start (one-minute setup games)."""
        orders = {}
        for fog in (True, False):
            label = f'{cell["id"]}-setup-fog{int(fog)}'
            game, error = self.play(label, cell, 0, fog, False, 1)
            if error:
                raise RuntimeError(f'Start resolution failed for {label}: {error}')
            section = game['sections'].get(HOUSE_IDS[cell['candidate']])
            if section not in STARTS:
                raise RuntimeError(f'Start resolution found no candidate section for {label}: {game["sections"]}')
            orders[fog] = {start: 0 if section == start else 1 for start in STARTS}
            emit('START', dict(cell=cell['id'], fog=fog, order0_candidate_section=section,
                               sections={str(h): s for h, s in game['sections'].items()},
                               kits={str(h): k for h, k in game['kits'].items()}))
        return orders

    def house_row(self, game, house, map_row):
        kit, end, scenario = game['kits'].get(house, {}), game['ends'].get(house, {}), game['houses'].get(house, {})
        wave = game['waves'].get(house)
        hunts = game['trace']['hunts'].get(house, [])
        deferrals = game['trace']['deferrals'].get(house, [])
        launch = int(wave['launched']) if wave else None
        roster = game['roster'].get(house, {})
        return dict(
            house=house, team=int(roster['team']) if roster else None, players=roster.get('players'),
            section=game['sections'].get(house), start=scenario.get('start'), config_hash=game['configs'].get(house),
            style=game['styles'].get(house, {}).get('style'),
            kit={key: int(value) for key, value in kit.items() if key not in ('house',)},
            first_wave=dict(cycle=launch, seconds=seconds(launch), members=int(wave['members']),
                            value=int(wave['value'])) if wave else None,
            no_wave=wave is None, waves=int(end['waves']) if end else None,
            first_hunt=dict(cycle=hunts[0][0], seconds=seconds(hunts[0][0]), members=hunts[0][1],
                            value=hunts[0][2]) if hunts else None,
            hunts=len(hunts), income4=game['income4'].get(house),
            income_total=int(end['harvested']) if end else None, credits_end=int(end['credits']) if end else None,
            alive=scenario.get('alive') == '1',
            eliminated_seconds=float(scenario['eliminated_s']) if scenario.get('eliminated_s', '-1.0') != '-1.0' else None,
            kill_value=int(scenario['kill_value']) if scenario else None,
            loss_value=int(scenario['loss_value']) if scenario else None,
            army_value_end=int(scenario['army_value']) if scenario else None,
            structures_end=int(scenario['structures']) if scenario else None,
            population_end=int(end['population']) if end else None,
            max_population=int(end['max_population']) if end else None,
            fog_honest=game['trace']['fog'].get(house, dict(events=0, rejected=0, sites={})),
            tactical_knowledge=game['trace']['knowledge'].get(house, dict(samples=0, rejected_queries=0,
                fresh_threat_samples=0, remembered_threat_samples=0, known_base_samples=0)),
            native_authority=dict(samples=int(end.get('mission_samples', 0)),
                peak_missions=int(end.get('mission_peak', 0)), peak_held_locks=int(end.get('mission_held_peak', 0))),
            deferrals=counts(reason for _, reason in deferrals),
            prelaunch_deferrals=counts(reason for cycle, reason in deferrals if launch is None or cycle < launch))

    def check(self, game, cell, start, fog, arm, map_row, minutes):
        """Harness and product invariants of one game; outcomes are not checked."""
        problems = []
        candidate, opponent = HOUSE_IDS[cell['candidate']], 1 - HOUSE_IDS[cell['candidate']]
        player_class = 'qBot' + cell['difficulty'].title()
        setup, result = game['setup'] or {}, game['result'] or {}
        expect = lambda condition, text: condition or problems.append(text)  # noqa: E731
        expect(not game['telemetry_failed'], 'AI decision log failed; rejection counts incomplete')
        expect(setup.get('observing') == '1', 'not a detached observer game')
        expect(setup.get('seed') == str(cell['seed']), f'seed {setup.get("seed")} is not {cell["seed"]}')
        expect(setup.get('city_sim') == str(int(cell['mode'] == 'dunecity')),
               f'city_sim={setup.get("city_sim")} in {cell["mode"]}')
        expect(set(game['roster']) == {candidate, opponent}
               and game['roster'][candidate].get('team') == '1' and game['roster'][opponent].get('team') == '2'
               and all(game['roster'][h].get('players') == player_class for h in (candidate, opponent)),
               f'roster {game["roster"]} is not {player_class} candidate team 1 against team 2')
        expect(game['sections'].get(candidate) == start and game['sections'].get(opponent) == ({*STARTS} - {start}).pop(),
               f'starts {game["sections"]} do not give the candidate {start}')
        for house in (candidate, opponent):
            kit = game['kits'].get(house)
            expect(kit is not None and int(kit['credits']) == map_row['credits'] and int(kit['tech']) == TECH
                   and int(kit['yards']) + int(kit['mcvs']) >= 1,
                   f'house {house} starting state {kit} is not the authored credits {map_row["credits"]}, tech {TECH} with a yard or MCV')
        global_hash = setup.get('config_hash')
        expect(game['configs'].get(opponent) == global_hash, 'opponent does not play the shipped QuantBot config')
        if arm:
            expect(game['styles'].get(candidate, {}).get('style') == STYLE and game['styles'][candidate].get('bots') == '1'
                   and game['play_styles'].get(candidate) == STYLE and set(game['styles']) == {candidate}
                   and set(game['play_styles']) == {candidate}, f'switch not applied to the candidate alone: {game["styles"]}')
            expect(game['configs'].get(candidate) not in (None, global_hash), 'candidate config hash did not change')
        else:
            expect(not game['styles'] and not game['play_styles'], f'OFF arm applied a style: {game["styles"]}')
            expect(game['configs'].get(candidate) == global_hash, 'OFF candidate does not play the shipped config')
        fog_rows = game['trace']['fog']
        expect(opponent not in fog_rows, f'opponent rejected sightings with its switch off: {fog_rows.get(opponent)}')
        if not (fog and arm):
            expect(candidate not in fog_rows, f'rejections with the switch or fog off: {fog_rows.get(candidate)}')
        knowledge = game['trace']['knowledge']
        expect(opponent not in knowledge, 'opponent entered the honest tactical root with its switch off')
        if fog and arm:
            expect(knowledge.get(candidate, {}).get('samples', 0) > 0, 'ON fog game never used the honest tactical root')
        else:
            expect(candidate not in knowledge, 'honest tactical root ran outside its switch/fog scope')
        candidate_missions = int(game['ends'].get(candidate, {}).get('mission_peak', 0))
        opponent_missions = int(game['ends'].get(opponent, {}).get('mission_peak', 0))
        expect(opponent_missions == 0, 'opponent acquired honest native mission authority with its switch off')
        expect(candidate_missions > 0 if fog and arm else candidate_missions == 0,
               'honest native missions never activated in ON fog play or activated outside switch/fog scope')
        expect(result.get('mode') == 'match' and result.get('outcome') in ('decided', 'time_limit')
               and game['final_digest'] is not None, f'no complete match result: {result}')
        if result.get('outcome') == 'time_limit':
            expect(int(result['cycle']) == minutes * CYCLES_PER_MINUTE, f'time limit at cycle {result["cycle"]}')
        city_start, city_end = game['city'].get('start', {}), game['city'].get('end', {})
        if cell['mode'] == 'dunecity':
            advanced = (int(city_end.get('year', -1)), int(city_end.get('day', -1))) > (
                int(city_start.get('year', -1)), int(city_start.get('day', -1)))
            expect(city_end.get('city_sim') == '1' and city_end.get('initialized') == '1' and advanced,
                   f'DuneCity simulation did not run: start {city_start} end {city_end}')
        else:
            expect(city_end.get('city_sim') == '0', f'vanilla game ran the city simulation: {city_end}')
        return problems

    def game_row(self, cell, start, order, fog, arm, game, error, minutes):
        map_row = MAPS[cell['map']]
        candidate, opponent = HOUSE_IDS[cell['candidate']], 1 - HOUSE_IDS[cell['candidate']]
        row = dict(id=f'{cell["id"]}-{start}-fog{int(fog)}-{"on" if arm else "off"}', map=map_row['name'],
                   map_path=map_row['path'], mod=cell['mode'], difficulty=cell['difficulty'],
                   candidate_house=cell['candidate'].title(), seed=cell['seed'], candidate_start=start.title(),
                   fog=fog, FogHonestSightings=arm, cap_minutes=minutes, lobby_order=order, error=error)
        if error:
            row['problems'] = [f'game failed: {error[:600]}']
            return row
        problems = self.check(game, cell, start, fog, arm, map_row, minutes)
        result = game['result']
        winner = int(result['winner_team'])
        setup = game['setup']
        row.update(
            problems=problems, wall_seconds=game['wall_seconds'], loop_ms=game['loop_ms'],
            setup={key: setup.get(key) for key in ('config_hash', 'options_hash', 'map_hash', 'content_hash',
                                                   'object_data_hash', 'city_sim', 'observing', 'research_enabled')},
            outcome={0: 'time_limit', 1: 'won', 2: 'lost', -1: 'draw'}[winner], winner_team=winner,
            end_cycle=int(result['cycle']), end_seconds=float(result['end_s']),
            candidate=self.house_row(game, candidate, map_row), opponent=self.house_row(game, opponent, map_row),
            final_digest=game['final_digest'], digest_samples=len(game['digests']),
            trace=dict(bytes=game['trace']['bytes'],
                       capture_limited=game['trace']['capture_limited'] or game['capture_limited']),
            city={phase: {key: value for key, value in values.items() if key != 'phase'}
                  for phase, values in game['city'].items()})
        if game['provenance']['probeBinaryHash'] != self.probe_sha256:
            problems.append(f'game ran probe {game["provenance"]["probeBinaryHash"]}, not {self.probe_sha256}')
        if self.provenance is None:
            self.provenance = game['provenance']
            emit('IDENTITY', dict(stage='first_game', **self.provenance))
        elif game['provenance'] != self.provenance:
            row['provenance'] = game['provenance']
        return row

    def cell(self, cell, orders, minutes):
        for start in STARTS if not self.args.smoke else STARTS[:1]:
            rows, games = {}, {}
            for fog in (True, False):
                for arm in (False, True):
                    order = orders[fog][start]
                    label = f'{cell["id"]}-{start}-fog{int(fog)}-{"on" if arm else "off"}'
                    game, error = self.play(label, cell, order, fog, arm, minutes)
                    row = self.game_row(cell, start, order, fog, arm, game, error, minutes)
                    self.games += 1
                    self.problems += [f'{row["id"]}: {problem}' for problem in row['problems']]
                    rows[fog, arm], games[fog, arm] = row, game
                    emit('GAME', row)
            pair = dict(id=f'{cell["id"]}-{start}', map=MAPS[cell['map']]['name'], mod=cell['mode'],
                        difficulty=cell['difficulty'], candidate_house=cell['candidate'].title(), seed=cell['seed'],
                        candidate_start=start.title())
            for fog in (True, False):
                off, on = games[fog, False], games[fog, True]
                if off is None or on is None:
                    pair[f'fog{int(fog)}'] = dict(complete=False)
                    continue
                divergence = next((a[0] for a, b in zip(off['digests'], on['digests']) if a != b), None)
                identical = off['digests'] == on['digests'] and off['final_digest'] == on['final_digest']
                if divergence is None and not identical:
                    divergence = min(int(off['result']['cycle']), int(on['result']['cycle']))
                pair[f'fog{int(fog)}'] = dict(
                    complete=True, identical=identical, first_divergence_cycle=divergence,
                    first_divergence_seconds=seconds(divergence), off_digest=off['final_digest'],
                    on_digest=on['final_digest'], off_outcome=rows[fog, False]['outcome'],
                    on_outcome=rows[fog, True]['outcome'],
                    on_rejections=rows[fog, True]['candidate']['fog_honest']['rejected'])
                if not fog and not identical:
                    self.problems.append(f'{pair["id"]}: fog-OFF game changed with FogHonestSightings enabled '
                                         f'(first divergence cycle {divergence})')
            emit('CELL', pair)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--map', choices=sorted(MAPS))
    parser.add_argument('--mode', choices=MODES)
    parser.add_argument('--difficulty', choices=DIFFICULTIES)
    parser.add_argument('--candidate', choices=[house for house, _ in CANDIDATES])
    parser.add_argument('--smoke', action='store_true',
                        help='Harness check only: Habbanya-Sanjeev Hard Harkonnen42 Player1, both modes, five minutes')
    args = parser.parse_args()
    if args.smoke:
        if any((args.map, args.mode, args.difficulty, args.candidate)):
            parser.error('--smoke selects its own case.')
        cells = [dict(map='habbanya-sanjeev', mode=mode, difficulty='hard', candidate='harkonnen', seed=42)
                 for mode in MODES]
    elif not all((args.map, args.mode, args.difficulty, args.candidate)):
        parser.error('Give --map, --mode, --difficulty and --candidate, or --smoke.')
    else:
        cells = [dict(map=args.map, mode=args.mode, difficulty=args.difficulty, candidate=args.candidate,
                      seed=dict(CANDIDATES)[args.candidate])]
    for cell in cells:
        cell['id'] = f'{cell["map"]}-{cell["mode"]}-{cell["difficulty"]}-{cell["candidate"]}{cell["seed"]}'
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    for name, row in MAPS.items():
        if (args.smoke and name == 'habbanya-sanjeev') or name == args.map:
            actual = sha256(ROOT / row['path'])
            if actual != row['sha256']:
                raise RuntimeError(f'{row["path"]} is {actual}, not the frozen {row["sha256"]}')
    with scratch_dir('fog-promotion') as scratch:
        probe = args.prebuilt_probe
        if probe is None:
            prepare = scratch / 'prepare'
            subprocess.run([sys.executable, str(RUNNER), '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                            '--build-only', '--headless-assets'], check=True)
            probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                     else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
        promotion = Promotion(args, scratch, probe.resolve())
        emit('IDENTITY', dict(stage='harness', probe_sha256=promotion.probe_sha256, runner_sha256=sha256(__file__),
                              style_sha256=sha256(ROOT / 'tests/ai/play-styles' / f'{STYLE}.ini'),
                              observer_sha256=sha256(ROOT / 'tests/ai/fog-promotion-observer.inc'),
                              maps={MAPS[c['map']]['path']: MAPS[c['map']]['sha256'] for c in cells},
                              cells=[c['id'] for c in cells], smoke=args.smoke, host=platform.node(),
                              platform=platform.platform(), python=platform.python_version()))
        for cell in cells:
            minutes = 5 if args.smoke else MAPS[cell['map']]['minutes']
            try:
                orders = promotion.resolve(cell)
            except RuntimeError as failure:
                promotion.problems.append(f'{cell["id"]}: {failure}')
                continue
            promotion.cell(cell, orders, minutes)
        expected = len(cells) * (1 if args.smoke else len(STARTS)) * 4
        if promotion.games != expected:
            promotion.problems.append(f'played {promotion.games} of {expected} games')
        (args.results / 'problems.json').write_text(json.dumps(promotion.problems, indent=1) + '\n')
        if promotion.problems:
            emit('FAIL', dict(games=promotion.games, problems=promotion.problems))
            sys.exit(1)
        emit('PASS', dict(games=promotion.games, cells=[c['id'] for c in cells]))


if __name__ == '__main__':
    main()
