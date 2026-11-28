#!/usr/bin/env python3
"""Real Game::updateGameState infantry exchanges, using one sealed native fixture for every arm.

Default: 8 seeds, mirrored starts, open / real 2x2-city-block layouts, exact 1800-credit
single purchases, contact and guard encounters, plus separately labelled forced tracked assaults.
Eleven explicit pairs include Soldier/Trooper only once. --purchase-mode squad diagnoses the
unchanged 50/200-credit three-man orders separately (real builder payment and deployment).

--assertions-only is the fast headless OFF/activation/weapon/death-source/save contract.
--prepare-only compiles once; --fixture-dir runtime consumers refuse missing/stale fixtures.
CTest shards select a pair, arm, terrain and two seeds; full selection remains available here.
Credits lost mean prescribed starting units destroyed. Surviving partial-HP credit loss is a
separate column, never silently added to the exchange ratio. Newly ejected vehicle crews and
city buildings are not purchases and are not counted as prescribed kills. All tick-cap outcomes
are draws, not inferred victories. Summary 95% intervals resample seeds, retaining mirrored pairs.
"""
import argparse
from collections import defaultdict
import concurrent.futures
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import random
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/performance'))
sys.path.insert(0, str(ROOT / 'tests/menu'))
from probe_profile import (NATIVE_TARGET, default_build_dir, discard_profile_assets,
                           native_build_commands, native_probe_binary, native_probe_includes,
                           native_probe_relative, require_free_space, scratch_dir)
from probe_fixture import prepare_fixture
from probe_process import processes, run

ARMS = (0, 7, 1, 2, 3, 6)  # 4 is dropped; 5 has no applicable victim-armour penalty.
PAIRS = ('soldier-trike', 'soldier-quad', 'soldier-tank', 'soldier-launcher',
         'soldier-soldier', 'soldier-trooper', 'trooper-trike', 'trooper-quad',
         'trooper-tank', 'trooper-launcher', 'trooper-trooper')
SQUAD_PAIRS = ('soldier-trike', 'soldier-tank', 'trooper-trike', 'trooper-tank')
ORDERS = ('contact', 'guard', 'forced_crush')
SEEDS = (11, 22, 33, 44, 55, 66, 77, 88)
SAMPLE_KEYS = ('source_sha', 'variant', 'seed', 'pair', 'terrain',
               'order', 'purchase_mode', 'budget', 'mirror')
BASE_INI = ('[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
            'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
            'Player Name = Infantry tester\n[Audio]\nPlay Music = false\nPlay SFX = false\n'
            '[Network]\nMetaServer = ""\nRelay Endpoint = ""\nDirect Endpoint = ""\n'
            '[Discord]\nWebhookUrl = ""\n')


