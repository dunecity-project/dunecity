#!/usr/bin/env python3
"""Land a revision, build it, run the complete game scenario suite and push the result to main."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
STATE = Path.home() / '.local/state/dunecity-pipeline/last-good.json'
BRANCH = 'integrate/feature-batch'
PUSH = ['git', 'push', '--atomic', 'origin']
BINARY = ROOT / 'build-int/bin/dunecity.app/Contents/MacOS/dunecity'
CACHE_TTL_BUDGET_S = 240.0
# Several GB a day that no later run reads: the test programs and (read-only) mod copies of earlier builds and the AI
# decision logs of earlier scenario runs, all older than two days. Their other logs, saves and replays stay.
CLEAN = r'''cd "$1" && {
    find scenario-probe-cache headless-mod-cache -mindepth 1 -maxdepth 1 -mtime +2 -print0
    find scenario-results -type d -name ai-decisions -mtime +2 -prune -print0
} | xargs -0 sh -c 'chmod -R u+w "$@"; rm -rf "$@"' sh'''

def load_previous_metrics():
    try:
        data = json.loads(STATE.read_text())
        return data.get('metrics') if isinstance(data, dict) else None
    except (OSError, ValueError):
        return None

def fmt_delta(cur, prev, unit='s', scale=1.0):
    if prev is None:
        return ''
    diff = (cur - prev) / scale
    sign = '+' if diff >= 0 else ''
    return f' ({sign}{diff:.1f}{unit})'

def git(*args):
    return subprocess.check_output(['git', *args], cwd=ROOT, text=True).strip()

def is_ancestor(old, new):
    return subprocess.run(['git', 'merge-base', '--is-ancestor', old, new], cwd=ROOT).returncode == 0

def queue():
    """Landings run one after the other. A commit that reaches staging during another landing's tests fails both."""
    STATE.parent.mkdir(parents=True, exist_ok=True)
    lock = open(STATE.parent / 'landing.lock', 'a')  # Free again when this process ends; its children do not inherit it.
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print('Another landing is running; this one starts when it is done', flush=True)
        fcntl.flock(lock, fcntl.LOCK_EX)
    return lock

