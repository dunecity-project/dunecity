#!/usr/bin/env python3
"""Read exact native rush-window counters after a game; never controls a player."""
from collections import Counter, defaultdict
import gzip
import json
from pathlib import Path
import re

CYCLES_PER_MINUTE = 3750
NONCOMBAT_CORE = {27, 30, 31, 34, 38, 59}


def fields(line, marker):
    return dict(re.findall(r'([a-z_]+)=([^\s]+)', line.split(marker, 1)[1]))


def read(game_directory, terminal_seconds, *, mode='ordinary', initial_state=None):
    game_directory = Path(game_directory)
    samples = defaultdict(dict)
    audits = defaultdict(dict)
    economy = defaultdict(dict)
    prices = {}
    mode_proof = []
    with (game_directory/'run.log').open(errors='replace') as stream:
        for line in stream:
            if 'SCENARIO_SETUP:' in line:
                mode_proof.append(fields(line, 'SCENARIO_SETUP:'))
            for marker, destination in (('ELIMINATION_SAMPLE:', samples),
                                        ('DUNECITY_AUDIT:', audits),
                                        ('DUNECITY_ECONOMY:', economy)):
                if marker not in line:
                    continue
                row = fields(line, marker)
                cycle, minute, house = int(row['cycle']), int(row['minute']), row['house']
                if cycle == minute*CYCLES_PER_MINUTE:
                    destination[house][minute] = row
                break
            if 'DUNECITY_COMPOSITION:' in line:
                row = fields(line, 'DUNECITY_COMPOSITION:')
                if int(row['slot']) >= 10:
                    continue
                for prefix in ('live', 'queued'):
                    count = int(row[prefix+'_count'])
                    if count:
                        value = int(row[prefix+'_value'])
                        if value % count:
                            raise RuntimeError('A native single-item composition slot has inconsistent value')
                        prices[(row['house'], int(row['item']))] = value//count
    if mode == 'ordinary':
        if not mode_proof or any(row.get('city_sim') != '1' for row in mode_proof):
            raise RuntimeError('The ordinary native DuneCity rules were not proved')
    elif mode == 'scripted-rusher':
        # API execution does not call ScenarioMatch::run or emit SCENARIO_SETUP.
        # Its initial JSON exposes a city object only for an initialized native
        # CitySimulation; require that AND the distinct native script authority.
        if initial_state is None or initial_state['partner']['preset'] != 'scripted-rusher' \
                or initial_state['scripted_rusher']['research_only'] is not True \
                or initial_state['fog'] is not True or 'city' not in initial_state['economy']:
            raise RuntimeError('The native scripted DuneCity/fog/control proof is absent')
        mode_proof = [dict(source='native_api_initial', initialized_city_simulation=True,
                           preset='scripted-rusher', fog=True)]
    else:
        raise ValueError('Choose the actual ordinary or scripted-rusher execution mode')
    if set(samples) != {'0', '1'}:
        raise RuntimeError('Both actual native houses must be measured')
    # The native cycle0 elimination sample proves the literal start. A bot's
    # city audit need not exist before its first update; do not confuse that
    # lifecycle fact with the required, exact later measurement counters.
    for house in ('0', '1'):
        if 0 not in samples[house]:
            raise RuntimeError('Missing actual native cycle0 start for house'+house)
    for minute in (3, 5, 7, 8, 10, 12, 16, 20):
        if minute*60 > terminal_seconds:
            continue
        for house in ('0', '1'):
            if minute not in samples[house] or minute not in audits[house] or minute not in economy[house]:
                raise RuntimeError(f'Missing exact native minute{minute} sample for house{house}')
    births = {}
    first_combat = {}
    attacks = defaultdict(list)
    losses = defaultdict(list)
    unit_items = set(range(27, 48)) | {59}
    interventions = defaultdict(Counter)
    first_structures = defaultdict(dict)
    selected = {'object_built', 'unit_produced', 'unit_lost', 'ground_hunt',
                'duel_opening_raid', 'production_order', 'object_destroyed'}
    for path in sorted((game_directory/'profile/ai-decisions').glob('*/events.jsonl*')):
        opener = gzip.open if path.suffix == '.gz' else open
        with opener(path, 'rt') as stream:
            for line in stream:
                if not any('"'+kind+'"' in line for kind in selected) and '"rush_' not in line:
                    continue
                event = json.loads(line)
                kind = event['event']
                if kind not in selected and not kind.startswith('rush_'):
                    continue
                house, cycle, data = str(event['house']), event['cycle'], event['data']
                if house not in samples:
                    continue
                if kind.startswith('rush_'):
                    interventions[house][kind] += 1
                elif kind in ('unit_produced', 'object_built'):
                    item = int(data['item'])
                    if kind == 'unit_produced':
                        unit_items.add(item)
                    if 'object' in data:
                        births[int(data['object'])] = (house, item)
                    if kind == 'object_built' and item in (9, 12) and item not in first_structures[house]:
                        first_structures[house][item] = dict(cycle=cycle, seconds=cycle*.016, object=data.get('object'))
                    # These are actual completed combat units, not queues, workers,
                    # aircraft transports or an MCV deployment counted as a loss.
                    if 27 <= item <= 47 and item not in NONCOMBAT_CORE:
                        old = first_combat.get(house)
                        if old is None or cycle < old['cycle']:
                            first_combat[house] = dict(cycle=cycle, seconds=cycle*.016,
                                                       item=item, object=data.get('object'),
                                                       completion_receipt=kind)
                elif kind == 'unit_lost':
                    # This callback also fires for an MCV deployment and a
                    # healthy free Carryall departing; it is not a death record.
                    unit_items.add(int(data['item']))
                elif kind == 'object_destroyed' and data['health'] <= 0:
                    losses[house].append((cycle, int(data['item'])))
                elif kind == 'production_order':
                    item = data.get('item')
                    price = data.get('price', data.get('cost'))
                    if item is not None and isinstance(price, (int, float)) and price > 0:
                        prices[(house, int(item))] = price
                elif kind == 'duel_opening_raid':
                    attacks[house].append(dict(kind=kind, cycle=cycle, seconds=cycle*.016,
                                               units=1, object=data['unit'], target=data.get('target'),
                                               target_item=data.get('target_item')))
                elif kind == 'ground_hunt' and data.get('members', 0) > 0 and data.get('value', 0) > 0:
                    attacks[house].append(dict(kind=kind, cycle=cycle, seconds=cycle*.016,
                                               units=data['members'], value=data['value'],
                                               whole_army=bool(data.get('whole_army'))))
    result = {}
    for house in ('0', '1'):
        ordered = sorted(attacks[house], key=lambda row: row['cycle'])
        for attack in ordered:
            if attack['kind'] == 'duel_opening_raid':
                birth = births.get(int(attack['object']))
                if birth is not None and birth[0] == house:
                    attack['item'] = birth[1]
                    attack['value'] = prices.get((house, birth[1]))
        military, turrets, income, survival = {}, {}, {}, {}
        for minute in (3, 5, 7, 8):
            sample, audit = samples[house].get(minute), audits[house].get(minute)
            military[str(minute)] = None if sample is None else int(sample['army_value'])
            turrets[str(minute)] = None if audit is None else dict(gun=int(audit['gun']), rocket=int(audit['rocket']))
        for minute in (5, 10):
            row = economy[house].get(minute)
            previous = economy[house].get(minute-1)
            if row is None:
                income[str(minute)] = None
                continue
            gross = int(row['spice_gross'])+int(row['tax_gross'])
            income[str(minute)] = dict(gross_received=gross, spice_received=int(row['spice_gross']),
                                      tax_received=int(row['tax_gross']),
                                      last_minute_income=None if previous is None else gross-int(previous['spice_gross'])-int(previous['tax_gross']))
        for minute in (8, 12, 16, 20):
            row, audit = samples[house].get(minute), audits[house].get(minute)
            if row is None:
                survival[str(minute)] = None  # Game ended earlier; never fabricate a future sample.
                continue
            kinds = Counter(item for cycle, item in losses[house] if cycle <= minute*CYCLES_PER_MINUTE and item in unit_items)
            survival[str(minute)] = dict(native_house_alive=bool(int(row['alive'])),
                                        construction_yards=int(audit['yards']), structures=int(row['structures']),
                                        base_hp=int(audit['base_hp']), harvesters=int(row['harvesters']),
                                        harvesters_lost=kinds[31]+kinds[59],
                                        other_units_lost=sum(count for item, count in kinds.items() if item not in (31,59)),
                                        structures_lost=sum(1 for cycle, item in losses[house] if cycle <= minute*CYCLES_PER_MINUTE and item not in unit_items),
                                        native_structures_lost=int(audit['structures_lost']))
        result[house] = dict(first_completed_combat=first_combat.get(house),
                             first_attack=ordered[0] if ordered else None,
                             first_main_wave=next((row for row in ordered if row.get('whole_army')), None),
                             first_outpost=first_structures[house].get(9),
                             first_rocket_turret=first_structures[house].get(12),
                             army_value_at_minutes=military, turrets_at_minutes=turrets,
                             income_at_minutes=income, survival_at_minutes=survival,
                             rush_interventions=dict(interventions[house]),
                             initial_native=samples[house][0],
                             attack_observation_censored_seconds=terminal_seconds)
    return dict(houses=result, native_city_mode=mode_proof,
                clock='Exact native cycle=minute*3750; no interpolation',
                time_limit='Ongoing at limit, not a strategic draw or a win',
                income='Cumulative delivered spice+city receipts; last-minute difference when available',
                losses='Native zero-health object_destroyed records; healthy deployments, departing transports and sales are not combat deaths')
