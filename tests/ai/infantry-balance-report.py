#!/usr/bin/env python3
"""Read-only, fail-closed infantry FFA scorecard; never builds, schedules or plays games.

Schedule: 24 seeds, one all-v7 four-seat control game per seed (24 games). Each candidate
plays one seat against three v7 seats, rotated through Neutral/Atreides/Ordos/Mercenary
for EVERY seed (96 games/arm). Each intervention is paired with the control's same
map/seed/house. Average the four seat-paired outcomes within seed BEFORE bootstrapping:
24 independent seed clusters, not 96 independent games or 384 house observations.

Use vanilla-match.py through the supported committed-SHA queue. This reporter consumes
its collected CSV/CSV.gz tables, including exact startup data and actual in-game effects.
A zero activation/effect is NOT OBSERVED, never evidence of no effect. View-contact and
movement counts establish real mechanism use, not a counterfactual combat benefit;
placement differences are the controlled outcome. Count/value shares are initial armies
plus factory/starport completions, excluding later free escapees. Values are nominal
catalogue values, not cash spending; losses include free escapees.
"""
import argparse
import configparser
import hashlib
import io
import csv
import gzip
import re
import statistics
from collections import defaultdict
from pathlib import Path

import match_score

KEY = ('tag', 'difficulty', 'map', 'seed', 'sides')
HOUSES = ('neutral', 'atreides', 'ordos', 'mercenary')
CONTROL = 'default@infantry-v7'
IDENTITY = ('source_sha', 'probe_hash', 'config_hash', 'options_hash', 'options_sha256', 'map_hash', 'map_sha256', 'content_hash', 'dev_switches')
DATA = ('price', 'view', 'speed_raw', 'range')
METRICS = ('infantry_created', 'infantry_lost', 'infantry_value', 'units_created', 'unit_value', 'observed_men', 'shots', 'hits', 'damage_value',
           'moving_cycles', 'move_raw', 'short_view_contacts', 'short_view_fired', 'extended_range_contacts',
           'extended_range_shots', 'shot_deaths', 'splash_deaths', 'crushed_deaths')
DEV_SWITCHES = 'EconomyFirst,RepairReturnCheck,SquadOrders,InfantryLanes,InfantryInMix,GarrisonHold,AirliftColonists'


def air_inputs(options_path):
    directory = Path(__file__).resolve().parent / 'maps'
    options = configparser.ConfigParser(strict=False, interpolation=None)
    options.optionxform = str
    options.read(options_path or directory / 'air-1v3-game-options.ini')
    # Match the harness defaults, preserving the exact explicitly frozen common input.
    if not any(key.casefold() == 'garrisoning and capturing' for key in options['Game Options']):
        options.set('Game Options', 'Garrisoning and Capturing', 'true')
    if not any(key.casefold() == 'all units for all houses' for key in options['Game Options']):
        options.set('Game Options', 'All Units for All Houses', 'true')
    encoded = io.StringIO()
    options.write(encoded)
    return (hashlib.sha256(encoded.getvalue().encode()).hexdigest(),
            hashlib.sha256((directory / '4P - 192x192 - Air 1v3.ini').read_bytes()).hexdigest())


def unique_rows(rows, fields, description):
    indexed = {}
    for row in rows:
        identity = (key(row),) + tuple(row[field] for field in fields)
        if identity in indexed and indexed[identity] != row:
            raise ValueError(f'Conflicting duplicate {description}: {identity}')
        indexed[identity] = row
    return indexed


def read_table(directory, name):
    path = directory / name
    if path.is_file():
        stream = path.open(newline='', encoding='utf-8-sig')
    elif path.with_name(path.name + '.gz').is_file():
        stream = gzip.open(path.with_name(path.name + '.gz'), 'rt', newline='', encoding='utf-8-sig')
    else:
        raise ValueError(f'{directory}: missing {name}')
    with stream:
        return list(csv.DictReader(stream))


def key(row):
    return tuple(row[field] for field in KEY)


def integer(row, field):
    try:
        value = int(row[field])
    except (KeyError, TypeError, ValueError) as error:
        raise ValueError(f'Missing/invalid integer {field}: {row}') from error
    if value < 0:
        raise ValueError(f'Negative {field}: {row}')
    return value


