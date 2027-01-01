#!/usr/bin/env python3
"""Send a tagged release to TestFlight: build it, test it on the iPhone wired to this Mac, upload it, hand it to the testers.

scripts/ship-release.py runs this last. Nothing is uploaded unless scripts/test-ios-phone.py passes on the phone.
Run it again after a failure: a build App Store Connect already has is not built or uploaded twice.
"""
import argparse
import base64
import datetime
import json
import os
from pathlib import Path
import plistlib
import re
import shlex
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
BRANCH = 'integrate/feature-batch'
BUNDLE = 'net.dunecity.DuneCity'
APP = '6828374570'
PUBLIC_GROUP = 'Public'   # the internal group "Team" gets every build by itself, without review
KEY = 'op://Agent-Operator/App Store Connect API key/'
SHOTS = Path('/private/tmp/dunecity-work')
UPLOADED = Path.home() / '.local/state/dunecity-pipeline/ios-uploaded'   # last version; Apple lists an upload minutes later


def output(*command, **options):
    return subprocess.run(command, check=True, stdout=subprocess.PIPE, **options).stdout


# Another task may land while the phone is tested or a build waits for the lock. So every build takes the release out
# of Git itself, and staging is back on its branch before the lock is free again.
ON_TAG = f'''
[ "$(git branch --show-current)" = {BRANCH} ] && [ -z "$(git status --porcelain)" ] ||
    {{ echo "Staging must be clean and on {BRANCH}" >&2; exit 1; }}
trap 'git checkout --quiet {BRANCH}' EXIT
git checkout --quiet --detach "$0"
"$@"
'''


def heavy(version, *command):
    """Run on the release's source, under the machine's one build lock."""
    print(shlex.join(command), flush=True)
    subprocess.run(['agent-workspace', 'run', '--project', 'dunecity', '--owner', f'ship-ios:{os.getpid()}', '--wait', '--',
                    'bash', '-euc', ON_TAG, f'v{version}', *command], cwd=ROOT, check=True)


class AppStoreConnect:
    def __init__(self):
        self.key_id, self.issuer, self.key = (output('agent-op', 'read', KEY + field).strip()
                                              for field in ('key_id', 'issuer_id', 'p8'))

    def token(self):
        def encode(data):
            return base64.urlsafe_b64encode(data).rstrip(b'=')
        now = int(time.time())
        text = b'.'.join(encode(json.dumps(part).encode()) for part in (
            dict(alg='ES256', kid=self.key_id.decode(), typ='JWT'),
            dict(iss=self.issuer.decode(), iat=now, exp=now + 600, aud='appstoreconnect-v1')))
        read, write = os.pipe()   # the key never touches the disk
        os.write(write, self.key + b'\n')
        os.close(write)
        try:
            der = output('openssl', 'dgst', '-sha256', '-sign', f'/dev/fd/{read}', input=text, pass_fds=[read])
        finally:
            os.close(read)
        # DER: 30 len 02 len r 02 len s. A JWT wants r and s as 32 bytes each.
        r_end = 4 + der[3]
        numbers = der[4:r_end], der[r_end + 2:]
        return b'.'.join([text, encode(b''.join(n.lstrip(b'\0').rjust(32, b'\0') for n in numbers))]).decode()

    def call(self, method, path, body=None, **query):
        url = 'https://api.appstoreconnect.apple.com/v1/' + path + ('?' + urllib.parse.urlencode(query) if query else '')
        for wait in (10, 20, 40, 60, 60, None):   # the home line drops new connections for minutes at a time
            request = urllib.request.Request(url, method=method, data=json.dumps(body).encode() if body else None,
                                             headers={'Authorization': 'Bearer ' + self.token(), 'Content-Type': 'application/json'})
            try:
                with urllib.request.urlopen(request, timeout=60) as response:
                    return json.loads(response.read() or b'{}')
            except urllib.error.HTTPError as error:
                raise RuntimeError(f'App Store Connect {method} {path}: {error.code} {error.read().decode()[:600]}') from error
            except OSError as error:
                if wait is None:
                    raise
                print(f'App Store Connect did not answer ({error}); trying again in {wait} s')
                time.sleep(wait)

    def build(self, version):
        """The newest build of this version, or None."""
        found = self.call('GET', 'builds', **{'filter[app]': APP, 'filter[preReleaseVersion.version]': version,
                                              'sort': '-uploadedDate', 'limit': 1})['data']
        return found[0] if found else None

    def wait_until_processed(self, version, minutes=45):
        end = time.monotonic() + minutes * 60
        while time.monotonic() < end:
            build = self.build(version)
            state = build['attributes']['processingState'] if build else 'not listed yet'
            if state == 'VALID':
                return build
            if state in ('INVALID', 'FAILED'):
                raise RuntimeError(f'Apple rejected the {version} upload: {state}')
            time.sleep(30)
        raise RuntimeError(f'Apple is still processing {version} ({state}); run this again later')

    def give_to_testers(self, build, notes):
        ref = dict(type='builds', id=build['id'])
        texts = self.call('GET', f'builds/{build["id"]}/betaBuildLocalizations')['data']
        mine = next((t for t in texts if t['attributes']['locale'] == 'en-US'), None)
        if mine:
            self.call('PATCH', f'betaBuildLocalizations/{mine["id"]}',
                      dict(data=dict(type='betaBuildLocalizations', id=mine['id'], attributes=dict(whatsNew=notes))))
        else:
            self.call('POST', 'betaBuildLocalizations',
                      dict(data=dict(type='betaBuildLocalizations', attributes=dict(locale='en-US', whatsNew=notes),
                                     relationships=dict(build=dict(data=ref)))))
        groups = self.call('GET', 'betaGroups', **{'filter[app]': APP, 'filter[name]': PUBLIC_GROUP})['data']
        if len(groups) != 1:
            raise RuntimeError(f'Expected one TestFlight group {PUBLIC_GROUP}, found {len(groups)}')
        self.call('POST', f'betaGroups/{groups[0]["id"]}/relationships/builds', dict(data=[ref]))
        if not self.review(build):
            self.call('POST', 'betaAppReviewSubmissions',
                      dict(data=dict(type='betaAppReviewSubmissions', relationships=dict(build=dict(data=ref)))))
        states = self.call('GET', f'builds/{build["id"]}/buildBetaDetail')['data']['attributes']
        print(f'TestFlight build {build["attributes"]["version"]}: team {states["internalBuildState"]}, '
              f'public {states["externalBuildState"]}, review {self.review(build)}')

    def review(self, build):
        data = self.call('GET', 'betaAppReviewSubmissions', **{'filter[build]': build['id']})['data']
        return data[0]['attributes']['betaReviewState'] if data else None


