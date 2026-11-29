#!/usr/bin/env python3
"""Check on real units that a harvester carrying spice reaches its refinery and unloads in bounded time.

Stefan's 3v3 Civilization Wars seed (2026-11-29) left a Dune City harvester holding 584 spice
shuttling between two spice tiles for the rest of the game: the harvester took a route that was not
requested, searched or stepped yet for a blocked one and dropped its job. For Harvester under each
mod (and Tornie's RebelHarvester): a route held in the path scheduler keeps the job and then harvests;
584 cargo in a sparse field fills, returns and unloads within three game minutes; a full load
unloads within two (tests/units/harvester-delivery-probe.inc).

Requires the existing Ninja Release build and bundled game assets. Uses an isolated profile and
dummy SDL drivers. Logs and the test executable are retained in --output-dir.
"""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import NATIVE_TARGET, native_build_commands, native_probe_binary, native_probe_includes  # noqa: E402
NATIVE_INCLUDES = ''.join('#include "' + p.as_posix() + '"\n' for p in native_probe_includes(root))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path)
parser.add_argument('--mods', default='vanilla,dunecity,Tornie')
args = parser.parse_args()
build = args.build_dir.resolve()
out = args.output_dir.resolve() if args.output_dir else Path(tempfile.mkdtemp(prefix='dunecity-harvester-delivery-'))
out.mkdir(parents=True, exist_ok=True)
subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
lines = native_build_commands(build)
main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
if main.count(needle) != 1:
    raise RuntimeError('Main menu entry changed; update the test injection point.')
main = main.replace(needle, 'int menuResult = runHarvesterDeliveryProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))', 'if(false && shouldPlayIntro && (bFirstInit==true))')
pos = main.index('int main(')
include = root / 'tests/units/harvester-delivery-probe.inc'
main = main[:pos] + NATIVE_INCLUDES + '#include "' + str(include) + '"\n' + main[pos:]
source = out / 'harvester-delivery-probe-main.cpp'
source.write_text(main)
cc = shlex.split(next(line for line in lines if ' -c ' in line and '/src/main.cpp' in line))
# Test compilation must not overwrite Ninja's production dependency records.
for option in ('-include', '-MT', '-MF'):
    if option in cc:
        i = cc.index(option)
        del cc[i:i + 2]
for option in ('-MD', '-MMD'):
    if option in cc:
        cc.remove(option)
obj = out / 'harvester-delivery-probe-main.o'
cc[cc.index('-o') + 1] = str(obj)
cc[cc.index('-c') + 1] = str(source)
cc.append('-fno-access-control')  # Reads the harvesters' private job state; this binary only.
binary = native_probe_binary(build, out, 'harvester-delivery-probe')
link = shlex.split(next(line for line in lines if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
link = [str(obj) if arg.endswith('/main.cpp.o') else arg for arg in link]
with (out / 'build.log').open('w') as log:
    subprocess.run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    subprocess.run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
failed = []
for mod in [name for name in args.mods.split(',') if name]:
    env = dict(os.environ, DUNECITY_USERDIR=str(out / ('profile-' + mod)),
               SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', HARVESTER_DELIVERY_PROBE_MOD=mod)
    logfile = out / ('run-' + mod + '.log')
    with logfile.open('w') as log:
        done = subprocess.run([str(binary), '--window', '--showlog'], cwd=out, env=env,
                              stdout=log, stderr=subprocess.STDOUT, timeout=600)
    text = logfile.read_text(errors='replace')
    for line in text.splitlines():
        if 'HARVESTER_DELIVERY_CASE:' in line or 'HARVESTER_DELIVERY_PROBE_' in line:
            print(mod + ': ' + line[line.index('HARVESTER_DELIVERY_'):])
    if done.returncode != 0 or 'HARVESTER_DELIVERY_PROBE_PASS:' not in text \
            or 'HARVESTER_DELIVERY_PROBE_FAIL:' in text:
        failed.append(str(logfile))
subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
if failed:
    raise RuntimeError('Harvester delivery probe failed: ' + ', '.join(failed))
print('Harvester delivery verified for: ' + args.mods + '. Logs: ' + str(out))
