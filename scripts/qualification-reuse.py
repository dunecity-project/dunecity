#!/usr/bin/env python3
"""Import exact-source native results through the trusted queue, never local package evidence.

Opt-in only. Legacy queue jobs without immutable per-attempt native provenance
are deliberately ineligible. The maximum age is 24 hours from queue admission.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = b'#!/bin/sh\nexec /usr/bin/python3 "$HOME/.local/share/dunecity-runner/queue.py" "$@"\n'
MAX_AGE = 24 * 60 * 60
PROPERTY = 'combined_gate_reuse'
PROVENANCE = 'native_provenance'
SHA = re.compile(r'[0-9a-f]{40}\Z')
DIGEST = re.compile(r'[0-9a-f]{64}\Z')
CHECKS = {'mini-quick', 'mini-perf', 'aws-selection', 'mac-package-cold-seat', 'configure', 'credential-scan'}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def properties(element):
    return {item.get('name'): item.get('value') for item in element.findall('./properties/property')}


def operator_queue():
    import pwd
    user = pwd.getpwuid(os.getuid())
    home = Path(user.pw_dir).resolve()
    state = home / '.local/state/dunecity-queue'
    override = os.environ.get('DUNECITY_QUEUE_STATE')
    require(override is None or Path(override).expanduser().resolve() == state.resolve(),
            'Refusing noncanonical queue-state environment')
    launcher = (home / '.local/bin/dunecity-queue').resolve(strict=True)
    info = launcher.stat()
    require(launcher.is_relative_to(home) and stat.S_ISREG(info.st_mode)
            and info.st_uid == os.getuid() and not info.st_mode & 0o022
            and launcher.read_bytes() == LAUNCHER, 'Untrusted operator queue launcher')
    # No inherited SDK overrides, Python search paths or shell startup hooks.
    env = dict(HOME=str(home), USER=user.pw_name, LOGNAME=user.pw_name,
               PATH='/usr/bin:/bin:/usr/sbin:/sbin', LANG='C.UTF-8',
               PYTHONNOUSERSITE='1', DUNECITY_QUEUE_STATE=str(state))
    return launcher, env


def load_job(job, directory):
    """Caller-supplied JSON is a job hint, not authority for source, age or results."""
    launcher, env = operator_queue()
    metadata = subprocess.check_output([str(launcher), 'aws-window', 'job', job], text=True, env=env)
    path = directory / (job + '.xml')
    subprocess.run([str(launcher), 'report', job, '--junit', str(path)],
                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=True, env=env)
    return json.loads(metadata), path


def execution_profiles(value, machines):
    require(isinstance(value, dict) and set(value) == set(machines),
            'Missing frozen operator-approved execution profiles')
    for profile in value.values():
        require(isinstance(profile, dict)
                and set(profile) == {'schema', 'files', 'build_options', 'compiler_policy'}
                and profile['schema'] == 'native-ctest-profile/1'
                and profile['compiler_policy'] == 'recipe-installed-toolchain/1'
                and isinstance(profile['build_options'], str) and DIGEST.fullmatch(profile['build_options'])
                and isinstance(profile['files'], dict)
                and set(profile['files']) == {'node.py', 'cluster_unit.py', 'config.json'}
                and all(isinstance(value, str) and DIGEST.fullmatch(value)
                        for value in profile['files'].values()), 'Unapproved native execution recipe')
    return value


def provenance(case, job, sha, scope, profiles, native_key):
    facts = properties(case)
    history = [part.rsplit(':', 1) for part in facts.get('attempts', '').split(';') if part]
    require(history and all(len(part) == 2 and part[1] == 'Passed' for part in history),
            'Native case failed, retried a failure or lacks attempt history: ' + case.get('name', ''))
    proof = json.loads(facts.get(PROVENANCE, 'null'))
    require(isinstance(proof, dict) and set(proof) == {'schema', 'kind', 'job', 'test', 'complete', 'attempts'}
            and proof.get('schema') == 'native-ctest-provenance/1'
            and proof.get('kind') == 'native-ctest', 'Untrusted or locally-labelled native evidence')
    records = proof.get('attempts', [])
    require(proof.get('complete') is True and proof.get('job') == job
            and proof.get('test') == case.get('name') and len(records) == len(history),
            'Missing immutable per-attempt native provenance: ' + case.get('name', ''))
    seen, identities = set(), {}
    fields = {'source', 'commit', 'native_key', 'harness_digest', 'config_digest',
              'platform', 'toolchain', 'build_options'}
    for record, (machine, _) in zip(records, history):
        require(isinstance(record, dict)
                and set(record) == {'attempt', 'machine', 'started', 'finished', 'status', 'identity', 'profile', 'error'},
                'Unexpected native attempt metadata')
        require(record['error'] in (None, ''), 'Native attempt contains an execution error')
        require(record.get('machine') == machine and machine in profiles
                and record.get('status') == 'Passed'
                and isinstance(record.get('attempt'), str) and record['attempt'].startswith(job + '.')
                and record['attempt'] not in seen, 'Native attempt binding differs or is duplicated')
        require(0 < float(record['started']) <= float(record['finished']), 'Native attempt timing is incomplete')
        seen.add(record['attempt'])
        identity = record.get('identity')
        require(isinstance(identity, dict) and set(identity) == fields
                and identity['source'] == sha and identity['commit'] == sha,
                'Native build identity belongs to a different source')
        require(all(isinstance(identity[key], str) and DIGEST.fullmatch(identity[key])
                    for key in ('native_key', 'harness_digest', 'config_digest', 'build_options'))
                and isinstance(identity['toolchain'], dict)
                and set(identity['toolchain']) == {'CMAKE_C_COMPILER', 'CMAKE_CXX_COMPILER'}
                and all(isinstance(value, str) and DIGEST.fullmatch(value)
                        for value in identity['toolchain'].values()), 'Incomplete frozen native build identity')
        require(record['profile'] == profiles[machine]
                and identity['build_options'] == profiles[machine]['build_options']
                and identity['native_key'] == native_key,
                'Native execution profile differs from the frozen approved recipe')
        platform = identity['platform']
        require(isinstance(platform, str)
                and re.fullmatch(r'(linux|darwin)-[A-Za-z0-9_]+', platform)
                and (platform.startswith('linux-') if scope == 'aws-selection'
                     else platform.startswith('darwin-')), 'Native evidence came from the wrong platform')
        key = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()
        identities[key] = identity
    return identities


def validate_job(metadata, xml, expected, sha, owner, scope, now):
    job = metadata.get('id')
    require(metadata.get('source') == sha and metadata.get('owner') == owner
            and metadata.get('state') == 'done' and metadata.get('terminal') is True,
            'Canonical queue job is not green for the exact source/owner')
    admitted = float(metadata['submitted'])
    require(0 <= now - admitted <= MAX_AGE, 'Native evidence exceeds the stated 24-hour age or is future-dated')
    suite = ET.parse(xml).getroot()
    facts = properties(suite)
    require(suite.tag == 'testsuite' and suite.get('name') == 'dunecity-queue'
            and facts.get('queue_job') == job and facts.get('source_commit') == sha
            and facts.get('queue_state') == 'done', 'JUnit is not authoritative native queue evidence')
    native = json.loads(facts.get('native_job', 'null'))
    require(isinstance(native, dict) and native.get('schema') == 'native-ctest-job/1'
            and native.get('kind') == 'native-ctest' and native.get('job') == job
            and native.get('source') == native.get('commit') == sha
            and native.get('state') == 'done' and float(native['submitted']) == admitted
            and admitted <= float(native['finished']) <= now, 'Missing or mismatched frozen native job')
    plan = native.get('plan', {})
    machines = plan.get('machines', [])
    require(sorted(plan.get('tests', [])) == sorted(expected)
            and plan.get('diagnostic_retry') is False and machines
            and len(machines) == len(set(machines))
            and (set(machines).issubset({'aws', 'aws-mel2', 'aws-mel4'}) if scope == 'aws-selection'
                 else machines == ['mini']), 'Frozen authoritative native plan differs')
    profiles = execution_profiles(native.get('expected_profiles'), machines)
    native_key = native.get('native_key')
    require(isinstance(native_key, str) and DIGEST.fullmatch(native_key),
            'Missing source-approved native build key')
    cases = list(suite.iter('testcase'))
    names = [case.get('name') for case in cases]
    require(len(expected) == len(set(expected)) and sorted(names) == sorted(expected),
            'Native plan/results contain duplicate, missing or extra cases')
    identities = {}
    for case in cases:
        require(case.get('status') == 'run'
                and not any(child.tag in {'failure', 'error', 'skipped'} for child in case.iter()),
                'Native case is failed, skipped or incomplete: ' + case.get('name', ''))
        identities.update(provenance(case, job, sha, scope, profiles, native_key))
    return cases, dict(job=job, sourceCommit=sha, scope=scope, submitted=admitted,
                       finished=native['finished'], resultsSha256=digest(xml),
                       nativeKey=native_key, expectedProfiles=profiles, identities=identities)


def verify_summary(summary, sha=None, now=None):
    require(summary.get('schema') == 1 and summary.get('kind') == 'authenticated-native-gate'
            and summary.get('maxAgeSeconds') == MAX_AGE
            and isinstance(summary.get('sourceCommit'), str)
            and SHA.fullmatch(summary['sourceCommit'])
            and (sha is None or summary['sourceCommit'] == sha), 'Reused source gate identity differs')
    jobs = summary.get('nativeJobs', [])
    require(len(jobs) == 3 and {job.get('scope') for job in jobs} == {'mini-quick', 'mini-perf', 'aws-selection'}
            and len({job.get('job') for job in jobs}) == len(jobs)
            and all(job.get('sourceCommit') == summary['sourceCommit'] for job in jobs),
            'Reused source gate is incomplete or duplicates a job')
    clock = time.time() if now is None else now
    require(all(0 <= clock - float(job['submitted']) <= MAX_AGE for job in jobs),
            'Reused native evidence exceeds the stated 24-hour age or is future-dated')
    return summary


def consume(build, state_path, directory, sha, read=load_job, now=None):
    require(SHA.fullmatch(sha), 'Reuse requires a full committed SHA')
    spec = importlib.util.spec_from_file_location('qualification_reuse_aws', ROOT / 'scripts/qualification-aws.py')
    aws = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(aws)
    state = aws.split(build, sha)
    expected = {'mini-quick': [name for name in state['mac'] if name != 'perf_regression'],
                'mini-perf': ['perf_regression'], 'aws-selection': state['aws']}
    receipt = json.loads((directory / 'receipt.json').read_text())
    frozen = json.loads((directory / 'submission.json').read_text())
    require(receipt.get('schema') == 1 and receipt.get('scope') == 'combined-prepush'
            and receipt.get('sourceCommit') == frozen.get('sourceCommit') == sha
            and receipt.get('green') is True, 'Combined gate is not green for this exact SHA')
    rows = receipt.get('checks', [])
    require(len(rows) == len(CHECKS) and {row.get('check') for row in rows} == CHECKS
            and all(row.get('status') == 'PASS' for row in rows), 'Combined gate has missing, duplicate or red checks')
    rows = {row['check']: row for row in rows}
    scopes = frozen.get('scopes', [])
    require(len(scopes) == 4 and {scope.get('name') for scope in scopes} == set(expected) | {'mac-package-cold-seat'},
            'Frozen gate plan is incomplete or duplicated')
    scopes = {scope['name']: scope for scope in scopes}
    suite = ET.Element('testsuite', name='reused-combined-native-gate', tests=str(len(state['mac']) + len(state['aws'])), failures='0')
    summary = dict(schema=1, kind='authenticated-native-gate', sourceCommit=sha,
                   maxAgeSeconds=MAX_AGE, gateReceiptSha256=digest(directory / 'receipt.json'),
                   submissionSha256=digest(directory / 'submission.json'), nativeJobs=[])
    selected = set(state['mac'] + state['aws'])
    clock = time.time() if now is None else now
    for scope, names in expected.items():
        require(sorted(scopes[scope].get('tests', [])) == sorted(names), 'Frozen native plan is incomplete or differs')
        jobs = rows[scope].get('jobs', [])
        require(rows[scope].get('sourceCommit') == sha and len(jobs) == 1,
                'Native scope is not one exact-source queue job')
        metadata, xml = read(jobs[0], build)
        require(metadata.get('id') == jobs[0], 'Canonical job lookup returned another job')
        cases, evidence = validate_job(metadata, xml, names, sha, frozen['owner'], scope, clock)
        summary['nativeJobs'].append(evidence)
        for case in cases:
            if case.get('name') not in selected:
                continue
            props = case.find('properties')
            for name, value in (('queue_job' if scope == 'aws-selection' else 'origin_queue_job', jobs[0]),
                                ('source_commit', sha)):
                ET.SubElement(props, 'property', name=name, value=value)
            suite.append(case)
    verify_summary(summary, sha, clock)
    root_props = ET.SubElement(suite, 'properties')
    ET.SubElement(root_props, 'property', name=PROPERTY, value=json.dumps(summary, sort_keys=True))
    ET.ElementTree(suite).write(build / aws.RESULTS, encoding='UTF-8', xml_declaration=True)
    state['reusedGate'] = dict(sourceCommit=sha, planSha256=digest(build / aws.PLAN),
                               resultsSha256=digest(build / aws.RESULTS))
    aws.save(state_path, state)
    print('Authenticated exact-source native gate; no test cases rerun; maximum age 24h.')
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--state', type=Path, required=True)
    parser.add_argument('--gate-directory', type=Path, required=True)
    parser.add_argument('--sha', required=True)
    args = parser.parse_args()
    consume(args.build, args.state, args.gate_directory, args.sha)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.SubprocessError, ET.ParseError) as error:
        print('Qualification gate reuse rejected: ' + str(error), file=sys.stderr)
        sys.exit(1)