def fixture(build, out, directory, require_prepared):
    run([sys.executable, str(ROOT / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=ROOT)
    commands = native_build_commands(build)
    link = shlex.split(next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line))
    link = link[link.index('&&') + 1:]
    link = link[:link.index('&&')]

    def compile_fixture(work):
        main = (ROOT / 'src/main.cpp').read_text(encoding='utf-8')
        needle = 'int menuResult = MainMenu().showMenu();'
        if main.count(needle) != 1:
            raise RuntimeError('Main-menu probe injection point changed')
        main = main.replace(needle, 'int menuResult = runInfantryBalanceProbe();')
        main = main.replace('if(shouldPlayIntro && (bFirstInit==true))',
                            'if(false && shouldPlayIntro && (bFirstInit==true))')
        position = main.index('int main(')
        includes = ''.join('#include "' + path.as_posix() + '"\n' for path in native_probe_includes(ROOT))
        includes += '#include "' + (ROOT / 'tests/units/infantry-balance-probe.inc').as_posix() + '"\n'
        main = main[:position] + includes + main[position:]
        source, obj = work / 'infantry-balance-main.cpp', work / 'infantry-balance-main.o'
        source.write_text(main, encoding='utf-8')
        compile_command = shlex.split(next(line for line in commands if ' -c ' in line and '/src/main.cpp' in line))
        for option in ('-include', '-MT', '-MF'):
            if option in compile_command:
                index = compile_command.index(option)
                del compile_command[index:index + 2]
        for option in ('-MD', '-MMD'):
            if option in compile_command:
                compile_command.remove(option)
        compile_command[compile_command.index('-o') + 1] = str(obj)
        compile_command[compile_command.index('-c') + 1] = str(source)
        compile_command.append('-fno-access-control')
        if sys.platform.startswith('linux'):
            # Match the approved AI probe mapping for both absolute and ccache-relative TUs.
            compile_command.extend(
                f'{flag}={prefix}=tests/units/generated'
                for flag in ('-ffile-prefix-map', '-fmacro-prefix-map')
                for prefix in (str(work), os.path.relpath(work, build)))
        binary = native_probe_binary(build, work, 'infantry-balance')
        private_link = [str(obj) if argument.endswith('/main.cpp.o') else argument for argument in link]
        private_link[private_link.index('-o') + 1] = str(binary)
        with (work / 'build.log').open('w') as log:
            run(['nice', '-n', '10'] + compile_command, cwd=build, stdout=log,
                stderr=subprocess.STDOUT, check=True, timeout=240)
            run(private_link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)

    return prepare_fixture(ROOT, build, out, directory, native_probe_relative('infantry-balance'),
                           commands, link, compile_fixture, require_prepared=require_prepared)


def play(binary, output, profile, source_sha, args, variant, terrain, pairs, assertions=False):
    output.mkdir(parents=True, exist_ok=True)
    profile.mkdir(parents=True, exist_ok=True)
    (profile / 'Dune City.ini').write_text(BASE_INI, encoding='utf-8')
    environment = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy',
                       SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1',
                       DUNECITY_AI_TELEMETRY='0', IBP_OUT=str(output), IBP_SHA=source_sha,
                       IBP_PROBE_HASH=args.probe_hash,
                       IBP_ASSERTIONS='1' if assertions else '0', IBP_MATRIX='0' if assertions else '1',
                       IBP_VARIANT=str(variant), IBP_TERRAIN=terrain, IBP_PAIRS=','.join(pairs),
                       IBP_SEEDS=','.join(map(str, args.seeds)), IBP_BUDGETS=','.join(map(str, args.budgets)),
                       IBP_ORDERS=','.join(args.orders), IBP_PURCHASE=args.purchase_mode, IBP_TICKS=str(args.ticks))
    logfile = output / 'run.log'
    try:
        with logfile.open('w') as log:
            run([str(binary), '--window', '--showlog'], cwd=output, env=environment,
                stdout=log, stderr=subprocess.STDOUT, check=True, timeout=args.wall_timeout)
        text = logfile.read_text(errors='replace')
        if text.count('INFANTRY_BALANCE_PASS') != 1 or 'INFANTRY_BALANCE_FAIL' in text:
            raise RuntimeError('Missing/failed real-engine result: ' + str(logfile))
    except (subprocess.SubprocessError, RuntimeError):
        print(logfile.read_text(errors='replace')[-16000:], flush=True)
        raise
    finally:
        discard_profile_assets(profile)
    if assertions:
        with (output / 'checks.csv').open(newline='') as stream:
            checks = list(csv.DictReader(stream))
        if len(checks) < 20:
            raise RuntimeError('Incomplete activation / source / save checks: ' + str(logfile))
        print('INFANTRY_BALANCE_ASSERTIONS_PASS checks=%d source=%s' % (len(checks), source_sha))
        return []
    with (output / 'fights.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    expected_orders = sum(sum(order != 'forced_crush' or pair.endswith(('-tank', '-launcher'))
                              for order in args.orders) for pair in pairs)
    expected = expected_orders * len(args.seeds) * len(args.budgets) * 2
    if len(rows) != expected:
        raise RuntimeError('Incomplete matrix: expected %d rows, got %d (%s)' % (expected, len(rows), logfile))
    return rows


