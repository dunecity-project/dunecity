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

    def adjudication_fixture(self):
        self.binary.write_text('#!' + sys.executable + '\nimport json,os,pathlib,sys\n'
            'a=sys.argv[1:]; body=sys.stdin.buffer.read() if a[0]=="stdin" else b""\n'
            'hits=[dict(RuleID="fixture-marker",File="",Commit="",StartLine=i,EndLine=i) '
            'for i,line in enumerate(body.splitlines(),1) if line==b"CREDENTIAL_SENTINEL"]\n'
            'pathlib.Path(a[a.index("--report-path")+1]).write_text(json.dumps(hits))\n'
            'if hits: print("12:34PM WRN leaks found: "+str(len(hits)),file=sys.stderr)\n'
            'if os.environ.get("FIXTURE_LOG"): print("12:34PM "+os.environ["FIXTURE_LOG"],file=sys.stderr)\n'
            'sys.exit(23 if hits else 0)\n')
        self.pin = prep.digest(self.binary)
        path = self.repo / 'source.txt'
        path.write_text('CREDENTIAL_SENTINEL\nbase\n')
        base = self.commit('base')
        self.prefix = self.seed(base)
        entries = []
        for text in ('first', 'second'):
            path.write_text('CREDENTIAL_SENTINEL\n' + text + '\n')
            self.sha = self.commit(text)
            entries.append(dict(rule_id='fixture-marker', path='source.txt',
                blob=self.git('rev-parse', self.sha + ':source.txt'), line=1,
                line_sha256=prep.hashlib.sha256(b'CREDENTIAL_SENTINEL').hexdigest(),
                owner='fixture:reviewer', date='2026-12-06', reason='Approved synthetic false positive'))
        result = prep.credential_scan(self.repo, self.sha, self.out, self.binary,
                                      self.baseline, self.prefix, self.pin)
        self.assertEqual('BLOCKED', result['verdict'])
        command = json.loads((self.out / 'scanner-execution.json').read_text())[0]['command']
        self.document = dict(schema=1, base_exclusive=base, tip_inclusive=self.sha,
            scanner_sha256=self.pin, scan_policy_sha256=prep.scan_policy(
                self.out, command[2:command.index('--log-opts')]), findings=entries)
        self.approval = self.root / 'approval.json'

    def approved_scan(self, **kwargs):
        self.approval.write_text(json.dumps(self.document))
        return prep.credential_scan(self.repo, self.sha, self.out, self.binary,
            self.baseline, self.prefix, self.pin, adjudication=self.approval,
            adjudication_sha256=prep.digest(self.approval), **kwargs)

    def test_two_exact_blob_findings_clear_without_hiding_scanner_evidence_or_source(self):
        self.adjudication_fixture()
        result = self.approved_scan()
        self.assertEqual('CLEAR', result['verdict'])
        self.assertTrue(result['adjudications_used'])
        self.assertFalse(result['repository_suppressions_used'])
        self.assertEqual(2, len(result['adjudicated_findings']))
        scans = json.loads((self.out / 'scanner-execution.json').read_text())
        self.assertEqual((23, 2, 1, 1), tuple(scans[1][key] for key in
                         ('exit_code', 'candidate_count', 'warnings', 'findings_warnings')))
        for path in self.out.iterdir():
            self.assertNotIn('CREDENTIAL_SENTINEL', path.read_text())

    def test_every_pinned_finding_field_is_required(self):
        self.adjudication_fixture()
        for key, value in dict(rule_id='different', path='other.txt', blob='0' * 40,
                               line=2, line_sha256='0' * 64).items():
            with self.subTest(field=key):
                old = self.document['findings'][0][key]
                self.document['findings'][0][key] = value
                self.assertEqual('BLOCKED', self.approved_scan()['verdict'])
                self.document['findings'][0][key] = old

    def test_unlisted_third_finding_blocks_even_inside_the_approved_range(self):
        self.adjudication_fixture()
        (self.repo / 'source.txt').write_text('CREDENTIAL_SENTINEL\nthird\n')
        self.sha = self.commit('third')
        self.document['tip_inclusive'] = self.sha
        self.assertEqual('BLOCKED', self.approved_scan()['verdict'])
        scans = json.loads((self.out / 'scanner-execution.json').read_text())
        self.assertEqual(3, scans[1]['candidate_count'])

    def test_approval_digest_location_scanner_and_controls_are_bound(self):
        self.adjudication_fixture()
        self.approved_scan()
        with self.assertRaisesRegex(ValueError, 'file digest differs'):
            prep.credential_scan(self.repo, self.sha, self.out, self.binary, self.baseline,
                self.prefix, self.pin, self.approval, '0' * 64)
        internal = self.repo / 'approval.json'
        internal.write_bytes(self.approval.read_bytes())
        with self.assertRaisesRegex(ValueError, 'outside source'):
            prep.credential_scan(self.repo, self.sha, self.out, self.binary, self.baseline,
                self.prefix, self.pin, internal, prep.digest(internal))
        for key in ('scanner_sha256', 'scan_policy_sha256'):
            with self.subTest(context=key):
                old = self.document[key]
                self.document[key] = '0' * 64
                with self.assertRaisesRegex(ValueError, 'scanner or scan controls differ'):
                    self.approved_scan()
                self.document[key] = old

    def test_unrelated_warning_or_error_is_never_adjudicated(self):
        from unittest.mock import patch
        self.adjudication_fixture()
        for message in ('WRN unrelated warning', 'ERR scanner failed'):
            with self.subTest(message=message), patch.dict(prep.os.environ, FIXTURE_LOG=message):
                self.assertEqual('BLOCKED', self.approved_scan()['verdict'])

    def test_linked_prefix_requires_the_same_explicit_approval_digest(self):
        self.adjudication_fixture()
        result = self.approved_scan()
        self.baseline = self.root / 'linked.json'
        self.baseline.write_text(json.dumps(result))
        self.prefix = prep.digest(self.baseline)
        (self.repo / 'safe').write_text('safe new delta')
        self.sha = self.commit('safe extension')
        with self.assertRaisesRegex(ValueError, 'same explicit adjudication digest'):
            prep.credential_scan(self.repo, self.sha, self.out, self.binary,
                                 self.baseline, self.prefix, self.pin)
        carried = self.approved_scan()
        self.assertEqual('CLEAR', carried['verdict'])
        self.assertEqual(prep.digest(self.approval), carried['prior_linked_gate']['adjudication_sha256'])
        self.assertEqual(result['adjudicated_findings'], carried['adjudicated_findings'])
        self.document['findings'][0]['reason'] = 'Changed document needs a fresh pre-adjudication baseline'
        with self.assertRaisesRegex(ValueError, 'same explicit adjudication digest'):
            self.approved_scan()


if __name__ == '__main__':
    unittest.main()