def load_arm(directory, variant, seeds, map_name, expected_inputs):
    directory = Path(directory)
    attempts = read_table(directory, 'games.csv')
    games = {key(row): row for row in attempts}  # A retained failed attempt may precede an explicit successful retry.
    house_rows = unique_rows(read_table(directory, 'houses.csv'), ('house',), 'house row')
    measured = unique_rows(read_table(directory, 'infantry-balance.csv'), ('house',), 'native observation')
    data = unique_rows(read_table(directory, 'infantry-balance-data.csv'), ('house', 'name'), 'startup blueprint')
    expected_games = len(seeds) * (1 if variant == 7 else 4)
    if len(games) != expected_games:
        raise ValueError(f'{directory}: {len(games)}/{expected_games} games, cannot report a partial arm')
    if len(house_rows) != 4 * len(games) or len(measured) != 4 * len(games) or len(data) != 8 * len(games):
        raise ValueError(f'{directory}: orphaned or incomplete house/startup/effect evidence')
    options_sha256, map_sha256 = expected_inputs
    seat_schedule = defaultdict(list)
    signature = set()
    out = []
    for game_key, game in games.items():
        if game.get('error'):
            raise ValueError(f'{directory}: failed game {game_key}: {game["error"]}')
        if game['map'] != map_name or int(game['seed']) not in seeds:
            raise ValueError(f'{directory}: game outside the declared map/seed schedule: {game_key}')
        sides = [entry.split(':', 1) for entry in game['sides'].split('|')]
        labels = dict(sides)
        if len(sides) != 4 or tuple(h for h, _ in sides) != HOUSES:
            raise ValueError(f'{directory}: must preserve Air map slot order {HOUSES}: {game_key}')
        if variant == 7:
            if set(labels.values()) != {CONTROL}:
                raise ValueError(f'{directory}: control must put v7 on every seat')
            candidate = None
            seat_schedule[int(game['seed'])].append('all')
        else:
            chosen = [h for h, label in sides if label == f'default@infantry-v{variant}']
            if len(chosen) != 1 or any(label != CONTROL for h, label in sides if h not in chosen):
                raise ValueError(f'{directory}: needs exactly one v{variant} and three v7 seats: {game_key}')
            candidate = chosen[0]
            seat_schedule[int(game['seed'])].append(candidate)
        houses = {}
        metrics = {}
        startup = {}
        for house, label in sides:
            house_row = house_rows.get((game_key, house))
            metric = measured.get((game_key, house))
            if not house_row or not metric or metric.get('label') != label or house_row.get('label') != label:
                raise ValueError(f'{directory}: missing/mislabeled house evidence for {game_key}/{house}')
            if metric.get('variant') != label[-1] or metric.get('garrison') != '1' or metric.get('observing') != '1':
                raise ValueError(f'{directory}: variant, observer or Garrison permission changed: {game_key}/{house}')
            if metric.get('all_units') != '1':
                raise ValueError(f'{directory}: current All Units city permissions were not retained')
            if metric.get('options_sha256') != options_sha256 or metric.get('map_sha256') != map_sha256:
                raise ValueError(f'{directory}: inputs differ from the exact captured Air options/map')
            if not re.fullmatch('[0-9a-f]{40}', metric.get('source_sha', '')):
                raise ValueError(f'{directory}: no exact committed source SHA')
            if metric.get('source_modified') not in ('False', 'false', '0'):
                raise ValueError(f'{directory}: source was dirty or its state is unknown')
            if not re.fullmatch('[0-9a-f]{64}', metric.get('probe_hash', '')) or not metric.get('digest'):
                raise ValueError(f'{directory}: missing native binary hash/final state digest')
            if game.get('probe_hash') != metric['probe_hash']:
                raise ValueError(f'{directory}: game/house native binary hashes disagree or game hash is unknown')
            identity = tuple(metric.get(field, '') for field in IDENTITY)
            if not all(identity):
                raise ValueError(f'{directory}: incomplete frozen identity')
            signature.add((game['difficulty'],) + identity)
            numbers = {field: integer(metric, field) for field in METRICS}
            if numbers['infantry_created'] > numbers['units_created'] or numbers['infantry_value'] > numbers['unit_value']:
                raise ValueError(f'{directory}: infantry creation accounting exceeds its denominator')
            if metric.get('dev_switches') != DEV_SWITCHES:
                raise ValueError(f'{directory}: the frozen Air dev-switch set changed')
            houses[house] = house_row
            metrics[house] = numbers
            startup[house] = {}
            for name in ('soldier', 'trooper'):
                row = data.get((game_key, house, name))
                if not row or row['variant'] != label[-1] or row['data_hash'] != metric['data_hash']:
                    raise ValueError(f'{directory}: incomplete/mismatched startup data: {game_key}/{house}/{name}')
                startup[house][name] = {field: integer(row, field) for field in DATA}
                for field in DATA:
                    integer(row, 'base_' + field)
            if startup[house]['soldier']['price'] != (30 if label[-1] == '0' else 60):
                raise ValueError(f'{directory}: Soldier price did not reach arm {label}')
        eliminated = {house: float(row['eliminated_s']) for house, row in houses.items() if row.get('eliminated_s') != ''}
        if any(row.get('alive') == '0' and house not in eliminated for house, row in houses.items()):
            raise ValueError(f'{directory}: terminal elimination missing; cannot invent its placing')
        scored = match_score.score_game(HOUSES, eliminated)
        timeout = sum(not placing.eliminated for placing in scored.values()) > 1
        out.append(dict(seed=int(game['seed']), candidate=candidate, scores=scored, metrics=metrics,
                        startup=startup, timeout=timeout))
    expected_seats = ['all'] if variant == 7 else sorted(HOUSES)
    if set(seat_schedule) != set(seeds) or any(sorted(seats) != expected_seats for seats in seat_schedule.values()):
        raise ValueError(f'{directory}: every seed must cover the complete declared seat rotation')
    if len(signature) != 1:
        raise ValueError(f'{directory}: source/binary/config/options/map/content drift within arm')
    return dict(games=out, identity=next(iter(signature)), failures=sum(bool(row.get('error')) for row in attempts))