def validate(rows):
    sources = {row['source_sha'] for row in rows}
    if (len(sources) != 1 or any(len(source) != 40
                               or any(character not in '0123456789abcdef' for character in source)
                               for source in sources)):
        raise RuntimeError('Combat rows must belong to one exact committed source SHA')
    hashes = {row.get('probe_hash', '') for row in rows}
    if len(hashes) != 1 or any(len(value) != 64 or any(c not in '0123456789abcdef' for c in value)
                               for value in hashes):
        raise RuntimeError('Combat rows must belong to one exact native binary hash; no cross-host waiver')
    seen = set()
    for row in rows:
        identity = tuple(row[key] for key in SAMPLE_KEYS)
        if identity in seen:
            raise RuntimeError('Duplicate fight sample: ' + repr(identity))
        seen.add(identity)
        if int(row['variant']) not in ARMS:
            raise RuntimeError('Removed/non-applicable infantry selector in collected row: ' + repr(identity))
        expected_soldier_price = 30 if int(row['variant']) == 0 else 60
        if (row['pair'].startswith('soldier-')
                and int(row['own_order_price']) != (50 if row['purchase_mode'] == 'squad' else expected_soldier_price)):
            raise RuntimeError('Soldier purchase price disagrees with the selected arm: ' + repr(identity))
        if row['pair'].endswith('-soldier') and int(row['enemy_order_price']) != expected_soldier_price:
            raise RuntimeError('Opposing Soldier price disagrees with the selected arm: ' + repr(identity))
        if (row['purchase_mode'] == 'squad' and row['pair'].startswith('trooper-')
                and int(row['own_order_price']) != 200):
            raise RuntimeError('Trooper squad price changed: ' + repr(identity))
        budget = int(row['budget'])
        men = 3 if row['purchase_mode'] == 'squad' else 1
        if (int(row['own_orders']) * int(row['own_order_price']) != budget
                or int(row['enemy_orders']) * int(row['enemy_order_price']) != budget
                or int(row['own_start_count']) != int(row['own_orders']) * men
                or int(row['enemy_start_count']) != int(row['enemy_orders'])):
            raise RuntimeError('Unequal real purchase setup: ' + repr(identity))
        for side, other in (('own', 'enemy'), ('enemy', 'own')):
            start = int(row[side + '_start_count'])
            survivors = int(row[side + '_survivors'])
            deaths = sum(int(row[side + '_' + cause + '_deaths']) for cause in ('shot', 'splash', 'crushed'))
            unit_price = budget / start
            if (deaths != start - survivors or deaths != int(row[other + '_killed'])
                    or not math.isclose(float(row[side + '_lost_credits']), deaths * unit_price, abs_tol=0.03)
                    or not math.isclose(float(row[side + '_surviving_credits'])
                                        + float(row[side + '_lost_credits']), budget, abs_tol=0.03)):
                raise RuntimeError('Casualty/source/credit accounting mismatch: ' + repr(identity))
        if (int(row['own_shots']) + int(row['enemy_shots']) <= 0
                or int(row['own_killed']) + int(row['enemy_killed']) <= 0
                or int(row['own_acquired']) + int(row['enemy_acquired']) <= 0):
            raise RuntimeError('Unexercised fight: ' + repr(identity))
        if int(row['city_blocks']) != (16 if row['terrain'] == 'city' else 0):
            raise RuntimeError('City layout was only an option, not real buildings: ' + repr(identity))
        if row.get('original_damage') != '1':
            raise RuntimeError('Combat row did not use Stefan’s captured Original Unit Damage setting')
        if row['order'] == 'forced_crush' and int(row['forced_orders']) == 0:
            raise RuntimeError('Forced tracked-assault arm never issued its real order')


def percentile(values, fraction):
    values.sort()
    point = fraction * (len(values) - 1)
    lower = int(point)
    upper = min(lower + 1, len(values) - 1)
    if values[lower] == values[upper]:
        return values[lower]
    return values[lower] + (values[upper] - values[lower]) * (point - lower)


