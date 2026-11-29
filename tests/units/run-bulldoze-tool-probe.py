#!/usr/bin/env python3
"""Check the sidebar Bulldoze tool (tests/units/bulldoze-tool-probe.inc) at 640x480, 854x480 and 1280x720.

The real sidebar icon and real SDL mouse drags through Game::doInput in a Dune City game: the icon row's
place in the sidebar, the preview, the commands a sweep sends, what game cycles then remove (own
buildings, zones and roads only; a garrison walks out unharmed first), a single click, the cancel paths
and the road command's authority. bulldoze-preview-<size>.png show the preview for a person to look at.

Requires the existing Ninja Release build and bundled game assets. Uses an isolated profile and dummy
SDL drivers. Logs, pictures and the test executable are kept in --output-dir.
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
from probe_profile import discard_profile_assets, require_free_space, scratch_dir  # noqa: E402
NATIVE_INCLUDES = ''.join('#include "' + p.as_posix() + '"\n' for p in native_probe_includes(root))
SIZES = ((640, 480), (854, 480), (1280, 720))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--output-dir', type=Path)
parser.add_argument('--wall-timeout', type=int, default=240, help='seconds for each screen size')
args = parser.parse_args()
build = args.build_dir.resolve()
out = args.output_dir.resolve() if args.output_dir else Path(tempfile.mkdtemp(prefix='dunecity-bulldoze-tool-probe-'))
out.mkdir(parents=True, exist_ok=True)
require_free_space()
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
    return argv


main = (root / 'src/main.cpp').read_text()
needle = 'int menuResult = MainMenu().showMenu();'
if main.count(needle) != 1:
    raise RuntimeError('Main menu entry changed; update the test injection point.')
main = main.replace(needle, 'int menuResult = runBulldozeToolProbe();')
main = main.replace('if(shouldPlayIntro && (bFirstInit==true))', 'if(false && shouldPlayIntro && (bFirstInit==true))')
pos = main.index('int main(')
include = root / 'tests/units/bulldoze-tool-probe.inc'
main = main[:pos] + NATIVE_INCLUDES + '#include "' + str(include) + '"\n' + main[pos:]
source = out / 'bulldoze-tool-probe-main.cpp'
source.write_text(main)
binary = native_probe_binary(build, out, 'bulldoze-tool-probe')
link = shlex.split(next(line for line in lines if ' -o ' + NATIVE_TARGET + ' ' in line))
link = link[link.index('&&') + 1:]
link = link[:link.index('&&')]
link[link.index('-o') + 1] = str(binary)
with (out / 'build.log').open('w') as log:
    cc = compile_command('src/main.cpp')
    obj = out / 'main.cpp.o'
    cc[cc.index('-o') + 1] = str(obj)
    cc[cc.index('-c') + 1] = str(source)
    cc.append('-fno-access-control')
    subprocess.run(cc, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
    hits = [i for i, argument in enumerate(link) if argument.endswith('/main.cpp.o')]
    if len(hits) != 1:
        raise RuntimeError('Link line carries ' + str(len(hits)) + ' objects for src/main.cpp')
    link[hits[0]] = str(obj)
    subprocess.run(link, cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)

failed = []
for width, height in SIZES:
    size = '%dx%d' % (width, height)
    with scratch_dir('bulldoze-tool-probe') as scratch:
        profile = scratch / 'profile'
        profile.mkdir()
        (profile / 'Dune City.ini').write_text(
            '[Video]\nPhysical Width = %d\nPhysical Height = %d\nWidth = %d\nHeight = %d\n'
            'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
            'Player Name = Bulldoze tester\n' % (width, height, width, height), encoding='utf-8')
        env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
                   SDL_RENDER_DRIVER='software', DUNECITY_PATH_WORKERS='1', BULLDOZE_TOOL_OUT=str(out),
                   BULLDOZE_TOOL_SIZE=size)
        logfile = out / ('run-' + size + '.log')
        with logfile.open('w') as log:
            done = subprocess.run([str(binary), '--window', '--showlog'], cwd=out, env=env,
                                  stdout=log, stderr=subprocess.STDOUT, timeout=args.wall_timeout)
        text = logfile.read_text(errors='replace')
        for line in text.splitlines():
            if 'BULLDOZE_TOOL_' in line:
                print(line[line.index('BULLDOZE_TOOL_'):])
        if done.returncode != 0 or text.count('BULLDOZE_TOOL_PROBE_PASS:') != 1 or 'BULLDOZE_TOOL_PROBE_FAIL:' in text:
            failed.append(size + ' (' + str(logfile) + ')')
        discard_profile_assets(profile)
subprocess.run([sys.executable, str(root / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=root)
if failed:
    raise RuntimeError('Bulldoze tool probe failed at ' + ', '.join(failed))
print('Bulldoze tool passed at ' + ', '.join('%dx%d' % size for size in SIZES) + '. Logs and pictures: ' + str(out))