def release_notes(version):
    """The desktop notes as plain text, whole lines, within TestFlight's 4000 characters."""
    text = (ROOT / 'releases/desktop' / f'{version}.md').read_text()
    text = re.sub(r'(?m)^#+ *', '', re.sub(r'\*\*|`', '', text))
    lines, size = [], 0
    for line in text.strip().splitlines():
        size += len(line) + 1
        if size > 3900:
            break
        lines.append(line)
    return '\n'.join(lines).strip()


def development_signing(device):
    """The Apple Development certificate and a profile covering the game on this phone."""
    names = re.findall(r'([0-9A-F]{40}) "Apple Development:', output('security', 'find-identity', '-v', '-p', 'codesigning', text=True))
    if not names:
        raise RuntimeError('No Apple Development certificate in the keychain (IOS_PORT.md, "iPhone hardware")')
    folder = Path.home() / 'Library/Developer/Xcode/UserData/Provisioning Profiles'
    for path in folder.glob('*.mobileprovision'):
        profile = plistlib.loads(output('security', 'cms', '-D', '-i', str(path), stderr=subprocess.DEVNULL))
        app = profile['Entitlements']['application-identifier'].split('.', 1)[1]
        if (app in ('*', BUNDLE) and device in profile.get('ProvisionedDevices', [])
                and profile['ExpirationDate'] > datetime.datetime.utcnow()):
            return names[0], str(path)
    raise RuntimeError(f'No valid development profile covers {BUNDLE} on phone {device} (IOS_PORT.md, "iPhone hardware")')


def test_on_phone(version):
    sys.path.insert(0, str(ROOT / 'scripts'))
    device = __import__('test-ios-phone').connected_iphone()
    identity, profile = development_signing(device)
    heavy(version, 'bash', 'scripts/build-ios.sh', '--device', '--release-build', '--identity', identity, '--profile', profile)
    subprocess.run([sys.executable, 'scripts/test-ios-phone.py', '--device', device, '--app', 'build-ios-device/bin/dunecity.app',
                    '--output', str(SHOTS / f'ios-{version}')], cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--version', required=True)
    parser.add_argument('--execute', action='store_true', help='without it, print the plan')
    args = parser.parse_args()
    os.environ.setdefault('DEVELOPER_DIR', '/Applications/Xcode.app/Contents/Developer')
    notes = release_notes(args.version)
    if not args.execute:
        print(f'Build v{args.version}, test it on the wired iPhone, upload it to TestFlight, submit it for beta review with:\n\n{notes}')
        return
    store = AppStoreConnect()
    if store.build(args.version) or (UPLOADED.exists() and UPLOADED.read_text().strip() == args.version):
        print(f'{args.version} was already uploaded; not uploading it again')
    else:
        test_on_phone(args.version)
        heavy(args.version, 'bash', 'scripts/build-ios.sh', '--testflight')
        UPLOADED.write_text(args.version + '\n')
    store.give_to_testers(store.wait_until_processed(args.version), notes)


if __name__ == '__main__':
    try:
        main()
    except (OSError, KeyError, RuntimeError, subprocess.SubprocessError) as error:
        print(f'iPhone release failed: {error}', file=sys.stderr)
        sys.exit(1)
