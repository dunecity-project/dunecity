#!/usr/bin/env python3
"""Acceptance test of the Fremen Palace worm in real games (match rule Fremen Palace Worm).

Stefan, 2026-11-27: "i want freeman house to get a worm as its palace special - it has full control
over the worm and can eat enemy units with it via hunt, or can explode to create spice where the ai
wants near its base", and the AI behaviour tweaked to use it.

Plays QuantBot Brutal free-for-alls through tests/ai/vanilla-match.py, with the rule on (seeds 9101-9106)
and, for one seed, off, and asserts each acceptance line from the PALACE_WORM lines of the match log
(worms.csv), pooled over the games. Six seeds, not three, since 2026-11-30: with three, A4 rested on one
game's few bursts (seed 9102: 1 of 4 bursts near a refinery when Fremen was wiped out early, 2 of 10 when it
survived), and a change elsewhere flipped it; over six it stood at 28 of 45 and 29 of 52. Main, 2026-11-30:
"pooling over more samples with unchanged thresholds is stronger evidence, not a loosening".
The map is the game's own Random Skirmish, 4 players, 160x160, DuneCity (rs160-dunecity, Fremen,
Harkonnen, Atreides, Ordos), the set-up of the OFF/ON measurement and of quantbot_ffa_army_deploys:
there the Fremen house starts with a Palace and its first charge is due at 5 minutes. On the bundled
4P Deserted map the Fremen QuantBot never builds a Palace before it is wiped out (18 minutes, seed
7301), so no worm is ever called there; the player's path on Deserted is asserted by the probe.

  A1 the Fremen Palace calls a worm the Fremen house owns, in every game with the rule on;
  A2 the rule off calls none (the Palace calls the Fremen warriors);
  A3 the worm hunts: QuantBot orders hunts and the hunting worms eat enemy units;
  A4 the worm bursts into spice where the AI chose near its base: bursts made a spice field,
     near a Fremen refinery;
  A5 the AI's orders reach their effect: most hunts end in a meal, most bloom orders in a burst;
  A6 no other controller orders the worm about.

Each line prints ACCEPT <id> PASS|FAIL with its measured value; any FAIL exits non-zero. The human
player's control (Palace button, select, Hunt, Attack, Spice Bloom) is asserted through the real
UI in tests/units/run-palace-worm-probe.py.
"""
import argparse
import ast
import csv
import itertools
import json
import statistics
import subprocess
import sys
import types
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import probe_binary, remove_tree, require_free_space, scratch_dir  # noqa: E402
sys.path.insert(0, str(root / 'tests/menu'))
from probe_process import processes  # noqa: E402

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--build-dir', default=str(root / 'build'))
parser.add_argument('--output-dir', type=Path, required=True)
parser.add_argument('--map', default='rs160-dunecity')
parser.add_argument('--seeds', nargs='+', type=int, default=[9101, 9102, 9103, 9104, 9105, 9106])
parser.add_argument('--minutes', type=int, default=45)
parser.add_argument('--jobs', type=int, default=1,
                    help='Independent complete matches at once, across both arms (default: full serial run)')
parser.add_argument('--verify-parallel', action='store_true',
                    help='Compare deterministic CSV fields serially and in parallel; retain/report actual clock values; diagnostic only')
parser.add_argument('--reuse', action='store_true', help='Only check the tables already in --output-dir')
parser.add_argument('--worker-tag', choices=('worm-on', 'worm-off'), help=argparse.SUPPRESS)
parser.add_argument('--prebuilt-probe', type=Path, help=argparse.SUPPRESS)
parser.add_argument('--worker-scratch', type=Path, help=argparse.SUPPRESS)
args = parser.parse_args()
if args.jobs < 1 or len(set(args.seeds)) != len(args.seeds):
    parser.error('--jobs must be positive and --seeds must be distinct')
if args.verify_parallel and (args.jobs < 2 or args.reuse or args.worker_tag):
    parser.error('--verify-parallel needs at least two workers and cannot be combined with --reuse or worker mode')
if args.worker_tag and (len(args.seeds) != 1 or not args.prebuilt_probe or not args.worker_scratch or args.reuse):
    parser.error('A private worker needs one seed, a prepared probe and private scratch')
out = args.output_dir.resolve()
FREMEN = '3'
HOUSES = ['fremen', 'harkonnen', 'atreides', 'ordos']


