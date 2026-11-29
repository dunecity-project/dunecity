import importlib.util
import json
from pathlib import Path
import subprocess
import unittest

spec = importlib.util.spec_from_file_location('routing', Path(__file__).resolve().parents[1] / 'qualification-routing.py')
routing = importlib.util.module_from_spec(spec)
spec.loader.exec_module(routing)


class RoutingTests(unittest.TestCase):
    def setUp(self):
        self.env = dict(CANDIDATE_SHA='a' * 40, GITHUB_REF_NAME='integrate/feature-batch',
                        GITHUB_REPOSITORY=routing.REPOSITORY, GITHUB_RUN_ID='123', GITHUB_RUN_ATTEMPT='2')
        self.calls, self.elapsed = [], 0

    def simulate(self, states, fail_dispatch=False, fail_cancel=False):
        states = iter(states)
        last = 'queued'

        def call(*args):
            nonlocal last
            self.calls.append(args)
            if args[:3] == ('gh', 'workflow', 'run'):
                if fail_dispatch:
                    raise subprocess.CalledProcessError(1, args)
                return ''
            if args[-1].endswith('/cancel'):
                if fail_cancel:
                    raise subprocess.CalledProcessError(1, args)
                return ''
            last = next(states, last)
            jobs = [] if last == 'missing' else [dict(name='qualify', status=last)]
            return json.dumps(dict(total_count=len(jobs), jobs=jobs))

        def sleep(seconds):
            self.elapsed += seconds

        routing.watch(self.env, call, lambda: self.elapsed, sleep)

    def test_available_or_completed_mini_never_retries_tests(self):
        for state in ('in_progress', 'completed'):
            with self.subTest(state=state):
                self.calls.clear()
                self.simulate(['queued', state])
                self.assertFalse(any(call[:3] == ('gh', 'workflow', 'run') for call in self.calls))

    def test_offline_or_unassigned_mini_gets_one_hosted_dispatch_then_cancel(self):
        for state in ('queued', 'missing'):
            with self.subTest(state=state):
                self.calls.clear(); self.elapsed = 0
                self.simulate([state])
                self.assertEqual(self.elapsed, routing.QUEUE_SECONDS)
                self.assertIn('backend=hosted', self.calls[-2])
                self.assertEqual(sum(call[:3] == ('gh', 'workflow', 'run') for call in self.calls), 1)
                self.assertTrue(self.calls[-1][-1].endswith('/runs/123/cancel'))

    def test_assignment_at_deadline_wins_over_fallback(self):
        self.simulate(['queued'] * 8 + ['in_progress'])
        self.assertEqual(self.elapsed, 120)
        self.assertFalse(any(call[:3] == ('gh', 'workflow', 'run') for call in self.calls))

    def test_failed_dispatch_does_not_cancel_the_original(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.simulate(['queued'], fail_dispatch=True)
        self.assertFalse(any(call[-1].endswith('/cancel') for call in self.calls))

    def test_failed_cancel_is_reported(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.simulate(['queued'], fail_cancel=True)

    def test_unknown_or_incomplete_job_state_fails_closed(self):
        for data in (dict(total_count=101, jobs=[]), dict(total_count=2, jobs=[dict(name='qualify', status='queued')]),
                     dict(total_count=2, jobs=[dict(name='qualify', status='queued')] * 2)):
            with self.subTest(data=data), self.assertRaises(ValueError):
                routing.watch(self.env, lambda *args: json.dumps(data))

    def test_untrusted_context_cannot_dispatch(self):
        for key, value in [('CANDIDATE_SHA', 'main'), ('GITHUB_REF_NAME', 'untrusted'),
                           ('GITHUB_REPOSITORY', 'fork/dunecity'), ('GITHUB_RUN_ID', '0'),
                           ('GITHUB_RUN_ATTEMPT', '1/other')]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                routing.context(dict(self.env, **{key: value}))

    def refusal(self, admitted, steps):
        calls = []
        def call(*args):
            calls.append(args)
            return json.dumps(dict(total_count=1, jobs=[dict(name='qualify', conclusion='failure', steps=steps)]))
        routing.refused(dict(self.env, MINI_ADMITTED=admitted), call)
        self.assertIn('backend=hosted', calls[-1])

    def test_known_refusal_and_pre_job_denial_can_fall_back(self):
        self.refusal('false', [dict(name='Report whether Mini qualification actually started', conclusion='success')])
        self.refusal('', [])

    def test_real_failure_or_lost_marker_output_cannot_fall_back(self):
        lane = dict(name='Qualify frozen staging source before production selection', status='completed', conclusion='failure')
        for admitted in ('true', '', 'false'):
            with self.subTest(admitted=admitted), self.assertRaisesRegex(ValueError, 'may have started'):
                self.refusal(admitted, [lane])


class LinuxSanitizerCacheTests(unittest.TestCase):
    def test_cache_reuses_only_compilation_and_never_skips_the_sanitizer_gate(self):
        workflow = (Path(__file__).resolve().parents[2] / '.github/workflows/build.yml').read_text()
        lane = workflow.split('  test-linux:\n', 1)[1].split('\n  build-emscripten:', 1)[0]
        for setting in ('CCACHE_DIR=%s/dunecity-linux-asan-ccache\\nCCACHE_BASEDIR=%s\\nCCACHE_COMPILERCHECK=content\\n',
                        '"$RUNNER_TEMP" "$GITHUB_WORKSPACE" >> "$GITHUB_ENV"',
                        'uses: hendrikmuhs/ccache-action@v1',
                        'key: linux-asan-v1-${{ runner.os }}', 'max-size: 2G',
                        '-DCMAKE_C_COMPILER_LAUNCHER=ccache', '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache',
                        '-DDUNECITY_BUILD_TESTS=ON', '-DDUNECITY_DIRECT_P2P=OFF',
                        '-DCMAKE_BUILD_TYPE=Debug', '-DDUNECITY_RELEASE_BUILD=OFF',
                        'ccache --zero-stats', 'ccache --show-stats'):
            self.assertIn(setting, lane)
        for target in ('dunelegacy_tests', 'network_wire_harness', 'relay_wire_harness',
                       'relay_session_tests', 'relay_http_transport_tests',
                       'desktop_updater_tests', 'renderer_initialization_tests'):
            self.assertIn(target, lane)
        self.assertIn('cmake --build build --parallel 2\n', lane)
        self.assertNotIn('CCACHE_SLOPPINESS', lane)
        self.assertNotIn('CCACHE_', lane.split('    steps:', 1)[0])
        run_tests = lane.split('      - name: Run tests\n', 1)[1]
        self.assertNotIn('if:', run_tests)
        self.assertIn('ASAN_OPTIONS: detect_stack_use_after_return=1:strict_string_checks=1:check_initialization_order=1',
                      run_tests)
        self.assertIn('UBSAN_OPTIONS: print_stacktrace=1', run_tests)
        self.assertIn('cores=$(getconf _NPROCESSORS_ONLN)', run_tests)
        self.assertIn('ASAN_CTEST_CORES=%s\\n', run_tests)
        self.assertIn('ctest --test-dir build --output-on-failure --no-tests=error --parallel "$cores" '
                      "-L '${{ needs.select-inputs.outputs.tier }}' -LE gui", run_tests)



class WindowsPackageReuseTests(unittest.TestCase):
    def test_windows_packages_are_produced_once_and_exact_ci_artifacts_are_reused(self):
        workflow = (Path(__file__).resolve().parents[2] / '.github/workflows/build.yml').read_text()
        lane = workflow.split('  build-windows:\n', 1)[1].split('\n  release-headless-qualification:', 1)[0]
        self.assertIn("github.event_name == 'push' && github.ref == 'refs/heads/integrate/feature-batch'", lane)
        reuse = lane.split('      - name: Reuse the green integration Windows packages\n', 1)[1]
        self.assertIn('run-id: ${{ needs.select-inputs.outputs.windows_run }}', reuse)
        self.assertIn('name: DuneCity-Windows-Installer', reuse)
        self.assertIn('digest-mismatch: error', reuse)
        self.assertIn('validate-windows-reuse --sha "$env:SOURCE_SHA" --run-id "$env:SOURCE_RUN"', reuse)
        for name in ('Install NSIS', 'Preflight Windows installer configuration',
                     'Check installer desktop shortcut', 'Initialise the MSVC x64 toolchain',
                     'Install sccache', 'Setup vcpkg', 'Configure CMake', 'Build',
                     'Check nested game stack budgets', 'Verify secure relay support'):
            step = lane.split('      - name: ' + name + '\n', 1)[1].split('\n      - ', 1)[0]
            self.assertIn("if: needs.select-inputs.outputs.windows_run == ''", step)
        for name in ('Create Installer Package', 'Record Windows package inputs'):
            step = lane.split('      - name: ' + name + '\n', 1)[1].split('\n      - ', 1)[0]
            self.assertIn("env.PACKAGE_BUILD == 'true'", step)
            self.assertIn("needs.select-inputs.outputs.windows_run == ''", step)
            self.assertIn('inputs.windows_cache_probe != true', step)
        self.assertIn('staging-nightly', workflow.split('  dev-release:\n', 1)[1])

class SkirmishShardCoverageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        path = Path(__file__).resolve().parents[1] / 'check-skirmish-shards.py'
        module_spec = importlib.util.spec_from_file_location('skirmish_shards', path)
        cls.shards = importlib.util.module_from_spec(module_spec)
        module_spec.loader.exec_module(cls.shards)

    def test_exact_disjoint_case_partition(self):
        self.shards.require_complete_partition(['a', 'b', 'c', 'd'], [['a'], ['b'], ['c'], ['d']])

    def test_missing_case_fails(self):
        with self.assertRaises(ValueError):
            self.shards.require_complete_partition(['a', 'b'], [['a']])

    def test_repeated_case_fails(self):
        with self.assertRaises(ValueError):
            self.shards.require_complete_partition(['a', 'b'], [['a'], ['a', 'b']])

    def test_extra_case_fails(self):
        with self.assertRaises(ValueError):
            self.shards.require_complete_partition(['a'], [['a', 'b']])

    def test_empty_shard_fails(self):
        with self.assertRaises(ValueError):
            self.shards.require_complete_partition(['a'], [['a'], []])

    def test_stable_four_shard_registration_keeps_selector_and_environment(self):
        cmake = (Path(__file__).resolve().parents[2] / 'tests/CMakeLists.txt').read_text()
        self.assertIn('set(SKIRMISH_INTEGRATION_SHARDS 4)', cmake)
        self.assertIn('NAME skirmish_generator_tests_${shard}', cmake)
        self.assertIn('--order decl --shard-count ${SKIRMISH_INTEGRATION_SHARDS} --shard-index ${shard}', cmake)
        self.assertIn('${SKIRMISH_INTEGRATION_TESTS} ${SKIRMISH_SWEEP_TESTS}', cmake)
        self.assertNotIn('NAME skirmish_generator_tests COMMAND', cmake)


if __name__ == '__main__':
    unittest.main()
