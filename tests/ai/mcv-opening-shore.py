#!/usr/bin/env python3
"""Focused native first-MCV shore, applicability and expansion assertions.

Stefan's acceptance rule: "building placement algorithm look at current logs and save 'place by sand' - refineries don't need road between them and the sand - save space place BY THE FUCKING SAND".

The fixtures crop unchanged natural terrain from the bundled community Big
Border map. Only starting scenario inputs differ: MCV/yard positions, a fixed
starting grant, removal of spice for the tax-only map, and an authored enemy
battery for the no-safe-site map. The native unavailable-content case disables
that house's refinery ObjectData before its first AI action. No runtime income,
finished material, passing refinery, production-rule bypass or road removal is
injected. The auto-road case is explicitly a manual negative engine control;
every positive opening and the deployment negatives run the ordinary game/AI.
"""

import argparse
import configparser
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'data/maps/multiplayer/4P - 448x448 - Big Border.ini'
OPTIONS = ROOT / 'tests/ai/maps/air-1v3-game-options.ini'
SIZE = 96
CROP_X, CROP_Y = 80, 175
START = (48, 48)
TRAP = (92, 25)
ROAD = (48, 70)
CASES = (
    ('spice-easy', 'spice', 'easy'),
    ('spice-medium', 'spice', 'medium'),
    ('spice-hard', 'spice', 'hard'),
    ('spice-brutal', 'spice', 'brutal'),
    ('tax-only', 'tax-only', 'hard'),
    ('tax-under-fire', 'tax-under-fire', 'hard'),
    ('refinery-unavailable', 'refinery-unavailable', 'hard'),
    ('expansion', 'expansion', 'hard'),
    ('auto-road', 'auto-road', 'hard'),
    ('no-safe-shore', 'no-safe-shore', 'hard'),
)


def source_terrain():
    source = configparser.RawConfigParser(interpolation=None, strict=False)
    source.read(SOURCE, encoding='utf-8')
    rows = [source['MAP'][f'{y:03d}'][CROP_X:CROP_X + SIZE]
            for y in range(CROP_Y, CROP_Y + SIZE)]
    if len(rows) != SIZE or any(len(row) != SIZE for row in rows):
        raise RuntimeError('Bundled Big Border natural terrain no longer contains the pinned crop')
    return rows


def position(at):
    return at[1] * SIZE + at[0]


def write_scenario(path, terrain, case):
    rows = list(terrain)
    if case in ('tax-only', 'tax-under-fire'):
        # A genuinely spiceless city start, not a temporarily stale AI spice total.
        rows = [''.join('-' if char in '~+gGrRbBlLiIwWxXOQ' else char for char in row)
                for row in rows]
    start = TRAP if case == 'auto-road' else (54, 48) if case == 'expansion' else START
    if any(rows[start[1] + dy][start[0] + dx] != '%' for dy in range(2) for dx in range(2)):
        raise RuntimeError(f'{case}: the pinned starting MCV is no longer on natural rock')
    config = configparser.RawConfigParser(interpolation=None)
    config.optionxform = str
    config['BASIC'] = {
        'Version': '2', 'MapVersion': '3', 'License': 'CC-BY-SA',
        'Name': f'MCV opening shore: {case} (natural Big Border crop)',
        'Mod': 'dunecity', 'TechLevel': '8', 'WinFlags': '3', 'LoseFlags': '1',
    }
    config['MAP'] = {'SizeX': str(SIZE), 'SizeY': str(SIZE),
                     **{f'{y:03d}': row for y, row in enumerate(rows)}}
    config['Harkonnen'] = {'Credits': '12000', 'Brain': 'Team1'}
    config['Atreides'] = {'Credits': '0', 'Brain': 'Team2'}
    # The registered enemy HumanPlayer never issues an order. Its real MCV keeps
    # the match alive, without modifying victory rules or pausing other houses.
    enemy = (SIZE - 1, SIZE - 1)
    config['UNITS'] = {
        'ID001': f'Harkonnen,MCV,256,{position(start)},64,Area Guard',
        'ID002': f'Atreides,MCV,256,{position(enemy)},64,Area Guard',
    }
    if case == 'tax-under-fire':
        config['UNITS']['ID003'] = f'Atreides,Tank,256,{position((START[0] + 4, START[1]))},64,Area Guard'
    structures = {}
    if case == 'expansion':
        structures['ID001'] = f'Harkonnen,Const Yard,256,{position(START)}'
    if case == 'no-safe-shore':
        # Real, map-authored enemy Rocket Turrets on natural rock. The five-tile
        # lattice leaves physical refinery footprints between turrets, while its
        # range covers the coast. Keep a large genuinely safe inland start.
        for y in range(0, SIZE, 5):
            for x in range(0, SIZE, 5):
                if (rows[y][x] != '%' or (x, y) == enemy
                        or max(abs(x - START[0]), abs(y - START[1])) <= 18):
                    continue
                structures[f'ID{len(structures) + 1:04d}'] = f'Atreides,R-Turret,256,{position((x, y))}'
    # Loading a normal authored Road exercises preservation; the fixture never
    # clears a road to manufacture a refinery frontage or a passing yard site.
    structures[f'GEN{position(ROAD):010d}'] = 'Atreides,Road'
    config['STRUCTURES'] = structures
    with path.open('w', encoding='utf-8') as handle:
        config.write(handle, space_around_delimiters=False)
    return {'map_sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
            'start': start, 'starting_grant': 12000,
            'enemy_turrets': sum(',R-Turret,' in value for value in structures.values())}


