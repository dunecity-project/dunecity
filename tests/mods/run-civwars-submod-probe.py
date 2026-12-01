#!/usr/bin/env python3
"""Civilization Wars is Dune City's submod: an update moves it onto Dune City's rules.

Stefan, 2026-11-29: "civ wars. we want to make this a submod. it should have all changes we make for
dunecity and then its own specific ones". One profile is started by two copies of the real game
that differ only in what they ship (tests/mods/civwars-submod-probe.inc):

  old       the CivWars bundle from before it was a submod, and QuantBot defaults with
            GarrisonGrowRelease=0. It starts a Civ Wars match and saves it.
  current   the build's CivWars bundle (Parent Mod = dunecity), and QuantBot defaults with
            GarrisonGrowRelease=1, as the Air's DEV_SWITCHES edit them. Civ Wars must play Dune
            City's files and choices with its own Research Lab; the old save keeps its rules.
"""
import argparse
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import (NATIVE_TARGET, native_build_commands, native_build_data_dir,  # noqa: E402
                           native_probe_binary, native_probe_data_dir, native_probe_includes,
                           native_probe_relative)

parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path)
args = parser.parse_args()
build = args.build_dir.resolve()
out = args.output_dir.resolve() if args.output_dir else Path(tempfile.mkdtemp(prefix='dunecity-civwars-submod-'))
if out.exists():
    shutil.rmtree(out)   # profiles and data directories of an earlier run are not this run's input
out.mkdir(parents=True)

# The CivWars bundle as shipped before it became a submod (mods/CivWars at 6197cf177).
OLD_MOD_INI = ('[Mod]\nDisplay Name = Civilization Wars\nAuthor = Stefan\n'
               'Description = DuneCity city economy with Research Lab tech progression, respawning sandworms '
               'and trooper anti-air. Play on any scenario; map and lobby tech levels are unchanged.\n'
               'Version = 1.0\nGame Version = 1.0.864\nBase Mod = dunecity\nEnables City Mode = true\n')
OLD_GAME_OPTIONS = ('# Civilization Wars: DuneCity economy and research on any authored scenario.\n[Game Options]\n'
                    'Game Speed = 16\nConcrete Required = false\nFog of War = false\nStart with Explored Map = true\n'
                    'Instant Build = false\nOnly One Palace = false\nRocket-Turrets Need Power = true\n'
                    'Sandworms Respawn = true\nKilled Sandworms Drop Spice = true\nManual Carryall Drops = true\n'
                    'Maximum Number of Units Override = 0\nMaximum Number of Harvesters Override = -1\n'
                    'Immortal Human Player = false\nCity Effects = true\nResearch Lab = true\nTrooper Anti-Air = true\n')


def bundled_mods(data):
    """Where the build's bundled mods sit relative to its data directory (findBundledModPath)."""
    for above in ('.', '..', '../..', '../../..'):
        if (data / above / 'mods/dunecity/graphics_skins').is_dir():
            return above, (data / above / 'mods').resolve()
    raise RuntimeError('The build has no bundled mods beside its data directory')


def install_build(name, binary, data, grow, civwars):
    """A copy of the program whose data ships CIVWARS and GarrisonGrowRelease=GROW; the rest is the build's."""
    target = out / native_probe_relative(name)
    target.parent.mkdir(parents=True)
    shutil.copy2(binary, target)
    own = native_probe_data_dir(out, name)
    own.mkdir(parents=True, exist_ok=True)
    above, mods = bundled_mods(data)
    for entry in data.iterdir():
        if entry.name not in ('config', 'mods'):
            (own / entry.name).symlink_to(entry.resolve(), target_is_directory=entry.is_dir())
    shutil.copytree(data / 'config', own / 'config')
    quantbot = own / 'config/QuantBot Config.ini.default'
    text, count = re.subn(r'(?m)^GarrisonGrowRelease=.*$', f'GarrisonGrowRelease={grow}', quantbot.read_text())
    if count != 1:
        raise RuntimeError('The shipped QuantBot defaults no longer have one GarrisonGrowRelease key')
    quantbot.write_text(text)
    own_mods = Path(os.path.normpath(own / above / 'mods'))
    own_mods.mkdir(parents=True)
    for entry in mods.iterdir():
        if entry.name != 'CivWars':
            (own_mods / entry.name).symlink_to(entry.resolve(), target_is_directory=entry.is_dir())
    (own_mods / 'CivWars').mkdir()
    for file, text in civwars.items():
        (own_mods / 'CivWars' / file).write_text(text)
    return target


