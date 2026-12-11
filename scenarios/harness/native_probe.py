"""Link private scenario mains to an already-built game; never rebuild production objects."""
import fcntl
import hashlib
import os
from pathlib import Path
import shlex
import subprocess

from probe_profile import NATIVE_TARGET, native_build_commands, native_probe_binary, native_probe_includes

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def compile_command(commands, source_name, source, obj):
    command = shlex.split(next(line for line in commands if ' -c ' in line and source_name in line))
    for flag in ('-include', '-MT', '-MF'):
        if flag in command:
            at = command.index(flag)
            del command[at:at + 2]
    command = [arg for arg in command if arg not in ('-MD', '-MMD')]
    command[command.index('-c') + 1] = str(source)
    command[command.index('-o') + 1] = str(obj)
    return command + ['-fno-access-control']


def build_probe(build, include, entry, *, agent=False, rtc=False):
    build = Path(build).resolve()
    subprocess.run(['python3', str(ROOT / 'scripts/check-build-deps.py'), str(build)], check=True, cwd=ROOT)
    commands = native_build_commands(build)
    main = (ROOT / 'src/main.cpp').read_text()
    needle = 'int menuResult = MainMenu().showMenu();'
    if main.count(needle) != 1:
        raise RuntimeError('Main menu injection point changed')
    main = main.replace(needle, f'int menuResult = {entry}();')
    main = main.replace('if(shouldPlayIntro && (bFirstInit==true))', 'if(false && shouldPlayIntro && (bFirstInit==true))')
    main = main.replace('clampWindowedSizeToDisplay(displayIndex, windowWidth, windowHeight);', '(void)displayIndex;')
    at = main.index('int main(')
    includes = ''.join(f'#include "{p}"\n' for p in native_probe_includes(ROOT))
    main = main[:at] + includes + f'#include "{HERE / include}"\n' + main[at:]
    overrides = {}
    if agent:
        from agent_seat import probe_hook_sources
        overrides.update(probe_hook_sources(ROOT))
    if rtc:
        source = (ROOT / 'src/Network/DirectPeerConnectionLibdatachannel.cpp').read_text()
        marker = '        rtc::Configuration configuration;'
        if source.count(marker) != 1:
            raise RuntimeError('RTC configuration injection point changed')
        overrides['DirectPeerConnectionLibdatachannel'] = source.replace(marker, marker + '\n        configuration.bindAddress = "127.0.0.1";')
    digest = hashlib.sha256(main.encode())
    for text in overrides.values():
        digest.update(text.encode())
    for path in sorted(HERE.glob('*.inc')) + sorted(HERE.glob('*.h')):
        digest.update(path.read_bytes())
    digest.update('\n'.join(commands).encode())
    link_text = next(line for line in commands if ' -o ' + NATIVE_TARGET + ' ' in line)
    link = shlex.split(link_text)
    if '&&' in link:
        link = link[link.index('&&') + 1:]
        if '&&' in link:
            link = link[:link.index('&&')]
    # Object/library mtimes invalidate the private link without hashing large binaries.
    for arg in link:
        path = build / arg
        if path.is_file():
            info = path.stat()
            digest.update(f'{arg}:{info.st_size}:{info.st_mtime_ns}'.encode())
    cache = build / 'scenario-probe-cache' / digest.hexdigest()
    cache.mkdir(parents=True, exist_ok=True)
    with (cache / 'lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        binary = native_probe_binary(build, cache, 'balance-probe')
        if binary.exists():
            return binary
        source, obj = cache / 'main.cpp', cache / 'main.o'
        source.write_text(main)
        recipes = [compile_command(commands, '/src/main.cpp', source, obj)]
        replacements = {'main': obj}
        for name, text in overrides.items():
            source, override_obj = cache / (name + '.cpp'), cache / (name + '.o')
            source.write_text(text)
            recipe = compile_command(commands, '/' + name + '.cpp', source, override_obj)
            original = next(line for line in commands if ' -c ' in line and '/' + name + '.cpp' in line)
            original_source = Path(shlex.split(original)[shlex.split(original).index('-c') + 1])
            recipe += ['-I', str(original_source.parent)]
            recipes.append(recipe)
            replacements[name] = override_obj
        link[link.index('-o') + 1] = str(binary)
        for at, arg in enumerate(link):
            for name, replacement in replacements.items():
                if arg.endswith('/' + name + '.cpp.o'):
                    link[at] = str(replacement)
                    break
        with (cache / 'build.log').open('w') as log:
            for recipe in [*recipes, link]:
                result = subprocess.run(recipe, cwd=build, stdout=log, stderr=subprocess.STDOUT)
                if result.returncode:
                    binary.unlink(missing_ok=True)
                    raise RuntimeError(f'Scenario compilation failed: {cache / "build.log"}')
        return binary


def profile_env(out, mod='vanilla', *, headless=False, size=(640, 480)):
    out = Path(out).resolve()
    profile = out / 'profile'
    profile.mkdir(parents=True, exist_ok=True)
    width, height = size
    (profile / 'Dune City.ini').write_text(
        f'[Video]\nPhysical Width = {width}\nPhysical Height = {height}\nWidth = {width}\nHeight = {height}\n'
        'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n'
        f'Player Name = Scenario player\nCustom Game Mod = {mod}\n')
    env = dict(os.environ, DUNECITY_USERDIR=str(profile), SDL_VIDEODRIVER='dummy',
               SDL_AUDIODRIVER='dummy', SDL_RENDER_DRIVER='software')
    if headless:
        env['DUNECITY_HEADLESS_ASSETS'] = '1'
    return env