def run_case(args, output, terrain, label, case, difficulty):
    scenario = output / f'{label}.ini'
    manifest = write_scenario(scenario, terrain, case)
    destination = output / label
    command = [
        sys.executable, str(ROOT / 'tests/ai/run-campaign-balance.py'),
        '--build-dir', str(args.build_dir.resolve()), '--output-dir', str(destination),
        '--custom-map', str(scenario), '--mod', 'dunecity', '--house', 'harkonnen',
        '--scenario', '--scenario-sides',
        f'harkonnen:1:qBot{difficulty.capitalize()},atreides:2:HumanPlayer',
        '--partner-difficulty', difficulty, '--game-options', str(OPTIONS),
        '--minutes', '4', '--seed', '486409243', '--wall-timeout', '120',
        '--capture-mib', '256', '--headless-assets',
    ]
    # An inherited diagnostic must never dispatch another probe and masquerade
    # as this case. The canonical runner still supplies all normal game inputs.
    environment = {key: value for key, value in os.environ.items() if not key.startswith('BALANCE_')}
    environment.update(BALANCE_OPENING_SHORE_PROBE='1', BALANCE_OPENING_SHORE_CASE=case)
    with (output / f'{label}-runner.log').open('w', encoding='utf-8') as log:
        subprocess.run(command, cwd=ROOT, env=environment, stdout=log,
                       stderr=subprocess.STDOUT, check=True)
    lines = (destination / 'run.log').read_text(encoding='utf-8', errors='replace').splitlines()
    passed = [line for line in lines if 'MCV_OPENING_SHORE_PASS:' in line]
    results = [line for line in lines if 'CAMPAIGN_BALANCE_RESULT:' in line]
    failures = [line for line in lines if 'MCV_OPENING_SHORE_FAIL:' in line]
    if (failures or len(passed) != 1 or f'case={case} ' not in passed[0]
            or len(results) != 1 or 'probe=mcv_opening_shore ' not in results[0]
            or f'case={case} ' not in results[0] or 'outcome=passed' not in results[0]):
        raise RuntimeError(f'{label}: missing/failed real native acceptance; evidence: {destination / "run.log"}')
    evidence = [line[line.index('MCV_OPENING_SHORE_'):] for line in lines
                if 'MCV_OPENING_SHORE_' in line]
    required = {
        'spice': ('_YARD:', '_PAID:', '_REFINERY:'),
        'tax-only': ('_APPLICABILITY:',),
        'tax-under-fire': ('_FIRE:',),
        'refinery-unavailable': ('_APPLICABILITY:',),
        'expansion': ('_EXPANSION:',),
        'auto-road': ('_AUTOROAD:',),
        'no-safe-shore': ('_SAFETY:',),
    }[case]
    if any(not any(marker in line for line in evidence) for marker in required):
        raise RuntimeError(f'{label}: a required native obligation was not observed')
    for line in evidence:
        print(f'{label}: {line}', flush=True)
    return {'label': label, 'case': case, 'difficulty': difficulty,
            'fixture': manifest, 'command': command, 'evidence': evidence}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-int')
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    # The canonical runner owns native compilation/cache locking and isolated
    # profiles. Repeated invocations must not silently consume old case evidence.
    args.output_dir.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(ROOT / 'tests/performance'))
    from probe_profile import prune_runs
    prune_runs(args.output_dir, 'run-', 2)
    import tempfile
    output = Path(tempfile.mkdtemp(prefix='run-', dir=args.output_dir.resolve()))
    terrain = source_terrain()
    receipt = {'source_map': str(SOURCE.relative_to(ROOT)),
               'source_map_sha256': hashlib.sha256(SOURCE.read_bytes()).hexdigest(),
               'crop': [CROP_X, CROP_Y, SIZE, SIZE], 'cases': [], 'outcome': 'running'}
    receipt_path = output / 'acceptance.json'
    try:
        for label, case, difficulty in CASES:
            receipt['cases'].append(run_case(args, output, terrain, label, case, difficulty))
            receipt_path.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    except BaseException:
        receipt['outcome'] = 'failed'
        receipt_path.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
        print(f'Opening-shore failure evidence: {output}', file=sys.stderr)
        raise
    receipt['outcome'] = 'passed'
    receipt_path.write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    print(f'MCV opening shore: {len(CASES)}/{len(CASES)} native cases passed; {receipt_path}')


if __name__ == '__main__':
    main()