def summarize(rows, output, print_rows=True):
    validate(rows)
    # Queue CTest evidence retains stdout even when the worker's build directory is reused.
    if print_rows:
        for row in rows:
            print('INFANTRY_BALANCE_ROW: ' + json.dumps(row, sort_keys=True, separators=(',', ':')), flush=True)
    with (output / 'fights.csv').open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader(); writer.writerows(rows)
    keys = ('source_sha', 'variant', 'pair', 'troop', 'opponent', 'terrain', 'order', 'purchase_mode', 'budget')
    groups = defaultdict(list)
    for row in rows:
        groups[tuple(row[key] for key in keys)].append(row)
    with (output / 'summary.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow((*keys, 'fights', 'independent_seeds', 'wins', 'draws', 'losses', 'winrate',
                         'score_draw_half', 'score95_low', 'score95_high', 'exchange_dead_credits',
                         'exchange95_low', 'exchange95_high', 'own_dead_credits', 'enemy_dead_credits',
                         'own_partial_hp_credits', 'enemy_partial_hp_credits', 'own_shot_deaths',
                         'own_splash_deaths', 'own_crushed_deaths', 'enemy_shot_deaths',
                         'enemy_splash_deaths', 'enemy_crushed_deaths'))
        for key, group in sorted(groups.items()):
            seeds = defaultdict(list)
            for row in group:
                seeds[row['seed']].append(row)
            clusters = []
            for seed_rows in seeds.values():
                if {row['mirror'] for row in seed_rows} != {'0', '1'} or len(seed_rows) != 2:
                    raise RuntimeError('A seed is missing its mirrored start')
                clusters.append((sum((int(row['result']) + 1) / 2 for row in seed_rows),
                                 sum(float(row['enemy_lost_credits']) for row in seed_rows),
                                 sum(float(row['own_lost_credits']) for row in seed_rows)))
            wins = sum(int(row['result']) > 0 for row in group)
            draws = sum(int(row['result']) == 0 for row in group)
            own = sum(value[2] for value in clusters)
            enemy = sum(value[1] for value in clusters)
            scores, ratios = [], []
            rng = random.Random(0x1BF)
            for _ in range(2000):
                sampled = [clusters[rng.randrange(len(clusters))] for _ in clusters]
                scores.append(sum(value[0] for value in sampled) / (2 * len(sampled)))
                denominator = sum(value[2] for value in sampled)
                numerator = sum(value[1] for value in sampled)
                ratios.append(numerator / denominator if denominator else math.inf)
            # One seed is a deterministic fixture, not an inferential confidence interval.
            score_ci = (percentile(scores, 0.025), percentile(scores, 0.975)) if len(clusters) > 1 else ('', '')
            ratio_ci = (percentile(ratios, 0.025), percentile(ratios, 0.975)) if len(clusters) > 1 else ('', '')
            totals = [sum(float(row[name]) for row in group) for name in (
                'own_partial_hp_credits', 'enemy_partial_hp_credits', 'own_shot_deaths',
                'own_splash_deaths', 'own_crushed_deaths', 'enemy_shot_deaths', 'enemy_splash_deaths',
                'enemy_crushed_deaths')]
            writer.writerow((*key, len(group), len(clusters), wins, draws, len(group) - wins - draws,
                             wins / len(group), (wins + draws / 2) / len(group), *score_ci,
                             enemy / own if own else math.inf, *ratio_ci, own, enemy, *totals))
    print('INFANTRY_BALANCE_MATRIX_PASS fights=%d groups=%d summary=%s' %
          (len(rows), len(groups), output / 'summary.csv'))


