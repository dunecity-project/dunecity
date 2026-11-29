#!/usr/bin/env python3
"""Launcher rockets against static targets: hit rate, damage per volley and time to kill.

Stefan, 2026-11-30: "launcher missiles they just seem way less good compared to original dune legacy
ones ... can you double double check against dune dynasty and open dune".

Builds tests/units/launcher-accuracy-probe.inc into a private copy of the existing native build and
plays it headless. First the launch-heading check: real Launchers, Deviators and a Combat Tank fire
through UnitBase::attack, and every Launcher and Deviator rocket must leave heading at its target's
centre (protocol 255, as Dune Dynasty and OpenDUNE aim) while the Tank's shell keeps the nearest tile.
Then one Launcher at a time fires real pairs (UnitBase::attack, Bullet, Map::damage) at a static Tank,
a 1x1 Rocket Turret, a 2x2 Windtrap and a 3x2 Heavy Factory, 3, 6 and 9 tiles beyond the target's
edge, from eight directions. Arms (see the .inc): now, original (the "Original Dune II damage" rule),
nearest (a building aimed at its nearest tile, as before protocol 255), legacy (upstream Dune Legacy)
and city758 (DuneCity 1.0.758, before the Dynasty alignment). Four real Launchers then kill each
target with its real hit points at the natural cadence.

Time to kill for every arm is also modelled from that arm's own rockets and its own cadence (Monte
Carlo); the four-Launcher model must agree with the real kill runs, which validates the model for
the Legacy arms, whose code no longer runs in the game.

Outputs in --output-dir: <mod>-headings.csv (one row per heading-check shot), <mod>-rockets.csv (one
row per rocket), <mod>-kills.csv, summary.csv, summary.md (also printed).
"""
import argparse
import collections
import csv
import os
from pathlib import Path
import random
import shlex
import statistics
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import NATIVE_TARGET, native_build_commands, native_probe_binary, native_probe_includes  # noqa: E402

NATIVE_INCLUDES = ''.join('#include "' + p.as_posix() + '"\n' for p in native_probe_includes(root))
BASE_INI = ('[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
            'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
            'Player Name = Launcher tester\n')
CYCLE = 0.016
# Pair gap and pair period in 16 ms cycles: the current Launcher (Dynasty's 12 s, docs/weapon-reload-
# comparison.md) and the pre-Dynasty one (WeaponReloadTime 360, second rocket 15 cycles later).
CADENCE = {'now': (18, 768), 'original': (18, 768), 'nearest': (18, 768), 'legacy': (15, 360), 'city758': (15, 360)}
ARM_TEXT = {
    'now': 'DuneCity now (City ground damage, centre aim at buildings)',
    'original': 'DuneCity + Original Dune II damage (Dynasty damage)',
    'nearest': 'nearest-tile aim at buildings (before protocol 255)',
    'legacy': 'Dune Legacy upstream 3f68ac17',
    'city758': 'DuneCity 1.0.758 (before the Dynasty change)',
}


def build_probe(build, out):
    subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
    commands = native_build_commands(build)
    main = (root / 'src/main.cpp').read_text(encoding='utf-8')
    needle = 'int menuResult = MainMenu().showMenu();'
    if main.count(needle) != 1:
        raise RuntimeError('Main-menu injection point changed; update the launcher accuracy runner.')
    main = main.replace(needle, 'int menuResult = runLauncherAccuracyProbe();')
    main = main.replace('if(shouldPlayIntro && (bFirstInit==true))', 'if(false && shouldPlayIntro && (bFirstInit==true))')
    position = main.index('int main(')
    main = (main[:position] + NATIVE_INCLUDES + '#include "'
            + (root / 'tests/units/launcher-accuracy-probe.inc').as_posix() + '"\n' + main[position:])
    source, obj = out / 'launcher-accuracy-main.cpp', out / 'launcher-accuracy-main.o'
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
    compile_command.append('-fno-access-control')  # weapon timers, explosion types and match options
    binary = native_probe_binary(build, out, 'launcher-accuracy-probe')
    link = shlex.split(next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line))
    link = link[link.index('&&') + 1:]
    link = link[:link.index('&&')]
    link[link.index('-o') + 1] = str(binary)
    link = [str(obj) if argument.endswith('/main.cpp.o') else argument for argument in link]
    with (out / 'build.log').open('w') as log:
        subprocess.run(compile_command, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
        subprocess.run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
    return binary


def play(binary, out, mod, pairs, seeds):
    profile = Path(tempfile.mkdtemp(prefix='profile-' + mod + '-', dir=out))
    (profile / 'Dune City.ini').write_text(BASE_INI + 'Custom Game Mod = ' + mod + '\n', encoding='utf-8')
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
               SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1', LAUNCHER_PROBE_MOD=mod,
               LAUNCHER_PROBE_OUT=str(out), LAUNCHER_PROBE_PAIRS=str(pairs), LAUNCHER_PROBE_KILL_SEEDS=str(seeds))
    logfile = out / ('run-' + mod + '.log')
    with logfile.open('w') as log:
        subprocess.run([str(binary), '--window', '--showlog'], cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT,
                       check=True, timeout=3000)
    log = logfile.read_text(errors='replace')
    for marker in ('LAUNCHER_HEADING_CHECK: ', 'LAUNCHER_ACCURACY_PROBE_PASS: ' + mod):
        if marker not in log:
            raise RuntimeError('Missing launcher probe result ' + marker.strip() + ': ' + str(logfile))
    print(next(line for line in log.splitlines() if 'LAUNCHER_HEADING_CHECK: ' in line).strip())


