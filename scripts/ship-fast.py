#!/usr/bin/env python3
"""Fast-path production updates for Dune Bench and/or macOS without a full release.

Lets Dune Bench (source.json pin) and macOS (signed/notarized DMG+ZIP under
tag vX.Y.Z-mac, non-Latest) drift ahead while Windows, Linux, Browser, and
SourceForge stay on the previous full release.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
STATE = Path.home() / '.local/state/dunecity-pipeline/last-good.json'
DEFAULT_WEBSITE = Path('/Users/stefan/Documents/projects/dunelegacy.com')
BRANCH = 'integrate/feature-batch'
REPO = 'dunecity-project/dunecity'
VERSION_RE = r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)'
MAC_IDENTITY = 'Developer ID Application: Stefan van der Wel (34X7AYJZ93)'
SIGNING_KEYCHAIN = Path.home() / 'Library/Keychains/DuneCity-Signing.keychain-db'


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def git(cwd: Path, *args: str) -> str:
    return subprocess.check_output(['git', *args], cwd=cwd, text=True).strip()


def run(cmd, cwd: Path, execute: bool, env=None):
    print(shlex.join([str(c) for c in cmd]), flush=True)
    if execute:
        subprocess.run([str(c) for c in cmd], cwd=cwd, env=env, check=True)


def update_mac_website_html(html: str, version: str, tag: str) -> str:
    ver = r'[0-9]+\.[0-9]+\.[0-9]+'
    html = re.sub(
        r'/releases/download/v' + ver + r'(?:-mac)?/DuneCity-' + ver + r'-macOS\.dmg',
        f'/releases/download/{tag}/DuneCity-{version}-macOS.dmg',
        html,
    )
    html = re.sub(r'(macOS: )' + ver, lambda m: m[1] + version, html)
    html = re.sub(r'(macOS )' + ver, lambda m: m[1] + version, html)
    html = re.sub(r'(>Download )' + ver + r'( DMG</a>)', lambda m: m[1] + version + m[2], html)
    return html


def update_bench_source_json(source_json_path: Path, sha: str, execute: bool):
    pin = json.loads(source_json_path.read_text())
    base_raw = f'https://raw.githubusercontent.com/{REPO}/{sha}'
    manifest = ROOT / 'benchmarks/dune-bench/1.0.0.json'
    agents = ROOT / 'docs/dune-bench/AGENTS.md'
    result_schema = ROOT / 'tools/dune-bench/result.schema.json'
    suite_schema = ROOT / 'tools/dune-bench/suite.schema.json'
    for p in (manifest, agents, result_schema, suite_schema):
        if not p.is_file():
            raise SystemExit(f'Missing Dune Bench file: {p}')

    pin['source_sha'] = sha
    pin['manifest_sha256'] = sha256_file(manifest)
    pin['manifest_url'] = f'{base_raw}/benchmarks/dune-bench/1.0.0.json'
    pin['protocol_url'] = f'{base_raw}/docs/dune-bench/PROTOCOL.md'
    pin['agents_url'] = f'{base_raw}/docs/dune-bench/AGENTS.md'
    pin['agents_sha256'] = sha256_file(agents)
    pin['result_schema_url'] = f'{base_raw}/tools/dune-bench/result.schema.json'
    pin['result_schema_sha256'] = sha256_file(result_schema)
    pin['suite_schema_sha256'] = sha256_file(suite_schema)

    print(f'Update {source_json_path} -> source_sha={sha}', flush=True)
    if execute:
        source_json_path.write_text(json.dumps(pin, indent=2) + '\n')


def build_and_sign_mac(version: str, owner: str, execute: bool) -> tuple[Path, Path]:
    build_dir = ROOT / 'build-mac-fast'
    out_dir = ROOT / 'build-mac-fast-out'
    dmg_path = out_dir / f'DuneCity-{version}-macOS.dmg'
    zip_path = out_dir / f'DuneCity-{version}-macOS.zip'

    vcpkg_root = os.environ.get('VCPKG_ROOT')
    if not vcpkg_root:
        for candidate in (
            Path.home() / 'vcpkg',
            Path('/opt/homebrew/share/vcpkg'),
            Path('/Users/stefan/vcpkg'),
        ):
            if (candidate / 'scripts/buildsystems/vcpkg.cmake').is_file():
                vcpkg_root = str(candidate)
                break

    cmake_args = [
        'cmake', '-S', str(ROOT), '-B', str(build_dir), '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release',
        '-DDUNECITY_RELEASE_BUILD=ON',
        '-DCMAKE_C_COMPILER_LAUNCHER=ccache',
        '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache',
        '-DDUNECITY_BUILD_TESTS=OFF',
    ]
    if vcpkg_root:
        cmake_args += [
            f'-DCMAKE_TOOLCHAIN_FILE={vcpkg_root}/scripts/buildsystems/vcpkg.cmake',
            '-DVCPKG_TARGET_TRIPLET=arm64-osx',
        ]
    else:
        cmake_args += ['-DCMAKE_PREFIX_PATH=/opt/homebrew']

    def gated(cmd):
        return [
            'agent-workspace', 'run', '--project', 'dunecity',
            '--owner', owner, '--tests', '--wait', '--', *cmd,
        ]

    run(['npm', 'ci', '--ignore-scripts', '--prefix', 'platform/web'], ROOT, execute)
    run(gated(cmake_args), ROOT, execute)
    run(gated(['cmake', '--build', str(build_dir), '--config', 'Release', '--parallel', '4']), ROOT, execute)

    install_dir = Path(tempfile.mkdtemp(prefix='dunecity-mac-fast-')) if execute else Path('/tmp/dunecity-mac-fast')
    try:
        if execute and out_dir.exists():
            shutil.rmtree(out_dir)
        if execute:
            out_dir.mkdir(parents=True, exist_ok=True)
        run(['cmake', '--install', str(build_dir), '--prefix', str(install_dir), '--config', 'Release'], ROOT, execute)
        run(gated([sys.executable, 'scripts/unlock-macos-signing.py']), ROOT, execute)
        run(
            gated([
                sys.executable, 'scripts/package-signed-macos.py',
                '--app', str(install_dir / 'dunecity.app'),
                '--output', str(out_dir),
                '--identity', MAC_IDENTITY,
                '--signing-keychain', str(SIGNING_KEYCHAIN),
                '--notary-profile', 'DuneCityNotarization',
                '--notary-keychain', str(SIGNING_KEYCHAIN),
            ]),
            ROOT,
            execute,
        )
        run(['bash', 'scripts/verify-macos-dmg.sh', str(dmg_path)], ROOT, execute)
    finally:
        if execute and install_dir.exists():
            shutil.rmtree(install_dir, ignore_errors=True)

    return dmg_path, zip_path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bench', action='store_true', help='Update Dune Bench source.json pin in production')
    parser.add_argument('--mac', action='store_true', help='Build, sign, notarize, and publish macOS-only release')
    parser.add_argument('--version', help='X.Y.Z version (required with --mac)')
    parser.add_argument('--website', type=Path, default=DEFAULT_WEBSITE, help='Path to dunelegacy.com checkout')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--dry-run', action='store_true')
    mode.add_argument('--execute', action='store_true')
    args = parser.parse_args()

    if not args.bench and not args.mac:
        parser.error('Specify at least one of --bench or --mac')
    if args.mac:
        if not args.version or not re.fullmatch(VERSION_RE, args.version):
            parser.error('--mac requires --version X.Y.Z without leading zeroes')

    if git(ROOT, 'branch', '--show-current') != BRANCH:
        parser.error(f'Run from staging on {BRANCH}: {ROOT}')
    if git(ROOT, 'status', '--porcelain'):
        parser.error('Staging must be clean')
    sha = git(ROOT, 'rev-parse', 'HEAD')
    try:
        good = json.loads(STATE.read_text())['sha']
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.error(f'No usable last-good record at {STATE}: {error}')
    if sha != good:
        parser.error(f'Staging HEAD {sha} is not the last good SHA {good}')

    if not (args.website / '.git').exists():
        parser.error(f'Website repo not found at {args.website}')
    if git(args.website, 'status', '--porcelain'):
        parser.error(f'Website repo must be clean: {args.website}')

    owner = os.environ.get('AGENT_WORKSPACE_OWNER', f'ship-fast:{os.getpid()}')
    tag = f'v{args.version}-mac' if args.mac else None

    if args.mac:
        local_tag = subprocess.run(
            ['git', 'show-ref', '--verify', '--quiet', f'refs/tags/{tag}'], cwd=ROOT
        ).returncode == 0
        if local_tag:
            parser.error(f'Local tag {tag} already exists')
        remote_tag = git(ROOT, 'ls-remote', '--tags', 'origin', f'refs/tags/{tag}')
        if remote_tag:
            parser.error(f'Remote tag {tag} already exists')

        run(['bash', 'scripts/bump-version.sh', args.version], ROOT, args.execute)
        if args.execute:
            run(['git', 'add', '--', 'CMakeLists.txt', 'include/config.h', 'vcpkg.json'], ROOT, True)
            if subprocess.run(['git', 'diff', '--cached', '--quiet'], cwd=ROOT).returncode != 0:
                run(['git', 'commit', '-m', f'Release {args.version} (macOS fast-path)'], ROOT, True)
            sha = git(ROOT, 'rev-parse', 'HEAD')
        run(['git', 'tag', tag], ROOT, args.execute)
        run(['git', 'push', '--atomic', 'origin', f'HEAD:refs/heads/{BRANCH}', f'refs/tags/{tag}'], ROOT, args.execute)

        dmg_path, zip_path = build_and_sign_mac(args.version, owner, args.execute)
        notes = f'Fast-path macOS build from `{sha}`.\n\nWindows, Linux, and Browser remain on the previous full release.'
        run(
            [
                'gh', 'release', 'create', tag,
                str(dmg_path), str(zip_path),
                '--repo', REPO,
                '--latest=false',
                '--title', f'DuneCity {args.version} (macOS)',
                '--notes', notes,
            ],
            ROOT,
            args.execute,
        )
    else:
        run(['git', 'push', 'origin', f'HEAD:refs/heads/{BRANCH}'], ROOT, args.execute)

    # Update dunelegacy.com (bench pin and/or Mac download link only).
    run(['git', 'pull', '--ff-only', 'origin', 'main'], args.website, args.execute)
    website_files = []
    commit_parts = []

    if args.bench:
        source_json = args.website / 'website/dune-bench/source.json'
        update_bench_source_json(source_json, sha, args.execute)
        website_files.append('website/dune-bench/source.json')
        commit_parts.append(f'Dune Bench {sha[:9]}')

    if args.mac:
        for rel in ('website/index.html', 'website/dune-city.html'):
            page = args.website / rel
            print(f'Update macOS links in {page} -> {args.version} ({tag})', flush=True)
            if args.execute:
                page.write_text(update_mac_website_html(page.read_text(), args.version, tag))
            website_files.append(rel)
        commit_parts.append(f'macOS {args.version}')

    run(['git', 'add', '--', *website_files], args.website, args.execute)
    if args.execute:
        if subprocess.run(['git', 'diff', '--cached', '--quiet'], cwd=args.website).returncode != 0:
            run(['git', 'commit', '-m', 'Fast-path update: ' + ' + '.join(commit_parts)], args.website, True)
            run(['git', 'push', 'origin', 'HEAD:main'], args.website, True)
    else:
        print(f'Would commit and push {args.website}: Fast-path update: ' + ' + '.join(commit_parts), flush=True)

    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, subprocess.CalledProcessError) as error:
        print(f'Fast ship failed: {error}', file=sys.stderr)
        sys.exit(1)
