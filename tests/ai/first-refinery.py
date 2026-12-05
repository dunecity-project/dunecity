#!/usr/bin/env python3
"""First-income rescue and ordinary-game digest controls, without an agent seat."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import nullcontext
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

CYCLES_PER_MINUTE = 3750
MAPS = {
    'face': ROOT / 'data/maps/multiplayer/2P - 64x64 - Face Off.ini',
    'twin': ROOT / 'data/maps/singleplayer/2P - 64x64 - Twin Fists.ini',
    'duality': ROOT / 'data/maps/singleplayer/2P - 64x64 - Duality.ini',
    'north-south': ROOT / 'data/maps/singleplayer/2P - 64x64 - North vs. South.ini',
    'canyon': ROOT / 'data/maps/singleplayer/2P - 32x128 - Canyon.ini',
    'cliffs': ROOT / 'data/maps/multiplayer/2P - 64x32 - Cliffs Of Rene.ini',
    'broken-mountains': ROOT / 'data/maps/multiplayer/2P - 64x64 - Broken Mountains.ini',
    'sanctuarys': ROOT / 'data/maps/multiplayer/2P - 64x64 - Sanctuarys.ini',
}
SIGNATURE_STARTS = {
    'cliffs': ('3:6', '59:6'),
    'broken-mountains': ('50:12',),
    'sanctuarys': ('39:6', '22:55'),
}


def fields(line):
    return dict(re.findall(r'(\w+)=([^\s]+)', line))


def read_result(directory, expected_houses=2):
    lines = (directory / 'run.log').read_text(errors='replace').splitlines()
    houses, first, income, census, configs = {}, {}, {}, {}, {}
    digests, sites, openings, audits, result = [], [], {}, {}, None
    for line in lines:
        row = fields(line)
        if 'SCENARIO_HOUSE:' in line:
            houses[int(row['house'])] = row
        elif 'FIRST_REFINERY_COMPLETE:' in line:
            first[int(row['house'])] = {k: int(v) for k, v in row.items()}
        elif 'FIRST_REFINERY_INCOME:' in line:
            income.setdefault(int(row['house']), {})[int(row['cycle'])] = int(row['income'])
        elif 'FIRST_REFINERY_CENSUS:' in line:
            census[int(row['house'])] = {k: int(v) for k, v in row.items()}
        elif 'FIRST_REFINERY_SITE:' in line:
            sites.append({k: int(v) for k, v in row.items()})
        elif 'FIRST_REFINERY_OPENING:' in line:
            openings.setdefault(int(row['house']), []).append({k: int(v) for k, v in row.items()})
        elif 'FIRST_REFINERY_BRIDGE_AUDIT:' in line:
            audits[int(row['house'])] = {k: int(v) for k, v in row.items()}
        elif 'SCENARIO_AI_CONFIG:' in line:
            configs[int(row['house'])] = row['config_hash']
        elif 'PROBE_DIGEST:' in line:
            digests.append((int(row['cycle']), row['digest']))
        elif 'SCENARIO_RESULT:' in line:
            result = row
    assert result and digests and houses and (expected_houses is None or len(houses) == expected_houses), f'Incomplete native result: {directory}'
    activations, placements, rejections = {}, [], []
    for path in (directory / 'profile/ai-decisions').glob('*/events.jsonl'):
        with path.open() as stream:
            for line in stream:
                event = json.loads(line)
                if event['event'] == 'first_refinery_bridge':
                    activations.setdefault(event['house'], []).append(dict(cycle=event['cycle'], **event['data']))
                elif event['event'] == 'placement_result' and event['data'].get('item') in (10, 14, 15):
                    placements.append(dict(cycle=event['cycle'], house=event['house'], **event['data']))
                elif event['event'] == 'construction_rejected':
                    rejections.append(dict(cycle=event['cycle'], house=event['house'], **event['data']))
    return dict(directory=str(directory), houses=houses, first=first, income=income, census=census,
                sites=sites, configs=configs, digests=digests, result=result,
                openings=openings, audits=audits,
                activations=activations, placements=placements, rejections=rejections)

def assert_switches(game, bridge, mcv, targets=None):
    """Check effective runtime switches, including explicit-OFF untargeted bots."""
    selected = set(game['configs']) if targets is None else set(targets)
    assert game['configs'] and selected <= game['configs'].keys(), 'Missing targeted QuantBot configuration'
    for house in game['configs']:
        initial = next(row for row in game['openings'][house] if row['cycle'] == 0)
        expected = (bridge, mcv) if house in selected else (0, 0)
        assert (initial['bridge'], initial['mcv']) == expected, f'Wrong opening switches for house {house}: {initial}'


def retained_metrics(game):
    """Put acceptance evidence in the durable CTest log as well as node-local JSON."""
    winner = int(game['result']['winner_team'])
    houses = {}
    for house, row in game['houses'].items():
        first = game['first'].get(house)
        initial = next(sample for sample in game['openings'][house] if sample['cycle'] == 0)
        houses[house] = dict(
            start=row['start'],
            opening_switches=dict(bridge=initial['bridge'], mcv=initial['mcv']),
            refinery_seconds=None if first is None else first['cycle'] * 0.016,
            foundation_degrades=None if first is None else first['foundation_degrades'],
            income4=game['income'].get(house, {}).get(4 * CYCLES_PER_MINUTE),
            income10=game['income'].get(house, {}).get(10 * CYCLES_PER_MINUTE),
            result='time_limit' if winner == 0 else 'won' if winner == int(row['team']) else 'lost',
            end_seconds=float(game['result']['end_s']),
            army_end=int(row['army_value']),
            activations=len(game['activations'].get(house, [])))
    chain = hashlib.sha256(json.dumps(game['digests'], separators=(',', ':')).encode()).hexdigest()
    return dict(houses=houses, digest_chain_sha256=chain)


def signature_outcomes(off, on, targets):
    """Discovery, not an assertion that every ordinary signature is rescued."""
    outcomes = []
    metrics_off, metrics_on = retained_metrics(off), retained_metrics(on)
    for house, row in off['houses'].items():
        first = on['first'].get(house)
        income = on['income'].get(house, {})
        active = on['activations'].get(house, [])
        rejected = [r for r in on['rejections']
                    if r['house'] == house and r.get('reason') == 'foundation_incomplete']
        baseline = (house not in off['first']
                    and off['income'].get(house, {}).get(4 * CYCLES_PER_MINUTE) == 0
                    and off['income'].get(house, {}).get(10 * CYCLES_PER_MINUTE) == 0)
        reasons = []
        if not baseline:
            reasons.append('OFF_did_not_reproduce_zero_income_stall')
        if not active:
            reasons.append('zero_bridge_activations')
        if first is None:
            reasons.append('no_first_refinery')
        elif first['cycle'] > 4 * CYCLES_PER_MINUTE:
            reasons.append('first_refinery_after_minute_four')
        if first is not None and first['foundation_degrades']:
            reasons.append('refinery_foundation_degrades')
        if rejected:
            reasons.append('foundation_incomplete_rejection')
        for minute in (4, 10):
            value = income.get(minute * CYCLES_PER_MINUTE)
            if value is None or value <= 0:
                reasons.append(f'income{minute}_unobserved' if value is None else f'no_income{minute}')
        sites = [s for s in on['sites'] if s['house'] == house]
        eligible = [s for s in sites if s['access'] and not s['reserved'] and s['safe']]
        site_counts = dict(shore=len(sites), safe_access_unreserved=len(eligible),
                           visible_safe_access_unreserved=sum(s['visible'] for s in eligible),
                           in_range_visible_safe_access_unreserved=sum(
                               s['visible'] and s['in_range'] for s in eligible))
        if sites and not eligible:
            reasons.append('census_has_no_safe_access_unreserved_shore_site')
        elif eligible and not site_counts['visible_safe_access_unreserved']:
            reasons.append('census_safe_shore_sites_not_visible')
        outcomes.append(dict(
            house=house, start=row['start'], targeted=house in targets,
            outcome='rescued' if not reasons else 'not-rescued', reasons=reasons,
            off=metrics_off['houses'][house], on=metrics_on['houses'][house],
            bridge_events=active, census_off=off['census'].get(house),
            census_on=on['census'].get(house), site_counts_on=site_counts,
            bridge_audit=on['audits'].get(house), openings_off=off['openings'].get(house),
            openings_on=on['openings'].get(house), foundation_rejections=rejected,
            foundation_placements=[p for p in on['placements'] if p['house'] == house]))
    return outcomes



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--cases', choices=('rescue', 'controls', 'signatures'), required=True)
    parser.add_argument('--maps', nargs='+', choices=(*MAPS, 'ready'),
                        help='Run only these maps from the selected acceptance group')
    parser.add_argument('--prebuilt-probe', type=Path)
    args = parser.parse_args()
    require_free_space()
    args.results.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix='run-', dir=args.results))
    style = 'first-refinery-bridge'
    probe = args.prebuilt_probe
    if probe is None:
        prepare = run / 'prepare'
        subprocess.run([sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                        '--build-dir', str(args.build_dir), '--output-dir', str(prepare),
                        '--build-only', '--headless-assets'], check=True)
        probe = (prepare / 'balance-probe.app/Contents/MacOS/balance-probe' if sys.platform == 'darwin'
                 else Path((prepare / 'balance-probe-path.txt').read_text().strip()))
    probe = probe.resolve()

    def play(case, arm, targets=()):
        map_name, difficulty, reverse = case
        label = f'{map_name}-{difficulty}-' + ('reverse' if reverse else 'normal') + '-' + arm
        directory = scratch / label
        order = ('atreides', 'harkonnen') if reverse else ('harkonnen', 'atreides')
        roster = ','.join(f'{house}:{i + 1}:qBot{difficulty.title()}' for i, house in enumerate(order))
        command = [sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
                   '--build-dir', str(args.build_dir), '--prebuilt-probe', str(probe),
                   '--output-dir', str(directory), '--headless-assets', '--scenario',
                   '--scenario-sides', roster, '--local-spectator', '--house', 'harkonnen',
                   '--seed', '42', '--minutes', '30' if map_name == 'duality' or args.cases in ('rescue', 'signatures') else '10',
                   '--concrete-required']
        if map_name == 'ready':
            command += ['--skirmish', 'size=64,base=medium,army=0,city=0,seed=7301,tech=9,credits=3000,symmetric=1']
        else:
            command += ['--custom-map', str(MAPS[map_name])]
        env = {key: value for key, value in os.environ.items() if not key.startswith('AGENT_SEAT_')}
        for key in ('BALANCE_HOUSE_STYLES', 'BALANCE_SCENARIO_STYLE', 'BALANCE_GENOME_PHASE_DIR',
                    'BALANCE_GAME_OPTIONS', 'BALANCE_FIRST_OPENING_REPLAY', 'BALANCE_HELPER_STYLE',
                    'DUNECITY_QUANTBOT_OVERLAY'):
            env.pop(key, None)
        env['BALANCE_FIRST_REFINERY_OBSERVER'] = '1'
        # Apply OFF globally first; a targeted ON house must not enable its peers.
        env['BALANCE_SCENARIO_STYLE'] = 'first-opening-off'
        if targets:
            env['BALANCE_HOUSE_STYLES'] = ','.join(f'{house}={style}' for house in targets)
        with (scratch / (label + '.log')).open('w') as log:
            subprocess.run(command, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
        row = read_result(directory)
        assert_switches(row, 1, 0, targets)
        row.update(case=case, arm=arm, targets=targets)
        return row

    def compare(case):
        off = play(case, 'off')
        south = next((h for h, row in off['houses'].items() if row['start'] == '31:46'), None)
        north_start = {'face': '38:18', 'twin': '31:18'}.get(case[0])
        targets = (tuple(h for h, row in off['houses'].items()
                         if row['start'] in SIGNATURE_STARTS[case[0]]) if args.cases == 'signatures' else
                   (south,) if args.cases == 'rescue' else
                   (next(h for h, row in off['houses'].items() if row['start'] == north_start),)
                   if north_start and case[1] != 'medium' else tuple(off['houses']))
        on = play(case, 'on', targets)
        assert off['configs'].keys() == on['configs'].keys(), 'Occupied QuantBot houses changed'
        assert all(off['configs'][h] == on['configs'][h] for h in off['configs'] if h not in targets), 'Untargeted house configuration changed'
        assert set(on['activations']) <= set(targets), 'Untargeted house activated the bridge'
        if args.cases == 'signatures':
            outcomes = signature_outcomes(off, on, targets)
            proof = dict(case=case, verdict='audit-complete', outcomes=outcomes,
                         off=retained_metrics(off), on=retained_metrics(on),
                         configs_off=off['configs'], configs_on=on['configs'],
                         checkpoints=len(off['digests']))
            # Persist negatives too, before any positive/configuration assertion.
            (run / ('-'.join(map(str, case)) + '-proof.json')).write_text(
                json.dumps(proof, separators=(',', ':')) + '\n')
            print('FIRST_REFINERY_CASE:', json.dumps(proof, separators=(',', ':')), flush=True)
            assert {off['houses'][h]['start'] for h in targets} == set(SIGNATURE_STARTS[case[0]])
            assert not off['activations'], 'OFF bridge unexpectedly activated'
            for house in targets:
                assert off['configs'][house] != on['configs'][house], 'ON switch was not loaded'
            for game in (off, on):
                for opening in game['openings'].values():
                    initial = next((r for r in opening if r['cycle'] == 0), None)
                    if initial:
                        assert initial['credits'] == 1500 and initial['tech'] == 8 and initial['city_mode'] == 0
                finish_game(scratch, Path(game['directory']), failed=False)
            return proof
        for house in targets:
            assert off['configs'][house] != on['configs'][house], 'ON switch was not loaded'
        if args.cases == 'rescue':
            assert south is not None
            assert south not in off['first'] and not off['activations'], 'OFF no longer reproduces the opening stall'
            assert off['income'][south][4 * CYCLES_PER_MINUTE] == 0
            assert off['income'][south][10 * CYCLES_PER_MINUTE] == 0
            assert on['activations'].get(south), 'Rescue never acted'
            assert on['first'][south]['cycle'] <= 4 * CYCLES_PER_MINUTE, 'No first refinery by minute four'
            assert on['first'][south]['foundation_degrades'] == 0, 'Refinery was not fully founded'
            assert on['income'][south][4 * CYCLES_PER_MINUTE] > 0, 'No income by minute four'
            assert on['income'][south][10 * CYCLES_PER_MINUTE] > 0, 'No income by minute ten'
            assert not [r for r in on['rejections'] if r['house'] == south and r.get('reason') == 'foundation_incomplete']
            verdict = 'rescued'
        elif off['digests'] == on['digests']:
            assert not on['activations'], 'Unexpected activation in an unchanged ordinary game'
            verdict = 'byte-identical'
        else:
            # A control map may share the same defect, but unrelated drift is a failure.
            assert on['activations'], 'Ordinary game drifted without a first-income rescue'
            for house in on['activations']:
                assert house not in off['first'] and off['income'][house][4 * CYCLES_PER_MINUTE] == 0
                assert on['first'][house]['cycle'] <= 4 * CYCLES_PER_MINUTE
                assert on['first'][house]['foundation_degrades'] == 0
                assert on['income'][house][4 * CYCLES_PER_MINUTE] > 0
            verdict = 'same-defect-rescued'
        proof = dict(case=case, verdict=verdict, off=off, on=on,
                     digest_checkpoints=len(off['digests']))
        (run / ('-'.join(map(str, case)) + '-proof.json')).write_text(json.dumps(proof, indent=2) + '\n')
        print('FIRST_REFINERY_CASE:', json.dumps(dict(
              case=case, verdict=verdict, off=retained_metrics(off), on=retained_metrics(on),
              bridges=on['activations'], census=off['census'],
              checkpoints=len(off['digests']))), flush=True)
        return proof

    if args.cases == 'signatures':
        cases = [(m, d, r) for m in SIGNATURE_STARTS for d in ('hard', 'brutal') for r in (False, True)]
    elif args.cases == 'rescue':
        cases = [(m, d, r) for m in ('face', 'twin') for d in ('hard', 'brutal') for r in (False, True)]
    else:
        cases = [(m, d, r) for m in ('face', 'twin') for d in ('medium', 'hard', 'brutal') for r in (False, True)]
        cases += [('duality', d, r) for d in ('hard', 'brutal') for r in (False, True)]
        cases += [(m, 'hard', r) for m in ('north-south', 'canyon') for r in (False, True)]
        cases += [('ready', d, r) for d in ('hard', 'brutal') for r in (False, True)]
    if args.maps:
        cases = [case for case in cases if case[0] in args.maps]
        if not cases:
            parser.error('Selected maps have no cases in this acceptance group.')
    with (scratch_dir('first-refinery-signatures') if args.cases == 'signatures' else nullcontext(run)) as scratch:
        with ThreadPoolExecutor(max_workers=2) as pool:
            proofs = list(pool.map(compare, cases))
    report = dict(cases=args.cases, probe=str(probe),
                  probe_sha256=hashlib.sha256(probe.read_bytes()).hexdigest(), comparisons=proofs)
    if args.cases == 'signatures':
        report.update(verdict='audit-complete-not-universal-rescue-proof',
                      settings=dict(seed=42, minutes=30, concrete=True, fog=False,
                                    credits='authored1500', tech='authored8',
                                    detached_spectator=True, agent_seat='none'),
                      maps={m: dict(path=str(MAPS[m]), sha256=hashlib.sha256(MAPS[m].read_bytes()).hexdigest())
                            for m in {case[0] for case in cases}})
    (run / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'FIRST_REFINERY_PASS: cases={len(proofs)} report={run / "report.json"}', flush=True)


if __name__ == '__main__':
    main()
