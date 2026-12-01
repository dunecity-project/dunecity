#!/usr/bin/env python3
"""StrikeStaging study: the adaptive strike against three controls (docs/handover/2026-11-29-strike-staging.md).

    strike-staging-report.py --results DIR [DIR ...] [--output report.md]

Reads vanilla-match.py results: 4-seat FFA games, one candidate label (default@air-dev-strike-staging-on,
Stefan's Air dev switches with StrikeStaging at its defaults) against three default@air-dev-strike-staging-off
controls, rotated over the four seats per seed. Score: the candidate's placement score (match_score.score_game)
minus the mean of its three controls' in the same game, averaged per seed over the rotations; the 95%
interval bootstraps the seed means (10,000 rounds, seed 20261128). Per arm and map also: the mean
whole-army wave value as a share of the military value limit (waves_launched, wave_limit_bps), enemy
structures destroyed, own losses (loss_value), staged strikes by release rule, strikes scored and the
share of them that succeeded, the mean strike size the houses ended on, and activation (house-games
with a hold / with a strike of at least its size). Every games.csv row must carry one probe_hash.
"""
import argparse
import collections
import csv
import random
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import match_score  # noqa: E402

CONTROL = 'default@air-dev-strike-staging-off'
GAME = ('tag', 'difficulty', 'map', 'seed', 'sides')


def table(directory, name):
    path = Path(directory) / name
    if not path.exists():
        return []
    with path.open(newline='') as handle:
        return list(csv.DictReader(handle))


def num(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def bootstrap(values, seed=20261128, rounds=10000):
    rng = random.Random(seed)
    means = sorted(statistics.mean(rng.choices(values, k=len(values))) for _ in range(rounds))
    return means[int(0.025 * rounds)], means[int(0.975 * rounds) - 1]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--results', nargs='+', required=True)
    parser.add_argument('--output')
    args = parser.parse_args()
    games, houses, hashes = {}, collections.defaultdict(list), set()
    for directory in args.results:
        for row in table(directory, 'games.csv'):
            if row.get('error'):
                continue
            games[tuple(row[k] for k in GAME)] = row
            hashes.add(row.get('probe_hash', ''))
        for row in table(directory, 'houses.csv'):
            houses[tuple(row[k] for k in GAME)].append(row)
    if len(hashes) != 1:
        raise SystemExit(f'Every row needs one identical probe_hash; found {sorted(hashes)}')
    seeds = collections.defaultdict(list)            # (candidate, map) -> {seed: [differences]}
    per_seed = collections.defaultdict(lambda: collections.defaultdict(list))
    stats = collections.defaultdict(lambda: collections.defaultdict(float))
    for key, rows in houses.items():
        if key not in games or len(rows) != 4:
            continue
        labels = {row['label'] for row in rows}
        candidates = labels - {CONTROL}
        if len(candidates) != 1 or sum(row['label'] == CONTROL for row in rows) != 3:
            continue
        candidate = candidates.pop()
        eliminated = {row['house']: num(row['eliminated_s']) for row in rows if row['eliminated_s'] not in ('', '-1')}
        placing = match_score.score_game([row['house'] for row in rows], eliminated)
        mine = next(placing[row['house']].score for row in rows if row['label'] == candidate)
        theirs = statistics.mean(placing[row['house']].score for row in rows if row['label'] == CONTROL)
        game_map, seed = key[2], key[3]
        per_seed[(candidate, game_map)][seed].append(mine - theirs)
        for row in rows:
            arm = candidate if row['label'] == candidate else CONTROL
            s = stats[(candidate, game_map, arm)]
            s['house_games'] += 1
            s['waves'] += num(row.get('waves_launched'))
            s['wave_bps'] += num(row.get('wave_limit_bps'))
            s['structures_destroyed'] += num(row.get('structures_destroyed'))
            s['loss_value'] += num(row.get('loss_value'))
            s['kill_value'] += num(row.get('kill_value'))
            for field in ('strike_holds', 'strike_threshold', 'strike_caps', 'strike_timeouts', 'strikes_scored',
                          'strike_successes', 'strike_size'):
                s[field] += num(row.get(field))
            s['held'] += num(row.get('strike_holds')) > 0
            s['met'] += num(row.get('strike_threshold')) > 0
    out = ['# StrikeStaging study', '',
           f'probe_hash {hashes.pop()}; control {CONTROL}; score = candidate placement minus the mean of its three '
           'controls, per-seed mean over rotations, 95% bootstrap of the seed means (10,000, seed 20261128).', '',
           '| candidate | map | seeds | games | score delta | 95% CI | verdict |', '|---|---|---:|---:|---:|---|---|']
    for (candidate, game_map), by_seed in sorted(per_seed.items()):
        means = [statistics.mean(v) for v in by_seed.values()]
        low, high = bootstrap(means)
        verdict = 'beats' if low > 0 else 'loses to' if high < 0 else 'level with'
        out.append(f'| {candidate} | {game_map} | {len(means)} | {sum(len(v) for v in by_seed.values())} | '
                   f'{statistics.mean(means):+.3f} | [{low:+.3f}, {high:+.3f}] | {verdict} |')
    out += ['', '| candidate | map | arm | house-games | waves/house-game | mean wave % of limit | structures destroyed '
            '| loss value | kill value | holds>0 | strike >= size | strikes: threshold/cap/timeout | scored | succeeded '
            '| final size |',
            '|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---|---:|---:|---:|']
    for (candidate, game_map, arm), s in sorted(stats.items()):
        n = s['house_games']
        share = s['wave_bps'] / s['waves'] / 100 if s['waves'] else 0.0
        out.append(f"| {candidate} | {game_map} | {'candidate' if arm == candidate else 'control'} | {n:.0f} | "
                   f"{s['waves'] / n:.2f} | {share:.1f} | {s['structures_destroyed'] / n:.1f} | {s['loss_value'] / n:.0f} | "
                   f"{s['kill_value'] / n:.0f} | {s['held'] / n:.0%} | {s['met'] / n:.0%} | "
                   f"{s['strike_threshold']:.0f}/{s['strike_caps']:.0f}/{s['strike_timeouts']:.0f} | "
                   f"{s['strikes_scored']:.0f} | "
                   f"{(s['strike_successes'] / s['strikes_scored'] if s['strikes_scored'] else 0.0):.0%} | "
                   f"{s['strike_size'] / n:.0f} |")
    text = '\n'.join(out) + '\n'
    if args.output:
        Path(args.output).write_text(text)
    print(text)


if __name__ == '__main__':
    main()