subprocess.run(['python3', str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
lines = native_build_commands(build)
main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
if main.count(needle) != 1:
    raise RuntimeError('Main menu entry changed; update the test injection point.')
main = main.replace(needle, 'int menuResult = runCivWarsSubmodProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))', 'if(false && shouldPlayIntro && (bFirstInit==true))')
position = main.index('int main(')
main = (main[:position] + ''.join('#include "' + p.as_posix() + '"\n' for p in native_probe_includes(root))
        + '#include "' + str(root / 'tests/mods/civwars-submod-probe.inc') + '"\n' + main[position:])
source = out / 'civwars-submod-probe-main.cpp'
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
obj = out / 'civwars-submod-probe-main.o'
cc[cc.index('-o') + 1] = str(obj)
cc[cc.index('-c') + 1] = str(source)
cc.append('-fno-access-control')  # The Start handler is private.
probe_binary = native_probe_binary(build, out, 'civwars-submod-probe')
link = shlex.split(next(line for line in lines if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(probe_binary)
link = [str(obj) if arg.endswith('/main.cpp.o') else arg for arg in link]
with (out / 'build.log').open('w') as log:
    subprocess.run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    subprocess.run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)

data = native_build_data_dir(build)
_, shipped_mods = bundled_mods(data)
current_civwars = {f.name: f.read_text() for f in (shipped_mods / 'CivWars').iterdir() if f.is_file()}
if 'Parent Mod = dunecity' not in current_civwars.get('mod.ini', ''):
    raise RuntimeError('The build does not ship CivWars as a Dune City submod')
binaries = {
    'old': install_build('civwars-old', probe_binary, data, 0,
                         {'mod.ini': OLD_MOD_INI, 'GameOptions.ini': OLD_GAME_OPTIONS}),
    'current': install_build('civwars-current', probe_binary, data, 1, current_civwars),
}
profile = out / 'profile'
(profile / 'save').mkdir(parents=True)
(profile / 'Dune City.ini').write_text(
    '[General]\nPlay Intro = false\nDiagnostic Logs = true\n'
    '[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n')
save = profile / 'save/civwars-submod-probe.dls'


def run(stage, **extra):
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
               CIVWARS_SUBMOD_PROBE_STAGE=stage, CIVWARS_SUBMOD_PROBE_SAVE=str(save), **extra)
    logfile = out / f'{stage}.log'
    with logfile.open('w') as log:
        result = subprocess.run([str(binaries[stage]), '--window', '--showlog'], cwd=out, env=env,
                                stdout=log, stderr=subprocess.STDOUT, timeout=300)
    text = logfile.read_text(errors='replace')
    if result.returncode == 0 and f'CIVWARS_SUBMOD_PROBE_PASS: stage={stage}' in text:
        print(f'PASS {stage}')
        return text
    reason = re.findall(r'CIVWARS_SUBMOD_PROBE_FAIL: (.*)', text)
    print(f'FAIL {stage}: ' + (reason[-1] if reason else f'exit {result.returncode}, see {logfile}'))
    sys.exit(1)


old = re.search(r'CIVWARS_SUBMOD_PROBE_OLD: revision=([0-9a-f]{64}) config_hash=(\S+)', run('old'))
run('current', CIVWARS_SUBMOD_PROBE_OLD_REVISION=old.group(1), CIVWARS_SUBMOD_PROBE_OLD_CONFIG_HASH=old.group(2))
subprocess.run(['python3', str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
print(f'Civilization Wars submod checks passed. Logs: {out}')
