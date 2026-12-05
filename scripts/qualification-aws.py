#!/usr/bin/env python3
"""Mini qualification: the test games run on the AWS workers, the rest on the Mac.

The Mini builds the candidate and runs the quick tests that start no game; every test
that plays a game (PROCESSORS 2+, RUN_SERIAL, or a probe fixture) runs on the AWS
workers through `dunecity-queue` from the same full SHA. AWS results are merged into the
Mac JUnit before the unchanged receipt check, so production verifies one frozen file.
A pass that needed the queue's retry on another worker counts as a failure here: the
Mac run has no retries, and qualification must not be easier on AWS.

    prepare --sha SHA --state FILE                 build the AWS trees while the Mini builds (optional)
    split   --build build --sha SHA --state FILE   classify the frozen plan, write the Mac regex
    submit  --state FILE                           start the AWS job (inside the Mini gate)
    finish  --build build --state FILE             wait outside the gate, merge, check
    cancel  --state FILE                           stop the AWS job after a failed Mac lane
    release --state FILE                           drop the tree pin that prepare added
    check-ci-plan --build build                  reject bounded-CI gameplay already covered by AWS
"""
import argparse
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PLAN = 'macos-headless-plan.json'
RESULTS = 'macos-headless-results.xml'
MAC_RESULTS = 'macos-headless-mac-results.xml'
AWS_RESULTS = 'aws-headless-results.xml'
MACHINES = ('aws', 'aws-mel2', 'aws-mel4')
NAME = re.compile(r'[A-Za-z0-9_.\-]+\Z')
SHA = re.compile(r'[0-9a-f]{40}\Z')
# Qualification is short and gates staging; it goes ahead of research games.
PRIORITY = 110
# prepare: one registered quick test that starts no game. Its only purpose is a per-worker job
# whose discovery makes that worker build the candidate's tree.
PREPARE_TEST = 'display_version_tests'


def properties(test):
    return {item['name']: item['value'] for item in test.get('properties', [])}


def plays_a_game(props):
    """Single-game probes reserve two slots; whole-machine and fixture tests also run games."""
    serial = props.get('RUN_SERIAL') in (True, 'TRUE', 'ON', '1')
    return (serial or int(props.get('PROCESSORS', 1)) >= 2
            or bool(props.get('FIXTURES_REQUIRED')) or bool(props.get('FIXTURES_SETUP')))


def check_ci_partition(tests):
    """General AWS gameplay belongs to nightly, not the bounded native CI gate."""
    duplicated = []
    for test in tests:
        props = properties(test)
        labels = set(props.get('LABELS', []))
        aws_game = ({'headless', 'nightly'}.issubset(labels)
                    and not labels.intersection({'gui', 'network'}) and plays_a_game(props))
        local_check = labels.intersection({'macos', 'perf', 'infrastructure'})
        if aws_game and 'integration' in labels and not local_check:
            duplicated.append(test['name'])
    if duplicated:
        raise ValueError('General gameplay already in AWS qualification must be nightly-only: '
                         + ', '.join(sorted(duplicated)))


def regex(names):
    if not names or any(not NAME.fullmatch(name) for name in names):
        raise ValueError('Test names must be nonempty plain identifiers')
    return '^(' + '|'.join(name.replace('.', r'\.') for name in sorted(names)) + ')$'


def split(build, sha):
    if not SHA.fullmatch(sha):
        raise ValueError('The AWS split needs the candidate full SHA')
    tests = json.loads((build / PLAN).read_text())['tests']
    games, quick = [], []
    for test in tests:
        (games if plays_a_game(properties(test)) else quick).append(test['name'])
    if not games or not quick or len(set(games + quick)) != len(tests):
        raise ValueError('The plan must contain both test games and quick tests, each named once')
    return dict(sha=sha, aws=sorted(games), mac=sorted(quick), job=None)


def save(path, state):
    temporary = path.with_name(path.name + '.tmp')
    temporary.write_text(json.dumps(state, indent=2, sort_keys=True) + '\n')
    os.replace(temporary, path)


def submit(state, run=subprocess.run, env=os.environ):
    if state.get('job'):
        raise ValueError('This attempt already submitted AWS job ' + state['job'])
    owner = 'github:{}:{}:qualify'.format(env['GITHUB_RUN_ID'], env['GITHUB_RUN_ATTEMPT'])
    command = ['dunecity-queue', 'ctest', '--cwd', env['GITHUB_WORKSPACE'], '--rev', state['sha'],
               '--machines', *MACHINES, '--priority', str(PRIORITY), '--purpose', 'verification',
               '--tag', 'qualify-' + env['GITHUB_RUN_ID'], '--owner', owner,
               '--no-diagnostic-retry', '-R', regex(state['aws']), '-L', 'nightly', '-LE', 'network']
    result = run(command, stdout=subprocess.PIPE, text=True, timeout=600)
    lines = result.stdout.split()
    if result.returncode != 0 or not lines:
        raise ValueError('AWS test submission was refused (exit {})'.format(result.returncode))
    state['job'] = lines[-1]
    print('Test games for {} are AWS job {} ({} tests); the Mac runs {} quick tests.'.format(
        state['sha'], state['job'], len(state['aws']), len(state['mac'])), flush=True)
    return state


