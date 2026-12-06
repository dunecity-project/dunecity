#!/usr/bin/env python3
"""Isolated pipeline state/rollback tests; no builds, AWS calls or publication."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'scripts' / (name + '.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


gate, landing, shipping = map(module, ('post-land-gate', 'land', 'ship-release'))


def receipt(sha, status='PASS'):
    rows = [dict(check=name, sourceCommit=sha, status='PASS', jobs=['fixture-job'], exit_code=0)
            for name in sorted(gate.REQUIRED)]
    aws = next(row for row in rows if row['check'] == 'aws-selection')
    aws['status'] = status
    if status == 'FAIL':
        aws.update(exit_code=1, failures=['real_game_assertion'])
    return dict(scope='combined-prepush', sourceCommit=sha, green=status == 'PASS', checks=rows)


class RepositoryTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.repo, self.state = self.root / 'repo', self.root / 'state'
        self.repo.mkdir()
        self.git('init', '-q', '-b', gate.BRANCH)
        self.git('config', 'user.email', 'fixture@example.invalid')
        self.git('config', 'user.name', 'Pipeline fixture')
        (self.repo / 'source').write_text('base\n')
        self.base = self.commit('base')
        self.calls = []
        self.fail_stage = None
        self.empty_selection = False

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.repo), *args], stderr=subprocess.PIPE, text=True).strip()

    def commit(self, name):
        self.git('add', '.')
        self.git('commit', '-qm', name)
        return self.git('rev-parse', 'HEAD')

    def candidate(self, conflict=False):
        self.git('checkout', '-qb', 'worker')
        (self.repo / ('source' if conflict else 'feature')).write_text('feature\n')
        target = self.commit('feature')
        self.git('checkout', '-q', gate.BRANCH)
        if conflict:
            (self.repo / 'source').write_text('staging\n')
            self.commit('staging')
        return target

    def process(self, args, **kwargs):
        args = list(map(str, args))
        self.calls.append(args)
        if args[:2] == ['agent-workspace', 'run']:
            args = args[args.index('--') + 1:]
        elif args[:2] == ['agent-workspace', 'stage']:
            code = 1 if args[-1] == self.fail_stage else 0
            if code and kwargs.get('check'):
                raise subprocess.CalledProcessError(code, args)
            return subprocess.CompletedProcess(args, code, '', '')
        elif args[:2] == ['git', 'ls-remote']:
            return subprocess.CompletedProcess(args, 2, '', '')
        elif args[0] == 'ctest':
            tests = [] if self.empty_selection else [dict(name='unit', properties=[])]
            return subprocess.CompletedProcess(args, 0, json.dumps(dict(tests=tests)), '')
        elif args[:1] == ['bash']:
            return subprocess.CompletedProcess(args, 0, 'OK - all files agree on 1.2.3\n', '')
        return subprocess.run(args, **kwargs)

    def land(self, target, **kwargs):
        return landing.land(target, 'fixture', test_regex='^unit$', repo=self.repo, state_root=self.state,
                            run=self.process, render=Mock(), no_gate=True, **kwargs)

    def qualify(self, sha=None, status='PASS'):
        sha = sha or self.base
        path = self.root / ('receipt-' + sha + '.json')
        gate.save(path, receipt(sha, status))
        subject = gate.Gate(self.repo, self.state, render=Mock())
        subject.record(sha, path)
        return path

    def ship(self, **kwargs):
        return shipping.ship('1.2.3', repo=self.repo, state_root=self.state, run=self.process,
                             release_lookup=lambda tag: None, free_bytes=30 * 10**9, **kwargs)


class LandingTests(RepositoryTests):
    def test_already_landed_is_a_read_only_noop(self):
        self.assertEqual(0, self.land(self.base))
        self.assertFalse(self.state.exists())
        self.assertFalse(any(args[0] == 'agent-workspace' for args in self.calls))

    def test_conflict_restores_exact_pre_land_sha_and_worktree(self):
        target = self.candidate(conflict=True)
        before = self.git('rev-parse', 'HEAD')
        with self.assertRaises(subprocess.CalledProcessError):
            self.land(target)
        self.assertEqual(before, self.git('rev-parse', 'HEAD'))
        self.assertEqual('staging\n', (self.repo / 'source').read_text())
        self.assertEqual('', self.git('status', '--porcelain'))
        self.assertFalse((self.state / 'landings.jsonl').exists())

    def test_build_and_test_failures_restore_exact_pre_land_sha(self):
        target = self.candidate()
        for phase in ('build', 'test'):
            with self.subTest(phase=phase):
                self.fail_stage = phase
                with self.assertRaises(subprocess.CalledProcessError):
                    self.land(target)
                self.assertEqual(self.base, self.git('rev-parse', 'HEAD'))
                self.assertFalse((self.repo / 'feature').exists())
                self.assertEqual('', self.git('status', '--porcelain'))
                self.assertFalse((self.state / 'landings.jsonl').exists())

    def test_landing_logs_only_a_clean_tested_commit_and_triggers_gate(self):
        target = self.candidate()
        spawn, render = Mock(), Mock()
        self.assertEqual(0, landing.land(target, 'fixture', '^unit$', repo=self.repo,
                         state_root=self.state, run=self.process, render=render, spawn=spawn))
        row = json.loads((self.state / 'landings.jsonl').read_text())
        self.assertEqual((self.base, target, 'PASS'), (row['pre_land_sha'], row['landed_sha'], row['verdict']))
        self.assertEqual(target, self.git('rev-parse', 'HEAD'))
        self.assertEqual('', self.git('status', '--porcelain'))
        spawn.assert_called_once()
        self.assertIn('--once', spawn.call_args.args[0])

    def test_dry_run_does_not_create_state_or_change_head(self):
        target = self.candidate()
        self.assertEqual(0, self.land(target, dry_run=True))
        self.assertEqual(self.base, self.git('rev-parse', 'HEAD'))
        self.assertFalse(self.state.exists())

    def test_empty_test_selection_rolls_back_instead_of_false_green(self):
        target = self.candidate()
        self.empty_selection = True
        with self.assertRaisesRegex(ValueError, 'no tests'):
            self.land(target)
        self.assertEqual(self.base, self.git('rev-parse', 'HEAD'))

    def test_dirty_staging_refuses_before_any_git_mutation(self):
        target = self.candidate()
        (self.repo / 'source').write_text('unfinished\n')
        with self.assertRaisesRegex(ValueError, 'clean'):
            self.land(target)
        self.assertEqual('unfinished\n', (self.repo / 'source').read_text())
        self.assertFalse(any(args[0] == 'agent-workspace' for args in self.calls))


class GateTests(RepositoryTests):
    def test_pass_promotes_only_the_receipted_exact_sha(self):
        self.qualify()
        state = gate.load(self.state / 'state.json')
        self.assertEqual(self.base, state['last_good_sha'])
        self.assertEqual('PASS', gate.verified_pass(self.state, self.base)['verdict'])

    def test_failure_preserves_previous_good_and_records_introducer_and_tests(self):
        self.qualify()
        later = 'b' * 40
        self.qualify(later, 'FAIL')
        state = gate.load(self.state / 'state.json')
        self.assertEqual(self.base, state['last_good_sha'])
        self.assertEqual(later, state['broken_by_sha'])
        self.assertEqual(['real_game_assertion'], state['last_gate']['failures'])

    def test_held_does_not_promote_or_overwrite_last_good(self):
        self.qualify()
        self.qualify('c' * 40, 'HELD')
        state = gate.load(self.state / 'state.json')
        self.assertEqual(self.base, state['last_good_sha'])
        self.assertEqual('HELD', state['last_gate']['verdict'])
        with self.assertRaisesRegex(ValueError, 'PASS'):
            gate.verified_pass(self.state, 'c' * 40)

    def test_incomplete_or_mixed_sha_plan_cannot_pass(self):
        value = receipt(self.base)
        value['checks'].pop()
        self.assertEqual('FAIL', gate.verdict(value, self.base))
        value = receipt(self.base)
        value['checks'][0]['sourceCommit'] = 'd' * 40
        self.assertEqual('FAIL', gate.verdict(value, self.base))

    def test_receipt_byte_change_invalidates_release_authority(self):
        path = self.qualify()
        path.write_text(path.read_text() + '\n')
        with self.assertRaisesRegex(ValueError, 'digest'):
            gate.verified_pass(self.state, self.base)

    def test_status_is_one_screen_and_distinguishes_air_installed_from_staged(self):
        self.qualify(self.base, 'FAIL')
        air = self.root / 'air.json'
        gate.save(air, dict(installed_sha='1' * 40, staged_sha='2' * 40))
        destination = self.root / 'STATUS.md'
        text = gate.render_status(self.repo, self.state, destination, live=dict(tag='v1.2.2', sha=self.base),
                                 jobs=['job-' + str(i) + '\nextra' for i in range(30)], air_path=air,
                                 queue=self.root / 'queue')
        self.assertLessEqual(len(text.splitlines()), 45)
        self.assertIn('Air installed SHA: ' + '1' * 40, text)
        self.assertIn('Air staged SHA: ' + '2' * 40, text)
        self.assertIn('real_game_assertion', text)
        self.assertEqual(text, destination.read_text())

    def test_lock_contention_skips_without_running_helpers_or_changing_state(self):
        render = Mock()
        with gate.lock(self.state / 'gate.lock'):
            result = gate.Gate(self.repo, self.state, run=self.process, render=render).tick(once=True)
        self.assertEqual(0, result)
        self.assertFalse((self.state / 'state.json').exists())
        self.assertTrue(all(args[0] == 'git' for args in self.calls))

    def test_supervised_held_tick_never_submits_or_starts_aws(self):
        with patch.object(gate, 'aws_hold', return_value='AWS admission held: aws'):
            subject = gate.Gate(self.repo, self.state, run=self.process, render=Mock())
            self.assertEqual(0, subject.tick())
            self.assertEqual(0, subject.tick())
        self.assertEqual('HELD', gate.load(self.state / 'state.json')['last_gate']['verdict'])
        self.assertTrue(all(args[0] == 'git' for args in self.calls))
        self.assertEqual(1, len((self.state / 'events.jsonl').read_text().splitlines()))

    def test_aws_permission_is_off_by_default_and_never_overrides_holds(self):
        queue = self.root / 'queue'
        self.assertIn('disabled', gate.aws_hold({}, queue))
        gate.save(queue / 'admission-holds/aws.json', dict(reason='operator hold'))
        self.assertIn('held', gate.aws_hold(dict(allow_aws=True), queue))

    def test_dry_run_never_creates_state_or_submits(self):
        self.assertEqual(0, gate.Gate(self.repo, self.state, run=self.process,
                         queue=self.root / 'queue').tick(dry_run=True))
        self.assertFalse(self.state.exists())
        self.assertTrue(all(args[0] == 'git' for args in self.calls))


class ShippingTests(RepositoryTests):
    def test_unverified_sha_is_refused_before_any_mutation(self):
        with self.assertRaisesRegex(ValueError, 'PASS'):
            self.ship(sha=self.base)
        self.assertFalse(self.calls)

    def test_held_sha_is_refused(self):
        self.qualify(status='HELD')
        with self.assertRaisesRegex(ValueError, 'PASS'):
            self.ship(sha=self.base)
        self.assertFalse(self.calls)

    def test_mismatched_receipt_cannot_authorize_another_sha(self):
        path = self.qualify()
        altered = receipt('f' * 40)
        gate.save(path, altered)
        state = gate.load(self.state / 'state.json')
        state['receipts'][self.base]['sha256'] = gate.digest(path)
        gate.save(self.state / 'state.json', state)
        with self.assertRaisesRegex(ValueError, 'exact candidate'):
            self.ship()
        self.assertFalse(self.calls)

    def test_live_version_exits_even_without_a_receipt_or_clean_tree(self):
        (self.repo / 'source').write_text('unfinished')
        run = Mock(side_effect=AssertionError('already live must not run commands'))
        self.assertEqual(0, shipping.ship('1.2.3', repo=self.repo, state_root=self.state, run=run,
                                        release_lookup=lambda tag: dict(draft=False, prerelease=False)))
        self.assertFalse(self.state.exists())

    def test_default_dry_run_has_exact_helper_plan_and_no_mutations(self):
        self.qualify()
        before = {path: path.read_bytes() for path in self.state.rglob('*') if path.is_file()}
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(0, self.ship())
        plan = json.loads(output.getvalue())
        self.assertTrue(plan['dry_run'])
        self.assertEqual(self.base, plan['sha'])
        self.assertTrue(any('reuse-qualification' in args and self.base in args for args in plan['commands']))
        self.assertTrue(any('verify' in args and '--live' in args for args in plan['commands']))
        self.assertEqual({'manifest', 'publish'}, {args[2] for args in plan['workflow_owned_commands']})
        self.assertNotIn('dispatch-staging', json.dumps(plan))
        self.assertEqual(before, {path: path.read_bytes() for path in self.state.rglob('*') if path.is_file()})
        self.assertEqual('', self.git('status', '--porcelain'))
        self.assertTrue(all(args[0] in ('git', 'bash') for args in self.calls))

    def test_version_bump_after_pass_is_refused_without_touching_source(self):
        self.qualify()
        original = self.process
        def wrong_version(args, **kwargs):
            if args[0] == 'bash':
                return subprocess.CompletedProcess(args, 0, 'OK - all files agree on 1.2.2\n', '')
            return original(args, **kwargs)
        with patch.object(self, 'process', side_effect=wrong_version), self.assertRaisesRegex(ValueError, 'already be committed'):
            self.ship()
        self.assertEqual(self.base, self.git('rev-parse', 'HEAD'))

    def test_low_disk_and_dirty_tree_are_refused(self):
        self.qualify()
        with self.assertRaisesRegex(ValueError, '25 GB'):
            shipping.ship('1.2.3', repo=self.repo, state_root=self.state, run=self.process,
                          free_bytes=25 * 10**9 - 1, release_lookup=lambda tag: None)
        (self.repo / 'source').write_text('unfinished')
        with self.assertRaisesRegex(ValueError, 'dirty'):
            self.ship()

    def test_wrong_local_tag_refuses_before_push_even_with_execute(self):
        self.qualify()
        self.git('tag', 'v1.2.3', self.candidate())
        with self.assertRaisesRegex(ValueError, 'immutable local'):
            self.ship(execute=True)
        self.assertFalse(any('push' in args for args in self.calls))

    def test_downstream_is_correlated_by_selected_tag_not_default_branch_sha(self):
        calls = []
        def process(args, **kwargs):
            calls.append(args)
            if args[:3] == ['gh', 'run', 'list']:
                text = json.dumps([dict(databaseId=7, headSha='main-sha', createdAt='2026-12-06T02:00:00Z')])
            elif '--json' in args:
                text = json.dumps(dict(jobs=[dict(name='select', status='completed', databaseId=8)]))
            elif args[:2] == ['gh', 'api']:
                text = '2026-12-06T02:00:01Z eligible=true\n2026-12-06T02:00:01Z tag=v1.2.3\n'
            else:
                text = ''
            return subprocess.CompletedProcess(args, 0, text, '')
        self.assertEqual(7, shipping.follow_publication('web.yml', 'v1.2.3', '2026-12-06T01:00:00Z',
                                                       self.repo, process, sleep=lambda seconds: None))
        self.assertNotIn('--commit', calls[0])
        self.assertTrue(any(args[:3] == ['gh', 'run', 'watch'] for args in calls))


if __name__ == '__main__':
    unittest.main()
