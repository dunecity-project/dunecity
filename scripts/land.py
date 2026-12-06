#!/usr/bin/env python3
"""Land a revision, build it and run the complete game scenario suite."""
import argparse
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
BINARY = ROOT / 'build-int/bin/dunecity.app/Contents/MacOS/dunecity'
CACHE_TTL_BUDGET_S = 240.0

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

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('rev')
    parser.add_argument('--owner', default=os.environ.get('AGENT_WORKSPACE_OWNER', f'land:{os.getpid()}'))
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    if git('branch', '--show-current') != BRANCH:
        parser.error(f'Run from staging on {BRANCH}: {ROOT}')
    if git('status', '--porcelain'):
        parser.error('Staging must be clean')
    before = git('rev-parse', 'HEAD')
    target = git('rev-parse', '--verify', '--end-of-options', args.rev + '^{commit}')
    if subprocess.run(['git', 'merge-base', '--is-ancestor', target, before], cwd=ROOT).returncode == 0:
        print(f'Already landed: {target}')
        return 0
    ff = subprocess.run(['git', 'merge-base', '--is-ancestor', before, target], cwd=ROOT).returncode == 0
    wrapper = ['agent-workspace', 'run', '--project', 'dunecity', '--owner', args.owner, '--git', '--wait', '--', 'git']
    guard = ('!f() { expected=$1; shift; test "$(git rev-parse HEAD)" = "$expected" && '
             'test "$(git branch --show-current)" = integrate/feature-batch && '
             'test -z "$(git status --porcelain)" && { echo landing-started; '
             'git "$@" && echo "landed:$(git rev-parse HEAD)"; }; }; f')
    landing = [*wrapper, '-c', 'alias.land=' + guard, 'land', before,
               *(['merge', '--ff-only', target] if ff else ['cherry-pick', target])]
    build = ['agent-workspace', 'stage', '--project', 'dunecity', '--owner', args.owner, '--wait', 'build']
    scenarios = ['agent-workspace', 'run', '--project', 'dunecity', '--owner', args.owner, '--tests', '--wait', '--',
                 'ctest', '--test-dir', str(ROOT / 'build-int'), '-L', 'scenario', '-j4', '--output-on-failure', '--no-tests=error']
    if args.dry_run:
        for command in (landing, build, scenarios):
            print(shlex.join(command))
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
        return 0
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


if __name__ == '__main__':
    sys.exit(main())
