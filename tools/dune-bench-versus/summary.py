"""Complete-block points and honest accounting for portable versus results."""
from collections import defaultdict
import math


def counts():
    return dict(games=0, wins=0, losses=0, draws=0, time_limits=0, forfeits=0, points=0)


def add(stats, row, side):
    stats['games'] += 1
    stats['points'] += side['points']
    stats['wins'] += side['points'] == 1
    stats['losses'] += side['points'] == 0
    stats['time_limits'] += row['outcome'] == 'time_limit'
    stats['draws'] += side['points'] == .5 and row['outcome'] != 'time_limit'
    stats['forfeits'] += row['execution_status'] == 'forfeit'


def estimate(stats, available, blocks):
    rate = stats['points'] / stats['games'] if available else None
    radius = math.sqrt(math.log(40) / (2 * blocks)) if available else None
    return dict(stats, points_rate=rate,
                interval_95=[max(0, rate - radius), min(1, rate + radius)] if available else None)


def summarize(results, manifest, common, block_selector, stratum_id, stratum_setup):
    cells = {cell['id']: cell for cell in manifest['cells']}
    setups = {stratum_id(cell): stratum_setup(cell) for cell in manifest['cells']}
    systems, scopes, seen, accounting = {}, {}, set(), {}
    for result in results:
        game = result['seats'][0]['game']
        scope = common.object_digest(dict(suite=result['suite'], game=game, timing=manifest['timing']))
        axis = scopes.setdefault(scope, dict(game=game, pairs={}))
        ids = {}
        for seat in result['seats']:
            harness = seat['harness']
            identity = common.object_digest(harness)
            ids[seat['side']] = identity
            systems[identity] = dict(engine=harness['engine'], model_id=harness['model_id'],
                                     harness_name=harness['name'], harness_version=harness['version'],
                                     configuration_sha256=harness['configuration_sha256'])
            accounting.setdefault(identity, dict(calls=[], api=[], cash=[], void_attempts=0))
        pair = tuple(sorted(ids.values()))
        groups = axis['pairs'].setdefault(pair, {key: [] for key in setups})
        for row in result['matches']:
            if row['match_id'] in seen:
                raise ValueError('Overlapping native match ID in versus summary')
            seen.add(row['match_id'])
            groups[stratum_id(cells[row['cell_id']])].append(dict(
                game_id=row['match_id'], match_id=row['match_id'], execution_status=row['execution_status'],
                run=dict(seed=row['block_id']), public=row,
                seats=[dict(identity=ids[side['side']], house=side['house'], start_slot=side['start_slot'])
                       for side in row['sides']]))
        attempts = [attempt for row in result['matches'] for attempt in row['attempts']]
        attempts.extend(attempt for pending in result['pending_attempts'] for attempt in pending['attempts'])
        for attempt in attempts:
            rows = attempt.get('accounting')
            by_side = {row['side']: row for row in rows} if rows is not None else {}
            for side, identity in ids.items():
                ledger = accounting[identity]
                record = by_side.get(side, {})
                ledger['calls'].append(record.get('calls'))
                ledger['api'].append(record.get('cost_usd'))
                ledger['cash'].append(record.get('cash_cost_usd'))
                ledger['void_attempts'] += attempt['classification'] == 'void'
    strata, pairings, matrix, models = [], [], [], []
    assignments = ('h0-s0', 'h0-s1', 'h1-s0', 'h1-s1')
    for scope, axis in sorted(scopes.items()):
        active = {identity for pair in axis['pairs'] if pair[0] != pair[1] for identity in pair}
        covered = {frozenset(pair) for pair in axis['pairs'] if pair[0] != pair[1]}
        expected = {frozenset((a, b)) for a in active for b in active if a != b}
        pair_rows = []
        model_stats = {identity: {key: counts() for key in setups} for identity in active}
        for pair, groups in sorted(axis['pairs'].items()):
            mirror = pair[0] == pair[1]
            summaries = []
            for key, records in sorted(groups.items()):
                # The landed selector receives the physical block ID, not a made-up
                # game seed: it is the hash of the complete map/game-seed/setup.
                selected, blocks, repeats = block_selector(records, pair, assignments)
                observed = {identity: counts() for identity in pair}
                scored = {identity: counts() for identity in pair}
                for record in records:
                    row = record['public']
                    for seat, side in zip(record['seats'], row['sides']):
                        add(observed[seat['identity']], row, side)
                        if record['game_id'] in selected:
                            add(scored[seat['identity']], row, side)
                native_known = all(axis['game'].get(name) for name in ('source_sha', 'binary_sha256', 'data_sha256'))
                available = not mirror and native_known and len(selected) >= manifest['summary_minimum_games_per_pairing'] and len(blocks) >= 5
                summary = dict(scope=scope, competitors=list(pair), stratum=key, setup=setups[key],
                    mirror_control=mirror, observed_games=len(records), scored_games=len(selected),
                    pending_games=len(records) - len(selected) - repeats, excluded_repeated_cells=repeats,
                    complete_blocks=[dict(block_id=block['seed'], cells=block['cells']) for block in blocks],
                    summary_available=available, observed=observed,
                    sides={identity: estimate(stats, available, len(blocks)) for identity, stats in scored.items()})
                strata.append(summary)
                summaries.append(summary)
                if not mirror:
                    for identity, stats in scored.items():
                        for field, value in stats.items():
                            model_stats[identity][key][field] += value
            available = bool(summaries) and all(row['summary_available'] for row in summaries)
            scores = {identity: (sum(row['sides'][identity]['points_rate'] for row in summaries) / len(summaries)
                                 if available else None) for identity in pair}
            combined = dict(scope=scope, competitors=list(pair), mirror_control=mirror,
                            summary_available=available, points_rates=scores,
                            scored_games=sum(row['scored_games'] for row in summaries))
            pairings.append(combined)
            pair_rows.append(combined)
            if not mirror:
                for identity in pair:
                    matrix.append(dict(scope=scope, model=identity, opponent=next(other for other in pair if other != identity),
                                       points_rate=scores[identity], summary_available=available))
        complete = bool(active) and covered == expected and all(row['summary_available'] for row in pair_rows if not row['mirror_control'])
        for identity in sorted(active):
            rates = [stats['points'] / stats['games'] for stats in model_stats[identity].values()] if complete else []
            models.append(dict(scope=scope, model=identity, points_rate=sum(rates) / len(rates) if complete else None,
                               summary_available=complete, by_stratum=model_stats[identity]))
    costs = {}
    for identity, ledger in accounting.items():
        total = lambda values: common.money(values) if all(value is not None for value in values) else None
        costs[identity] = dict(calls=sum(ledger['calls']) if all(value is not None for value in ledger['calls']) else None,
                               cost_usd=total(ledger['api']), cash_cost_usd=total(ledger['cash']),
                               void_attempts=ledger['void_attempts'])
    return dict(method='Complete same-map/game-seed house/slot blocks; equal-weight strata; model totals within each stratum.',
        minimum_games_per_pairing_per_stratum=manifest['summary_minimum_games_per_pairing'], minimum_complete_blocks=5,
        interpretation='Exploratory points, never a ranking from four games; time limits are separate from draws. Intervals assume independent blocks.',
        systems=systems, matches=len(seen),
        strata=strata, pairings=pairings, model_matrix=matrix, model_summary=models, accounting=costs)
