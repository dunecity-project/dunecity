#!/usr/bin/env python3
"""Check the Palace panel's READY button through the player's own path.

Stefan, 2026-11-29: "the deploy button on freeman worms does not work. it has obviously never been
tested". Each case clicks the charged Palace's button where it is drawn on the sidebar, with real SDL
mouse events through Game::doInput, and checks the effect: the Fremen worm comes up (and the Atreides
warriors, the Ordos saboteur, the Harkonnen Death Hand through its target click), the charge restarts
and the button goes; a button that cannot be pressed (the house's worm is still out, or the player is
spectating) does not say READY but why, and sends nothing. QuantBot fires the same Palaces itself.
(tests/units/palace-ready-click-probe.inc)

Requires the existing Ninja Release build and bundled game assets. Uses an isolated profile and dummy
SDL drivers. Logs and the test executable are retained in --output-dir.

--overlay-source recompiles the named production sources from this checkout into the probe, and the
checkout's own include/ and src/ come first on the include path, so a change can be checked before the
shared tree is rebuilt.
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
parser.add_argument('--mods', default='vanilla,dunecity')
parser.add_argument('--overlay-source', action='append', default=[],
                    help='Production source (e.g. src/structures/Palace.cpp) to compile from this checkout '
                         'into the probe instead of linking the build tree\'s object')
parser.add_argument('--expect-failure', action='store_true',
                    help='Require the probe to fail: for showing the pre-fix behaviour of an older build')
args = parser.parse_args()
build = args.build_dir.resolve()
out = args.output_dir.resolve() if args.output_dir else Path(tempfile.mkdtemp(prefix='dunecity-palace-ready-click-probe-'))
out.mkdir(parents=True, exist_ok=True)
subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
lines = native_build_commands(build)


def compile_command(production):
    """The production compile of one source, with Ninja's dependency bookkeeping removed."""
    for line in lines:
        if ' -c ' not in line:
            continue
        argv = shlex.split(line)
        if '-c' in argv and argv[argv.index('-c') + 1].endswith('/' + production):
            break
    else:
        raise RuntimeError('No compile command for ' + production)
    for option in ('-include', '-MT', '-MF'):
        if option in argv:
            i = argv.index(option)
            del argv[i:i + 2]
    for option in ('-MD', '-MMD'):
        if option in argv:
            argv.remove(option)
    # This checkout's headers first (the same tree when the build is this checkout's own), after
    # the compiler and its ccache launcher.
    at = 2 if Path(argv[0]).name == 'ccache' else 1
    argv[at:at] = ['-I' + str(root / 'include'), '-I' + str(root / 'src')]
    return argv


main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
if main.count(needle) != 1:
    raise RuntimeError('Main menu entry changed; update the test injection point.')
main = main.replace(needle, 'int menuResult = runPalaceReadyClickProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))', 'if(false && shouldPlayIntro && (bFirstInit==true))')
pos = main.index('int main(')
include = root / 'tests/units/palace-ready-click-probe.inc'
main = main[:pos] + NATIVE_INCLUDES + '#include "' + str(include) + '"\n' + main[pos:]
source = out / 'palace-ready-click-probe-main.cpp'
source.write_text(main)
# The probe charges the Palace through its private weapon timer; only this diagnostic binary may.
units = [(source, 'src/main.cpp', ['-fno-access-control'])]
units += [(root / production, production, []) for production in args.overlay_source]
binary = native_probe_binary(build, out, 'palace-ready-click-probe')
link = shlex.split(next(line for line in lines if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
with (out / 'build.log').open('w') as log:
    for actual, production, extra in units:
        cc = compile_command(production)
        obj = out / (Path(production).name + '.o')
        cc[cc.index('-o') + 1] = str(obj)
        cc[cc.index('-c') + 1] = str(actual)
        cc.extend(extra)
        subprocess.run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
        # CMake names objects after the path below src/: src/structures/Palace.cpp -> .../structures/Palace.cpp.o
        suffix = '/' + production[len('src/'):] + '.o'
        hits = [i for i, argument in enumerate(link) if argument.endswith(suffix)]
        if len(hits) != 1:
            raise RuntimeError('Link line carries ' + str(len(hits)) + ' objects for ' + production)
        link[hits[0]] = str(obj)
    subprocess.run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)

mods = [mod for mod in args.mods.split(',') if mod]
for mod in mods:
    env = dict(os.environ, DUNECITY_USERDIR=str(out / ('profile-' + mod)),
               SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', PALACE_READY_PROBE_MOD=mod)
    logfile = out / ('run-' + mod + '.log')
    with logfile.open('w') as log:
        done = subprocess.run([str(binary), '--window', '--showlog'], cwd=out, env=env,
                              stdout=log, stderr=subprocess.STDOUT, timeout=600)
    text = logfile.read_text(errors='replace')
    for line in text.splitlines():
        if 'PALACE_READY_' in line:
            print(mod + ': ' + line[line.index('PALACE_READY_'):])
    passed = done.returncode == 0 and 'PALACE_READY_PROBE_PASS:' in text and 'PALACE_READY_PROBE_FAIL:' not in text
    if passed == args.expect_failure:
        raise RuntimeError(('Palace READY probe passed although a failure was expected: ' if passed
                            else 'Palace READY probe failed: ') + str(logfile))
subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
print('Palace READY ' + ('failed as expected' if args.expect_failure else 'passed')
      + ' in ' + ', '.join(mods) + '. Logs: ' + str(out))