def collect_rows(roots, output):
    paths = set()
    for root in roots:
        root = root.resolve()
        if root.is_file():
            paths.add(root)
        else:
            paths.update(path for path in root.rglob('fights.csv')
                         if path.resolve() != output / 'fights.csv'
                         and (path.parent / 'provenance.json').is_file())
            paths.update(root.rglob('*.log'))
    rows, evidence, incomplete = {}, [], []
    marker = 'INFANTRY_BALANCE_ROW: '
    for path in sorted(paths):
        raw = path.read_bytes()
        text = raw.decode('utf-8', errors='replace')
        if path.suffix == '.csv':
            samples = list(csv.DictReader(text.splitlines()))
        elif marker in text:
            if 'INFANTRY_BALANCE_MATRIX_PASS' not in text:
                incomplete.append(str(path))
                continue
            samples = [json.loads(line.partition(marker)[2])
                       for line in text.splitlines() if marker in line]
        else:
            continue
        for row in samples:
            identity = tuple(row[key] for key in SAMPLE_KEYS)
            if identity in rows and rows[identity] != row:
                raise RuntimeError('Conflicting duplicate fight evidence: ' + repr(identity))
            rows[identity] = row
        evidence.append({'path': str(path), 'sha256': hashlib.sha256(raw).hexdigest(),
                         'retained_rows': len(samples)})
    if not rows:
        raise RuntimeError('--collect found no completed fight evidence')
    (output / 'collection.json').write_text(json.dumps(
        {'inputs': evidence, 'incomplete_logs': incomplete, 'unique_fights': len(rows)},
        indent=2, sort_keys=True) + '\n')
    return list(rows.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, default=default_build_dir(ROOT))
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--fixture-dir', type=Path)
    parser.add_argument('--prepare-only', action='store_true')
    parser.add_argument('--assertions-only', action='store_true')
    parser.add_argument('--variant', type=int, nargs='+', choices=ARMS, default=list(ARMS))
    parser.add_argument('--pair', nargs='+', choices=PAIRS)
    parser.add_argument('--terrain', nargs='+', choices=('open', 'city'), default=['open', 'city'])
    parser.add_argument('--orders', nargs='+', choices=ORDERS, default=list(ORDERS))
    parser.add_argument('--purchase-mode', choices=('single', 'squad'), default='single')
    parser.add_argument('--budgets', type=int, nargs='+', default=[1800])
    parser.add_argument('--seeds', default=','.join(map(str, SEEDS)))
    parser.add_argument('--seed', action='append', type=int, help='Repeatable single-seed selection; overrides --seeds')
    parser.add_argument('--seed-offset', type=int, default=0)
    parser.add_argument('--seed-count', type=int)
    parser.add_argument('--ticks', type=int, default=10000, help='Bound per exchange, plus at most 200 projectile-drain ticks')
    parser.add_argument('--wall-timeout', type=int, default=180, help='Seconds per arm/terrain process')
    parser.add_argument('--jobs', type=int, default=1, help='Bounded arm/terrain concurrency; CTest shards need only one')
    parser.add_argument('--collect', type=Path, nargs='+',
                        help='Summarize retained shard CSVs or completed queue CTest logs, without running games')
    args = parser.parse_args()
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    if args.collect:
        summarize(collect_rows(args.collect, output), output, print_rows=False)
        return
    if not args.prepare_only:
        # Independent CTest processes can require the same activation fixture concurrently.
        # Share the sealed binary, never mutable logs/checks/provenance from a live run.
        output = Path(tempfile.mkdtemp(prefix='run-', dir=output))
    try:
        seeds = args.seed if args.seed is not None else [int(value) for value in args.seeds.split(',')]
    except ValueError:
        parser.error('--seeds must be comma-separated integers')
    if (not seeds or len(set(seeds)) != len(seeds) or any(value < 0 or value > 0x7fffffff for value in seeds)
            or args.seed_offset < 0 or (args.seed_count is not None and args.seed_count <= 0)):
        parser.error('Invalid deterministic seed selection')
    args.seeds = seeds[args.seed_offset:None if args.seed_count is None else args.seed_offset + args.seed_count]
    if not args.seeds:
        parser.error('Empty seed shard')
    if (not 1 <= args.jobs <= 4 or not 100 <= args.ticks <= 20000 or args.wall_timeout <= 0
            or any(budget <= 0 or budget > 3600 for budget in args.budgets)):
        parser.error('Invalid bound: jobs 1..4, ticks 100..20000, budgets 1..3600')
    for values in (args.variant, args.terrain, args.orders, args.budgets):
        if len(set(values)) != len(values):
            parser.error('Repeated arms, terrains, orders or budgets are not independent samples')
    pairs = args.pair or list(SQUAD_PAIRS if args.purchase_mode == 'squad' else PAIRS)
    if len(set(pairs)) != len(pairs) or (args.purchase_mode == 'squad' and any(pair not in SQUAD_PAIRS for pair in pairs)):
        parser.error('Squad-budget diagnostic supports Soldier/Trooper vs Tank/Trike, without duplicated pairs')
    if args.orders == ['forced_crush'] and not any(pair.endswith(('-tank', '-launcher')) for pair in pairs):
        parser.error('Forced tracked assault requires a Tank or Launcher opponent')
    build = args.build_dir.resolve()
    require_free_space(sweep='if-low')
    processes.install_signal_handlers()
    directory = args.fixture_dir.resolve() if args.fixture_dir else build / 'infantry-balance-fixture'
    binary = fixture(build, output, directory, bool(args.fixture_dir and not args.prepare_only))
    if args.prepare_only:
        return
    source_sha = run(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], check=True,
                     capture_output=True, text=True).stdout.strip()
    reference = json.loads((output / 'fixture-reference.json').read_text())
    args.probe_hash = reference['binary_sha256']
    (output / 'provenance.json').write_text(json.dumps(
        {'source_sha': source_sha, 'fixture': reference, 'arguments': {
            'variants': args.variant, 'pairs': pairs, 'terrains': args.terrain, 'orders': args.orders,
            'purchase_mode': args.purchase_mode, 'budgets': args.budgets, 'seeds': args.seeds,
            'tick_cap': args.ticks, 'confidence': 'seed-cluster percentile bootstrap; mirrored starts retained'}},
        indent=2, sort_keys=True) + '\n')
    with scratch_dir('infantry-balance-probe') as scratch:
        if args.assertions_only:
            play(binary, output / 'assertions', scratch / 'profile-assertions', source_sha,
                 args, 0, 'open', [], assertions=True)
            return
        jobs = [(variant, terrain) for variant in args.variant for terrain in args.terrain]

        def execute(job):
            variant, terrain = job
            name = 'arm-%d-%s' % (variant, terrain)
            try:
                return play(binary, output / name, scratch / ('profile-' + name), source_sha,
                            args, variant, terrain, pairs)
            except BaseException:
                processes.cancel()
                raise

        rows = []
        try:
            with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as executor:
                for result in executor.map(execute, jobs):
                    rows.extend(result)
        except BaseException:
            processes.cancel()
            raise
    summarize(rows, output)


if __name__ == '__main__':
    main()
