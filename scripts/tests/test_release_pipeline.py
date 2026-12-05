"""Offline artifact and retry boundaries; no release, signing key or Apple access."""
import argparse
from contextlib import redirect_stdout
import copy
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('pipeline_release', ROOT / 'scripts/release-automation.py')
release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release)
SHA = 'a' * 40
VERSION = release.re.search(r'project\(DuneCity VERSION ([0-9.]+)', (ROOT / 'CMakeLists.txt').read_text())[1]


class PipelineTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.env = patch.dict(os.environ, GITHUB_RUN_ID='71', GITHUB_RUN_ATTEMPT='2',
                              GITHUB_SHA=SHA, GITHUB_REF_NAME='v' + VERSION,
                              DUNECITY_RELEASE_BUILD='ON', RUNNER_TEMP=str(self.root))
        self.env.start()
        self.addCleanup(self.env.stop)

    @unittest.skipUnless(shutil.which('brotli'), 'Brotli CLI required for actual encoding')
    def test_q11_encodes_all_six_exact_sources_including_split_data(self):
        build = dict(sourceCommit=SHA, sha256={}, split={'dunecity.data': ['data.part-000', 'data.part-001']})
        sources = {}
        for name in release.BROWSER_COMPRESSED:
            sources[name] = (name.encode() + b'\x00\xff') * 100
            build['sha256'][name] = hashlib.sha256(sources[name]).hexdigest()
            if name != 'dunecity.data':
                (self.root / name).write_bytes(sources[name])
        (self.root / 'data.part-000').write_bytes(sources['dunecity.data'][:317])
        (self.root / 'data.part-001').write_bytes(sources['dunecity.data'][317:])
        release.write_json(self.root / 'build.json', build)
        release.precompress_browser(argparse.Namespace(directory=self.root))
        manifest = json.loads((self.root / 'browser-precompressed.json').read_text())
        self.assertEqual(manifest['recipe'], 'brotli-q11-v1')
        self.assertEqual(manifest['sourceCommit'], SHA)
        self.assertEqual(set(manifest['files']), set(sources))
        for name, source in sources.items():
            encoded = self.root / (name + '.br')
            self.assertEqual(subprocess.check_output(['brotli', '--decompress', '--stdout', str(encoded)]), source)
            self.assertEqual(manifest['files'][name], dict(sourceSha256=build['sha256'][name],
                                                         encodedSha256=release.digest(encoded)))
        self.assertFalse((self.root / 'dunecity.data').exists(), 'large data must stay split')
        self.assertEqual(json.loads((self.root / 'build.json').read_text()), build)

    @unittest.skipUnless(shutil.which('brotli'), 'Brotli CLI required for actual encoding')
    def test_changed_browser_source_never_emits_a_valid_compression_manifest(self):
        (self.root / 'dunecity.data').write_bytes(b'changed')
        release.write_json(self.root / 'build.json', dict(sourceCommit=SHA, sha256={'dunecity.data': '0' * 64}))
        with self.assertRaisesRegex(ValueError, 'changed during precompression'):
            release.precompress_browser(argparse.Namespace(directory=self.root))
        self.assertFalse((self.root / 'browser-precompressed.json').exists())

    def update_inputs(self):
        for platform, (_, suffix) in release.UPDATE_PLATFORMS.items():
            (self.root / ('DuneCity-' + VERSION + '-' + suffix)).write_bytes(platform.encode())
            with patch.object(release, 'run', return_value=SHA):
                release.freeze_update_input(argparse.Namespace(platform=platform, directory=self.root,
                    output=self.root / ('DuneCity-Update-input-' + platform)))

    def update_api(self, path):
        if '/jobs?' in path:
            return dict(jobs=[dict(name=name, conclusion='success') for name, _ in release.UPDATE_PLATFORMS.values()])
        return dict(path=release.BUILD_WORKFLOW, event='push', head_sha=SHA, head_branch='v' + VERSION)

    def test_feed_inputs_bind_all_three_files_and_successful_original_attempts(self):
        self.update_inputs()
        with patch.object(release, 'run', return_value=SHA), patch.object(release, 'api', side_effect=self.update_api):
            release.validate_update_inputs(argparse.Namespace(directory=self.root))
            os.environ['GITHUB_RUN_ATTEMPT'] = '3'
            release.validate_update_inputs(argparse.Namespace(directory=self.root))
            root = self.root / 'DuneCity-Update-input-windows-x64'
            path = root / 'input.json'
            original = json.loads(path.read_text())
            for changes in (dict(sourceCommit='b' * 40), dict(runId='72'), dict(runAttempt='4'),
                            dict(sha256='0' * 64), dict(filename='../foreign')):
                release.write_json(path, dict(original, **changes))
                with self.subTest(changes=changes), self.assertRaises(ValueError):
                    release.validate_update_inputs(argparse.Namespace(directory=self.root))
            release.write_json(path, original)
            (root / original['filename']).unlink()
            with self.assertRaises(ValueError):
                release.validate_update_inputs(argparse.Namespace(directory=self.root))

    def test_dev_packages_and_failed_producers_cannot_reach_the_local_feed_key(self):
        with patch.dict(os.environ, DUNECITY_RELEASE_BUILD='OFF'), self.assertRaises(ValueError):
            release.freeze_update_input(argparse.Namespace(platform='windows-x64', directory=self.root,
                                                          output=self.root / 'dev'))
        self.update_inputs()
        with patch.object(release, 'run', return_value=SHA), patch.object(release, 'api', side_effect=lambda path:
                dict(jobs=[]) if '/jobs?' in path else self.update_api(path)), self.assertRaises(ValueError):
            release.validate_update_inputs(argparse.Namespace(directory=self.root))

    def checkpoint(self):
        original = self.root / 'original'
        original.mkdir()
        (original / 'macos-pointer-pending').touch()
        packages = {}
        for extension in ('zip', 'dmg'):
            path = original / f'DuneCity-{VERSION}-macOS.{extension}'
            path.write_bytes(('immutable signed/stapled ' + extension).encode())
            packages[path.name] = release.digest(path)
        release.write_json(original / 'macos-signing.json', dict(sourceCommit=SHA, identity=release.MAC_IDENTITY,
                           runId='71', runAttempt=2, sha256=packages))
        compiler_hashes = {name + ':FILEPATH': 'f' * 64 for name in
                           ('CMAKE_C_COMPILER', 'CMAKE_CXX_COMPILER', 'CMAKE_TOOLCHAIN_FILE')}
        release.write_json(original / 'build-inputs-macos-arm64.json', dict(sourceCommit=SHA, releaseBuild='ON',
            platform='macos-arm64', runnerEnvironment='self-hosted', runnerArchitecture='ARM64',
            sourceRunId='71', sourceRunAttempt='2', configuration={'DUNECITY_RELEASE_BUILD:BOOL': 'ON',
            **{key: '/producer/compiler' for key in compiler_hashes}}, toolchainFileSha256=compiler_hashes))
        pointer = dict(producer=dict(runId='71', runAttempt='2'), source=dict(commit=SHA),
                       inputs=dict(context={'/producer/compiler': 'f' * 64}),
                       candidate=dict(package=f'DuneCity-{VERSION}-macOS.zip',
                                      packageSha256=packages[f'DuneCity-{VERSION}-macOS.zip']))
        with tarfile.open(original / 'pointer-fixture.tar.gz', 'w:gz') as archive:
            for name, data in (('receipt.json', json.dumps(pointer).encode()), ('menu-probe', b'fixture')):
                item = tarfile.TarInfo(name)
                item.size = len(data)
                archive.addfile(item, io.BytesIO(data))
        with patch.object(release, 'run', return_value=SHA):
            release.record_macos_resume(argparse.Namespace(directory=original))
        return original

    def test_late_checkpoint_rejects_package_source_recipe_and_toolchain_drift(self):
        original = self.checkpoint()
        receipt, paths = release.macos_checkpoint(original, SHA, '71')
        with self.assertRaises(ValueError):
            release.macos_checkpoint(original, 'b' * 40, '71')
        package = paths[f'DuneCity-{VERSION}-macOS.zip']
        before = package.read_bytes()
        package.write_bytes(b'tampered')
        with self.assertRaisesRegex(ValueError, 'digest mismatch'):
            release.macos_checkpoint(original, SHA, '71')
        package.write_bytes(before)
        build = paths['build-inputs-macos-arm64.json']
        metadata = json.loads(build.read_text())
        metadata['toolchainFileSha256']['CMAKE_CXX_COMPILER:FILEPATH'] = '0' * 64
        release.write_json(build, metadata)
        receipt['sha256'][build.name] = release.digest(build)
        release.write_json(original / release.MAC_RESUME, receipt)
        with self.assertRaisesRegex(ValueError, 'differs from its producer SDK/SDL'):
            release.macos_checkpoint(original, SHA, '71')

    def test_only_late_pointer_failures_create_recovery_authority(self):
        release.record_macos_resume(argparse.Namespace(directory=self.root))
        self.assertFalse((self.root / release.MAC_RESUME).exists())
        original = self.checkpoint()
        receipt = json.loads((original / release.MAC_RESUME).read_text())
        receipt['recipeSha256'][release.BUILD_WORKFLOW] = '0' * 64
        release.write_json(original / release.MAC_RESUME, receipt)
        with self.assertRaisesRegex(ValueError, 'recipe mismatch'):
            release.macos_checkpoint(original, SHA, '71')

    def test_retry_downloads_authenticated_original_bytes_and_never_resigns(self):
        original = self.checkpoint()
        payloads, artifacts = {}, []
        for identifier, name, files in ((1, 'DuneCity-macOS-failed-packages-2', list(original.glob('*'))),
                (2, f'DuneCity-macOS-pointer-fixture-{SHA}-2', [original / 'pointer-fixture.tar.gz'])):
            raw = io.BytesIO()
            with zipfile.ZipFile(raw, 'w') as archive:
                for path in files:
                    archive.write(path, path.name)
            payloads[identifier] = raw.getvalue()
            artifacts.append(dict(id=identifier, name=name, expired=False, size_in_bytes=len(raw.getvalue()),
                                  digest='sha256:' + hashlib.sha256(raw.getvalue()).hexdigest()))
        def api(path):
            if '/artifacts?' in path: return dict(artifacts=artifacts)
            if '/jobs?' in path: return dict(jobs=[dict(name='build-macos', conclusion='failure')])
            return dict(path=release.BUILD_WORKFLOW, event='push', head_sha=SHA, head_branch='v' + VERSION)
        def download(command, stdout, **_):
            stdout.write(payloads[int(command[-1].split('/')[-2])])
        os.environ['GITHUB_RUN_ATTEMPT'] = '3'
        restored = self.root / 'restored'
        with patch.object(release, 'api', side_effect=api), patch.object(release, 'resolve_tag', return_value=SHA), \
             patch.object(release.subprocess, 'run', side_effect=download), redirect_stdout(io.StringIO()):
            release.restore_macos_resume(argparse.Namespace(directory=restored))
        output, gate = self.root / 'output', self.root / 'gate'
        gate.mkdir()
        commands = []
        def execute(command, **_):
            commands.append(command)
            if 'tests/menu/run-menu-probe.py' in command:
                release.write_json(gate / 'gate-status.json', dict(status='passed', releaseGateSatisfied=True))
            return subprocess.CompletedProcess(command, 0, '', 'Authority=' + release.MAC_IDENTITY + '\nTeamIdentifier=34X7AYJZ93\n')
        with patch.object(release.subprocess, 'run', side_effect=execute), redirect_stdout(io.StringIO()):
            release.complete_macos_resume(argparse.Namespace(directory=restored, output=output, pointer_output=gate))
        for path in output.glob('*-macOS.*'):
            self.assertEqual(path.read_bytes(), (original / path.name).read_bytes())
        self.assertTrue(any('tests/menu/run-menu-probe.py' in command for command in commands))
        self.assertFalse(any('--sign' in command or 'notarytool' in command or '--build' in command
                             or 'staple' in command for command in commands))
        self.assertEqual(json.loads((output / release.MAC_RESUME).read_text())['producerAttempt'], 2)
        with patch.object(release.subprocess, 'run') as command, self.assertRaises(ValueError):
            release.actions_archive(dict(artifacts[0], expired=True), self.root / 'expired.zip')
        command.assert_not_called()
        commands.clear()
        def reject_staple(command, **kwargs):
            if command[:3] == ['xcrun', 'stapler', 'validate']:
                raise subprocess.CalledProcessError(1, command)
            return execute(command, **kwargs)
        with patch.object(release.subprocess, 'run', side_effect=reject_staple), \
             redirect_stdout(io.StringIO()), self.assertRaises(subprocess.CalledProcessError):
            release.complete_macos_resume(argparse.Namespace(directory=restored, output=output, pointer_output=gate))
        self.assertFalse(any('tests/menu/run-menu-probe.py' in command for command in commands))

    def test_checkpoint_transport_rejects_changed_bytes_and_path_escape(self):
        payload = b'immutable artifact envelope'
        metadata = dict(id=1, expired=False, digest='sha256:' + hashlib.sha256(payload).hexdigest(),
                        size_in_bytes=len(payload))
        with patch.object(release.subprocess, 'run', side_effect=lambda *_, **kwargs: kwargs['stdout'].write(b'changed')), \
             self.assertRaisesRegex(ValueError, 'digest/size mismatch'):
            release.actions_archive(metadata, self.root / 'download.zip')
        for index, name in enumerate(('../escape', '/absolute')):
            raw = self.root / 'unsafe.zip'
            with zipfile.ZipFile(raw, 'w') as archive:
                archive.writestr(name, b'foreign')
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'Unsafe Actions'):
                release.unpack_actions(raw, self.root / ('extracted-' + str(index)))


    def test_failed_phase_timings_survive_the_exception(self):
        path = self.root / 'timings.tsv'
        with patch.object(release.time, 'monotonic', side_effect=[10.0, 12.5]), redirect_stdout(io.StringIO()):
            with self.assertRaises(RuntimeError), release.mac_phase('pointer-gate', path):
                raise RuntimeError('real gate failure')
        self.assertEqual(path.read_text(), 'pointer-gate\t2.500\t1\n')

    def test_cache_warming_requires_main_scope_and_never_selects_official_packages(self):
        event = self.root / 'event.json'
        release.write_json(event, dict(inputs=dict(dependency_cache_sha=SHA)))
        args = argparse.Namespace(output=self.root / 'selection.json')
        with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_EVENT_NAME='workflow_dispatch',
                        GITHUB_REF='refs/heads/main'), patch.object(release, 'api', return_value=dict(sha=SHA)), \
             redirect_stdout(io.StringIO()):
            release.plan(args)
            selected = json.loads(args.output.read_text())
            self.assertEqual(selected['sha'], SHA)
            self.assertFalse(selected['package'] or selected['stable'] or selected['staging'])
            with patch.dict(os.environ, GITHUB_REF='refs/heads/integrate/feature-batch'), self.assertRaises(ValueError):
                release.plan(args)


if __name__ == '__main__':
    unittest.main()
