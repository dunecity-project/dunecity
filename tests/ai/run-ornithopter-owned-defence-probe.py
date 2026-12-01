#!/usr/bin/env python3
"""Ornithopters defend only zones their house originally built, never a captured zone (garrison or outside).

Stefan: "ornithopters should not rush to defend captured enemy buildings that are garrisonned.
only buildings which are originally owned by them, not captured ones".

Uses the configured production objects/assets, replacing main.cpp only; the native assertions in
ornithopter-owned-defence-probe.inc decide the result, this runner rechecks the recorded rows.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
sys.path.insert(0, str(root / 'tests/menu'))
from probe_profile import (NATIVE_TARGET, discard_profile_assets, native_build_commands,
                           native_probe_binary, native_probe_includes, require_free_space, scratch_dir)
from probe_process import processes, run

DIFFICULTIES = ('easy', 'medium', 'hard', 'brutal')
NONE_ID = 0xFFFFFFFF  # ObjectPointer with no target
CASES = {prefix + level for prefix in ('both_attacked_', 'captured_only_', 'outside_only_') for level in DIFFICULTIES}


def fields(line):
    return {key: int(value) if re.fullmatch(r'-?\d+', value) else value
            for key, value in re.findall(r'(\w+)=([^\s]+)', line)}


def require(ok, why):
    if not ok:
        raise RuntimeError(why)


processes.install_signal_handlers()
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path, required=True)
parser.add_argument('--wall-timeout', type=int, default=240)
args = parser.parse_args()
build, out = args.build_dir.resolve(), args.output_dir.resolve()
out.mkdir(parents=True, exist_ok=True)
require_free_space()
run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
commands = native_build_commands(build)
main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
require(main.count(needle) == 1, 'Main menu assertion injection point changed')
main = main.replace(needle, 'int menuResult = runOrnithopterOwnedDefenceProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))',
                    'if(false && shouldPlayIntro && (bFirstInit==true))')
position = main.index('int main(')
includes = ''.join('#include "' + path.as_posix() + '"\n' for path in native_probe_includes(root))
includes += '#include "' + str(root / 'tests/ai/ornithopter-owned-defence-probe.inc') + '"\n'
source, obj = out / 'ornithopter-owned-main.cpp', out / 'ornithopter-owned-main.o'
source.write_text(main[:position] + includes + main[position:], encoding='utf-8')
cc = shlex.split(next(line for line in commands if ' -c ' in line and '/src/main.cpp' in line))
for option in ('-include', '-MT', '-MF'):
    if option in cc:
        index = cc.index(option)
        del cc[index:index + 2]
for option in ('-MD', '-MMD'):
    if option in cc:
        cc.remove(option)
cc[cc.index('-o') + 1] = str(obj)
cc[cc.index('-c') + 1] = str(source)
cc.append('-fno-access-control')
binary = native_probe_binary(build, out, 'ornithopter-owned-defence-probe')
link = shlex.split(next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
main_objects = [index for index, argument in enumerate(link) if argument.endswith('/main.cpp.o')]
require(len(main_objects) == 1, 'Production link must contain exactly one main object')
link[main_objects[0]] = str(obj)
with (out / 'build.log').open('w') as log:
    run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)

with scratch_dir('ornithopter-owned-defence-probe') as scratch:
    profile = scratch / 'profile'
    profile.mkdir()
    (profile / 'Dune City.ini').write_text(
        '[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
        'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
        'Player Name = Hold observer\n', encoding='utf-8')
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1')
    try:
        with (out / 'run.log').open('w') as log:
            done = run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env,
                       stdout=log, stderr=subprocess.STDOUT, timeout=args.wall_timeout)
    finally:
        discard_profile_assets(profile)

passed, failed, results, summaries = set(), [], {}, []
for line in (out / 'run.log').read_text(errors='replace').splitlines():
    if 'ORNI_OWNED_' not in line:
        continue
    line = line[line.index('ORNI_OWNED_'):]
    print(line, flush=True)
    row = fields(line)
    if line.startswith('ORNI_OWNED_CASE:'):
        passed.add(row['name'])
    elif line.startswith('ORNI_OWNED_FAIL:'):
        failed.append(line)
    elif line.startswith('ORNI_OWNED_RESULT:'):
        results[row['name']] = row
    elif line.startswith('ORNI_OWNED_PASS:'):
        summaries.append(row)
(out / 'observations.json').write_text(json.dumps({'returncode': done.returncode, 'results': results,
                                                    'failures': failed}, indent=2) + '\n', encoding='utf-8')
require(not failed, 'Native cases failed: ' + '; '.join(failed))
require(done.returncode == 0, 'Native probe exited %d' % done.returncode)
require(passed == CASES and set(results) == CASES, 'Missing cases: %s' % sorted(CASES - passed))
require(summaries == [{'cases': len(CASES), 'failures': 0}], 'Native summary differs')
for name, row in results.items():
    # Real effects, not selection alone: the captured lot was really hit, and never answered from the air.
    require(row['captured_hits'] > 0 and row['captured_target_steps'] == 0 and row['ai_passes'] >= 8,
            name + ': captured lot not hit, answered by the ornithopter, or too few controller passes')
    if name.startswith('both_attacked_'):
        require(row['own_hits'] > 0 and row['own_target_steps'] == row['steps'] > 0
                and row['final_target'] == row['own_attacker'],
                name + ': the ornithopter did not defend the own lot throughout')
    else:
        require(row['final_target'] == NONE_ID, name + ': an ornithopter defence was ordered for the captured lot')
print('Ornithopter owned-zone defence passed. Evidence: ' + str(out), flush=True)