def queue(run, command, timeout):
    """A preparation queue call; refusal, timeout or a missing queue only skips preparation."""
    try:
        result = run(command, stdout=subprocess.PIPE, text=True, timeout=timeout)
    except (OSError, subprocess.TimeoutExpired) as error:
        return None, str(error)
    lines = result.stdout.split() if result.stdout else []
    return (lines[-1] if lines else '') if result.returncode == 0 else None, 'exit {}'.format(result.returncode)


def prepare(sha, run=subprocess.run, env=os.environ):
    """Start building the candidate's tree on every AWS worker before the Mini has its plan.

    The queue builds a worker's tree for a source only when a job wants it there, and the real
    AWS job exists only after the Mini's configure (`split` needs its CTest plan): 215 waited
    2m36 for AWS tree builds after that submission. One single-test job per worker starts each
    build at once; an operator source pin keeps the ready trees from being reused until
    `release`, and the real job then finds them ready. Exact SHA only; nothing here gates
    qualification: a refused step leaves the real submission to build the trees as before."""
    if not SHA.fullmatch(sha):
        raise ValueError('AWS preparation needs the candidate full SHA')
    owner = 'github:{}:{}:qualify'.format(env['GITHUB_RUN_ID'], env['GITHUB_RUN_ATTEMPT'])
    state = dict(sha=sha, owner=owner, jobs={}, pin=None)
    if env.get('DUNECITY_QUALIFICATION_GATE_ROOT'):
        state['reuseRequested'] = True
        return state
    for machine in MACHINES:
        job, why = queue(run, ['dunecity-queue', 'ctest', '--cwd', env['GITHUB_WORKSPACE'], '--rev', sha,
                               '--machines', machine, '--priority', str(PRIORITY), '--purpose', 'verification',
                               '--tag', 'qualify-prepare-{}-{}'.format(env['GITHUB_RUN_ID'], machine),
                               '--owner', owner, '-R', regex([PREPARE_TEST])], 300)
        if job:
            state['jobs'][machine] = job
        else:
            print('::warning::AWS tree preparation on {} was not started ({}); the qualification job '
                  'prepares it'.format(machine, why), flush=True)
    if state['jobs']:
        name = 'qualify-prepare-{}-{}'.format(env['GITHUB_RUN_ID'], env['GITHUB_RUN_ATTEMPT'])
        pinned, why = queue(run, ['dunecity-queue', 'pin', 'add', name, '--owner', owner, '--sid', sha], 120)
        if pinned is None:
            print('::warning::Prepared AWS trees are not pinned ({})'.format(why), flush=True)
        else:
            state['pin'] = name
    print('Preparing {} on AWS: {}'.format(sha, ', '.join(
        '{} {}'.format(machine, job) for machine, job in state['jobs'].items()) or 'none'), flush=True)
    return state


def release(state, run=subprocess.run):
    """Drop prepare's source pin; its single-test jobs end on their own."""
    if state.get('pin'):
        released, why = queue(run, ['dunecity-queue', 'pin', 'release', state['pin'], '--owner', state['owner']], 120)
        if released is None:
            raise ValueError('Could not release AWS preparation pin {} ({})'.format(state['pin'], why))
        state['pin'] = None
    return state


def cancel(state, run=subprocess.run):
    if state.get('job'):
        run(['dunecity-queue', 'cancel', state['job']], timeout=120)


