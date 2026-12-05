#!/usr/bin/env python3
"""Submit one exact-source release-readiness wave; never publish or change admission.

The configured native registry is a planning input, not a test pass. Configure the
frozen candidate normally first (retaining build-int's cache/options). All four
execution scopes are then submitted together; queue resource locks still serialize
Mini preparation, calibrated performance and packaging where necessary.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
SHA = re.compile(r'[0-9a-f]{40}\Z')
JOB = re.compile(r'^(\d{8}T\d{6}-[A-Za-z0-9_.-]+)\s*$')
PRINT_LOCK = threading.Lock()
COLD_TESTS = ('agent_builder_seat', 'agent_seat_versus',
              'agent_seat_observer_parity', 'agent_seat_observer_builder')


def save(path, value):
    temporary = path.with_suffix(path.suffix + '.tmp')
    temporary.write_text(json.dumps(value, indent=2, sort_keys=True) + '\n')
    temporary.replace(path)


def git(cwd, *args):
    return subprocess.check_output(['git', '-C', str(cwd), *args], text=True).strip()


def exact_source(cwd, sha):
    if not SHA.fullmatch(sha) or git(cwd, 'rev-parse', 'HEAD') != sha:
        raise ValueError('Candidate checkout must be at the full committed --sha')
    if git(cwd, 'status', '--porcelain', '--untracked-files=normal'):
        raise ValueError('Candidate checkout must be clean')


def prerequisite(path, sha, kind, cwd, build=None):
    receipt = json.loads(path.read_text())
    tested = sha
    inputs = []
    if kind == 'configure':
        command = receipt.get('command', [])
        tested = receipt.get('head', '')
        valid = (SHA.fullmatch(tested) and receipt.get('exit_code') == 0
                 and receipt.get('source_changed_during_run') is False
                 and receipt.get('source_checkout') == str(cwd)
                 and command and Path(command[0]).name == 'cmake'
                 and '--build' not in command and '-B' in command)
        if valid and tested != sha:
            graph = subprocess.check_output(['ninja', '-C', str(build), '-t', 'query', 'build.ninja'], text=True)
            tracked = set(git(cwd, 'ls-files').splitlines())
            for line in graph.splitlines():
                dependency = Path(line.strip().removeprefix('| '))
                if dependency.is_absolute() and dependency.is_relative_to(cwd):
                    relative = str(dependency.relative_to(cwd))
                    if relative in tracked:
                        inputs.append(relative)
            valid = bool(inputs) and subprocess.run(
                ['git', '-C', str(cwd), 'diff', '--quiet', tested, sha, '--', *inputs]).returncode == 0
        elapsed = round(receipt['ended'] - receipt['started'], 2) if valid else None
    else:
        valid = (receipt.get('tip_inclusive') == sha and receipt.get('verdict') == 'CLEAR'
                 and receipt.get('provider_validation_calls') is False)
        elapsed = None
    if not valid:
        raise ValueError('{} receipt is not green for the candidate inputs'.format(kind))
    return dict(check=kind, sourceCommit=tested, candidateSourceCommit=sha, status='PASS', jobs=[], seconds=elapsed,
                evidence=str(path), reused=True, equivalentConfigureInputs=inputs)


def partition(plan):
    spec = importlib.util.spec_from_file_location('release_ready_aws', ROOT / 'scripts/qualification-aws.py')
    aws = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(aws)
    games, quick = [], []
    for test in plan['tests']:
        props = aws.properties(test)
        labels = set(props.get('LABELS', []))
        if {'headless', 'nightly'}.issubset(labels) and not labels.intersection({'network', 'gui'}):
            if test['name'] == 'perf_regression':
                continue
            (games if aws.plays_a_game(props) else quick).append(test['name'])
    if not games or not quick:
        raise ValueError('Configured plan must contain both quick checks and AWS games')
    return aws.regex(quick), aws.regex(games), len(quick), len(games)


def junit_failures(path, expected):
    root = ET.parse(path).getroot()
    cases = list(root.iter('testcase'))
    if not cases:
        raise ValueError('Empty CTest report is not a pass')
    names = [case.attrib['name'] for case in cases]
    if len(names) != len(set(names)) or set(names) != set(expected):
        raise ValueError('CTest report has missing, duplicate or unexpected cases')
    return [case.attrib['name'] for case in cases
            if any(case.find(tag) is not None for tag in ('failure', 'error', 'skipped'))]


def record_ctest(check, report, build, *selection, required=()):
    """Validate the actual selected plan, including CTest's automatic fixtures."""
    try:
        plan = json.loads(subprocess.check_output(
            ['ctest', '--test-dir', str(build), '--show-only=json-v1', *selection], text=True))
        expected = {test['name'] for test in plan['tests']}
        missing = set(required) - expected
        if missing:
            raise ValueError('CTest plan is missing required cases: ' + ', '.join(sorted(missing)))
        check['failures'] = junit_failures(report, expected)
        if check['failures']:
            check['exit_code'] = check['exit_code'] or 1
    except (OSError, ValueError, KeyError, ET.ParseError, subprocess.CalledProcessError) as error:
        check.update(exit_code=check['exit_code'] or 1, error=str(error))


