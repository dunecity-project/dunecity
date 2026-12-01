#!/usr/bin/env python3
"""Keep all five original paid low-cash assertions and probe placement purposes."""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, required=True)
parser.add_argument('--output-dir', type=Path, required=True)
args = parser.parse_args()
args.output_dir.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import prune_runs  # noqa: E402
prune_runs(args.output_dir, 'bootstrap-', 2)
out = Path(tempfile.mkdtemp(prefix='bootstrap-', dir=args.output_dir))
variants = runpy.run_path(str(Path(__file__).with_name('economy-first-variants.py')))['VARIANTS']


def original_lowcash(entry):
    name, (pacing, turrets) = entry
    env = dict(os.environ, DUNECITY_TEST_ECONOMY_FIRST='1',
               DUNECITY_TEST_ECONOMY_UNIT_PACING=str(pacing),
               DUNECITY_TEST_ECONOMY_TURRETS=str(turrets))
    command = [sys.executable, str(Path(__file__).with_name('run-no-spice-city-progress.py')),
               '--build-dir', str(args.build_dir), '--output-dir', str(out / name), '--map', 'low-cash']
    result = subprocess.run(command, cwd=root, env=env, text=True, capture_output=True, timeout=390)
    (out / f'{name}.log').write_text(result.stdout + result.stderr)
    print(result.stdout + result.stderr, flush=True)
    assert result.returncode == 0, f'Original low-cash assertions failed for arm {name}; see {out / (name + ".log")}'
    receipts = list((out / name).glob('low-cash-*/income-receipt.json'))
    assert len(receipts) == 1
    return name, json.loads(receipts[0].read_text())


with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
    receipts = dict(pool.map(original_lowcash, variants.items()))
map_files = list((out / 'D').glob('low-cash-*/no-spice.ini'))
assert len(map_files) == 1, 'Use the unchanged original low-cash map transformation'
env = dict(os.environ, BALANCE_CITY_BOOTSTRAP_SITE_PROBE='1', DUNECITY_TEST_ECONOMY_FIRST='1',
           DUNECITY_TEST_ECONOMY_UNIT_PACING='0', DUNECITY_TEST_ECONOMY_TURRETS='1')
subprocess.run([sys.executable, str(Path(__file__).with_name('run-campaign-balance.py')),
                '--build-dir', str(args.build_dir), '--output-dir', str(out / 'placement-guards'),
                '--custom-map', str(map_files[0]), '--mod', 'dunecity', '--house', 'harkonnen',
                '--partner-difficulty', 'brutal', '--enemy-difficulty', 'brutal',
                '--concrete-required', '--harvester-limit', '0', '--seed', '148680876',
                '--minutes', '3', '--wall-timeout', '120'], cwd=root, env=env, check=True, timeout=180)
cases = {}
for line in (out / 'placement-guards/run.log').read_text().splitlines():
    marker = 'BOOTSTRAP_PLACEMENT_CASE: '
    if marker in line:
        result = json.loads(line.split(marker, 1)[1])
        if result['case'] == 'ordinary_preferred' and result['quality']['safe_production_plot_fallback_candidates'] == 0:
            continue
        cases[result['case']] = result
assert set(cases) == {'bootstrap_only', 'ordinary_preferred', 'paid_blueprint_blocked',
                      'under_fire_blocked', 'rocket_range_blocked'}, cases
assert cases['bootstrap_only']['quality']['production_plot_fallback']
assert not cases['ordinary_preferred']['quality']['production_plot_fallback']
assert cases['ordinary_preferred']['quality']['safe_production_plot_fallback_candidates'] > 0
assert not cases['under_fire_blocked']['quality']['production_plot_fallback']
assert cases['under_fire_blocked']['quality']['safe_production_plot_fallback_candidates'] == 0
for name in ('paid_blueprint_blocked', 'rocket_range_blocked'):
    assert cases[name]['x'] == -1 and cases[name]['y'] == -1, cases[name]
(out / 'receipt.json').write_text(json.dumps({'original_lowcash_arms': receipts, 'placement_cases': cases}, indent=2) + '\n')
print('CITY_BOOTSTRAP_PLACEMENT_OK', out)