def match_helpers():
    """Use the queue's existing AST boundary; never copy the match measurement parser."""
    path = root / 'tests/ai/vanilla-match.py'
    nodes = []
    for node in ast.parse(path.read_text(encoding='utf-8'), str(path)).body:
        if (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name) and node.targets[0].id == 'args'):
            break
        nodes.append(node)
    else:
        raise RuntimeError('Missing vanilla-match argument boundary')
    namespace = {'__file__': str(path), '__name__': 'palace_match'}
    exec(compile(ast.Module(body=nodes, type_ignores=[]), str(path), 'exec'), namespace)
    return types.SimpleNamespace(**namespace)


def worker():
    vanilla = match_helpers()
    options = 'fremen-worm-on.ini' if args.worker_tag == 'worm-on' else 'fremen-worm-off.ini'
    match_args = vanilla.parser.parse_args([
        '--build-dir', args.build_dir, '--results', str(out), '--tag', args.worker_tag,
        '--difficulty', 'brutal', '--minutes', str(args.minutes), '--maps', args.map,
        '--ffa', 'default', '--houses', *HOUSES,
        '--game-options', str(root / 'tests/ai/game-options' / options),
        '--seeds', str(args.seeds[0]), '--jobs', '1'])
    key, = vanilla.schedule(match_args)
    args.worker_scratch.mkdir(parents=True)
    # The coordinator owns this whole process tree. Keep vanilla's ordinary campaign
    # subprocesses in the worker's group, including its native game, until it exits.
    row = vanilla.play(match_args, args.worker_scratch, args.prebuilt_probe, key)
    if row['error']:
        raise RuntimeError(f'Palace match {args.worker_tag}/{args.seeds[0]} failed: {row["error"]}')


def cases(seeds):
    return [('worm-on', seed) for seed in seeds] + [('worm-off', seeds[0])]


def worker_name(index, tag, seed):
    return f'{index:04d}-{tag}-{seed}'


def merge_workers(destination, plan, vanilla):
    """Concatenate complete tables in schedule order, retaining each game's event order."""
    for tag in ('worm-on', 'worm-off'):
        sources = [(destination / 'workers' / worker_name(index, arm, seed), seed)
                   for index, (arm, seed) in enumerate(plan) if arm == tag]
        names = sorted(path.name for path in sources[0][0].glob('*.csv'))
        if 'games.csv' not in names or 'worms.csv' not in names:
            raise RuntimeError(f'Missing match measurement tables for {tag}')
        for source, _ in sources:
            if sorted(path.name for path in source.glob('*.csv')) != names:
                raise RuntimeError(f'Worker table inventory differs: {source}')
        merged = destination / tag
        merged.mkdir()
        for name in names:
            fields = None
            with (merged / name).open('w', newline='') as output:
                for source, seed in sources:
                    expected = (tag, 'brutal', args.map, str(seed),
                                '|'.join(f'{house}:default' for house in HOUSES))
                    with (source / name).open(newline='') as handle:
                        reader = csv.DictReader(handle)
                        if fields is None:
                            fields = reader.fieldnames
                            writer = csv.DictWriter(output, fieldnames=fields)
                            writer.writeheader()
                        elif reader.fieldnames != fields:
                            raise RuntimeError(f'Worker table schema differs: {source / name}')
                        count = 0
                        for row in reader:
                            if tuple(row[field] for field in vanilla.KEY) != expected:
                                raise RuntimeError(f'Unexpected match identity in {source / name}: {row}')
                            if name == 'games.csv' and row['error']:
                                raise RuntimeError(f'Failed match in {source / name}: {row}')
                            writer.writerow(row)
                            count += 1
                        if name == 'games.csv' and count != 1:
                            raise RuntimeError(f'Expected exactly one game in {source / name}, found {count}')


def run_games(destination, scratch, binary, seeds, minutes, jobs, vanilla):
    destination.mkdir(parents=True, exist_ok=True)
    # No resume across binaries or schedules. Worker tables/logs remain as merge evidence.
    for tag in ('worm-on', 'worm-off', 'workers'):
        remove_tree(destination / tag)
    plan = cases(seeds)
    (destination / 'workers').mkdir()
    (destination / 'workers/cases.json').write_text(json.dumps(plan, indent=2) + '\n')

    def execute(index, tag, seed):
        name = worker_name(index, tag, seed)
        output = destination / 'workers' / name
        output.mkdir()
        command = [sys.executable, str(Path(__file__).resolve()), '--build-dir', args.build_dir,
                   '--output-dir', str(output), '--map', args.map, '--seeds', str(seed),
                   '--minutes', str(minutes), '--worker-tag', tag, '--prebuilt-probe', str(binary),
                   '--worker-scratch', str(scratch / name)]
        print('+ ' + ' '.join(command), flush=True)
        with (output / 'worker.log').open('w') as log:
            processes.run(command, check=True, cwd=root, stdout=log, stderr=subprocess.STDOUT)

    with ThreadPoolExecutor(max_workers=min(jobs, len(plan))) as pool:
        futures = [pool.submit(execute, index, tag, seed) for index, (tag, seed) in enumerate(plan)]
        try:
            for future in as_completed(futures):
                future.result()
        except BaseException:
            # Stop owned native trees before the executor joins or scratch is finalized.
            processes.cancel()
            for future in futures:
                future.cancel()
            raise
    merge_workers(destination, plan, vanilla)


