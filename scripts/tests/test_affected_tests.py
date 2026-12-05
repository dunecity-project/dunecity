#!/usr/bin/env python3
"""Affected-test behavior/backtests; historical reds are selection replays, not reruns."""
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('affected_tests', ROOT / 'scripts/affected-tests.py')
planner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(planner)
RULES = json.loads((ROOT / 'scripts/affected-tests.rules.json').read_text())
HISTORY = json.loads(Path(__file__).with_name('affected-tests-history.json').read_text())['examples']


def change(path, status='M', new=None):
    return dict(status=status, old=None if status == 'A' else path,
                new=None if status == 'D' else (new or path))


def test_case(name, command=(), **properties):
    properties.setdefault('LABELS', ['headless', 'nightly'])
    return dict(name=name, command=list(command), properties=[dict(name=k, value=v) for k, v in properties.items()])


class SelectionTests(unittest.TestCase):
    def test_historical_reds_and_negative_controls(self):
        for example in HISTORY:
            with self.subTest(example=example['id']):
                raw = example['name_status'].encode()
                # A source export may omit .git. The captured NUL diff remains executable there.
                if (ROOT / '.git').exists():
                    have = subprocess.run(['git', '-C', str(ROOT), 'cat-file', '-e', example['head']],
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
                    if have:
                        actual = planner.git(ROOT, 'diff', '--no-ext-diff', '--find-renames=50%',
                                             '--name-status', '-z', example['base'], example['head'], '--')
                        self.assertEqual(actual, raw, 'Historical diff capture changed')
                        raw = actual
                plan = planner.make_plan(planner.parse_diff(raw), RULES, example['base'], example['head'])
                for name in example['expected_cases']:
                    self.assertEqual(planner.case_decision(plan, RULES, name, test_case(name, PROCESSORS=2))['action'], 'run', name)
                for scope in example['expected_scopes']:
                    self.assertEqual(plan['scopes'][scope]['action'], 'run', scope)
                for scope in example['skipped_scopes']:
                    self.assertEqual(plan['scopes'][scope]['action'], 'skip', scope)
                if example['id'].startswith('negative-'):
                    self.assertFalse(plan['full'])

    def test_docs_smoke_never_zero_and_no_simulation(self):
        for paths in ([], [change('docs/controls.md')], [change('releases/desktop/1.0.883.md')]):
            with self.subTest(paths=paths):
                plan = planner.make_plan(paths, RULES)
                for name in ('qualification_registry_contract', 'headless_parallel_admission', 'source_identity_regression'):
                    self.assertEqual(planner.case_decision(plan, RULES, name, test_case(name))['action'], 'run')
                self.assertEqual(planner.case_decision(plan, RULES, 'turret_drill_save', test_case('turret_drill_save'))['action'], 'skip')
                self.assertEqual(plan['scopes']['mini-perf']['action'], 'skip')

    def test_uncertain_and_protected_inputs_widen_to_full(self):
        for path in ('new-unmapped.xyz', 'docs/unknown-executable.py', 'tests/new-native.inc',
                     'tests/performance/probe_profile.py', 'tests/CMakeLists.txt', 'cmake/toolchain.cmake',
                     '.github/workflows/build.yml', 'scripts/qualification-aws.py', 'include/Definitions.h',
                     'src/Game.cpp', 'mods/new.ini'):
            with self.subTest(path=path):
                self.assertTrue(planner.make_plan([change(path)], RULES)['full'])
        plan = planner.make_plan([change('src/players/QuantBot.cpp')], RULES, version_changed=True)
        self.assertIn('protocol-save-version-full', {r['reason'] for r in plan['full_reasons']})

    def test_delete_unknown_consumers_and_union_both_rename_owners(self):
        self.assertTrue(planner.make_plan([change('src/players/QuantBot.cpp', 'D')], RULES)['full'])
        self.assertFalse(planner.make_plan([change('docs/old.md', 'D')], RULES)['full'])
        plan = planner.make_plan([change('docs/old.md', 'R100', 'src/players/new.cpp')], RULES)
        self.assertEqual(plan['scopes']['mini-perf']['action'], 'run')
        self.assertEqual(plan['scopes']['documentation-review']['action'], 'run')
        self.assertTrue(planner.make_plan([change('docs/old.md', 'R100', 'unknown/new')], RULES)['full'])

    def test_nul_diff_handles_add_delete_and_rename_with_literal_whitespace(self):
        raw = b'A\0docs/a\tfile.md\0D\0docs/gone.md\0R100\0docs/old\nname.md\0docs/new name.md\0'
        self.assertEqual(planner.parse_diff(raw), [change('docs/a\tfile.md', 'A'), change('docs/gone.md', 'D'),
                                                 change('docs/old\nname.md', 'R100', 'docs/new name.md')])

    def test_changed_test_keeps_real_owner_and_fixture_dependency_closure(self):
        inventory = dict(tests=[
            test_case('unconventional_seal_contract', ['python3', '/source/tests/menu/test_seal.py'],
                      FIXTURES_REQUIRED=['sealed'], DEPENDS=['independent_precondition']),
            test_case('seal_prepare', FIXTURES_SETUP=['sealed']),
            test_case('seal_cleanup', FIXTURES_CLEANUP=['sealed']),
            test_case('independent_precondition'), test_case('unrelated_game', PROCESSORS=2)])
        plan = planner.make_plan([change('tests/menu/test_seal.py')], RULES, inventory=inventory)
        for name in ('unconventional_seal_contract', 'seal_prepare', 'seal_cleanup', 'independent_precondition'):
            self.assertEqual(plan['cases'][name]['action'], 'run', name)
        self.assertEqual(plan['cases']['unrelated_game']['action'], 'skip')

    def test_incomplete_or_wrong_source_inventory_cannot_authorize_narrowing(self):
        for inventory in (dict(sourceCommit='wrong', tests=[]),
                          dict(tests=[test_case('requires_missing', FIXTURES_REQUIRED=['absent'])]),
                          dict(tests=[test_case('duplicate'), test_case('duplicate')]),
                          dict(tests=[test_case('mandatory', FIXTURES_REQUIRED=['research-only']),
                                      test_case('research_setup', FIXTURES_SETUP=['research-only'],
                                                LABELS=['headless', 'research'])])):
            with self.subTest(inventory=inventory):
                self.assertTrue(planner.make_plan([change('docs/controls.md')], RULES, head='head', inventory=inventory)['full'])

    def test_release_and_rollback_are_full_but_never_research(self):
        for flags in (dict(release=True), dict(force_full=True)):
            plan = planner.make_plan([change('docs/controls.md')], RULES, **flags)
            self.assertTrue(plan['full'])
            self.assertEqual(plan['scopes']['mac-package-cold-seat']['action'], 'run')
            self.assertEqual(planner.case_decision(plan, RULES, 'research_arm',
                             test_case('research_arm', LABELS=['headless', 'research']))['action'], 'skip')

    def test_shadow_reports_a_real_miss_without_claiming_wall_time_saved(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            (directory / 'receipt.json').write_text(json.dumps(dict(sourceCommit='head', checks=[
                dict(check='mac-package-cold-seat', status='FAIL')])) )
            (directory / 'plan.json').write_text(json.dumps(dict(sourceCommit='head', tests=[
                test_case('qualification_registry_contract'), test_case('turret_drill_save', PROCESSORS=2),
                test_case('perf_regression')])) )
            (directory / 'results.xml').write_text('''<testsuite>
              <testcase name="qualification_registry_contract" time="1"/>
              <testcase name="turret_drill_save" time="120"><failure message="real red"/></testcase>
              <testcase name="perf_regression" time="0"><skipped/></testcase>
            </testsuite>''')
            with patch.object(planner, 'revision', side_effect=lambda repo, value: value), \
                    patch.object(planner, 'changes_between', return_value=([change('docs/controls.md')], False)):
                report = planner.shadow_report(ROOT, 'base', directory, RULES, 'rules')
                receipt = json.loads((directory / 'receipt.json').read_text())
                receipt['checks'][0]['failures'] = ['unsigned-package']
                (directory / 'receipt.json').write_text(json.dumps(receipt))
                named_failure_report = planner.shadow_report(ROOT, 'base', directory, RULES, 'rules')
            self.assertEqual((report['actually_ran'], report['would_run'], report['would_skip']), (2, 1, 2))
            self.assertEqual(report['saved_case_minutes'], 2)
            self.assertEqual([row['name'] for row in report['misses']], ['turret_drill_save'])
            self.assertEqual(report['scope_misses'], ['mac-package-cold-seat'])
            self.assertEqual(named_failure_report['scope_misses'], ['mac-package-cold-seat'])

    def test_unknown_reported_case_is_retained_in_an_unaffected_scope(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            (directory / 'receipt.json').write_text(json.dumps(dict(sourceCommit='head')))
            (directory / 'plan.json').write_text(json.dumps(dict(sourceCommit='head', tests=[
                test_case('qualification_registry_contract')])))
            (directory / 'cold-agent-seat.xml').write_text('''<testsuite>
              <testcase name="new_packaged_contract" time="3"><failure message="real red"/></testcase>
            </testsuite>''')
            with patch.object(planner, 'revision', side_effect=lambda repo, value: value), \
                    patch.object(planner, 'changes_between', return_value=([change('docs/controls.md')], False)):
                report = planner.shadow_report(ROOT, 'base', directory, RULES, 'rules')
            self.assertEqual(report['scopes']['mac-package-cold-seat']['action'], 'skip')
            self.assertEqual((report['would_run'], report['would_skip'], report['failed_cases']), (1, 0, 1))
            self.assertEqual(report['cases'][0]['reason'], 'unknown-case-full')
            self.assertEqual(report['saved_case_minutes'], 0)
            self.assertEqual(report['misses'], [])


if __name__ == '__main__':
    unittest.main()
