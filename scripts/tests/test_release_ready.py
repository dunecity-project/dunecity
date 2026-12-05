#!/usr/bin/env python3
"""Release-wave regressions: parallel admission, complete reds and honest reports."""
import importlib.util
from pathlib import Path
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('release_ready', ROOT / 'scripts/release-ready.py')
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)


class ReleaseReadyTests(unittest.TestCase):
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
                           '<testcase name="export"/><testcase name="seat"><skipped/></testcase>'
                           '<testcase name="other"><error/></testcase></testsuite>')
            self.assertEqual(['export', 'seat', 'other'], gate.junit_failures(xml))
            xml.write_text('<testsuite/>')
            with self.assertRaisesRegex(ValueError, 'Empty'):
                gate.junit_failures(xml)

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


if __name__ == '__main__':
    unittest.main()