def local_result(path, sha):
    result = json.loads(path.read_text())
    expected = {'unsigned-macos-package-and-pointer-export', 'cold-agent-seat-tests'}
    names = [check['name'] for check in result.get('checks', [])]
    if (result.get('sourceCommit') != sha or result.get('complete') is not True
            or len(names) != len(expected) or set(names) != expected
            or result.get('exit_code') != int(any(check['exit_code'] for check in result['checks']))):
        raise ValueError('Local result is not terminal with the complete planned checks')
    return result


def workspace(owner, *command):
    return ['agent-workspace', 'run', '--project', 'dunecity', '--owner', owner,
            '--tests', '--wait', '--', *map(str, command)]


def aws_window(scope, directory, sha, job, accepted):
    """Own the opt-in SDK waiter without blocking other scope submissions."""
    config = scope['aws_window']
    path = directory / ('aws-window-' + job + '.json')
    log_path = path.with_suffix('.log')
    command = ['dunecity-queue', 'aws-window', 'run', '--job', job, '--sha', sha,
               '--owner', config['owner'], '--receipt', str(directory / 'aws-selection.json'),
               '--submission', str(directory / 'submission.json')]
    if config['cheap']:
        command.append('--cheap')
    started = time.time()
    result = dict(schema=1, scope='aws-window-client', sourceCommit=sha, job=job,
                  status='RUNNING', command=command, started=started,
                  acceptedToSupervisorSeconds=round(started - accepted, 6), log=str(log_path))
    save(path, result)
    with log_path.open('w') as log:
        try:
            code = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT).returncode
        except OSError as error:
            code = 127
            result['error'] = str(error)
        result['exit_code'] = code
        def query():
            try:
                state = json.loads(subprocess.check_output(
                    ['dunecity-queue', 'aws-window', 'job', job], text=True, stderr=log))
                if not isinstance(state, dict) or not isinstance(state.get('terminal'), bool):
                    raise ValueError('SDK returned no authoritative terminal state')
                return state
            except (OSError, subprocess.CalledProcessError, ValueError) as error:
                result.setdefault('queryErrors', []).append(str(error))
                save(path, result)
                return None
        # Never infer job state from the SDK exit or our queue client's PID.
        state = query()
        result['jobStateAtSupervisorExit'] = state
        if state is None or not state['terminal']:
            # Canonical cancel reads state under its writer lock: terminal jobs
            # are unchanged even if the SDK reader is unavailable or races completion.
            cancelled = subprocess.run(['dunecity-queue', 'cancel', job],
                                       stdout=log, stderr=subprocess.STDOUT)
            waited = subprocess.run(['dunecity-queue', 'wait', job],
                                    stdout=log, stderr=subprocess.STDOUT)
            acknowledged = query()
            # Canonical wait returns 0/1 only after terminal acknowledgement;
            # 2 means missing job. Do not invent a final state when query failed.
            terminal = (acknowledged['terminal'] if acknowledged is not None
                        else waited.returncode in (0, 1))
            result.update(status='HELD', cancelExitCode=cancelled.returncode,
                          waitExitCode=waited.returncode, cancellationAcknowledged=terminal,
                          finalJobState=acknowledged, reconciliationRequired=not terminal,
                          error='AWS window exited {}; owned reconciliation {}'.format(
                              code, 'acknowledged' if terminal else 'NOT acknowledged'))
        else:
            result['status'] = 'PASS' if code == 0 else 'FAIL'
            if code:
                result['error'] = 'AWS window exited {} with job {}'.format(code, state['state'])
        if result.get('queryErrors'):
            result['error'] += '; authoritative query failed: ' + '; '.join(result['queryErrors'])
    result.update(finished=time.time())
    save(path, result)
    return result