def compare_runs(serial, parallel, vanilla, binary):
    """Strict comparison: timing differences are reported, never normalized or discarded."""
    report = {'cases': cases(args.seeds), 'minutes': args.minutes, 'jobs': args.jobs,
              'probe_hash': vanilla.file_hash(binary), 'full_acceptance_run': False, 'tables': {}}
    for tag in ('worm-on', 'worm-off'):
        names = sorted({path.name for folder in (serial, parallel) for path in (folder / tag).glob('*.csv')})
        for name in names:
            pair = []
            for folder in (serial, parallel):
                path = folder / tag / name
                with path.open(newline='') as handle:
                    pair.append(list(csv.reader(handle)))
            left, right = pair
            differences = []
            deterministic_differences = []
            timing_measurements = []
            for index, (a, b) in enumerate(itertools.zip_longest(left, right)):
                if a != b:
                    differences.append({'csv_row': index, 'serial': a, 'parallel': b})
                if index == 0:
                    if a != b:
                        deterministic_differences.append({'csv_row': index, 'serial': a, 'parallel': b})
                    continue
                if (a is None or b is None or left[0] != right[0]
                        or len(a) != len(left[0]) or len(b) != len(right[0])):
                    deterministic_differences.append({'csv_row': index, 'serial': a, 'parallel': b})
                    continue
                for field, serial_value, parallel_value in zip(left[0], a, b):
                    measurement = {'csv_row': index, 'field': field,
                                   'serial': serial_value, 'parallel': parallel_value}
                    # Explicit Main-approved policy: preserve/report actual elapsed
                    # clocks, but never use them to assert deterministic game equality.
                    if name == 'games.csv' and field == 'wall_s':
                        timing_measurements.append(measurement)
                    elif serial_value != parallel_value:
                        deterministic_differences.append(measurement)
            report['tables'][f'{tag}/{name}'] = {
                'fields': left[0], 'serial_rows': len(left) - 1, 'parallel_rows': len(right) - 1,
                'differences': differences, 'deterministic_differences': deterministic_differences,
                'timing_measurements': timing_measurements}
    report['real_worm_summons'] = {}
    for label, folder in (('serial', serial), ('parallel', parallel)):
        with (folder / 'worm-on/worms.csv').open(newline='') as handle:
            report['real_worm_summons'][label] = sum(row['event'] == 'summoned' for row in csv.DictReader(handle))
    report['all_fields_equal'] = all(not value['differences'] for value in report['tables'].values())
    report['deterministic_fields_equal'] = all(
        not value['deterministic_differences'] for value in report['tables'].values())
    report['reported_clock_fields'] = ['games.csv:wall_s']
    path = out / 'parallel-equivalence.json'
    path.write_text(json.dumps(report, indent=2) + '\n')
    if not all(report['real_worm_summons'].values()):
        raise RuntimeError(f'Equality diagnostic did not observe real Palace worm activation; see {path}')
    if not report['deterministic_fields_equal']:
        raise RuntimeError(f'Parallel/serial deterministic CSV fields differ; see {path}')
    print(f'All deterministic Palace measurements match serial; actual wall_s values retained in {path}.', flush=True)


def table(tag, name):
    path = out / tag / name
    return list(csv.DictReader(path.open(newline=''))) if path.exists() else []


if args.worker_tag:
    worker()
    sys.exit(0)

