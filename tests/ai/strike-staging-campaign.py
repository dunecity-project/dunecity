#!/usr/bin/env python3
"""StrikeStaging never runs in a campaign game (docs/formations.md, "Strike staging").

Stefan, 2026-11-29: "the larger and larger attack waves should not be turned on in campaign games."

    strike-staging-campaign.py --build-dir build-int --output-dir DIR [--minutes 15] [--seed N]

Two authored campaign missions each play twice from the same seed under Stefan's Air dev switches,
tests/ai/play-styles/air-dev-strike-staging-off.ini and then -on.ini (the same switches with StrikeStaging
forced on for every QuantBot): vanilla Atreides mission 5 with every house a QuantBot (--campaign-ai-only),
and Dune City campaign mission 5, Cielago Watch, whose Custom-Game city map leaves only the campaign gate
between the switch and the Custom AI's whole-army waves. The forced-on game must have every QuantBot on the
switch (its config hash differs from the off game's), be the same simulation (every PROBE_DIGEST line equal),
launch the same ground waves (the AI decision log's ground_hunt records: house, cycle, members, value; at
least one), and print no STRIKE_STAGING line.
"""
import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import probe_binary  # noqa: E402

COMMON = ['--scenario', '--enemy-ai', 'quantbot', '--enemy-difficulty', 'hard', '--campaign-mode', 'full']
CASES = {
    'vanilla-atreides-m5': ['--mod', 'vanilla', '--house', 'atreides', '--level', '3', '--mission', '5',
                            '--campaign-ai-only', '--partner-difficulty', 'brutal'],
    'city-m5': ['--mod', 'dunecity', '--house', 'atreides', '--level', '5', '--mission', '5', '--city-campaign',
                '--partner-difficulty', 'hard'],
}
ARMS = ('off', 'on')


def marked(lines, marker):
    return [line[line.index(marker):].strip() for line in lines if marker in line]


def fields(line, marker):
    return dict(part.split('=', 1) for part in line.split(marker, 1)[1].split() if '=' in part)


def hunts(out):
    """The ground waves the AI decision log recorded: (cycle, house, members, value), in log order."""
    rows = []
    for trace in sorted((out / 'profile').rglob('events.jsonl')):
        with trace.open(errors='replace') as handle:
            for line in handle:
                if '"ground_hunt"' not in line:
                    continue
                row = json.loads(line)
                if row.get('event') == 'ground_hunt':
                    data = row.get('data', {})
                    rows.append((row.get('cycle'), row.get('house'), data.get('members'), data.get('value')))
    return rows


def play(args, case, arm, binary):
    out = args.output_dir / case / arm
    command = [sys.executable, str(root / 'tests/ai/run-campaign-balance.py'), '--build-dir', str(args.build_dir),
               '--output-dir', str(out), '--seed', str(args.seed), '--minutes', str(args.minutes),
               '--capture-mib', '256', '--path-workers', '1', '--scenario-style', 'air-dev-strike-staging-' + arm,
               *COMMON, *CASES[case]]
    if binary:
        command += ['--prebuilt-probe', str(binary)]
    process = subprocess.run(command, cwd=root, capture_output=True, text=True)
    (out / 'runner.log').write_text(process.stdout + process.stderr)
    if process.returncode:
        raise RuntimeError(f'{case} {arm}: run-campaign-balance.py exited {process.returncode}; see {out}/runner.log')
    lines = (out / 'run.log').read_text(errors='replace').splitlines()
    configs = {f['house']: f['config_hash']
               for f in (fields(line, 'SCENARIO_AI_CONFIG:') for line in marked(lines, 'SCENARIO_AI_CONFIG:'))}
    return dict(out=out, digests=marked(lines, 'PROBE_DIGEST:'), strikes=marked(lines, 'STRIKE_STAGING:'),
                configs=configs, hunts=hunts(out), result=marked(lines, 'SCENARIO_RESULT:'))


def check(case, off, on):
    failures = []
    if not off['configs'] or set(off['configs']) != set(on['configs']):
        failures.append(f'QuantBot houses differ or are missing: off {sorted(off["configs"])}, on {sorted(on["configs"])}')
    same = sorted(h for h in off['configs'] if off['configs'][h] == on['configs'].get(h))
    if same:
        failures.append(f'StrikeStaging was not forced on for houses {same} (config hash unchanged)')
    if not off['digests'] or not any('final=1' in line for line in off['digests']):
        failures.append('the off game printed no final PROBE_DIGEST')
    elif off['digests'] != on['digests']:
        first = next((i for i, (a, b) in enumerate(zip(off['digests'], on['digests'])) if a != b),
                     min(len(off['digests']), len(on['digests'])))
        failures.append(f'the simulations diverge at PROBE_DIGEST line {first + 1}: off '
                        f'{off["digests"][first] if first < len(off["digests"]) else "(none)"}, on '
                        f'{on["digests"][first] if first < len(on["digests"]) else "(none)"}')
    if not off['hunts']:
        failures.append('no ground wave launched in the off game, so the launch is untested')
    elif off['hunts'] != on['hunts']:
        failures.append(f'ground waves differ: off {len(off["hunts"])}, on {len(on["hunts"])} launches')
    for arm, run in (('off', off), ('on', on)):
        if run['strikes']:
            failures.append(f'{arm}: {len(run["strikes"])} STRIKE_STAGING lines, first: {run["strikes"][0]}')
    print(f'{case}: {len(off["configs"])} QuantBot houses, {len(off["digests"])} digests, '
          f'{len(off["hunts"])} ground waves, {(off["result"] or ["no SCENARIO_RESULT"])[-1]}')
    for failure in failures:
        print(f'FAIL {case}: {failure}')
    return not failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, default=root / 'build-int')
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--minutes', type=int, default=15)
    parser.add_argument('--seed', type=int, default=20261129)
    args = parser.parse_args()
    args.output_dir = args.output_dir.resolve()
    shutil.rmtree(args.output_dir, ignore_errors=True)
    binary, passed = None, True
    for case in CASES:
        runs = {}
        for arm in ARMS:
            runs[arm] = play(args, case, arm, binary)
            binary = binary or probe_binary(runs[arm]['out'])
        passed = check(case, runs['off'], runs['on']) and passed
    print('PASS' if passed else 'FAIL')
    return 0 if passed else 1


if __name__ == '__main__':
    sys.exit(main())