def execute(scope, directory, sha):
    """A refusal or failure is one result, not permission to omit other scopes."""
    row = dict(check=scope['name'], sourceCommit=sha, status='FAIL', jobs=[],
               command=scope['command'], started=time.time())
    path = directory / (scope['name'] + '.json')
    save(path, row)
    window_pool = None
    window_futures = []
    try:
        with (directory / (scope['name'] + '.log')).open('w') as log:
            if scope.get('aws_window'):
                row.update(status='HELD', coverageComplete=False)
                for action in ('run', 'job'):
                    subprocess.run(['dunecity-queue', 'aws-window', action, '--help'],
                                   stdout=log, stderr=subprocess.STDOUT, check=True)
                row['status'] = 'FAIL'
                row.pop('coverageComplete')
            with subprocess.Popen(scope['command'], stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True) as process:
                for line in process.stdout:
                    log.write(line)
                    log.flush()
                    match = JOB.fullmatch(line.strip())
                    if match and match[1] not in row['jobs']:
                        row['jobs'].append(match[1])
                        row['acceptedAt'] = time.time()
                        save(path, row)
                        if scope.get('aws_window'):
                            if window_pool is None:
                                window_pool = ThreadPoolExecutor(max_workers=1)
                            window_futures.append(window_pool.submit(
                                aws_window, scope, directory, sha, match[1], row['acceptedAt']))
                        with PRINT_LOCK:
                            print('ACCEPTED {} {}'.format(scope['name'], match[1]), flush=True)
                code = process.wait()
            if not row['jobs']:
                raise ValueError('No durable queue receipt; inspect scope log (exit {})'.format(code))
            windows = [future.result() for future in window_futures]
            held = any(window['status'] == 'HELD' for window in windows)
            if windows:
                row['awsWindows'] = windows
                failed = [window for window in windows if window['status'] != 'PASS']
                if failed:
                    code = code or failed[0]['exit_code'] or 1
                    row['error'] = '; '.join(window['error'] for window in failed)
                if held:
                    row['coverageComplete'] = False
            # Pinned CTest's workspace wrapper already waited and reported. A
            # local queue submission is acceptance only, even with --wait outside.
            if scope.get('local_result'):
                waited = subprocess.run(['dunecity-queue', 'wait', *row['jobs']],
                                        stdout=log, stderr=subprocess.STDOUT)
                reported = subprocess.run(['dunecity-queue', 'status', '--verbose'],
                                          stdout=log, stderr=subprocess.STDOUT)
                result = local_result(Path(scope['local_result']), sha)
                row['details'] = result['checks']
                code = code or waited.returncode or reported.returncode or result['exit_code']
            else:
                row['failures'] = []
                for job in row['jobs']:
                    xml = directory / (job + '.xml')
                    report = subprocess.run(['dunecity-queue', 'report', job, '--junit', str(xml)],
                                            stdout=log, stderr=subprocess.STDOUT)
                    if held:
                        # An acknowledged resource refusal is never qualified.
                        # Preserve actual partial failures without claiming the
                        # unexecuted frozen cases passed.
                        cases = ET.parse(xml).getroot().iter('testcase')
                        row['failures'].extend(case.attrib['name'] for case in cases
                            if any(case.find(tag) is not None for tag in ('failure', 'error', 'skipped')))
                    else:
                        row['failures'].extend(junit_failures(xml, scope['tests']))
                    code = code or report.returncode
                if row['failures']:
                    code = code or 1
            row.update(exit_code=code, status='HELD' if held else 'PASS' if code == 0 else 'FAIL')
    except (OSError, subprocess.CalledProcessError, ValueError, KeyError, ET.ParseError) as error:
        row.update(exit_code=1, error=str(error))
    finally:
        if window_pool is not None:
            window_pool.shutdown(wait=True)
    row.update(finished=time.time())
    row['seconds'] = round(row['finished'] - row['started'], 2)
    save(path, row)
    return row