def merge(build, state):
    """Append AWS testcases to the Mac JUnit, failing any that needed a retry."""
    mac = ET.parse(build / MAC_RESULTS)
    suite = mac.getroot()
    aws = ET.parse(build / AWS_RESULTS).getroot()
    facts = {item.get('name'): item.get('value') for item in aws.find('properties')}
    if facts.get('queue_job') != state['job'] or facts.get('source_commit') != state['sha']:
        raise ValueError('AWS results belong to a different job or source')
    if facts.get('queue_state') not in ('done', 'failed'):
        raise ValueError('AWS job did not finish: ' + str(facts.get('queue_state')))
    mac_names = sorted(case.get('name') for case in suite.iter('testcase'))
    if mac_names != state['mac']:
        raise ValueError('The Mac ran a different set of quick tests than the plan split selected')
    cases = list(aws.iter('testcase'))
    if sorted(case.get('name') for case in cases) != state['aws']:
        raise ValueError('AWS ran a different set of test games than the plan split selected')
    failures = 0
    for case in cases:
        props = case.find('properties')
        attempts = next(item.get('value') for item in props if item.get('name') == 'attempts')
        for name, value in (('queue_job', state['job']), ('source_commit', state['sha'])):
            ET.SubElement(props, 'property', name=name, value=value)
        statuses = [part.rpartition(':')[2] for part in attempts.split(';') if part]
        if case.get('status') == 'run' and (not statuses or any(status != 'Passed' for status in statuses)):
            case.set('status', 'fail')
            ET.SubElement(case, 'failure', message='passed only on a retry: ' + attempts)
        failures += case.get('status') != 'run'
        suite.append(case)
    suite.set('tests', str(len(state['mac']) + len(cases)))
    suite.set('failures', str(int(suite.get('failures', '0')) + failures))
    temporary = build / (RESULTS + '.tmp')
    mac.write(temporary, encoding='UTF-8', xml_declaration=True)
    os.replace(temporary, build / RESULTS)
    return failures


def finish(build, state, timeout, run=subprocess.run, clock=time.monotonic):
    if state.get('reusedGate'):
        reuse = runpy.run_path(str(ROOT / 'scripts/qualification-reuse.py'))
        frozen = state['reusedGate']
        if (frozen.get('sourceCommit') != state['sha']
                or frozen.get('planSha256') != reuse['digest'](build / PLAN)
                or frozen.get('resultsSha256') != reuse['digest'](build / RESULTS)):
            raise ValueError('Reused qualification plan/results/source changed after authentication')
        checked = run([sys.executable, str(ROOT / 'scripts/release-automation.py'), 'check-headless',
                       '--directory', str(build), '--ctest-status', '0'])
        if checked.returncode != 0:
            raise ValueError('Authenticated gate evidence is no longer eligible')
        return
    if not state.get('job'):
        raise ValueError('No AWS job was submitted for this attempt')
    started = clock()
    try:
        run(['dunecity-queue', 'wait', state['job']], timeout=timeout)
    except subprocess.TimeoutExpired:
        cancel(state, run)
        raise ValueError('AWS job {} did not finish within {} minutes; cancelled'.format(state['job'], timeout // 60))
    print('AWS job {} finished after {:.1f} minutes'.format(state['job'], (clock() - started) / 60), flush=True)
    written = run(['dunecity-queue', 'report', state['job'], '--junit', str(build / AWS_RESULTS)], timeout=300)
    if written.returncode not in (0, 1):
        raise ValueError('AWS JUnit was not written (exit {})'.format(written.returncode))
    failures = merge(build, state)
    mac_failures = sum(1 for case in ET.parse(build / RESULTS).getroot().iter('testcase')
                       if case.get('status') != 'run')
    # CTest exit 8 is "tests failed"; only committed known-failure decisions can accept them.
    status = 8 if mac_failures else 0
    check = run([sys.executable, str(ROOT / 'scripts/release-automation.py'), 'check-headless',
                 '--directory', str(build), '--ctest-status', str(status)])
    if check.returncode != 0:
        raise ValueError('Qualification failed: {} AWS and {} total test failures'.format(failures, mac_failures))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=('prepare', 'split', 'submit', 'finish', 'cancel', 'release',
                                            'check-ci-plan'))
    parser.add_argument('--state', type=Path)
    parser.add_argument('--build', type=Path, default=Path('build'))
    parser.add_argument('--sha')
    parser.add_argument('--timeout-minutes', type=int, default=40)
    args = parser.parse_args(argv)
    if args.command == 'check-ci-plan':
        registry = subprocess.run(
            ['ctest', '--test-dir', str(args.build), '--show-only=json-v1',
             '-L', 'headless', '-L', 'nightly', '-LE', 'network'],
            capture_output=True, text=True, check=True, timeout=30)
        check_ci_partition(json.loads(registry.stdout)['tests'])
        print('Bounded CI registry contains no duplicated general AWS gameplay.')
        return 0
    if args.state is None:
        parser.error('--state is required for ' + args.command)
    if args.command == 'split':
        state = split(args.build, args.sha or '')
        save(args.state, state)
        print(regex(state['mac']))
        return 0
    if args.command == 'prepare':
        save(args.state, prepare(args.sha or ''))
        return 0
    state = json.loads(args.state.read_text()) if args.state.exists() else {}
    if args.command == 'cancel':
        cancel(state)
    elif args.command == 'release':
        if state:
            save(args.state, release(state))
    elif args.command == 'submit':
        save(args.state, submit(state))
    else:
        finish(args.build, state, args.timeout_minutes * 60)
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except ValueError as error:
        print('::error::' + str(error), file=sys.stderr)
        sys.exit(1)