def verify_startup(control, arm, variant):
    reference = control['games'][0]['startup']
    for game in control['games']:
        if game['startup'] != reference:
            raise ValueError('Control startup table changed between seeds')
    variant_reference = {}
    for game in arm['games']:
        for house in HOUSES:
            selected = house == game['candidate']
            actual = game['startup'][house]
            if not selected and actual != reference[house]:
                raise ValueError('An opponent changed data instead of remaining baseline60')
            if not selected:
                continue
            if house in variant_reference and actual != variant_reference[house]:
                raise ValueError('Candidate startup table changed between seeds')
            variant_reference[house] = actual
            for name in ('soldier', 'trooper'):
                expected = dict(reference[house][name])
                if variant == 0 and name == 'soldier':
                    expected['price'] = 30
                if variant in (3, 6) and name == 'soldier':
                    expected['range'] = max(3, expected['range'])
                if variant in (1, 6):
                    expected['view'] = max(3, expected['range']) if name == 'soldier' else expected['range']
                if variant in (2, 6):
                    expected['speed_raw'] = expected['speed_raw'] * 3 // 2
                if actual[name] != expected:
                    raise ValueError(f'V{variant} changed unintended startup data for {house}/{name}')
    return variant_reference


def totals(rows):
    return {field: sum(row[field] for row in rows) for field in METRICS}


def mechanism(variant, rows, startup, reference):
    t = totals(rows)
    if variant in (0, 7):
        act, effect = t['observed_men'], t['hits']
        text = f'observed men {act}->hits {effect}'
    elif variant == 1:
        act, effect = t['short_view_contacts'], t['short_view_fired']
        text = f'short-view contacts {act}->fired {effect}'
    elif variant == 2:
        act, effect = t['moving_cycles'], t['move_raw']
        text = f'moving cycles {act}->distance(raw) {effect}'
    elif variant == 3:
        act, effect = t['extended_range_contacts'], t['extended_range_shots']
        text = f'extended-range contacts {act}->shots {effect}'
    else:
        active = []
        for field, subvariant in (('view', 1), ('speed_raw', 2), ('range', 3)):
            if any(startup[h][name][field] != reference[h][name][field] for h in HOUSES for name in ('soldier', 'trooper')):
                active.append(mechanism(subvariant, rows, startup, reference))
        return '; '.join(text for text, _ in active) or 'no changed mechanism observed', (
            'OBSERVED' if active and all(state == 'OBSERVED' for _, state in active) else 'NOT OBSERVED')
    activation_field, effect_field = {
        0: ('observed_men', 'hits'), 7: ('observed_men', 'hits'),
        1: ('short_view_contacts', 'short_view_fired'), 2: ('moving_cycles', 'move_raw'),
        3: ('extended_range_contacts', 'extended_range_shots'),
    }[variant]
    activated_games = sum(row[activation_field] > 0 for row in rows)
    effect_games = sum(row[effect_field] > 0 for row in rows)
    text += f' (house-games {activated_games}/{len(rows)}->{effect_games}/{len(rows)})'
    state = ('NOT OBSERVED' if act == 0 or effect == 0 else
             'OBSERVED' if effect_games * 2 >= len(rows) else 'INSUFFICIENT EFFECT COVERAGE')
    return text, state


def interval(values, seed):
    low, high = match_score.bootstrap(values, seed)
    return f'{statistics.mean(values):+.3f} [{low:+.3f},{high:+.3f}]'


