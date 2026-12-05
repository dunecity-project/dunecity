"""Exercise the public budget CLI on small real Git histories, without a game/build."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / 'test-budget.py'


class TestBudget(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='test-budget-')
        self.addCleanup(self.temporary.cleanup)
        self.repo = Path(self.temporary.name)
        self.env = dict(os.environ, GIT_CONFIG_NOSYSTEM='1', GIT_CONFIG_GLOBAL=os.devnull,
                        GIT_AUTHOR_NAME='Budget fixture', GIT_AUTHOR_EMAIL='fixture@example.invalid',
                        GIT_COMMITTER_NAME='Budget fixture', GIT_COMMITTER_EMAIL='fixture@example.invalid',
                        GIT_AUTHOR_DATE='2026-12-05T07:02:31Z', GIT_COMMITTER_DATE='2026-12-05T07:02:31Z')
        self.git('init', '-q')
        self.base = self.save({}, 'base')

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.repo), *args], env=self.env, stderr=subprocess.PIPE).decode().strip()

    def save(self, files, message):
        for name, text in files.items():
            path = self.repo / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        self.git('add', '.')
        self.git('-c', 'commit.gpgsign=false', 'commit', '--allow-empty', '-qm', message)
        return self.git('rev-parse', 'HEAD')

    def check(self, head, base=None, *extra):
        result = subprocess.run([sys.executable, str(SCRIPT), '--repo', str(self.repo),
                                 'check', base or self.base, head, *extra], env=self.env,
                                capture_output=True, text=True)
        return result.returncode, result.stdout

    def test_count_matches_audit_scope_and_ignores_noncode(self):
        included = ['tests/a.cpp', 'tests/fixtures/helper.py', 'scripts/tests/a.sh',
                    'web/test-support/a.js', 'src/test-helper.hpp', 'web/a.spec.mjs', 'runUnitTests.sh']
        excluded = ['tests/data/save.ini', 'tests/README.md', 'tests/CMakeLists.txt', 'tests/a.yaml',
                    'tests/vendor/a.cpp', 'src/enet/tests/a.h', 'tests/generated/a.py',
                    'tests/a.generated.js', 'tests/a.min.js', 'docs/test_a.py', 'tests/a.ts', 'src/a.cpp']
        head = self.save({p: '# comment\n\ncode\n \t\n' for p in included + excluded}, 'scope')
        code, output = self.check(head)
        self.assertEqual((code, output.splitlines()[0]), (0, '14'))

    def test_net_endpoints_include_consolidation_and_rename_without_churn(self):
        base = self.save({'tests/old.py': 'a\nb\nc\n', 'tests/stable.py': 'x\n'}, 'before')
        self.git('mv', 'tests/stable.py', 'tests/renamed.py')
        head = self.save({'tests/old.py': 'a\n', 'tests/new.py': 'd\ne\nf\n'}, 'after')
        code, output = self.check(head, base)
        self.assertEqual((code, output.splitlines()[0]), (0, '1'))
        self.assertIn('+3\t"tests/new.py"', output)

    def test_allowance_boundary_is_enforced_and_largest_files_are_ordered(self):
        head = self.save({'tests/z.py': 'z\n' * 200, 'tests/a.py': 'a\n' * 200}, 'boundary')
        self.assertEqual(self.check(head)[0], 0)
        head = self.save({'tests/z.py': 'z\n' * 201}, 'over')
        code, output = self.check(head)
        self.assertEqual((code, output.splitlines()[0]), (1, '401'))
        self.assertLess(output.index('"tests/z.py"'), output.index('"tests/a.py"'))
        self.assertEqual(self.check(head, None, '--allowance', '401')[0], 0)

    def test_only_covering_reasoned_trailer_in_range_can_raise_limit(self):
        for message in ('too small\n\nTest-Budget: 400 — new safety contract',
                        'no reason\n\nTest-Budget: 401 — ',
                        'body quotation\n\nTest-Budget: 999 — example\n\nNot a trailer.'):
            with self.subTest(message=message):
                head = self.save({'tests/a.py': 'a\n' * 401}, message)
                self.assertEqual(self.check(head)[0], 1)
        allowed = self.save({}, 'allocation\n\nTest-Budget: 401 — independent save-load contract')
        # Allocation may be in an interior range commit, not just HEAD.
        head = self.save({}, 'handover finish')
        self.assertEqual(self.check(head)[0], 0)
        head = self.save({'tests/a.py': 'a\n' * 402}, 'later growth')
        self.assertEqual(self.check(head)[0], 1)
        self.assertEqual(self.check(head, allowed, '--allowance', '0')[0], 1)

    def test_unrelated_histories_fail_closed(self):
        self.git('checkout', '--orphan', 'unrelated')
        head = self.save({'tests/other.py': 'a\n'}, 'other root')
        self.assertEqual(self.check(head)[0], 2)

    def test_history_counts_daily_endpoints_and_merge_handover_once(self):
        self.env.update(GIT_AUTHOR_DATE='2026-12-06T07:02:31Z', GIT_COMMITTER_DATE='2026-12-06T07:02:31Z')
        self.git('checkout', '-qb', 'worker')
        new = self.save({'tests/new.py': 'a\n' * 401}, 'worker')
        self.git('checkout', '-q', self.base)
        self.git('-c', 'commit.gpgsign=false', 'merge', '--no-ff', '-qm', 'land', new)
        head = self.git('rev-parse', 'HEAD')
        result = subprocess.run([sys.executable, str(SCRIPT), '--repo', str(self.repo), 'history',
                                 head, '--days', '1', '--handovers', '1'], env=self.env,
                                check=True, capture_output=True, text=True)
        report = json.loads(result.stdout)
        self.assertEqual([row['net_lines'] for row in report['daily']], [401])
        self.assertEqual(report['largest_surviving_new_files'], [['tests/new.py', 401]])
        self.assertEqual(report['needing_justification'], 1)
        self.assertEqual(report['handovers'][0]['base'], self.base)


if __name__ == '__main__':
    unittest.main()