if not args.reuse:
    processes.install_signal_handlers()
    require_free_space()
    with scratch_dir('palace-worm-real-game') as scratch:
        try:
            vanilla = match_helpers()
            probe = scratch / 'probe'
            # Prepare the same shared native probe once; unlike vanilla's historical
            # bootstrap, --build-only plays no extra one-minute match.
            processes.run([
                sys.executable, str(root / 'tests/ai/run-campaign-balance.py'),
                '--build-dir', args.build_dir, '--output-dir', str(probe), '--build-only',
                '--custom-map', str(vanilla.map_path('x-factor')),
                '--match-sides', 'harkonnen:none,atreides:none', '--local-spectator',
                '--enemy-difficulty', 'hard', '--partner-difficulty', 'hard',
                '--minutes', '1', '--capture-mib', '256', '--no-ai-telemetry'],
                check=True, cwd=root)
            binary = probe_binary(probe)
            if args.verify_parallel:
                reference = out / 'serial-reference'
                parallel = out / 'parallel'
                run_games(reference, scratch / 'serial', binary, args.seeds, args.minutes, 1, vanilla)
                run_games(parallel, scratch / 'parallel', binary, args.seeds, args.minutes, args.jobs, vanilla)
                compare_runs(reference, parallel, vanilla, binary)
                sys.exit(0)
            run_games(out, scratch / 'games', binary, args.seeds, args.minutes, args.jobs, vanilla)
        finally:
            processes.cancel()

results = []


def accept(line, ok, value):
    results.append(ok)
    print(f'ACCEPT {line} {"PASS" if ok else "FAIL"}: {value}', flush=True)


games_on = [g for g in table('worm-on', 'games.csv') if not g.get('error')]
games_off = [g for g in table('worm-off', 'games.csv') if not g.get('error')]
if len(games_on) != len(args.seeds) or len(games_off) != 1:
    print(f'ACCEPT setup FAIL: {len(games_on)} rule-on and {len(games_off)} rule-off games finished '
          f'(wanted {len(args.seeds)} and 1)')
    sys.exit(1)

per_game = defaultdict(lambda: defaultdict(int))
worms = defaultdict(list)
spice = []
for row in table('worm-on', 'worms.csv'):
    game = row['seed']
    per_game[game][(row['house'], row['event'])] += 1
    if row['house'] == FREMEN:
        worms[(game, row['object'])].append(row['event'])
        if row['event'] == 'spice':
            spice.append((int(row['spice_tiles'] or 0), int(row['refinery_dist'] or -1)))
seeds = [g['seed'] for g in games_on]

summons = [per_game[s][(FREMEN, 'summoned')] for s in seeds]
others = sum(n for s in seeds for (house, event), n in per_game[s].items() if event == 'summoned' and house != FREMEN)
accept('A1 Fremen Palace calls a Fremen worm in every game', min(summons) >= 1 and others == 0,
       f'worms per game {summons}, other houses {others}')

off = sum(1 for row in table('worm-off', 'worms.csv') if row['event'] == 'summoned')
accept('A2 rule off calls no worm', off == 0, f'{off} worms with the rule off')

hunts = sum(per_game[s][(FREMEN, 'hunt')] for s in seeds)
meals = sum(per_game[s][(FREMEN, 'ate')] for s in seeds)
eaten_games = sum(per_game[s][(FREMEN, 'ate')] > 0 for s in seeds)
accept('A3 the worm hunts and eats enemy units', hunts >= 1 and meals >= 3 and eaten_games * 2 >= len(seeds),
       f'{hunts} hunt orders, {meals} enemy units eaten, meals in {eaten_games}/{len(seeds)} games')

near = [d for tiles, d in spice if tiles >= 30 and 0 <= d <= 18]
accept('A4 bursts make spice fields near a Fremen refinery', len(spice) >= 1 and len(near) * 2 >= len(spice),
       f'{len(spice)} bursts, {len(near)} with >= 30 spice tiles within 18 tiles of a refinery'
       + (f', median distance {statistics.median(d for _, d in spice)}' if spice else ''))

hunted = [seq for seq in worms.values() if 'hunt' in seq]
hunted_ate = sum(any(e == 'ate' for e in seq[seq.index('hunt'):]) for seq in hunted)
ordered = [seq for seq in worms.values() if 'bloom_order' in seq]
burst = sum('bloom' in seq for seq in ordered)
accept('A5 the AI orders reach their effect',
       hunted and hunted_ate * 2 >= len(hunted) and ordered and burst * 2 >= len(ordered),
       f'{hunted_ate}/{len(hunted)} hunting worms ate, {burst}/{len(ordered)} bloom orders burst')

redirected = sum(per_game[s][(FREMEN, 'redirected')] for s in seeds)
cancelled = sum(per_game[s][(FREMEN, 'bloom_cancelled')] for s in seeds)
accept('A6 no other controller orders the worm', redirected == 0, f'{redirected} redirections, {cancelled} bloom trips cancelled')

sys.exit(0 if all(results) else 1)
