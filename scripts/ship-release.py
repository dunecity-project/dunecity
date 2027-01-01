#!/usr/bin/env python3
"""Publish a release from the last successfully landed staging commit: desktop, browser, then iPhone."""
import argparse
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
STATE = Path.home() / '.local/state/dunecity-pipeline/last-good.json'
BRANCH = 'integrate/feature-batch'
MONITOR = r'''
TAG=$1
REPO=dunecity-project/dunecity
SITE=VR48/dunelegacy.com
SHA=$(git rev-parse "$TAG^{commit}")
# The Mini's line drops connections for minutes at a time: a question without an answer is asked again,
# and only GitHub's own verdict ends the wait for a run. One that had failed before repeats its failed jobs.
finish() {
    local END=
    if [ "$(gh run view "$2" --repo "$1" --json conclusion --jq .conclusion)" = failure ]; then
        gh run rerun "$2" --repo "$1" --failed
        sleep 15
    fi
    until [ -n "$END" ]; do
        gh run watch "$2" --repo "$1" || sleep 10
        END=$(gh run view "$2" --repo "$1" --json conclusion --jq .conclusion) || sleep 10
    done
    [ "$END" = success ]
}
RUN=
for i in $(seq 1 200); do
    RUN=$(gh run list --repo "$REPO" --workflow build.yml --branch "$TAG" --event push --limit 100 --json databaseId,headSha --jq "map(select(.headSha == \"$SHA\"))[0].databaseId // empty") || true
    [ -z "$RUN" ] || break
    sleep 3
done
[ -n "$RUN" ] || { echo 'Tagged build did not appear' >&2; exit 1; }
finish "$REPO" "$RUN" || { echo "The build of $TAG failed. Once the cause is gone, run the same command again" >&2; exit 1; }
until SINCE=$(gh run view "$RUN" --repo "$REPO" --json createdAt --jq .createdAt); do sleep 10; done
watch_publication() {
    local WORKFLOW=$1 FOUND= ID JOB
    for i in $(seq 1 200); do
        for ID in $(gh run list --repo "$REPO" --workflow "$WORKFLOW" --event workflow_run --limit 200 --json databaseId,createdAt --jq ".[] | select(.createdAt >= \"$SINCE\") | .databaseId"); do
            JOB=$(gh run view "$ID" --repo "$REPO" --json jobs --jq '.jobs[] | select(.name == "select" and .conclusion == "success") | .databaseId') || continue
            [ -n "$JOB" ] || continue
            if gh api --allow-escape-sequences "repos/$REPO/actions/jobs/$JOB/logs" | grep -Eq "(^|[[:space:]])tag=${TAG//./[.]}([[:space:]]|$)"; then
                finish "$REPO" "$ID" || exit 1
                FOUND=$ID
                break
            fi
        done
        [ -z "$FOUND" ] || break
        sleep 3
    done
    [ -n "$FOUND" ] || { echo "$WORKFLOW publication for $TAG did not appear" >&2; exit 1; }
}
watch_publication web.yml &
WEB=$!
watch_publication sourceforge.yml &
SF=$!
STATUS=0
wait "$WEB" || STATUS=1
# The SourceForge mirror never fails a release; its daily scheduled run retries until it is current.
wait "$SF" || echo "SourceForge copy of $TAG did not finish; the daily sourceforge.yml run retries it" >&2
[ "$STATUS" = 0 ] || exit 1
# The website updates itself after the publication, in about five minutes. The live check that follows needs it finished.
ID=
for i in $(seq 1 100); do
    ID=$(gh run list --repo "$SITE" --workflow deploy-metaserver-droplet.yml --event push --limit 20 --json databaseId,displayTitle --jq "map(select(.displayTitle | startswith(\"Publish stable browser $TAG \")))[0].databaseId // empty") || true
    [ -z "$ID" ] || break
    sleep 3
done
[ -n "$ID" ] || { echo "The website update to $TAG did not appear" >&2; exit 1; }
finish "$SITE" "$ID"
'''.strip()
RELEASE = '''!f() {
set -eu
test "$(git rev-parse HEAD)" = "$1"
test "$(git branch --show-current)" = integrate/feature-batch
test -z "$(git status --porcelain)"
test -s "releases/desktop/$2.md"
git fetch --quiet origin main
git merge-base --is-ancestor origin/main HEAD || { echo 'main has commits staging lacks: run python3 scripts/land.py origin/main' >&2; return 1; }
if git show-ref --verify --quiet "refs/tags/v$2"; then echo 'Release tag already exists' >&2; return 1; fi
remote=$(git ls-remote --tags origin "refs/tags/v$2")
test -z "$remote" || { echo 'Remote release tag already exists' >&2; return 1; }
bash scripts/bump-version.sh "$2"
git add -- CMakeLists.txt include/config.h vcpkg.json
git diff --cached --quiet || git commit -m "Release $2"
git tag "v$2"
git push --atomic origin HEAD:refs/heads/main HEAD:refs/heads/integrate/feature-batch "refs/tags/v$2"
}; f'''