def model_kill(samples, arm, hitpoints, launchers, rng, trials=2000, pairs=300):
    """Seconds from the first rocket to the killing impact, from this arm's own rockets and cadence.
    A pair lands before the next is fired (gap + flight < period), so pairs are summed in order."""
    gap, period = CADENCE[arm]
    times = []
    for _ in range(trials):
        total, killed = 0, float('inf')
        for k in range(pairs):
            volley = []
            for _ in range(launchers):
                for second in (0, 1):
                    damage, flight = rng.choice(samples)
                    volley.append((k * period + second * gap + flight, damage))
            for at, damage in sorted(volley):
                total += damage
                if total >= hitpoints:
                    killed = at * CYCLE
                    break
            if killed != float('inf'):
                break
        times.append(killed)
    return statistics.mean(times), statistics.median(times)


def summarise(out, mod):
    rockets = collections.defaultdict(list)
    with (out / (mod + '-rockets.csv')).open() as f:
        for row in csv.DictReader(f):
            rockets[(row['arm'], row['target'], int(row['range']))].append(row)
    kills = collections.defaultdict(list)
    hitpoints = {}
    with (out / (mod + '-kills.csv')).open() as f:
        for row in csv.DictReader(f):
            hitpoints[row['target']] = int(row['hitpoints'])
            kills[(row['arm'], row['target'], int(row['range']))].append(float(row['seconds']))
    rng = random.Random(20261130)
    rows = []
    for (arm, target, distance), shots in sorted(rockets.items(), key=lambda item: (item[0][1], item[0][2], list(CADENCE).index(item[0][0]))):
        damage = [int(s['damage']) for s in shots]
        samples = [(int(s['damage']), int(s['flight_cycles'])) for s in shots]
        hp = hitpoints[target]
        one = model_kill(samples, arm, hp, 1, rng)
        four = model_kill(samples, arm, hp, 4, rng)
        engine = kills.get((arm, target, distance), [])
        rows.append({
            'mod': mod, 'arm': arm, 'target': target, 'range': distance, 'rockets': len(shots),
            'hit_rate': sum(d > 0 for d in damage) / len(shots),
            'centre_band': sum(float(s['off_dynasty_tiles']) < 0.25 for s in shots) / len(shots),
            'damage_per_rocket': statistics.mean(damage),
            'damage_per_volley': 2 * statistics.mean(damage),
            'median_miss_tiles': statistics.median(float(s['off_tiles']) for s in shots),
            'flight_s': statistics.mean(int(s['flight_cycles']) for s in shots) * CYCLE,
            'self_hits': sum(int(s['self_damage']) > 0 for s in shots) / len(shots),
            'hitpoints': hp,
            'model_ttk_1_mean_s': one[0], 'model_ttk_1_median_s': one[1],
            'model_ttk_4_mean_s': four[0], 'model_ttk_4_median_s': four[1],
            'engine_ttk_4_mean_s': statistics.mean(engine) if engine and min(engine) >= 0 else '',
            'engine_runs': len(engine),
        })
    with (out / 'summary.csv').open('w', newline='') as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    lines = ['# Launcher accuracy (%s)' % mod, '',
             'Per rocket: share that damaged the target, mean damage, damage per two-rocket volley, median miss',
             'distance from the aim point. Time to kill: seconds from the first rocket, one Launcher and four,',
             'modelled from each arm\'s own rockets and cadence; "real 4" is the measured four-Launcher kill run.', '',
             '| target | range | arm | hit % | dmg/rocket | dmg/volley | miss (tiles) | TTK 1 (s) | TTK 4 (s) | real 4 (s) |',
             '|---|---:|---|---:|---:|---:|---:|---:|---:|---:|']
    for r in rows:
        real = '%.1f' % r['engine_ttk_4_mean_s'] if r['engine_ttk_4_mean_s'] != '' else ''
        lines.append('| %s | %d | %s | %.0f | %.1f | %.1f | %.2f | %.1f | %.1f | %s |' % (
            r['target'], r['range'], r['arm'], 100 * r['hit_rate'], r['damage_per_rocket'], r['damage_per_volley'],
            r['median_miss_tiles'], r['model_ttk_1_mean_s'], r['model_ttk_4_mean_s'], real))
    lines += ['', 'Arms:'] + ['- %s: %s' % (k, v) for k, v in ARM_TEXT.items()]
    (out / 'summary.md').write_text('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--build-dir', type=Path, default=root / 'build')
    parser.add_argument('--output-dir', type=Path)
    parser.add_argument('--mod', default='dunecity')
    parser.add_argument('--pairs', type=int, default=25, help='real pairs per direction (rockets: 16x per arm/target/range)')
    parser.add_argument('--kill-seeds', type=int, default=6)
    args = parser.parse_args()
    build = args.build_dir.resolve()
    out = (args.output_dir or Path(tempfile.mkdtemp(prefix='launcher-accuracy-'))).resolve()
    out.mkdir(parents=True, exist_ok=True)
    binary = build_probe(build, out)
    play(binary, out, args.mod, args.pairs, args.kill_seeds)
    summarise(out, args.mod)
    print('Launcher accuracy probe passed. Results: ' + str(out))


if __name__ == '__main__':
    main()
