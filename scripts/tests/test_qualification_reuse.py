import importlib.util
import json
from pathlib import Path
from types import SimpleNamespace
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]


def module(name, filename):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / filename)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


reuse = module('reuse_test_consumer', 'qualification-reuse.py')
aws = module('reuse_test_aws', 'qualification-aws.py')
automation = module('reuse_test_automation', 'release-automation.py')


class QualificationReuseTests(unittest.TestCase):
    def fixture(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        self.build, self.gate = root / 'build', root / 'gate'
        self.build.mkdir()
        self.gate.mkdir()
        self.sha, self.owner, self.now = 'a' * 40, 'omp:reuse-test:main', time.time()
        names = {'mini-quick': ['quick'], 'mini-perf': ['perf_regression'], 'aws-selection': ['turret_drill_save']}
        tests = [dict(name=name, properties=[dict(name='LABELS', value=['headless', 'nightly']),
                 dict(name='PROCESSORS', value=2 if scope == 'aws-selection' else 1)])
                 for scope, selected in names.items() for name in selected]
        (self.build / aws.PLAN).write_text(json.dumps(dict(tests=tests)))
        self.receipt = dict(schema=1, scope='combined-prepush', sourceCommit=self.sha, green=True,
                            checks=[dict(check=name, sourceCommit=self.sha, status='PASS', jobs=[])
                                    for name in sorted(reuse.CHECKS)])
        self.frozen = dict(sourceCommit=self.sha, owner=self.owner,
                           scopes=[dict(name=name, tests=selected) for name, selected in names.items()]
                           + [dict(name='mac-package-cold-seat')])
        self.jobs = {}
        for scope, selected in names.items():
            job, machine = 'job-' + scope, 'aws' if scope == 'aws-selection' else 'mini'
            next(row for row in self.receipt['checks'] if row['check'] == scope)['jobs'] = [job]
            metadata = dict(id=job, source=self.sha, owner=self.owner, state='done', terminal=True, submitted=self.now - 100)
            profile = dict(schema='native-ctest-profile/1', compiler_policy='recipe-installed-toolchain/1',
                           build_options='4' * 64, files={'node.py': '7' * 64, 'cluster_unit.py': '8' * 64,
                                                        'config.json': '9' * 64})
            native = dict(schema='native-ctest-job/1', kind='native-ctest', job=job, source=self.sha,
                          commit=self.sha, submitted=metadata['submitted'], finished=self.now - 50, state='done',
                          native_key='1' * 64,
                          expected_profiles={machine: profile},
                          plan=dict(tests=selected, machines=[machine], diagnostic_retry=False,
                                    filters=dict(R=None, E=None, L='nightly', LE='network')))
            suite = ET.Element('testsuite', name='dunecity-queue')
            props = ET.SubElement(suite, 'properties')
            for key, value in dict(queue_job=job, queue_state='done', source_commit=self.sha,
                                   native_job=json.dumps(native)).items():
                ET.SubElement(props, 'property', name=key, value=value)
            for index, name in enumerate(selected):
                case = ET.SubElement(suite, 'testcase', name=name, status='run')
                props = ET.SubElement(case, 'properties')
                identity = dict(source=self.sha, commit=self.sha, native_key='1' * 64,
                                harness_digest='2' * 64, config_digest='3' * 64, build_options='4' * 64,
                                platform='linux-x86_64' if machine == 'aws' else 'darwin-arm64',
                                toolchain=dict(CMAKE_C_COMPILER='5' * 64, CMAKE_CXX_COMPILER='6' * 64))
                proof = dict(schema='native-ctest-provenance/1', kind='native-ctest', job=job, test=name,
                             complete=True, attempts=[dict(attempt=job + '.' + str(index), machine=machine,
                             started=self.now - 90, finished=self.now - 60, status='Passed', identity=identity,
                             profile=profile, error=None if scope == 'mini-perf' else '')])
                for key, value in dict(machine=machine, attempts=machine + ':Passed', native_provenance=json.dumps(proof)).items():
                    ET.SubElement(props, 'property', name=key, value=value)
            path = self.build / (job + '.xml')
            ET.ElementTree(suite).write(path)
            self.jobs[job] = metadata, path
        self.state = self.build / 'state.json'
        self.reads = []

    def read(self, job, directory):
        self.reads.append(job)
        return self.jobs[job]

    def consume(self):
        (self.gate / 'receipt.json').write_text(json.dumps(self.receipt))
        (self.gate / 'submission.json').write_text(json.dumps(self.frozen))
        return reuse.consume(self.build, self.state, self.gate, self.sha, read=self.read, now=self.now)

    def test_exact_source_freezes_all_results_and_finish_never_reexecutes_cases(self):
        self.fixture()
        summary = self.consume()
        self.assertEqual({'quick', 'perf_regression', 'turret_drill_save'},
                         {case.get('name') for case in ET.parse(self.build / aws.RESULTS).iter('testcase')})
        qualified = automation.headless_qualification(self.build)
        self.assertEqual('success', qualified['status'])
        self.assertEqual(summary, qualified['combinedGateReuse'])
        def only_metadata(command, **kwargs):
            if Path(command[0]).name in ('dunecity-queue', 'ctest'):
                self.fail('Attempted to rerun imported native cases')
            automation.headless_qualification(self.build)
            return subprocess.CompletedProcess(command, 0)
        state = json.loads(self.state.read_text())
        aws.finish(self.build, state, 1, run=only_metadata)
        self.assertEqual(set(self.jobs), set(self.reads))
        (self.build / aws.RESULTS).write_text('<testsuite/>')
        with self.assertRaisesRegex(ValueError, 'changed after authentication'):
            aws.finish(self.build, state, 1, run=only_metadata)
        prepared = aws.prepare(self.sha, env=dict(GITHUB_RUN_ID='1', GITHUB_RUN_ATTEMPT='1',
                               DUNECITY_QUALIFICATION_GATE_ROOT=str(self.gate)),
                               run=lambda *args, **kwargs: self.fail('Started duplicate AWS preparation'))
        self.assertEqual({}, prepared['jobs'])
        self.assertIsNone(prepared['pin'])

    def test_unusable_evidence_never_becomes_qualification(self):
        for defect in ('stale-sha', 'stale-job', 'incomplete-plan', 'canonical-plan', 'duplicate-case',
                       'missing-case', 'local-label', 'partial', 'legacy', 'old', 'wrong-build', 'skipped', 'retry',
                       'missing-profile', 'profile-mismatch', 'build-options-mismatch', 'native-key-mismatch',
                       'attempt-error', 'missing-attempt-error'):
            with self.subTest(defect=defect):
                self.fixture()
                metadata, path = self.jobs['job-aws-selection']
                suite = ET.parse(path).getroot()
                case = suite.find('testcase')
                native_prop = suite.find("./properties/property[@name='native_job']")
                proof_prop = case.find("./properties/property[@name='native_provenance']")
                native, proof = json.loads(native_prop.get('value')), json.loads(proof_prop.get('value'))
                if defect == 'stale-sha': self.receipt['sourceCommit'] = 'b' * 40
                elif defect == 'stale-job': metadata['source'] = 'b' * 40
                elif defect == 'incomplete-plan': self.frozen['scopes'][2]['tests'] = []
                elif defect == 'canonical-plan': native['plan']['tests'] = []
                elif defect == 'duplicate-case': suite.append(case)
                elif defect == 'missing-case': suite.remove(case)
                elif defect == 'local-label': proof['kind'] = 'local-unsigned-reproduction'
                elif defect == 'partial': proof['complete'] = False
                elif defect == 'legacy': case.find('properties').remove(proof_prop)
                elif defect == 'old': metadata['submitted'] = native['submitted'] = self.now - reuse.MAX_AGE - 1
                elif defect == 'wrong-build': proof['attempts'][0]['identity']['commit'] = 'b' * 40
                elif defect == 'skipped': ET.SubElement(case, 'skipped')
                elif defect == 'retry': case.find("./properties/property[@name='attempts']").set('value', 'aws:Failed;aws:Passed')
                elif defect == 'missing-profile': native.pop('expected_profiles')
                elif defect == 'profile-mismatch': proof['attempts'][0]['profile']['files']['node.py'] = '0' * 64
                elif defect == 'build-options-mismatch': proof['attempts'][0]['identity']['build_options'] = '0' * 64
                elif defect == 'native-key-mismatch': proof['attempts'][0]['identity']['native_key'] = '0' * 64
                elif defect == 'attempt-error': proof['attempts'][0]['error'] = 'Native fixture metadata failed'
                elif defect == 'missing-attempt-error': proof['attempts'][0].pop('error')
                native_prop.set('value', json.dumps(native))
                proof_prop.set('value', json.dumps(proof))
                ET.ElementTree(suite).write(path)
                with self.assertRaises(ValueError):
                    self.consume()
                self.assertFalse((self.build / aws.RESULTS).exists())

    def test_frozen_receipt_still_expires_and_cannot_change_candidate(self):
        self.fixture()
        summary = self.consume()
        with self.assertRaisesRegex(ValueError, '24-hour'):
            reuse.verify_summary(summary, self.sha, now=self.now + reuse.MAX_AGE)
        with self.assertRaisesRegex(ValueError, 'identity differs'):
            reuse.verify_summary(summary, 'b' * 40, now=self.now)

    @unittest.skipIf(reuse.os.name == 'nt', 'Canonical Mini operator transport is POSIX-only')
    def test_caller_state_and_home_cannot_redirect_canonical_evidence(self):
        import pwd
        self.fixture()
        home = self.build / 'operator'
        launcher = home / '.local/bin/dunecity-queue'
        script = home / '.local/share/dunecity-runner/queue.py'
        launcher.parent.mkdir(parents=True)
        script.parent.mkdir(parents=True)
        launcher.write_bytes(reuse.LAUNCHER)
        launcher.chmod(0o700)
        script.write_text('import json,os,pathlib,sys\n'
                          'assert \"PYTHONPATH\" not in os.environ\n'
                          'assert os.environ[\"DUNECITY_QUEUE_STATE\"] == os.environ[\"HOME\"]+\"/.local/state/dunecity-queue\"\n'
                          'if sys.argv[1]==\"aws-window\": print(json.dumps({\"source\":\"canonical\"}))\n'
                          'else: pathlib.Path(sys.argv[-1]).write_text(\"<canonical/>\")\n')
        user = SimpleNamespace(pw_dir=str(home), pw_name='unit-operator')
        with patch.object(pwd, 'getpwuid', return_value=user):
            with patch.dict(reuse.os.environ, dict(DUNECITY_QUEUE_STATE=str(self.gate)), clear=True):
                with self.assertRaisesRegex(ValueError, 'noncanonical queue-state'):
                    reuse.load_job('job', self.build)
            with patch.dict(reuse.os.environ, dict(HOME=str(self.gate), PYTHONPATH=str(self.gate)), clear=True):
                metadata, xml = reuse.load_job('job', self.build)
                self.assertEqual('canonical', metadata['source'])
                self.assertEqual('<canonical/>', xml.read_text())


if __name__ == '__main__':
    unittest.main()
