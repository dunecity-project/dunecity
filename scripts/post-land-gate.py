#!/usr/bin/env python3
"""Qualify committed staging once per SHA; held AWS is never a release receipt.

Operator inputs live in ~/.local/state/dunecity-pipeline/config.json:
  gitleaks, baseline_receipt, baseline_sha256, vcpkg_root;
  optional adjudication, adjudication_sha256, allow_aws (default false).
AWS permission never removes admission holds. No power/window commands are used.
"""
import argparse
import contextlib
import datetime
import fcntl
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shlex
import sqlite3
import subprocess
import sys
import tempfile
import time

ROOT = Path.home() / 'Documents/projects/dunecity-feature-batch'
STATE = Path.home() / '.local/state/dunecity-pipeline'
STATUS = Path.home() / '.omp/workspaces/dunecity/STATUS.md'
QUEUE = Path.home() / '.local/state/dunecity-queue'
OWNER = 'service:dunecity-post-land-gate:main'
BRANCH = 'integrate/feature-batch'
REPOSITORY = 'dunecity-project/dunecity'
SHA = re.compile(r'[0-9a-f]{40}\Z')
REQUIRED = {'mini-quick', 'mini-perf', 'aws-selection', 'mac-package-cold-seat',
            'configure', 'credential-scan'}


def helper(name, repo=ROOT):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), repo / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def load(path):
    return json.loads(path.read_text()) if path.exists() else {}


def atomic_text(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix='.' + path.name + '-', dir=path.parent)
    try:
        with os.fdopen(fd, 'w') as stream:
            stream.write(text)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def save(path, value):
    atomic_text(path, json.dumps(value, indent=2, sort_keys=True) + '\n')


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            result.update(block)
    return result.hexdigest()


def command(args, repo=ROOT, run=subprocess.run, **kwargs):
    return run(list(map(str, args)), cwd=repo, text=True, check=True, **kwargs)