def push(sha):
    """main and staging always name the same landed commit, so main never falls behind."""
    command = [*PUSH, f'{sha}:refs/heads/main', f'{sha}:refs/heads/{BRANCH}']
    if subprocess.run(command, cwd=ROOT).returncode:
        print('Landed on staging but NOT pushed to main. If main moved, run: '
              'python3 scripts/land.py origin/main', file=sys.stderr)
        return 1
    print(f'Pushed {sha} to main and {BRANCH}')
    return 0

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('rev')
    parser.add_argument('--owner', default=os.environ.get('AGENT_WORKSPACE_OWNER', f'land:{os.getpid()}'))
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    lock = None if args.dry_run else queue()  # Held until the push is done.
    if git('branch', '--show-current') != BRANCH:
        parser.error(f'Run from staging on {BRANCH}: {ROOT}')
    if git('status', '--porcelain'):
        parser.error('Staging must be clean')
    subprocess.run(['git', 'fetch', '--quiet', 'origin', 'main'], cwd=ROOT, check=True)
    before = git('rev-parse', 'HEAD')
    main_head = git('rev-parse', 'origin/main')
    target = git('rev-parse', '--verify', '--end-of-options', args.rev + '^{commit}')
    if is_ancestor(target, before):
        print(f'Already landed: {target}')
        try:
            good = json.loads(STATE.read_text())['sha']
        except (OSError, ValueError, KeyError, TypeError):
            good = None
        if args.dry_run or before == main_head or before != good:
            return 0
        return push(before)  # A push that failed after an earlier landing.
    if not is_ancestor(main_head, before) and not is_ancestor(main_head, target):
        parser.error('main has commits staging lacks (a pull request merged on GitHub). '
                     'Land them first: python3 scripts/land.py origin/main')
    ff = is_ancestor(before, target)
    # origin/main may end in a pull request's merge commit, which cherry-pick refuses.
    whole = ff or target == main_head
    if not whole:
        # A cherry-pick takes the last commit only: refuse a branch it would leave the rest of behind.
        # Commits already on staging as an equal patch ("-") do not count; a merge always does.
        left = [line[2:] for line in git('cherry', before, target).splitlines() if line.startswith('+ ')]
        left += git('rev-list', '--merges', f'{before}..{target}').split()
        left = [sha for sha in left if sha != target]
        if left or git('rev-list', '--merges', '--no-walk', target):
            names = ''.join('\n  ' + git('log', '-1', '--format=%h %s', sha) for sha in left)
            parser.error(f'Staging has moved on, so only the last commit of {args.rev} would land.'
                         + (f' Left behind:{names}' if names else ' It is a merge commit.')
                         + f'\nMerge {BRANCH} into the task branch and land the result.')
    wrapper = ['agent-workspace', 'run', '--project', 'dunecity', '--owner', args.owner, '--git', '--wait', '--', 'git']
    guard = ('!f() { expected=$1; shift; test "$(git rev-parse HEAD)" = "$expected" && '
             'test "$(git branch --show-current)" = integrate/feature-batch && '
             'test -z "$(git status --porcelain)" && { echo landing-started; '
             'git "$@" && echo "landed:$(git rev-parse HEAD)"; }; }; f')
    landing = [*wrapper, '-c', 'alias.land=' + guard, 'land', before,
               *(['merge', '--ff-only', target] if ff else ['merge', '--no-edit', target] if whole else ['cherry-pick', target])]
    build = ['agent-workspace', 'stage', '--project', 'dunecity', '--owner', args.owner, '--wait', 'build']
    scenarios = ['agent-workspace', 'run', '--project', 'dunecity', '--owner', args.owner, '--tests', '--wait', '--',
                 'ctest', '--test-dir', str(ROOT / 'build-int'), '-L', 'scenario', '-j4', '--output-on-failure', '--no-tests=error']
    if args.dry_run:
        for command in (landing, build, scenarios):
            print(shlex.join(command))
        print(shlex.join([*PUSH, 'LANDED:refs/heads/main', f'LANDED:refs/heads/{BRANCH}']))
        print(f'On success, atomically write {STATE}; on failure, restore {before} only while HEAD is ours.')
        return 0
    produced = failed = None
    try:
        result = subprocess.run(landing, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        print(result.stdout, end='', flush=True)
        produced = before if 'landing-started' in result.stdout.splitlines() else None
        match = re.search(r'^landed:([0-9a-f]{40})$', result.stdout, re.M)
        if match:
            produced = match[1]
        result.check_returncode()
        if not match:
            raise ValueError('Landing did not report its resulting commit')
        timings = {}
        for label, cmd in (('build', build), ('scenarios', scenarios)):
            failed = cmd
            t0 = time.monotonic()
            subprocess.run(cmd, cwd=ROOT, check=True)
            timings[f'{label}_s'] = round(time.monotonic() - t0, 2)
        failed = None
        if git('rev-parse', 'HEAD') != produced:
            raise ValueError('HEAD moved during landing; refusing to record a different revision')
        prev = load_previous_metrics() or {}
        total_s = round(timings['build_s'] + timings['scenarios_s'], 2)
        binary_bytes = BINARY.stat().st_size if BINARY.is_file() else None
        metrics = {**timings, 'total_s': total_s, 'binary_bytes': binary_bytes}
        STATE.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(mode='w', dir=STATE.parent, delete=False) as stream:
            json.dump({'sha': produced, 'at': int(time.time()), 'metrics': metrics}, stream)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(stream.name, STATE)
        bin_part = (f' binary={binary_bytes / (1024 * 1024):.2f}MiB'
                    f'{fmt_delta(binary_bytes, prev.get("binary_bytes"), "KiB", 1024.0)}'
                    if binary_bytes is not None else '')
        print(f'Metrics: build={timings["build_s"]:.1f}s{fmt_delta(timings["build_s"], prev.get("build_s"))} '
              f'scenarios={timings["scenarios_s"]:.1f}s{fmt_delta(timings["scenarios_s"], prev.get("scenarios_s"))} '
              f'total={total_s:.1f}s{bin_part}')
        if total_s > CACHE_TTL_BUDGET_S:
            print(f'WARNING: landing verify ({total_s:.1f}s) exceeded {CACHE_TTL_BUDGET_S:.0f}s prompt-cache TTL budget',
                  file=sys.stderr)
        prev_scen = prev.get('scenarios_s')
        if prev_scen and timings['scenarios_s'] - prev_scen > max(10.0, prev_scen * 0.25):
            print(f'WARNING: scenarios regressed {prev_scen:.1f}s -> {timings["scenarios_s"]:.1f}s',
                  file=sys.stderr)
        print(f'Last good: {produced}')
        landed = produced
    except (OSError, ValueError, KeyboardInterrupt, subprocess.CalledProcessError) as error:
        print(f'Landing failed: {error}', file=sys.stderr)
        names = ROOT / 'build-int/Testing/Temporary/LastTestsFailed.log'
        if isinstance(error, subprocess.CalledProcessError) and failed == scenarios and names.is_file():
            print('Failing scenarios:\n' + names.read_text(), file=sys.stderr)
        if produced:
            # Not named "restore": git ignores an alias that shadows a built-in command.
            undo = '!f() { test "$(git rev-parse HEAD)" = "$1" && git reset --hard "$2"; }; f'
            if subprocess.run([*wrapper, '-c', 'alias.land-undo=' + undo, 'land-undo', produced, before], cwd=ROOT).returncode:
                print('Rollback refused or failed; HEAD is no longer owned by this landing.', file=sys.stderr)
        return 1
    pushed = push(landed)  # Outside the try: a failed push never undoes a landing that passed.
    # Without --wait: when another session has the build tree by now, the next landing clears it. As --git, which
    # takes the same lock but is not refused on a nearly full disk.
    subprocess.run(['agent-workspace', 'run', '--project', 'dunecity', '--owner', args.owner, '--git', '--',
                    'sh', '-c', CLEAN, 'clean', str(ROOT / 'build-int')], cwd=ROOT)
    return pushed


if __name__ == '__main__':
    sys.exit(main())