def report(args):
    seeds = set(args.seeds)
    if seeds != set(range(9461, 9485)) or len(args.seeds) != 24 or args.map != 'air-1v3':
        raise ValueError('Acceptance requires the exact Air map and 24 seeds9461-9484')
    expected_inputs = air_inputs(args.game_options)
    baseline = load_arm(args.baseline, 7, seeds, args.map, expected_inputs)
    baseline_games = {game['seed']: game for game in baseline['games']}
    baseline_scores = [statistics.mean(p.score for p in baseline_games[seed]['scores'].values()) for seed in sorted(seeds)]
    baseline_rows = [game['metrics'][house] for game in baseline['games'] for house in HOUSES]
    baseline_totals = totals(baseline_rows)
    causes = [baseline_totals[field] for field in ('shot_deaths', 'splash_deaths', 'crushed_deaths')]
    other_deaths = baseline_totals['infantry_lost'] - sum(causes)
    if other_deaths < 0:
        raise ValueError('Observed death causes exceed the complete infantry loss ledger')
    crushing_main = causes[2] > 0 and causes[2] > max(causes[:2] + [other_deaths])
    reference = baseline['games'][0]['startup']
    verify_startup(baseline, baseline, 7)
    identities = baseline['identity']
    print('24 seeds; baseline=24 games/96 house observations; each candidate=96 games, all four seats per seed.')
    print('match_score placement; average four same-map/seed/house pairs first; paired seed bootstrap 95% CI (2,000 draws).')
    print('Shares: initial armies + factory/starport completions; later free escapees excluded. Catalogue value, not cash spending.')
    print('| Arm | Score [95% CI] | Difference vs60 [95% CI] | Timeouts | Completed men/units; catalogue share | Shots/hits; damage value | Activation -> proximate effect | Evidence |')
    print('|---|---|---|---|---|---|---|---|')

    def line(variant, arm, rows, score_text, difference, startup):
        t = totals(rows)
        share = 100 * t['infantry_value'] / t['unit_value'] if t['unit_value'] else 0
        effect, state = mechanism(variant, rows, startup, reference)
        timeouts = sum(game['timeout'] for game in arm['games'])
        print(f'| v{variant} | {score_text} | {difference} | {timeouts}/{len(arm["games"])} | '
              f'{t["infantry_created"]}/{t["units_created"]}; {share:.2f}% | '
              f'{t["shots"]}/{t["hits"]}; {t["damage_value"]} | {effect} | {state} |')

    line(7, baseline, baseline_rows, interval(baseline_scores, 20261128), '--', reference)
    seen_variants = set()
    for selected in args.candidate:
        variant_text, separator, directory = selected.partition('=')
        if not separator or variant_text not in ('0', '1', '2', '3', '6'):
            raise ValueError('--candidate requires 0/1/2/3/6=RESULTS_DIRECTORY')
        variant = int(variant_text)
        if variant in seen_variants:
            raise ValueError(f'Duplicate candidate arm v{variant}')
        seen_variants.add(variant)
        arm = load_arm(directory, variant, seeds, args.map, expected_inputs)
        if arm['identity'] != identities:
            raise ValueError(f'V{variant} differs from baseline source/binary/config/options/map/content')
        startup = verify_startup(baseline, arm, variant)
        grouped = defaultdict(list)
        rows = []
        for game in arm['games']:
            house = game['candidate']
            control = baseline_games[game['seed']]
            grouped[game['seed']].append((game['scores'][house], control['scores'][house]))
            rows.append(game['metrics'][house])
        pairs = [(statistics.mean(a.score for a, _ in grouped[seed]), statistics.mean(b.score for _, b in grouped[seed]),
                  any(a.drawn for a, _ in grouped[seed]), any(b.drawn for _, b in grouped[seed])) for seed in sorted(seeds)]
        compared = match_score.compare(pairs, 20261128)
        difference = f'{compared.difference:+.3f} [{compared.low:+.3f},{compared.high:+.3f}]'
        line(variant, arm, rows, interval([pair[0] for pair in pairs], 20261128), difference, startup)
        print(f'v{variant} startup (house: Soldier/Trooper price,view,speed_raw,range): ' + '; '.join(
            house + ':' + '/'.join(','.join(str(startup[house][name][field]) for field in DATA)
                                   for name in ('soldier', 'trooper')) for house in HOUSES))
    print(f'Baseline infantry losses (including free escapees): intended shot={causes[0]}, splash={causes[1]}, crushed={causes[2]}; '
          f'other/unclassified={other_deaths}; crushing strict largest cause={int(crushing_main)}. Zero attempts/effects never qualify an arm.')
    print('Identity: ' + '; '.join(f'{field}={value}' for field, value in zip(('difficulty',) + IDENTITY, identities)))
    print(f'Retained baseline failed attempts={baseline["failures"]}; raw per-house startup/effects remain in infantry-balance*.csv[.gz].')


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--baseline', required=True, type=Path)
parser.add_argument('--candidate', action='append', default=[], metavar='VARIANT=DIR')
parser.add_argument('--seeds', nargs='+', type=int, default=list(range(9461, 9485)))
parser.add_argument('--map', default='air-1v3')
parser.add_argument('--game-options', type=Path, help='Exact frozen common INI used by every arm; omitted keys use the current Air city defaults')
if __name__ == '__main__':
    try:
        report(parser.parse_args())
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f'INCOMPLETE/INVALID infantry evidence: {error}\n')
