#!/usr/bin/env python3
"""Release-wave regressions: parallel admission, complete reds and honest reports."""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('release_ready', ROOT / 'scripts/release-ready.py')
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


class ReleaseReadyTests(unittest.TestCase):
    def window_scope(self, mode, *, managed=True, cheap=False, other_failure=False):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tool = root / 'dunecity-queue'
            tool.write_text('#!' + sys.executable + '\n' + r'''import json, os, pathlib, sys, time
root = pathlib.Path(os.environ['RELEASE_READY_WINDOW_TEST_ROOT'])
config = json.loads((root / 'config.json').read_text())
args = sys.argv[1:]
job = '20261205T000001-release-ready-unit-123abc'
state_path = root / 'job.json'
def save(state):
    state_path.write_text(json.dumps(dict(id=job, source=config['sha'],
        owner=config['owner'], **state)))
def state():
    return json.loads(state_path.read_text())
if args[0] == 'aws-window' and args[-1] == '--help':
    raise SystemExit(2 if config['mode'] == 'unsupported' else 0)
if args[0] == 'ctest':
    save(dict(state='active', terminal=False))
    print(job, flush=True)
    print(job, flush=True)
    if config['mode'] == 'manual':
        save(dict(state='done', terminal=True))
    else:
        deadline = time.monotonic() + 5
        while not (root / 'release-client').exists():
            if time.monotonic() >= deadline:
                save(dict(state='failed', terminal=True))
                raise SystemExit(1)
            time.sleep(0.01)
    raise SystemExit(0 if state()['state'] == 'done' else 1)
if args[:2] == ['aws-window', 'run']:
    receipt = json.loads(pathlib.Path(args[args.index('--receipt') + 1]).read_text())
    frozen = json.loads(pathlib.Path(args[args.index('--submission') + 1]).read_text())
    assert receipt['jobs'] == [job] and 'finished' not in receipt
    assert receipt['sourceCommit'] == frozen['sourceCommit'] == config['sha']
    assert frozen['owner'] == config['owner']
    assert ('--cheap' in args) == config['cheap']
    with (root / 'window-calls').open('a') as stream:
        stream.write('admitted\n')
    if config['mode'] in ('refuse', 'early-zero', 'query-first', 'query-ack'):
        raise SystemExit(0 if config['mode'] == 'early-zero' else 2)
    assert not state()['terminal'], 'window started after the queue client finished'
    save(dict(state='failed' if config['mode'] == 'terminal-red' else 'done', terminal=True))
    raise SystemExit(1 if config['mode'] == 'terminal-red' else 0)
if args[:2] == ['aws-window', 'job']:
    counter = root / 'queries'
    count = int(counter.read_text()) + 1 if counter.exists() else 1
    counter.write_text(str(count))
    if (config['mode'], count) in (('query-first', 1), ('query-ack', 2)):
        raise SystemExit('authoritative reader unavailable')
    current = state()
    if current['terminal']:
        (root / 'release-client').touch()
    print(json.dumps(current))
    raise SystemExit(0)
if args[0] == 'cancel':
    if state()['terminal']:
        (root / 'cancelled-terminal-job').touch()
    else:
        save(dict(state='cancelling', terminal=False))
        (root / 'cancel-requested').touch()
    raise SystemExit(0)
if args[0] == 'wait':
    assert (root / 'cancel-requested').exists()
    save(dict(state='cancelled', terminal=True))
    (root / 'cancel-acknowledged').touch()
    (root / 'release-client').touch()
    raise SystemExit(1)
if args[0] == 'report':
    current = state()
    body = '' if current['state'] == 'cancelled' else (
        '<testcase name="seat"><failure/></testcase>' if current['state'] == 'failed'
        else '<testcase name="seat"/>')
    pathlib.Path(args[args.index('--junit') + 1]).write_text('<testsuite>' + body + '</testsuite>')
    raise SystemExit(0 if current['state'] == 'done' else 1)
raise SystemExit('unexpected fake command: ' + repr(args))
''')
            tool.chmod(0o755)
            config = dict(mode=mode, sha='a' * 40, owner='omp:window:main', cheap=cheap)
            (root / 'config.json').write_text(json.dumps(config))
            scope = dict(name='aws-selection', command=[str(tool), 'ctest'], tests=['seat'])
            if managed:
                scope['aws_window'] = dict(owner=config['owner'], cheap=cheap)
            gate.save(root / 'submission.json', dict(sourceCommit=config['sha'],
                      owner=config['owner'], scopes=[scope]))
            scopes = [scope]
            if other_failure:
                scopes.append(dict(name='mini-quick', command=['/missing/queue']))
            path = str(root / 'absent') if mode == 'unavailable' else str(root) + os.pathsep + os.environ['PATH']
            with patch.dict(os.environ, dict(PATH=path, RELEASE_READY_WINDOW_TEST_ROOT=str(root))):
                rows = gate.run_wave(scopes, root, config['sha'])
            facts = dict(calls=(root / 'window-calls').read_text().splitlines()
                         if (root / 'window-calls').exists() else [],
                         cancelled=(root / 'cancel-requested').exists(),
                         acknowledged=(root / 'cancel-acknowledged').exists(),
                         terminalCancelled=(root / 'cancelled-terminal-job').exists(),
                         admitted=(root / 'job.json').exists())
            return rows, facts

    def test_manual_default_does_not_start_the_window_sdk(self):
        rows, facts = self.window_scope('manual', managed=False)
        self.assertEqual('PASS', rows[0]['status'])
        self.assertEqual([], facts['calls'])
        self.assertFalse(facts['cancelled'])

    def test_window_unblocks_waiter_after_durable_acceptance_once(self):
        for cheap in (False, True):
            with self.subTest(cheap=cheap):
                rows, facts = self.window_scope('success', cheap=cheap)
                self.assertEqual('PASS', rows[0]['status'])
                self.assertEqual(['admitted'], facts['calls'])
                self.assertFalse(facts['terminalCancelled'])

    def test_window_refusal_is_acknowledged_held_and_other_reds_survive(self):
        rows, facts = self.window_scope('refuse', other_failure=True)
        self.assertEqual(['HELD', 'FAIL'], [row['status'] for row in rows])
        self.assertFalse(rows[0]['coverageComplete'])
        self.assertTrue(facts['cancelled'])
        self.assertTrue(facts['acknowledged'])
        self.assertFalse(facts['terminalCancelled'])
        self.assertFalse(all(row['status'] == 'PASS' for row in rows))

    def test_early_zero_exit_cannot_leave_an_active_job_or_turn_green(self):
        rows, facts = self.window_scope('early-zero')
        self.assertEqual('HELD', rows[0]['status'])
        self.assertTrue(facts['acknowledged'])

    def test_terminal_test_red_is_not_cancelled_or_mislabelled_held(self):
        rows, facts = self.window_scope('terminal-red')
        self.assertEqual('FAIL', rows[0]['status'])
        self.assertEqual(['seat'], rows[0]['failures'])
        self.assertFalse(facts['cancelled'])
        self.assertFalse(facts['terminalCancelled'])

    def test_unsupported_sdk_never_admits_a_job_and_keeps_other_reds(self):
        for mode in ('unsupported', 'unavailable'):
            with self.subTest(mode=mode):
                rows, facts = self.window_scope(mode, other_failure=True)
                self.assertEqual(['HELD', 'FAIL'], [row['status'] for row in rows])
                self.assertEqual([], rows[0]['jobs'])
                self.assertFalse(facts['admitted'])
                self.assertFalse(rows[0]['coverageComplete'])

    def test_each_query_failure_reconciles_owned_job_and_keeps_other_reds(self):
        for mode in ('query-first', 'query-ack'):
            with self.subTest(mode=mode):
                rows, facts = self.window_scope(mode, other_failure=True)
                self.assertEqual(['HELD', 'FAIL'], [row['status'] for row in rows])
                self.assertTrue(facts['cancelled'] and facts['acknowledged'])
                window = rows[0]['awsWindows'][0]
                self.assertTrue(window['cancellationAcknowledged'])
                self.assertEqual(1, len(window['queryErrors']))
                self.assertIn('authoritative query failed', rows[0]['error'])
                self.assertFalse(rows[0]['coverageComplete'])

    def test_independent_scopes_start_before_any_result_is_collected(self):
        scopes = [dict(name=name) for name in ('quick', 'perf', 'package', 'aws')]
        admitted = threading.Barrier(len(scopes), timeout=3)
        def execute(scope, directory, sha):
            admitted.wait()
            return dict(check=scope['name'], sourceCommit=sha,
                        status='FAIL' if scope['name'] in ('quick', 'aws') else 'PASS',
                        jobs=[scope['name'] + '-receipt'], failures=['broken-' + scope['name']])
        rows = gate.run_wave(scopes, Path('.'), 'a' * 40, runner=execute)
        rendered = gate.table(rows)
        self.assertIn('broken-quick', rendered)
        self.assertIn('broken-aws', rendered)
        self.assertIn('package-receipt', rendered)
        self.assertFalse(all(row['status'] == 'PASS' for row in rows))

    def test_failed_skipped_and_duplicate_attempts_cannot_disappear(self):
        with tempfile.TemporaryDirectory() as tmp:
            xml = Path(tmp) / 'results.xml'
            xml.write_text('<testsuite><testcase name="export"><failure/></testcase>'
                           '<testcase name="seat"><skipped/></testcase>'
                           '<testcase name="other"><error/></testcase></testsuite>')
            self.assertEqual(['export', 'seat', 'other'], gate.junit_failures(xml, ['export', 'seat', 'other']))
            xml.write_text('<testsuite/>')
            with self.assertRaisesRegex(ValueError, 'Empty'):
                gate.junit_failures(xml, ['export', 'seat', 'other'])

    def test_partition_uses_actual_capability_tier_and_game_properties(self):
        def case(name, labels, **properties):
            return dict(name=name, properties=[dict(name=k, value=v)
                        for k, v in dict(LABELS=labels, **properties).items()])
        plan = dict(tests=[case('quick', ['headless', 'nightly']),
                          case('game', ['headless', 'nightly'], PROCESSORS=2),
                          case('fixture', ['headless', 'nightly'], FIXTURES_SETUP=['probe']),
                          case('perf_regression', ['headless', 'nightly'], RUN_SERIAL=True),
                          case('research', ['headless', 'research'], PROCESSORS=2),
                          case('network', ['headless', 'nightly', 'network']),
                          case('window', ['gui', 'nightly'])])
        quick, games, quick_count, game_count = gate.partition(plan)
        self.assertEqual('^(quick)$', quick)
        self.assertEqual('^(fixture|game)$', games)
        self.assertEqual((1, 2), (quick_count, game_count))

    def test_failed_registry_contract_does_not_prevent_other_scopes(self):
        plan = dict(tests=[dict(name='registry', properties=[dict(name='LABELS', value=['headless', 'nightly'])]),
                           dict(name='duplicated_game', properties=[dict(name='LABELS', value=['headless', 'nightly', 'integration']),
                                                                  dict(name='PROCESSORS', value=2)])])
        quick, games, _, _ = gate.partition(plan)
        self.assertIn('registry', quick)
        self.assertIn('duplicated_game', games)

    def test_refused_scope_is_reported_without_claiming_a_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            row = gate.execute(dict(name='missing-queue', command=['/not/an/executable']), Path(tmp), 'a' * 40)
            self.assertEqual('FAIL', row['status'])
            self.assertEqual([], row['jobs'])
            self.assertIn('No such file', row['error'])

    def test_missing_duplicate_and_extra_passes_do_not_qualify(self):
        with tempfile.TemporaryDirectory() as tmp:
            xml = Path(tmp) / 'results.xml'
            for names in (['export'], ['export', 'export'], ['export', 'seat', 'extra']):
                xml.write_text('<testsuite>' + ''.join('<testcase name="{}"/>'.format(name) for name in names)
                               + '</testsuite>')
                with self.assertRaisesRegex(ValueError, 'missing, duplicate or unexpected'):
                    gate.junit_failures(xml, ['export', 'seat'])

    def test_fixture_setup_and_missing_reports_are_part_of_cold_coverage(self):
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / 'CTestTestfile.cmake').write_text(
                'add_test(cold_setup "ctest" "--version")\n'
                'set_tests_properties(cold_setup PROPERTIES FIXTURES_SETUP cold_probe)\n'
                'add_test(seat "ctest" "--version")\n'
                'set_tests_properties(seat PROPERTIES FIXTURES_REQUIRED cold_probe)\n')
            xml = build / 'cold.xml'
            check = dict(name='cold-agent-seat-tests', exit_code=2)
            gate.record_ctest(check, xml, build, '-R', '^seat$', required=['seat'])
            self.assertEqual(2, check['exit_code'])
            self.assertIn('No such file', check['error'])

            xml.write_text('<testsuite><testcase name="seat"/></testsuite>')
            check = dict(name='cold-agent-seat-tests', exit_code=0)
            gate.record_ctest(check, xml, build, '-R', '^seat$', required=['seat'])
            self.assertEqual(1, check['exit_code'])
            self.assertIn('missing, duplicate or unexpected', check['error'])

            xml.write_text('<testsuite><testcase name="cold_setup"><failure/></testcase>'
                           '<testcase name="seat"><skipped/></testcase></testsuite>')
            check = dict(name='cold-agent-seat-tests', exit_code=0)
            gate.record_ctest(check, xml, build, '-R', '^seat$', required=['seat'])
            self.assertEqual(1, check['exit_code'])
            self.assertEqual(['cold_setup', 'seat'], check['failures'])

            xml.write_text('<testsuite><testcase name="cold_setup"/>'
                           '<testcase name="seat"/></testsuite>')
            check = dict(name='cold-agent-seat-tests', exit_code=0)
            gate.record_ctest(check, xml, build, '-R', '^seat$', required=['seat', 'observer'])
            self.assertEqual(1, check['exit_code'])
            self.assertIn('missing required cases: observer', check['error'])

            check = dict(name='cold-agent-seat-tests', exit_code=0)
            gate.record_ctest(check, xml, build, '-R', '^seat$', required=['seat'])
            self.assertEqual(0, check['exit_code'])
            self.assertEqual([], check['failures'])

    def test_partial_local_checkpoint_is_never_a_terminal_pass(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'local.json'
            package = dict(name='unsigned-macos-package-and-pointer-export', exit_code=0)
            cold = dict(name='cold-agent-seat-tests', exit_code=0)
            for checks, complete in (([package], False), ([package], True), ([package, cold], False),
                                     ([package, package], True)):
                gate.save(path, dict(sourceCommit='a' * 40, checks=checks, complete=complete, exit_code=0))
                with self.assertRaisesRegex(ValueError, 'not terminal'):
                    gate.local_result(path, 'a' * 40)
            gate.save(path, dict(sourceCommit='a' * 40, checks=[package, cold], complete=True, exit_code=0))
            self.assertEqual(0, gate.local_result(path, 'a' * 40)['exit_code'])

    def mac_lane(self, mode=None, *, stable='OFF', fail=False):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tools, source, temp = root / 'tools', root / 'source', root / 'temp'
            tools.mkdir()
            (source / 'scripts').mkdir(parents=True)
            temp.mkdir()
            shutil.copyfile(ROOT / 'scripts/macos-ci-lane.sh', source / 'scripts/macos-ci-lane.sh')
            (source / 'CMakeLists.txt').write_text('project(DuneCity VERSION 1.0.999 LANGUAGES CXX)\n')
            (source / 'scripts/verify-macos-dmg.sh').write_text('#!/bin/bash\nverify-dmg "$@"\n')
            spy = tools / 'spy'
            spy.write_text('#!' + sys.executable + '\n' + '''import json, os, pathlib, shutil, sys
name, args = pathlib.Path(sys.argv[0]).name, sys.argv[1:]
with open(os.environ['COMMAND_LOG'], 'a') as log:
    log.write(json.dumps([name, *args]) + '\\n')
if name == 'brew':
    print('autoconf\\nautoconf-archive\\nautomake\\ncmake\\nlibtool\\npkg-config\\nnasm\\nninja')
if name == 'sw_vers':
    print('unit-fixture')
if name == 'xcode-select':
    print('/unit-sdk')
if name == 'cmake':
    pathlib.Path(os.environ['COMMAND_LOG']).with_suffix('.environment.json').write_text(
        json.dumps(dict(cwd=os.getcwd(), cacheBase=os.environ.get('CCACHE_BASEDIR'))))
    binary = pathlib.Path('build/bin/dunecity.app/Contents/MacOS/dunecity')
    binary.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(__file__, binary)
    binary.chmod(0o755)
if name == 'ctest':
    if '--output-junit' in args:
        path = pathlib.Path(args[args.index('--output-junit') + 1])
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('<testsuite/>')
    if 'integration' in args and os.environ.get('FAIL_INTEGRATION') == '1':
        sys.exit(8)
if name == 'python3' and args[:1] == ['scripts/package-signed-macos.py']:
    output = pathlib.Path(args[args.index('--output') + 1])
    output.mkdir(parents=True)
    for extension in ('zip', 'dmg'):
        (output / ('DuneCity-1.0.999-macOS.' + extension)).write_text('fixture')
if name == 'codesign' and '-dv' in args:
    print('Authority=Developer ID Application: Stefan van der Wel (34X7AYJZ93)', file=sys.stderr)
    print('TeamIdentifier=34X7AYJZ93', file=sys.stderr)
''')
            spy.chmod(0o755)
            for tool in ('brew', 'npm', 'cmake', 'ctest', 'python3', 'ditto', 'codesign', 'xcrun',
                         'sw_vers', 'xcode-select', 'php', 'verify-dmg'):
                (tools / tool).symlink_to(spy)
            log = root / 'commands.jsonl'
            env = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ['PATH'],
                       GITHUB_WORKSPACE=str(source), RUNNER_TEMP=str(temp), GITHUB_RUN_ID='77',
                       GITHUB_RUN_ATTEMPT='1', DUNECITY_HEADLESS_MOD_CACHE=str(root / 'cache'),
                       DUNECITY_REPRODUCTION_WORKSPACE=str(source), DUNECITY_REPRODUCTION_ID='local-unit',
                       DUNECITY_RELEASE_BUILD=stable, PACKAGE_BUILD='false' if mode == 'release-headless-qualification' else 'true',
                       DUNECITY_MAC_DEFER_DMG='false' if stable == 'ON' else 'true',
                       RUNNER_ENVIRONMENT='github-hosted', VCPKG_ROOT='/unit-vcpkg', TEST_TIER='integration',
                       COMMAND_LOG=str(log), FAIL_INTEGRATION='1' if fail else '0')
            for key in ('GITHUB_ACTIONS', 'DUNECITY_QUALIFY_GAMES_ON_AWS', 'MACOS_SKIN_PROBE'):
                env.pop(key, None)
            if mode == 'release-ready':
                for key in list(env):
                    if key.startswith('GITHUB_'):
                        env.pop(key)
                env['RUNNER_ENVIRONMENT'] = 'self-hosted'
            command = ['bash', str(source / 'scripts/macos-ci-lane.sh'), '--leased-headless-cache']
            if mode:
                command.append(mode)
            done = subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            commands = [json.loads(line) for line in log.read_text().splitlines()] if log.exists() else []
            self.mac_commands = commands
            timing = source / 'build/Testing/Temporary/macos-lane-timings.tsv'
            phases = [tuple(command[:2]) for command in commands if command[0] not in ('sw_vers', 'xcode-select')]
            environment = log.with_suffix('.environment.json')
            self.cache_environment = json.loads(environment.read_text()) if environment.exists() else {}
            return done, phases, timing.read_text() if timing.exists() else ''

    def test_cache_base_follows_actual_checkout_hosted_and_local(self):
        for mode in ('build', 'release-ready'):
            with self.subTest(mode=mode):
                done, _, _ = self.mac_lane(mode)
                self.assertEqual(0, done.returncode, done.stdout)
                self.assertEqual(Path(self.cache_environment['cwd']).resolve(),
                                 Path(self.cache_environment['cacheBase']).resolve())

    def test_existing_default_build_command_sequence_is_unchanged(self):
        expected = [('brew', 'list'), ('npm', 'ci'), ('cmake', '-S'),
                    ('python3', 'tests/menu/pointer_artifact.py'), ('cmake', '--build'),
                    ('python3', 'scripts/check-build-deps.py'), ('ctest', '--test-dir'),
                    ('dunecity', '--check-relay-support'), ('cmake', '--install'), ('ditto', '-c'),
                    ('python3', 'tests/menu/run-menu-probe.py'), ('python3', '-')]
        for mode in (None, 'build'):
            done, commands, _ = self.mac_lane(mode)
            self.assertEqual(0, done.returncode, done.stdout)
            self.assertEqual(expected, commands)

    def test_official_build_keeps_required_behaviour_and_order(self):
        done, _, _ = self.mac_lane('build', stable='ON')
        self.assertEqual(0, done.returncode, done.stdout)
        expected = [
            ('cmake', '-S'), ('python3', 'tests/menu/pointer_artifact.py'),
            ('cmake', '--build'), ('python3', 'scripts/check-build-deps.py'),
            ('ctest', '-L', 'integration', '-LE', 'gui'),
            ('ctest', '-L', 'headless', '-L', 'network'),
            ('dunecity', '--check-relay-support'), ('ctest', '-R', '^perf_regression$'),
            ('python3', 'tests/skins/run-skin-probe.py'),
            ('python3', 'scripts/check-build-deps.py'), ('cmake', '--install'),
            ('python3', 'scripts/unlock-macos-signing.py'),
            ('python3', 'scripts/package-signed-macos.py'), ('ditto', '-x'),
            ('codesign', '--verify'), ('codesign', '-dv'), ('xcrun', 'stapler', 'validate'),
            ('verify-dmg',), ('python3', 'tests/menu/run-menu-probe.py', '--prepare-only'),
            ('python3', 'tests/menu/run-menu-probe.py', '--pointer-mapping'),
        ]
        required_heads = {step[:2] for step in expected}
        actual = []
        for command in self.mac_commands:
            head = tuple(command[:2])
            if command[0] == 'ctest':
                selectors = tuple(value for index, flag in enumerate(command[:-1])
                                  if flag in ('-L', '-LE', '-R') for value in (flag, command[index + 1]))
                actual.append(('ctest', *selectors))
            elif command[0] == 'verify-dmg':
                actual.append(('verify-dmg',))
            elif head == ('xcrun', 'stapler'):
                actual.append(tuple(command[:3]))
            elif head == ('python3', 'tests/menu/run-menu-probe.py'):
                actual.append((*head, '--prepare-only' if '--prepare-only' in command else '--pointer-mapping'))
            elif head in required_heads:
                actual.append(head)
        # Compare executed behaviour, not incidental timing/receipt wrapper calls.
        self.assertEqual(expected, actual)

    def test_existing_qualification_command_sequence_is_unchanged(self):
        done, commands, _ = self.mac_lane('release-headless-qualification')
        self.assertEqual(0, done.returncode, done.stdout)
        self.assertEqual([('brew', 'list'), ('npm', 'ci'), ('cmake', '-S'), ('ctest', '--test-dir'),
                          ('cmake', '--build'), ('python3', 'scripts/check-build-deps.py'),
                          ('ctest', '--test-dir'), ('python3', 'scripts/release-automation.py'),
                          ('dunecity', '--check-relay-support')], commands)

    def test_unsigned_reproduction_collects_integration_red_and_still_exports(self):
        done, commands, timing = self.mac_lane('release-ready', fail=True)
        self.assertEqual(8, done.returncode, done.stdout)
        self.assertIn(('python3', 'tests/menu/run-menu-probe.py'), commands)
        self.assertRegex(timing, r'integration\t\d+\t8')
        legacy, legacy_commands, _ = self.mac_lane('build', fail=True)
        self.assertEqual(8, legacy.returncode, legacy.stdout)
        self.assertNotIn(('python3', 'tests/menu/run-menu-probe.py'), legacy_commands)

    def test_reproduction_cannot_enter_official_signing_path(self):
        done, commands, _ = self.mac_lane('release-ready', stable='ON')
        self.assertEqual(2, done.returncode, done.stdout)
        self.assertEqual([], commands)

    def pointer_module(self):
        sys.path.insert(0, str(ROOT / 'tests/menu'))
        try:
            spec = importlib.util.spec_from_file_location('release_ready_pointer', ROOT / 'tests/menu/pointer_artifact.py')
            artifact = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(artifact)
            return artifact
        finally:
            sys.path.pop(0)

    def test_production_consumer_rejects_local_unsigned_reproduction_identity(self):
        artifact = self.pointer_module()
        sha = 'a' * 40
        with patch.dict(os.environ, dict(DUNECITY_POINTER_REPRODUCTION_ID='local-unit',
                        DUNECITY_REPRODUCTION_MODE='release-ready', DUNECITY_CANDIDATE_SOURCE=sha,
                        DUNECITY_RELEASE_BUILD='OFF', PACKAGE_BUILD='true'), clear=True):
            producer = artifact.producer_identity()
        source = dict(commit=sha)
        receipt = dict(schema=1, kind='producer-static-sdl-full-menu-pointer-fixture',
                       actualPackageExecutable=False, source=source, producer=producer)
        manifest = dict(sourceCommit=sha, repository=producer['repository'], runId=producer['runId'],
                        runAttempt=1, producerSourceCommit=sha)
        with self.assertRaisesRegex(RuntimeError, 'different/untrusted producer'):
            artifact.validate_receipt(receipt, manifest, source, {}, '')

    def test_real_producer_identity_contract_is_unchanged(self):
        artifact = self.pointer_module()
        values = dict(repository='dunecity-project/dunecity', runId='77', runAttempt='1', sourceCommit='a' * 40,
                      workflowCommit='a' * 40, workflowRef='dunecity-project/dunecity/.github/workflows/build.yml@refs/heads/main')
        env = dict(zip(('GITHUB_REPOSITORY', 'GITHUB_RUN_ID', 'GITHUB_RUN_ATTEMPT', 'GITHUB_SHA',
                        'GITHUB_WORKFLOW_SHA', 'GITHUB_WORKFLOW_REF'), values.values()))
        with patch.dict(os.environ, dict(env, GITHUB_ACTIONS='true', GITHUB_JOB='build-macos'), clear=True):
            actual = artifact.producer_identity()
        expected = dict(values, checkedOutWorkflowSha256=artifact.file_hash(ROOT / '.github/workflows/build.yml'),
                        frontendSha256=artifact.file_hash(ROOT / 'scripts/macos-ci-lane.sh'))
        self.assertEqual(expected, actual)


if __name__ == '__main__':
    unittest.main()