def git(*args, repo=ROOT, run=subprocess.run):
    return command(['git', *args], repo, run, stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout.strip()


def workspace(owner, mode='--tests'):
    return ['agent-workspace', 'run', '--project', 'dunecity', '--owner', owner, mode, '--wait', '--']


@contextlib.contextmanager
def lock(path, blocking=False):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a') as lease:
        try:
            fcntl.flock(lease, fcntl.LOCK_EX | (0 if blocking else fcntl.LOCK_NB))
        except BlockingIOError:
            yield False
            return
        try:
            yield True
        finally:
            fcntl.flock(lease, fcntl.LOCK_UN)


def verdict(receipt, sha):
    if receipt.get('sourceCommit') != sha or receipt.get('scope') != 'combined-prepush':
        raise ValueError('Gate receipt is not for the exact candidate and full scope')
    rows = receipt.get('checks', [])
    names = [row.get('check') for row in rows]
    if len(names) != len(set(names)) or set(names) != REQUIRED:
        return 'FAIL'
    if any(row.get('candidateSourceCommit', row.get('sourceCommit')) != sha for row in rows):
        return 'FAIL'
    if any(row.get('status') == 'FAIL' or row.get('failures') for row in rows):
        return 'FAIL'
    if any(row.get('status') == 'HELD' for row in rows):
        return 'HELD'
    if receipt.get('green') is not True or any(row.get('status') != 'PASS' for row in rows):
        return 'FAIL'
    for row in rows:
        if row['check'] in REQUIRED - {'configure', 'credential-scan'}:
            if not row.get('jobs') or row.get('exit_code') != 0 or row.get('coverageComplete') is False:
                return 'FAIL'
    return 'PASS'


def verified_pass(state_root, sha):
    if not SHA.fullmatch(sha or ''):
        raise ValueError('A full exact source SHA with a verified PASS is required')
    record = load(state_root / 'state.json').get('receipts', {}).get(sha, {})
    if record.get('verdict') != 'PASS':
        raise ValueError('No verified exact-SHA PASS receipt (HELD is not PASS) for ' + sha)
    path = Path(record['receipt'])
    if digest(path) != record.get('sha256') or verdict(load(path), sha) != 'PASS':
        raise ValueError('Gate receipt digest, SHA or full PASS verification failed')
    return record


def aws_hold(config, queue=QUEUE):
    held = [host for host in ('aws', 'aws-mel2', 'aws-mel4')
            if (queue / 'admission-holds' / (host + '.json')).exists()]
    if held:
        return 'AWS admission held: ' + ', '.join(held)
    if config.get('allow_aws') is not True:
        return 'AWS automatic runs disabled (allow_aws must be explicitly true)'
    return ''


def active_jobs(queue=QUEUE):
    jobs = []
    database = queue / 'cluster.db'
    if database.exists():
        try:
            with contextlib.closing(sqlite3.connect(database.as_uri() + '?mode=ro', uri=True, timeout=1)) as db:
                jobs.extend(f'{ident}: {state}' for ident, state in db.execute(
                    "SELECT id,state FROM jobs WHERE state IN ('active','cancelling') ORDER BY submitted LIMIT 8"))
        except sqlite3.Error as error:
            jobs.append('cluster status unavailable: ' + str(error))
    for folder in ('running', 'pending'):
        for path in sorted((queue / folder).glob('*.json'))[:8]:
            jobs.append(path.stem + ': ' + folder)
    return jobs


def public_release(repo=ROOT, run=subprocess.run):
    result = command(['gh', 'api', 'repos/' + REPOSITORY + '/releases/latest'], repo, run,
                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=10)
    release = json.loads(result.stdout)
    tag = release['tag_name']
    source = release.get('target_commitish', '')
    if not SHA.fullmatch(source):
        source = git('rev-parse', '--verify', tag + '^{commit}', repo=repo, run=run)
    return dict(tag=tag, sha=source)


def render_status(repo=ROOT, state_root=STATE, destination=STATUS, run=subprocess.run,
                  live=None, jobs=None, air_path=None, queue=QUEUE):
    state = load(state_root / 'state.json')
    head = git('rev-parse', 'HEAD', repo=repo, run=run)
    if live is None:
        try:
            live = public_release(repo, run)
        except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
            live = dict(tag='UNAVAILABLE', sha='', error=str(error).splitlines()[0])
    air = load(air_path or Path.home() / '.local/state/dunecity-air-autodeploy/state.json')
    gate = state.get('last_gate', {})
    lines = ['# DuneCity', '',
             'Live public release: ' + live.get('tag', 'UNKNOWN') + ' ' + live.get('sha', ''),
             'Air installed SHA: ' + air.get('installed_sha', 'UNKNOWN'),
             'Air staged SHA: ' + air.get('staged_sha', 'none'),
             'Staging HEAD: ' + head,
             'Last full PASS SHA: ' + state.get('last_good_sha', 'none'),
             'Last gate: ' + gate.get('verdict', 'UNVERIFIED') + ' ' + gate.get('sha', ''),
             'Broken by SHA: ' + state.get('broken_by_sha', 'none')]
    if gate.get('reason'):
        lines.append('Gate hold/error: ' + ' '.join(gate['reason'].split())[:240])
    for failure in (gate.get('failures') or state.get('broken_failures', []))[:6]:
        lines.append('Failure: ' + ' '.join(str(failure).split())[:220])
    config = load(state_root / 'config.json')
    hold = aws_hold(config, queue)
    lines.append('AWS: ' + (hold or 'explicitly enabled; existing holds remain authoritative'))
    if config.get('checkpoint'):
        lines.append('Retained failure archive: ' + config['checkpoint'])
    lines.extend(['', '## Commits since live release'])
    if SHA.fullmatch(live.get('sha', '')):
        try:
            count = git('rev-list', '--count', live['sha'] + '..' + head, repo=repo, run=run)
            subjects = git('log', '-8', '--format=%h %s', live['sha'] + '..' + head, repo=repo, run=run)
            lines.append('Total: ' + count)
            lines.extend('- ' + ' '.join(line.split())[:180] for line in subjects.splitlines())
        except subprocess.SubprocessError:
            lines.append('Unavailable: live source is not in the local history')
    else:
        lines.append('Unavailable: live source could not be verified')
    lines.extend(['', '## Active queue jobs'])
    jobs = active_jobs(queue) if jobs is None else jobs
    lines.extend('- ' + ' '.join(job.split())[:220] for job in jobs[:8])
    if not jobs:
        lines.append('None')
    if len(jobs) > 8:
        lines.append(f'Plus {len(jobs) - 8} other active jobs')
    lines.append('\nUpdated: ' + datetime.datetime.now(datetime.timezone.utc).isoformat(timespec='seconds'))
    text = '\n'.join(lines) + '\n'
    if len(text.splitlines()) > 45:
        raise ValueError('STATUS exceeds its 45-line contract')
    atomic_text(destination, text)
    return text


class Gate:
    def __init__(self, repo=ROOT, state_root=STATE, run=subprocess.run, clock=time.time,
                 render=render_status, queue=QUEUE):
        self.repo, self.root, self.run, self.clock, self.render = repo, state_root, run, clock, render
        self.queue = queue

    def event(self, stage, **fields):
        self.root.mkdir(parents=True, exist_ok=True)
        record = dict(at=self.clock(), stage=stage)
        record.update(fields)
        with (self.root / 'events.jsonl').open('a') as stream:
            stream.write(json.dumps(record, sort_keys=True) + '\n')
        print(json.dumps(record, sort_keys=True), flush=True)

    def record(self, sha, receipt_path=None, reason=''):
        state = load(self.root / 'state.json')
        if receipt_path is None:
            result, failures = 'HELD', []
        else:
            receipt = load(receipt_path)
            result = verdict(receipt, sha)
            failures = [failure for row in receipt['checks'] for failure in row.get('failures', [])]
            failures += [row['check'] + ': ' + row['error'] for row in receipt['checks'] if row.get('error')]
            state.setdefault('receipts', {})[sha] = dict(verdict=result, receipt=str(receipt_path),
                                                       sha256=digest(receipt_path))
        previous = state.get('last_gate', {})
        state['last_gate'] = dict(sha=sha, verdict=result, failures=failures, reason=reason, at=self.clock())
        if result == 'PASS':
            state['last_good_sha'] = sha
            state.pop('broken_by_sha', None)
            state.pop('broken_failures', None)
        elif result == 'FAIL':
            state['broken_by_sha'] = sha
            state['broken_failures'] = failures
        save(self.root / 'state.json', state)
        if previous.get('sha') != sha or previous.get('verdict') != result or previous.get('reason') != reason:
            self.event('gate-result', **state['last_gate'])
        return result

    def plan(self, sha, directory, config):
        required = ('gitleaks', 'baseline_receipt', 'baseline_sha256', 'vcpkg_root')
        missing = [key for key in required if not config.get(key)]
        if missing:
            raise ValueError('Missing pipeline config: ' + ', '.join(missing))
        owner = config.get('owner', OWNER)
        prerequisites = directory / 'prerequisites'
        prepare = [sys.executable, self.repo / 'scripts/release-ready-prepare.py', '--cwd', self.repo,
                   '--sha', sha, '--owner', owner, '--directory', prerequisites, '--build-dir', self.repo / 'build-int',
                   '--gitleaks', config['gitleaks'], '--baseline-receipt', config['baseline_receipt'],
                   '--baseline-sha256', config['baseline_sha256']]
        if config.get('adjudication'):
            if not config.get('adjudication_sha256'):
                raise ValueError('Adjudication requires its explicitly approved SHA-256')
            prepare.extend(['--adjudication', config['adjudication'], '--adjudication-sha256', config['adjudication_sha256']])
        wave = [sys.executable, self.repo / 'scripts/release-ready.py', '--cwd', self.repo, '--sha', sha,
                '--owner', owner, '--directory', directory / 'gate', '--build-dir', self.repo / 'build-int',
                '--configure-receipt', prerequisites / 'configure.json',
                '--credential-receipt', prerequisites / 'credential-clear.json',
                '--vcpkg-root', config['vcpkg_root'], '--aws-machines', 'aws', 'aws-mel2', 'aws-mel4', '--priority', '110']
        return [list(map(str, workspace(owner) + prepare)), list(map(str, wave))]

    def tick(self, sha=None, dry_run=False, once=False):
        head = git('rev-parse', 'HEAD', repo=self.repo, run=self.run)
        if sha is not None and sha != head:
            raise ValueError('--sha must equal the committed staging HEAD')
        if git('branch', '--show-current', repo=self.repo, run=self.run) != BRANCH:
            raise ValueError('Gate requires ' + BRANCH)
        sha = head
        config = load(self.root / 'config.json')
        hold = aws_hold(config, self.queue)
        directory = self.root / 'runs' / (sha + '-' + str(int(self.clock())))
        if dry_run:
            try:
                commands = self.plan(sha, directory, config)
                error = ''
            except ValueError as blocked:
                commands, error = [], str(blocked)
            print(json.dumps(dict(sha=sha, dry_run=True, verdict='HELD' if hold or error else 'PLANNED',
                                  reason=hold or error, commands=commands), indent=2))
            return 0
        with lock(self.root / 'gate.lock') as acquired:
            if not acquired:
                print('SKIP: gate.lock is held', flush=True)
                self.render(self.repo, self.root)
                return 0
            state = load(self.root / 'state.json')
            prior = state.get('receipts', {}).get(sha, {})
            if prior.get('verdict') in ('PASS', 'FAIL'):
                self.render(self.repo, self.root)
                return 0
            if hold:
                self.record(sha, reason=hold)
                self.render(self.repo, self.root)
                return 0
            now = self.clock()
            if not once and now - state.get('last_started_at', 0) < 3600:
                self.render(self.repo, self.root)
                return 0
            today = datetime.datetime.fromtimestamp(now, datetime.timezone.utc).date().isoformat()
            runs = state.get('aws_runs', {}).get(today, 0)
            if runs >= 6:
                self.record(sha, reason='AWS six-run UTC daily cap reached')
                self.render(self.repo, self.root)
                return 0
            try:
                commands = self.plan(sha, directory, config)
                if git('status', '--porcelain', '--untracked-files=normal', repo=self.repo, run=self.run):
                    raise ValueError('Staging source must be clean')
            except ValueError as error:
                self.record(sha, reason=str(error))
                self.render(self.repo, self.root)
                return 0
            state['last_started_at'] = now
            state['aws_runs'] = {today: runs + 1}
            save(self.root / 'state.json', state)
            directory.mkdir(parents=True)
            self.event('gate-started', sha=sha, directory=str(directory))
            with (directory / 'execution.log').open('w') as log:
                prepared = self.run(commands[0], cwd=self.repo, text=True, stdout=log, stderr=subprocess.STDOUT)
                if prepared.returncode:
                    receipt = load(directory / 'prerequisites/prerequisites.json')
                    receipt.update(scope='combined-prepush', sourceCommit=sha, green=False)
                    receipt.setdefault('checks', [])
                    path = directory / 'prerequisite-failure.json'
                    save(path, receipt)
                else:
                    wave = self.run(commands[1], cwd=self.repo, text=True, stdout=log, stderr=subprocess.STDOUT)
                    path = directory / 'gate/receipt.json'
                    if not path.exists() or wave.returncode:
                        original = load(path)
                        path = directory / 'execution-failure.json'
                        save(path, dict(scope='combined-prepush', sourceCommit=sha, green=False,
                             checks=original.get('checks', []) + [dict(check='gate-execution',
                             sourceCommit=sha, status='FAIL', error='Incomplete execution; helper exit '
                             + str(wave.returncode))]))
            result = self.record(sha, path)
            self.render(self.repo, self.root)
            return 1 if result == 'FAIL' else 0


def supervise(interval, run=subprocess.run, sleep=time.sleep):
    # launchd cannot read Documents; only the queue's existing authenticated server can.
    tmux, session = '/opt/homebrew/bin/tmux', 'dunecity-post-land-gate'
    worker = ['/usr/bin/python3', str(ROOT / 'scripts/post-land-gate.py'), '--interval', str(interval)]
    path = str(Path.home() / '.local/bin') + ':/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin'
    shell = ('export PATH=' + shlex.quote(path) + '; exec ' + shlex.join(worker)
             + ' >> ' + shlex.quote(str(STATE / 'worker.stdout.log'))
             + ' 2>> ' + shlex.quote(str(STATE / 'worker.stderr.log')))
    while True:
        if run([tmux, 'has-session', '-t', '=dunecity-queue'], stdout=subprocess.DEVNULL,
               stderr=subprocess.DEVNULL).returncode:
            raise RuntimeError('Authenticated queue tmux context unavailable; no new server started')
        if run([tmux, 'has-session', '-t', '=' + session], stdout=subprocess.DEVNULL,
               stderr=subprocess.DEVNULL).returncode:
            run([tmux, 'new-session', '-d', '-s', session, shell], check=True)
        sleep(interval)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--once', action='store_true')
    modes.add_argument('--supervise', action='store_true')
    modes.add_argument('--status-only', action='store_true')
    parser.add_argument('--sha')
    parser.add_argument('--dry-run', action='store_true')
    parser.add_argument('--interval', type=float, default=30)
    args = parser.parse_args(argv)
    if args.interval <= 0 or (args.sha and not SHA.fullmatch(args.sha)):
        parser.error('A positive interval and full --sha are required')
    if args.status_only:
        if args.dry_run:
            print('DRY RUN: would atomically render ' + str(STATUS))
        else:
            print(render_status(), end='')
        return 0
    if args.dry_run:
        return Gate().tick(args.sha, dry_run=True)
    STATE.mkdir(parents=True, exist_ok=True, mode=0o700)
    if args.supervise:
        supervise(args.interval)
        return 0
    gate = Gate()
    while True:
        try:
            code = gate.tick(args.sha, once=args.once)
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            gate.event('error', error=str(error))
            render_status()
            code = 1
        if args.once:
            return code
        time.sleep(args.interval)


if __name__ == '__main__':
    raise SystemExit(main())
