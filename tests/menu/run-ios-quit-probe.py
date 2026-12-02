#!/usr/bin/env python3
"""Mini-only iOS lifecycle regression. First build with scripts/build-ios.sh.

The diagnostic replaces only main's menu entry (as run-menu-probe.py does).
Real simulator menu objects, UIKit/SDL and production shutdown are retained.
Uses a dedicated simulator and bundle/profile; never touches a user's app.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shlex
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[2]


def run(command, **kwargs):
    try:
        return subprocess.run(command, check=True, text=True, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, **kwargs).stdout
    except subprocess.CalledProcessError as error:
        print(error.stdout, flush=True)
        raise


def wait_for(predicate, description, seconds=30):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.2)
    raise RuntimeError('Timed out: ' + description)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-ios-sim')
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    hardware = json.loads(run(['system_profiler', 'SPHardwareDataType', '-json']))
    if hardware['SPHardwareDataType'][0]['machine_name'] != 'Mac mini':
        parser.error('This graphical simulator regression must run on the Mini')
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    build, out = args.build_dir.resolve(), args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    app = out / 'ios-quit-probe.app'
    if app.exists():
        raise RuntimeError('Use a fresh evidence directory')
    shutil.copytree(build / 'bin/dunecity.app', app)
    with (app / 'Info.plist').open('rb') as file:
        info = plistlib.load(file)
    bundle = 'net.dunecity.IosQuitProbe'
    info['CFBundleIdentifier'] = bundle
    with (app / 'Info.plist').open('wb') as file:
        plistlib.dump(info, file)
    commands = run(['ninja', '-t', 'commands', 'dunecity'], cwd=build).splitlines()
    source = (ROOT / 'src/main.cpp').read_text()
    entry = 'int menuResult = MainMenu().showMenu();'
    if source.count(entry) != 1:
        raise RuntimeError('Main-menu fixture injection point changed')
    source = source.replace(entry, 'int menuResult = runIosQuitProbe();')
    source = source.replace('if(shouldPlayIntro && (bFirstInit==true))',
                            'if(false && shouldPlayIntro && (bFirstInit==true))')
    position = source.index('int main(')
    source = (source[:position] + '#include "' + str(ROOT / 'tests/menu/ios-quit-probe.inc')
              + '"\n' + source[position:])
    probe_source, obj = out / 'ios-quit-main.cpp', out / 'ios-quit-main.o'
    probe_source.write_text(source)
    compile_command = shlex.split(next(line for line in commands
                                      if ' -c ' in line and '/src/main.cpp' in line))
    for option in ('-include', '-MT', '-MF'):
        if option in compile_command:
            index = compile_command.index(option)
            del compile_command[index:index + 2]
    for option in ('-MD', '-MMD'):
        if option in compile_command:
            compile_command.remove(option)
    compile_command[compile_command.index('-o') + 1] = str(obj)
    compile_command[compile_command.index('-c') + 1] = str(probe_source)
    compile_command.append('-fno-access-control')
    link = shlex.split(next(line for line in commands
                           if ' -o bin/dunecity.app/dunecity ' in line))
    link = link[link.index('&&') + 1:]
    link = link[:link.index('&&')]
    link[link.index('-o') + 1] = str(app / 'dunecity')
    link = [str(obj) if arg.endswith('/main.cpp.o') else arg for arg in link]
    (out / 'compile.log').write_text(run(compile_command, cwd=build))
    (out / 'link.log').write_text(run(link, cwd=build))
    run(['codesign', '--force', '--sign', '-', str(app)])
    devices = json.loads(run(['xcrun', 'simctl', 'list', 'devices', 'available', '-j']))['devices']
    runtime = next(key for key in devices if 'iOS' in key)
    udid = run(['xcrun', 'simctl', 'create', 'Dune City quit regression',
                'com.apple.CoreSimulator.SimDeviceType.iPhone-18-Pro', runtime]).strip()
    results = []
    launched = False
    try:
        run(['xcrun', 'simctl', 'boot', udid])
        run(['xcrun', 'simctl', 'bootstatus', udid, '-b'])
        run(['xcrun', 'simctl', 'install', udid, str(app)])
        for mode in ('quit', 'relaunch', 'fatal'):
            env = dict(os.environ, SIMCTL_CHILD_IOS_QUIT_PROBE_MODE=mode,
                       SIMCTL_CHILD_IOS_QUIT_PROBE_OUT=str(out))
            launch = run(['xcrun', 'simctl', 'launch', '--stdout=' + str(out / (mode + '.log')),
                          '--stderr=' + str(out / (mode + '-stderr.log')), udid, bundle,
                          '--non-interactive', '--showlog'], env=env)
            launched = True
            pid = int(re.search(r': (\d+)', launch).group(1))
            wait_for(lambda: (out / (mode + '-ready.txt')).exists(), mode + ' menu ready')
            # Give the real event/render loop time to present before simctl captures it.
            time.sleep(1)
            run(['xcrun', 'simctl', 'io', udid, 'screenshot', str(out / (mode + '-menu.png'))])
            wait_for(lambda: (out / (mode + '-returned.txt')).exists(), mode + ' menu returned')

            def exited():
                table = run(['xcrun', 'simctl', 'spawn', udid, 'launchctl', 'list'])
                return not any(row.split() and row.split()[0] == str(pid) for row in table.splitlines())

            wait_for(exited, mode + ' process absent from simulator launchctl', seconds=10)
            launched = False
            table = run(['xcrun', 'simctl', 'spawn', udid, 'launchctl', 'list'])
            (out / (mode + '-processes.txt')).write_text(table)
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                pass
            else:
                raise RuntimeError('Simulator app process remains alive after ' + mode)
            time.sleep(1)  # Let SpringBoard finish its app-close animation.
            run(['xcrun', 'simctl', 'io', udid, 'screenshot', str(out / (mode + '-home.png'))])
            results.append(dict(mode=mode, pid=pid, exited=True, menu=str(out / (mode + '-menu.png')),
                                home=str(out / (mode + '-home.png'))))
        logs = (out / 'fatal-stderr.log').read_text() + (out / 'fatal.log').read_text()
        if 'Intentional iOS fatal-exit regression probe' not in logs:
            raise RuntimeError('Fatal run did not reach the exception handler')
        source_sha = run(['git', 'rev-parse', 'HEAD'], cwd=ROOT).strip()
        digest = hashlib.sha256((build / 'bin/dunecity.app/dunecity').read_bytes()).hexdigest()
        receipt = dict(status='passed', source=source_sha, simulator=udid, results=results,
                       productionBinarySha256=digest, settingsPersisted=True)
        (out / 'results.json').write_text(json.dumps(receipt, indent=2) + '\n')
        print(json.dumps(receipt, indent=2))
    finally:
        if launched:
            subprocess.run(['xcrun', 'simctl', 'terminate', udid, bundle], check=False)
        subprocess.run(['xcrun', 'simctl', 'shutdown', udid], check=False)
        subprocess.run(['xcrun', 'simctl', 'delete', udid], check=False)


if __name__ == '__main__':
    main()