def run_wave(scopes, directory, sha, runner=execute):
    # Submit every independent scope before observing any result. No fail-fast.
    with ThreadPoolExecutor(max_workers=len(scopes)) as pool:
        futures = [pool.submit(runner, scope, directory, sha) for scope in scopes]
        return [future.result() for future in futures]


def table(rows):
    lines = ['| Check | Result | Seconds | Queue receipt / failures |',
             '|---|---|---:|---|']
    for row in rows:
        evidence = ', '.join(row.get('jobs', [])) or row.get('evidence', '')
        failures = row.get('failures', []) + [r['name'] for r in row.get('details', []) if r['exit_code']]
        for detail in row.get('details', []):
            failures.extend(detail.get('failures', []))
            reason = detail.get('error') or detail.get('reason')
            if reason:
                failures.append(detail['name'] + ': ' + reason.replace('|', '/'))
        if failures:
            evidence += '; FAILED: ' + ', '.join(failures)
        if row.get('error'):
            evidence += '; ' + row['error'].replace('|', '/')
        lines.append('| {} | {} | {} | {} |'.format(row['check'], row['status'],
                     row.get('seconds') if row.get('seconds') is not None else '-', evidence))
    return '\n'.join(lines)


def local(args):
    checks = []
    result = args.directory / 'mac-package-cold-seat-result.json'
    def check(name, command, env=None):
        started = time.time()
        code = subprocess.run(command, cwd=args.cwd, env=env).returncode
        checks.append(dict(name=name, exit_code=code, seconds=round(time.time() - started, 2)))
        save(result, dict(sourceCommit=args.sha, checks=checks, complete=False,
                          exit_code=int(any(r['exit_code'] for r in checks))))
        return code
    exact_source(args.cwd, args.sha)
    build = args.cwd / 'build'
    if build.exists():
        raise ValueError('Mac reproduction requires its own fresh static-toolchain tree')
    env = {key: value for key, value in os.environ.items() if not key.startswith('GITHUB_')}
    env.update(DUNECITY_REPRODUCTION_WORKSPACE=str(args.cwd), RUNNER_TEMP=str(args.directory / 'mac-temp'),
               DUNECITY_REPRODUCTION_ID='local-' + args.directory.name, DUNECITY_CANDIDATE_SOURCE=args.sha,
               RUNNER_ENVIRONMENT='self-hosted', DUNECITY_RELEASE_BUILD='OFF',
               PACKAGE_BUILD='true', DUNECITY_MAC_DEFER_DMG='true', TEST_TIER='integration',
               MACOS_SKIN_PROBE='false', VCPKG_ROOT=str(args.vcpkg_root),
               CCACHE_MAXSIZE='2G', CCACHE_DIR=str(Path.home() / '.cache/dunecity-qualification/ccache'),
               VCPKG_BINARY_SOURCES='clear;files,' + str(Path.home() / '.cache/dunecity-qualification/vcpkg/archives') + ',readwrite')
    Path(env['RUNNER_TEMP']).mkdir()
    check('unsigned-macos-package-and-pointer-export',
          workspace(args.owner, 'agent-workspace', 'performance-lock', '--project', 'dunecity',
                    '--shared', '--wait', '--', 'bash', args.cwd / 'scripts/macos-ci-lane.sh', 'release-ready'), env)
    integration_xml = build / 'macos-integration-results.xml'
    if integration_xml.is_file():
        record_ctest(checks[-1], integration_xml, build, '-L', 'integration', '-LE', 'gui')
    # This is our fresh private build only, never a queue-owned/shared probe cache.
    # Clear it even when bounded integration prepared another gameplay probe.
    cache = build / 'balance-probe-cache'
    if cache.exists():
        shutil.rmtree(cache)
    if (build / 'build.ninja').is_file():
        selection = ('-R', '^(' + '|'.join(COLD_TESTS) + ')$')
        check('cold-agent-seat-tests', workspace(args.owner, 'agent-workspace', 'performance-lock',
              '--project', 'dunecity', '--shared', '--wait', '--', 'ctest', '--test-dir', build,
              '--output-on-failure', '--no-tests=error', '-j1',
              *selection, '--output-junit', args.directory / 'cold-agent-seat.xml'), env)
        record_ctest(checks[-1], args.directory / 'cold-agent-seat.xml', build,
                     *selection, required=COLD_TESTS)
    else:
        checks.append(dict(name='cold-agent-seat-tests', exit_code=1, seconds=0,
                           reason='Static Mac configure did not produce a runnable tree'))
    exact_source(args.cwd, args.sha)
    save(result, dict(sourceCommit=args.sha, checks=checks, complete=True,
                      exit_code=int(any(r['exit_code'] for r in checks))))
    return int(any(r['exit_code'] for r in checks))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sha', required=True)
    parser.add_argument('--configure-receipt', type=Path, help='Retained full real configure receipt at --sha')
    parser.add_argument('--credential-receipt', type=Path, help='Retained exact-candidate credential CLEAR receipt')
    parser.add_argument('--cwd', type=Path, default=ROOT)
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--directory', type=Path, required=True, help='New compact evidence directory, outside source')
    parser.add_argument('--owner', required=True)
    parser.add_argument('--vcpkg-root', type=Path, required=True)
    parser.add_argument('--aws-machines', nargs='+', choices=('aws', 'aws-mel2', 'aws-mel4'),
                        default=['aws', 'aws-mel2', 'aws-mel4'])
    parser.add_argument('--mini-only', action='store_true', help='Report AWS HELD, never a combined green')
    parser.add_argument('--aws-window', action='store_true',
                        help='Opt in to the reviewed bounded AWS-window SDK (default OFF)')
    parser.add_argument('--priority', type=int, default=110)
    parser.add_argument('--budget-gb', type=float, default=8, help='Peak growth budget above the 60 GB reserve')
    parser.add_argument('--local', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    args.cwd = args.cwd.resolve()
    args.directory = args.directory.resolve()
    if args.local:
        return local(args)
    exact_source(args.cwd, args.sha)
    if shutil.disk_usage(args.cwd).free < (60 + args.budget_gb) * 10**9:
        parser.error('Mini requires 60 GB free plus the package/probe growth budget before this wave')
    if not (args.vcpkg_root / 'scripts/buildsystems/vcpkg.cmake').is_file():
        parser.error('--vcpkg-root must name the existing approved static Mac toolchain')
    build = (args.build_dir or args.cwd / 'build-int').resolve()
    if not args.configure_receipt or not args.credential_receipt:
        parser.error('Retain --configure-receipt and --credential-receipt for this exact candidate first')
    prerequisites = [prerequisite(args.configure_receipt, args.sha, 'configure', args.cwd, build),
                     prerequisite(args.credential_receipt, args.sha, 'credential-scan', args.cwd)]
    # Read the real registry configured by the integrator for this frozen HEAD.
    # Never infer tests/labels by parsing CMake text or reuse yesterday's name list.
    cache = (build / 'CMakeCache.txt').read_text()
    if 'CMAKE_HOME_DIRECTORY:INTERNAL=' + str(args.cwd) not in cache.splitlines():
        parser.error('Native registry build directory belongs to a different checkout')
    plan = json.loads(subprocess.check_output(['ctest', '--test-dir', str(build), '--show-only=json-v1'], text=True))
    exact_source(args.cwd, args.sha)
    quick, games, quick_count, game_count = partition(plan)
    args.directory.mkdir(parents=True, exist_ok=False)
    save(args.directory / 'plan.json', dict(sourceCommit=args.sha, nativeBuild=str(build), tests=plan['tests']))
    # A leased snapshot is necessary because this static SDK producer differs
    # from the normal Homebrew native tree. Never repoint or copy CMake caches.
    scratch = subprocess.check_output(['agent-scratch', 'new', '--project', 'dunecity', '--owner', args.owner,
                                       '--purpose', 'release-ready-macos', '--pid', str(os.getpid())], text=True).strip()
    snapshot = Path(scratch) / 'source'
    for command in (['git', 'clone', '--shared', '--no-checkout', str(args.cwd), str(snapshot)],
                    ['git', '-C', str(snapshot), 'checkout', '--detach', args.sha]):
        subprocess.run(['agent-workspace', 'run', '--project', 'dunecity', '--owner', args.owner,
                        '--git', '--wait', '--', *command], check=True)
    local_result = args.directory / 'mac-package-cold-seat-result.json'
    tag = 'release-ready-' + args.sha[:10]
    scopes = []
    for name, machines, regex in [('mini-quick', ['mini'], quick),
                                  ('mini-perf', ['mini'], '^perf_regression$'),
                                  ('aws-selection', args.aws_machines, games)]:
        if name == 'aws-selection' and args.mini_only:
            continue
        command = workspace(args.owner, 'dunecity-queue', 'ctest', '--cwd', args.cwd, '--rev', args.sha,
                            '--owner', args.owner, '--tag', tag + '-' + name, '--purpose', 'verification',
                            '--priority', args.priority, '--no-diagnostic-retry', '--machines', *machines,
                            '-R', regex, '-L', 'nightly', '-LE', 'network')
        scopes.append(dict(name=name, command=command,
                           tests=[test['name'] for test in plan['tests'] if re.fullmatch(regex, test['name'])]))
        if name == 'aws-selection' and args.aws_window:
            scopes[-1]['aws_window'] = dict(owner=args.owner, cheap=args.aws_machines == ['aws'])
    command = workspace(args.owner, 'dunecity-queue', 'submit', '--local', '--cwd', snapshot,
                        '--owner', args.owner, '--tag', tag + '-mac-package-cold-seat', '--purpose', 'mac',
                        '--priority', args.priority, '--slots', '4', '--', sys.executable,
                        snapshot / 'scripts/release-ready.py', '--local', '--cwd', snapshot,
                        '--sha', args.sha, '--owner', args.owner, '--directory', args.directory,
                        '--vcpkg-root', args.vcpkg_root)
    scopes.append(dict(name='mac-package-cold-seat', command=command, local_result=str(local_result)))
    save(args.directory / 'submission.json', dict(sourceCommit=args.sha, owner=args.owner,
         quickTests=quick_count, awsTests=game_count, scratch=scratch, scopes=scopes,
         managedAwsWindow=args.aws_window))
    rows = run_wave(scopes, args.directory, args.sha)
    if args.mini_only:
        rows.append(dict(check='aws-selection', sourceCommit=args.sha, status='HELD', jobs=[],
                         error='AWS not authorized for this invocation'))
    rows.extend(prerequisites)
    green = all(row['status'] == 'PASS' for row in rows)
    save(args.directory / 'receipt.json', dict(schema=1, scope='combined-prepush', sourceCommit=args.sha,
                                              green=green, checks=rows))
    rendered = table(rows)
    (args.directory / 'table.txt').write_text(rendered + '\n')
    print(rendered, flush=True)
    print('Combined pre-push gate {} for {}'.format('GREEN' if green else 'NOT GREEN', args.sha), flush=True)
    # Never delete failed evidence. Successful package/probe scratch is disposable.
    subprocess.run(['agent-scratch', 'finish', *([] if green else ['--failed']), scratch], check=True)
    return 0 if green else 1


if __name__ == '__main__':
    raise SystemExit(main())
