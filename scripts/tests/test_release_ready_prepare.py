import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('prepare_unit', ROOT / 'scripts/release-ready-prepare.py')
prep = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prep)


@unittest.skipIf(sys.platform == 'win32', 'Mini preparer uses POSIX scanner executables')
class PreparationTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.repo, self.out = self.root / 'repo', self.root / 'out'
        self.repo.mkdir()
        self.out.mkdir()
        self.git('init', '-q', '-b', 'main')
        for key, value in (('user.email', 'fixture@example.invalid'), ('user.name', 'Fixture')):
            self.git('config', key, value)
        self.binary = self.root / 'scanner'
        self.binary.write_text('#!' + sys.executable + '\nimport json,pathlib,sys\na=sys.argv[1:]\n'
            'body=sys.stdin.buffer.read() if a[0]=="stdin" else b""\n'
            'hits=[{"RuleID":"fixture-marker","File":"stdin"}] if b"CREDENTIAL_SENTINEL" in body else []\n'
            'pathlib.Path(a[a.index("--report-path")+1]).write_text(json.dumps(hits))\nsys.exit(23 if hits else 0)\n')
        self.binary.chmod(0o700)
        self.pin = prep.digest(self.binary)

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.repo), *args], stderr=subprocess.PIPE).decode().strip()

    def commit(self, name):
        self.git('add', '.')
        self.git('commit', '-qm', name)
        return self.git('rev-parse', 'HEAD')

    def seed(self, base):
        self.baseline = self.root / 'baseline.json'
        self.baseline.write_text(json.dumps(dict(verdict='CLEAR', base_exclusive=base, tip_inclusive=base,
            commit_count=0, binary_sha256=self.pin, provider_validation_calls=False, repository_suppressions_used=False)))
        return prep.digest(self.baseline)

    def test_full_blob_catches_unchanged_secret_outside_the_changed_hunk(self):
        path = self.repo / 'source.txt'
        path.write_text('CREDENTIAL_SENTINEL\nold\n')
        prefix = self.seed(self.commit('base'))
        path.write_text('CREDENTIAL_SENTINEL\nnew\n')
        sha = self.commit('delta')
        result = prep.credential_scan(self.repo, sha, self.out, self.binary, self.baseline, prefix, self.pin)
        self.assertEqual('BLOCKED', result['verdict'])
        scans = json.loads((self.out / 'scanner-execution.json').read_text())
        self.assertEqual([0, 1], [scan['candidate_count'] for scan in scans])
        blob = result['linked_segments'][-1]['blobs'][0]
        self.assertEqual(len(path.read_bytes()), blob['bytes'])
        self.assertFalse(result['source_blob_exports'] or result['provider_validation_calls'])

    def test_merge_scans_both_parent_edges_without_relabeling_the_prefix(self):
        (self.repo / 'base').write_text('safe')
        base = self.commit('base')
        prefix = self.seed(base)
        self.git('checkout', '-qb', 'side')
        (self.repo / 'side').write_text('safe side')
        self.commit('side')
        self.git('checkout', '-q', 'main')
        (self.repo / 'main').write_text('safe main')
        self.commit('main')
        self.git('merge', '--no-ff', '-qm', 'merge', 'side')
        result = prep.credential_scan(self.repo, self.git('rev-parse', 'HEAD'), self.out, self.binary, self.baseline, prefix, self.pin)
        self.assertEqual(('CLEAR', 3, 4, 1), (result['verdict'], result['commit_count'], result['parent_edge_count'], result['merge_commit_count']))
        self.assertEqual(base, result['prior_linked_gate']['tip_inclusive'])
        with self.assertRaisesRegex(ValueError, 'digest differs'):
            prep.credential_scan(self.repo, base, self.out, self.binary, self.baseline, '0' * 64, self.pin)

    def test_failed_admission_and_bad_prefix_are_both_retained_not_green(self):
        (self.repo / 'base').write_text('safe')
        sha = self.commit('base')
        self.seed(sha)
        target = self.root / 'failed'
        green = prep.prepare(self.repo, sha, 'fixture', self.root / 'missing-build', target,
                             self.binary, self.baseline, '0' * 64)
        self.assertFalse(green)
        result = json.loads((target / 'prerequisites.json').read_text())
        self.assertEqual(['FAIL', 'FAIL'], [row['status'] for row in result['checks']])
        with self.assertRaises(ValueError):
            prep.gate.prerequisite(target / 'configure.json', sha, 'configure', self.repo)

    def test_cli_refuses_unguarded_preparation_before_creating_evidence(self):
        (self.repo / 'base').write_text('safe')
        sha = self.commit('base')
        prefix = self.seed(sha)
        target = self.root / 'unguarded'
        environment = {key: value for key, value in prep.os.environ.items()
                       if key not in {'AGENT_WORKSPACE_PROJECT', 'AGENT_WORKSPACE_OWNER'}}
        command = [sys.executable, str(ROOT / 'scripts/release-ready-prepare.py'), '--cwd', str(self.repo),
                   '--sha', sha, '--owner', 'fixture', '--directory', str(target), '--gitleaks', str(self.binary),
                   '--baseline-receipt', str(self.baseline), '--baseline-sha256', prefix]
        result = subprocess.run(command, env=environment, text=True, capture_output=True)
        self.assertEqual(1, result.returncode, result.stdout + result.stderr)
        self.assertIn('Queue the whole preparer', result.stderr)
        self.assertFalse(target.exists())
        environment.update(AGENT_WORKSPACE_PROJECT='dunecity', AGENT_WORKSPACE_OWNER='fixture')
        admitted = subprocess.run(command, env=environment, text=True, capture_output=True)
        self.assertEqual(1, admitted.returncode, admitted.stdout + admitted.stderr)
        self.assertNotIn('Queue the whole preparer', admitted.stderr)
        rows = json.loads((target / 'prerequisites.json').read_text())['checks']
        self.assertEqual(['FAIL', 'FAIL'], [row['status'] for row in rows])


if __name__ == '__main__':
    unittest.main()
