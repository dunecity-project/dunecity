#!/usr/bin/env python3
"""Install a signed Dune City app on the iPhone wired to this Mac and test it there. About a minute.

Needs no touches: iOS asks for the phone's passcode before it lets a Mac tap the screen. Checks that the game
  - installs, starts and draws its menu, in the expected version
  - survives going to the background and coming back
  - is gone after being closed the way the app switcher does it, and starts again
  - plays a match, then quits through its own shutdown and leaves no process behind (--match)
  - wrote no crash report
"""
import argparse
import json
from pathlib import Path
import os
import plistlib
import re
import subprocess
import sys
import tempfile
import time

BUNDLE = 'net.dunecity.DuneCity'
SETTINGS = 'com.apple.Preferences'
MATCH_SECONDS = 25


class Phone:
    def __init__(self, device, output):
        self.device, self.output = device, output

    def call(self, *command, options=(), timeout=60):
        """Run one devicectl device command and return its JSON result."""
        with tempfile.TemporaryDirectory() as scratch:
            result = Path(scratch) / 'result.json'
            done = subprocess.run(['xcrun', 'devicectl', 'device', *command, '--device', self.device,
                                   '--json-output', str(result), *options],
                                  text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
            if done.returncode:
                raise RuntimeError(f'devicectl {" ".join(command)} failed:\n{done.stdout.strip()[-1500:]}')
            return json.loads(result.read_text()).get('result', {})

    def launch(self, bundle=BUNDLE, *options):
        return self.call('process', 'launch', options=[*options, bundle])['process']['processIdentifier']

    def close(self, pid):
        """End the game as swiping it away in the app switcher does."""
        self.call('process', 'terminate', options=['--pid', str(pid), '--kill'])
        wait(lambda: not self.game_pids(), 'closed from the app switcher: nothing is left running')

    def game_pids(self):
        return [p['processIdentifier'] for p in self.call('info', 'processes')['runningProcesses']
                if p.get('executable', '').endswith('/dunecity.app/dunecity')]

    def crashes(self):
        files = self.call('info', 'files', options=['--domain-type', 'systemCrashLogs'])['files']
        return {name for name in (json.dumps(f) for f in files) if re.search(r'dunecity[^/"]*\.ips', name)}

    def screenshot(self, name):
        """Save a screenshot and return it scaled down, as a list of pixels."""
        path = self.output / f'{name}.png'
        path.parent.mkdir(parents=True, exist_ok=True)   # the machine's scratch sweep removes a folder while it is empty
        self.call('capture', 'screenshot', options=['--destination', str(path)])
        bitmap = path.with_suffix('.bmp')
        subprocess.run(['sips', '-s', 'format', 'bmp', '-Z', '300', str(path), '--out', str(bitmap)],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        data = bitmap.read_bytes()
        bitmap.unlink()
        pixels = data[int.from_bytes(data[10:14], 'little'):]
        size = int.from_bytes(data[28:30], 'little') // 8
        return [tuple(pixels[i:i + size]) for i in range(0, len(pixels) - size, size)]

    def game_picture(self, name, seconds=30):
        """The game's painted scenes have thousands of colours; a dead app or an iOS prompt over it a few hundred."""
        end = time.monotonic() + seconds
        time.sleep(2)   # past the animation from the previous app
        while (colours := len(set(pixels := self.screenshot(name)))) <= 3000 and time.monotonic() < end:
            time.sleep(0.5)
        check(colours > 3000, f'{name}: the game is drawn ({colours} colours)')
        return pixels


def changed(before, after):
    """Share of the pixels that differ clearly between two screenshots, 0 to 1."""
    if len(before) != len(after):
        return 1.0
    return sum(max(abs(a - b) for a, b in zip(x, y)) > 40 for x, y in zip(before, after)) / len(before)


def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what, flush=True)
    if not ok:
        raise RuntimeError(what)


def wait(predicate, what, seconds=10):
    end = time.monotonic() + seconds
    while not (ok := predicate()) and time.monotonic() < end:
        time.sleep(0.5)
    check(ok, what)


def connected_iphone():
    with tempfile.TemporaryDirectory() as scratch:
        result = Path(scratch) / 'devices.json'
        subprocess.run(['xcrun', 'devicectl', 'list', 'devices', '--json-output', str(result)],
                       check=True, stdout=subprocess.DEVNULL)
        devices = json.loads(result.read_text())['result']['devices']
    phones = [d['hardwareProperties']['udid'] for d in devices
              if d['hardwareProperties'].get('deviceType') == 'iPhone' and d['hardwareProperties'].get('reality') == 'physical'
              and d['connectionProperties'].get('transportType') == 'wired']
    if len(phones) != 1:
        raise RuntimeError(f'Expected one iPhone wired to this Mac, found {len(phones)}')
    return phones[0]


def test(phone, app, match):
    with (app / 'Info.plist').open('rb') as file:
        version = plistlib.load(file)['CFBundleShortVersionString']
    check(not phone.call('info', 'lockState').get('passcodeRequired', True), 'the phone is unlocked')
    crashes = phone.crashes()
    phone.call('install', 'app', options=[str(app)], timeout=300)
    installed = phone.call('info', 'apps', options=['--bundle-id', BUNDLE])['apps']
    check([a['version'] for a in installed] == [version], f'version {version} is installed')

    # A first start plays the intro, so the menu is judged from the second start on.
    pid = phone.launch(BUNDLE, '--terminate-existing')
    time.sleep(6)
    check(phone.game_pids() == [pid], 'it starts')
    phone.screenshot('1-first-start')
    phone.close(pid)
    pid = phone.launch()
    menu = phone.game_picture('2-menu')
    phone.launch(SETTINGS)
    time.sleep(3)
    check(phone.game_pids() == [pid], 'in the background the game keeps running')
    check(changed(menu, phone.screenshot('3-background')) > 0.5, 'another app is in front')
    check(phone.launch() == pid, 'opening it again returns to the same game')
    difference = changed(menu, phone.game_picture('4-returned'))
    check(difference < 0.2, f'the menu is back as it was ({difference:.0%} changed)')
    phone.close(pid)

    if match:
        log = phone.output / 'match.log'
        with log.open('w') as file:
            game = subprocess.Popen(['xcrun', 'devicectl', 'device', 'process', 'launch', '--console', '--device', phone.device,
                                     BUNDLE, '--', '--showlog', '--non-interactive', '--Open=skirmish',
                                     f'--QuitAfter={MATCH_SECONDS}'], stdout=file, stderr=subprocess.STDOUT)
            try:
                time.sleep(MATCH_SECONDS - 7)
                phone.game_picture('5-match')
                status = game.wait(timeout=40)
            finally:
                if game.poll() is None:
                    game.kill()
        cycles = re.search(r'Quit a match after (\d+) game cycles', log.read_text(errors='replace'))
        check(cycles and int(cycles[1]) > 200, f'a match was played ({cycles[1] if cycles else 0} game cycles)')
        check(status == 0, f'quitting ended the game normally (exit status {status})')
        wait(lambda: not phone.game_pids(), 'after quitting nothing is left running')

    check(not phone.crashes() - crashes, 'no crash report')
    return version


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--app', type=Path, required=True, help='app signed for the phone (build-ios.sh --device --identity --profile)')
    parser.add_argument('--output', type=Path, required=True, help='folder for screenshots and the log')
    parser.add_argument('--device', help='UDID; default: the one iPhone wired to this Mac')
    parser.add_argument('--no-match', dest='match', action='store_false', help='for builds before 1.0.906, which cannot start one')
    args = parser.parse_args()
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    args.output.mkdir(parents=True, exist_ok=True)
    version = test(Phone(args.device or connected_iphone(), args.output.resolve()), args.app.resolve(), args.match)
    print(f'Dune City {version} passed on the phone; screenshots in {args.output}')


if __name__ == '__main__':
    try:
        main()
    except (OSError, KeyError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'Phone test failed: {error}', file=sys.stderr)
        sys.exit(1)