def git(*args):
    return subprocess.check_output(['git', *args], cwd=ROOT, text=True).strip()


def failed_builds(sha):
    """Platform builds GitHub already failed for the landed commit. A tag of it would fail the same way."""
    checks = json.loads(subprocess.check_output(
        ['gh', 'api', f'repos/dunecity-project/dunecity/commits/{sha}/check-runs?per_page=100&filter=latest'], text=True))
    # The hosted Mac queue drops jobs it cannot serve, which says nothing about the code; the Mini built it already.
    return sorted({run['name'] for run in checks['check_runs']
                   if run['name'] in ('build-linux', 'build-windows', 'build-emscripten') and run['conclusion'] == 'failure'})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--version', required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--dry-run', action='store_true')
    mode.add_argument('--execute', action='store_true')
    args = parser.parse_args()
    if not re.fullmatch(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)', args.version):
        parser.error('--version must be X.Y.Z without leading zeroes')
    if git('branch', '--show-current') != BRANCH:
        parser.error(f'Run from staging on {BRANCH}: {ROOT}')
    if git('status', '--porcelain'):
        parser.error('Staging must be clean')
    commands = [
        ['bash', '-euc', MONITOR, 'dunecity-release', 'v' + args.version],
        [sys.executable, 'scripts/release-automation.py', 'verify', 'v' + args.version, '--live'],
    ]
    if git('tag', '--list', 'v' + args.version):
        print(f'v{args.version} is tagged already: continuing its release', flush=True)
    else:
        sha = git('rev-parse', 'HEAD')
        try:
            good = json.loads(STATE.read_text())['sha']
        except (OSError, ValueError, KeyError, TypeError) as error:
            parser.error(f'No usable last-good record at {STATE}: {error}')
        if sha != good:
            parser.error(f'Staging HEAD {sha} is not the last good SHA {good}')
        if not (ROOT / 'releases/desktop' / (args.version + '.md')).is_file():
            parser.error('Write and land the desktop release notes before shipping')
        broken = failed_builds(sha)
        if broken:
            parser.error(f'GitHub failed to build {sha}: {", ".join(broken)}. Land a fix first')
        commands.insert(0, ['git', '-c', 'alias.release=' + RELEASE, 'release', sha, args.version])
    for command in commands:
        print(shlex.join(command), flush=True)
        if not args.execute:
            continue
        # The live check only reads. A dropped connection, or a page still in a cache, gets a few minutes.
        waits = (20, 40, 60, 60, 60) if 'verify' in command else ()
        for wait in waits:
            if subprocess.run(command, cwd=ROOT).returncode == 0:
                break
            time.sleep(wait)
        else:
            subprocess.run(command, cwd=ROOT, check=True)
    # Last, so that the phone or Apple can never hold up the other platforms.
    iphone = [sys.executable, 'scripts/ship-ios.py', '--version', args.version, '--execute']
    print(shlex.join(iphone), flush=True)
    if args.execute and subprocess.run(iphone, cwd=ROOT).returncode:
        print(f'{args.version} is released on every other platform, but NOT on iPhone. Fix the cause and run:\n  '
              + shlex.join(iphone), file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, subprocess.CalledProcessError) as error:
        print(f'Release failed: {error}', file=sys.stderr)
        sys.exit(1)
