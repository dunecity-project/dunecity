import argparse
import base64
import copy
from contextlib import redirect_stdout
import datetime as dt
import importlib.util
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile
import unittest
import zipfile
from unittest.mock import patch

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

ROOT = Path(__file__).resolve().parents[2]


def load(name, filename):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


automation = load('release_automation', 'release-automation.py')
updates = load('release_updates', 'prepare-desktop-updates.py')
SHA = 'a' * 40
OTHER = 'b' * 40
VERSION = re.search(r'project\(DuneCity VERSION ([0-9.]+)', (ROOT / 'CMakeLists.txt').read_text())[1]


def browser_fixture(root, sha=SHA, channel='staging'):
    root.mkdir(parents=True, exist_ok=True)
    names = ['index.html', 'shell.js', 'shell.css', 'p2p-direct.js',
             'dunecity.js', 'dunecity.wasm', 'dunecity.data']
    for name in names:
        (root / name).write_bytes(('browser fixture ' + name).encode())
    (root / '.htaccess').write_text("Header always set Content-Security-Policy \"default-src 'none'\"\n")
    build = dict(sourceCommit=sha, version=VERSION, channel=channel,
                 releaseBuild='OFF' if channel == 'staging' else 'ON', artifacts=names,
                 sha256={name: automation.digest(root / name) for name in names})
    automation.write_json(root / 'build.json', build)
    return build


def qualification_fixture(destination, aws=True):
    """Real receipt/JUnit validation with only GitHub and build transport replaced."""
    games = ['quantbot_all_against_atreides', 'quantbot_scenario_matrix',
             'quantbot_ffa_army_deploys', 'dune2r_ai_all_against_atreides']
    names = games + ['mini_quick_check']
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        automation.write_json(root / automation.HEADLESS_PLAN, {'tests': [
            dict(name=name, properties=[dict(name='LABELS', value=['headless', 'nightly'])]
                 + ([dict(name='PROCESSORS', value=2)] if name in games else [])) for name in names]})
        tree = automation.ET.Element('testsuite')
        for name in names:
            case = automation.ET.SubElement(tree, 'testcase', name=name, status='run')
            if aws and name in games:
                properties = automation.ET.SubElement(case, 'properties')
                for key, value in (('queue_job', 'aws-qualification-fixture'),
                                   ('source_commit', SHA), ('attempts', 'aws:Passed')):
                    automation.ET.SubElement(properties, 'property', name=key, value=value)
        (root / automation.HEADLESS_RESULTS).write_text(automation.ET.tostring(tree, encoding='unicode'))
        (root / 'CMakeCache.txt').write_text('DUNECITY_RELEASE_BUILD:BOOL=OFF\nDUNECITY_BUILD_TESTS:BOOL=ON\n')
        with patch.dict(os.environ, DUNECITY_RELEASE_BUILD='OFF', PACKAGE_BUILD='false',
                        GITHUB_RUN_ID='71', GITHUB_RUN_ATTEMPT='1', RUNNER_NAME='mini-test',
                        RUNNER_ENVIRONMENT='self-hosted', RUNNER_ARCH='ARM64',
                        ImageOS='macos15', ImageVersion='fixture-image'), \
             patch.object(automation, 'exception_policy', return_value={}), \
             patch.object(automation, 'run', side_effect=lambda *command: SHA if command[0] == 'git' else 'cmake fixture'):
            automation.record_build(argparse.Namespace(platform='macos-arm64-headless-qualification',
                build_root=root, output=root / automation.HEADLESS_RECEIPT))
        destination.mkdir(parents=True, exist_ok=True)
        for name in automation.QUALIFY_FILES:
            shutil.copyfile(root / name, destination / name)
    receipt = json.loads((destination / automation.HEADLESS_RECEIPT).read_text())
    producer = dict(id=71, run_attempt=1, workflow_id=7, path=automation.QUALIFY_WORKFLOW,
                    status='completed', conclusion='success', event='workflow_run',
                    head_branch='main', head_sha=OTHER, head_repository={'full_name': automation.repository()},
                    display_title='Qualify ' + SHA)
    raw = io.BytesIO()
    with zipfile.ZipFile(raw, 'w') as archive:
        for name in automation.QUALIFY_FILES:
            archive.writestr(name, (destination / name).read_bytes())
    archive_bytes = raw.getvalue()
    responses = {
        'actions/runs/71/attempts/1': producer,
        'actions/runs/71/attempts/1/jobs?per_page=100': {'jobs': [
            dict(name=name, conclusion='success', runner_name='mini-test',
                 labels=['self-hosted', 'macOS', 'ARM64', 'dunecity-builder'])
            for name in ('select-candidate', 'qualify')]},
        'actions/workflows/qualify-release.yml': {'id': 7},
        'actions/runs/71/artifacts?per_page=100': {'total_count': 1, 'artifacts': [
            dict(id=73, name=automation.QUALIFY_ARTIFACT + '-1', expired=False,
                 size_in_bytes=len(archive_bytes), digest='sha256:' + hashlib.sha256(archive_bytes).hexdigest())]},
        'actions/workflows/qualify-release.yml/runs?status=success&per_page=100&page=1': {'workflow_runs': [producer]},
        'actions/workflows/qualify-release.yml/runs?per_page=100': {'workflow_runs': [producer]},
    }
    prefix = f'repos/{automation.repository()}/'
    def read(*command):
        if command[:2] != ('gh', 'api'):
            raise AssertionError(command)
        suffix = command[2].removeprefix(prefix)
        if suffix == 'actions/artifacts/73/zip':
            return archive_bytes
        if suffix.startswith('contents/' + automation.QUALIFY_WORKFLOW + '?ref='):
            return b'{"sha":"same-qualified-workflow-blob"}'
        return json.dumps(responses[suffix]).encode()
    return receipt, read


class StagingSelectionTests(unittest.TestCase):
    def test_snapshot_identity_is_immutable_and_requires_full_sha(self):
        self.assertEqual(automation.snapshot_tag(SHA), automation.snapshot_tag(SHA))
        self.assertNotEqual(automation.snapshot_tag(SHA), automation.snapshot_tag(OTHER))
        self.assertTrue(automation.snapshot_tag(SHA).startswith('staging-' + SHA + '-'))
        for value in ('main', 'abc12345', SHA.upper(), SHA + '\n'):
            with self.subTest(value=value), self.assertRaises(ValueError):
                automation.snapshot_tag(value)

    def test_existing_snapshot_is_not_rebuilt_even_on_manual_request(self):
        selected, reason = automation.package_decision(SHA, True, {'draft': False})
        self.assertFalse(selected)
        self.assertIn('no-new-inputs', reason)

    def test_current_red_head_never_falls_back_to_previous_green(self):
        selected, reason = automation.package_decision(SHA, False, None)
        self.assertFalse(selected)
        self.assertIn(SHA, reason)

    def test_distinct_green_inputs_are_immediately_eligible(self):
        self.assertTrue(automation.package_decision(SHA, True, None)[0])
        self.assertTrue(automation.package_decision(OTHER, True, None)[0])

    def test_recent_publication_does_not_delay_manual_or_automatic_qualified_inputs(self):
        recent = dict(id=9, display_title='Staging packages ' + OTHER,
                      created_at=dt.datetime.now(dt.timezone.utc).isoformat())
        source = dict(id=7, head_sha=SHA, head_branch=automation.STAGING,
                      event='push', conclusion='success', display_title='CI integration',
                      workflow_id=1)
        jobs = [dict(name=name, conclusion='success') for name in automation.CI_JOBS]
        for manual, receipt, existing, green, expected in (
                (True, '', None, True, True), (True, '7', None, True, True),
                (False, '', None, True, True), (True, '7', {'draft': False}, True, False),
                (True, '7', {'draft': True}, True, False), (True, '7', None, False, False)):
            with self.subTest(manual=manual, receipt=receipt, existing=existing, green=green), \
                 tempfile.TemporaryDirectory() as directory:
                event = Path(directory) / 'event.json'
                automation.write_json(event, {'inputs': {'staging_sha': SHA, 'integration_run_id': receipt}}
                                      if manual else {'schedule': '17 */2 * * *'})
                selected = Path(directory) / 'selection.json'
                def read(path):
                    if path.endswith('/jobs?per_page=100'):
                        return {'jobs': jobs if green else jobs[:-1]}
                    if path.endswith('/actions/runs/7'):
                        return source
                    if path.endswith('/actions/workflows/build.yml'):
                        return {'id': 1}
                    return {'object': {'sha': SHA}}
                with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event),
                                GITHUB_EVENT_NAME='workflow_dispatch' if manual else 'schedule',
                                GITHUB_REF='refs/heads/main', GITHUB_SHA=OTHER, GITHUB_RUN_ID='8',
                                GITHUB_OUTPUT='', GITHUB_STEP_SUMMARY=''), \
                     patch.object(automation, 'api', side_effect=read), \
                     patch.object(automation, 'workflow_runs', return_value=[source, recent]), \
                     patch.object(automation, 'optional_release', return_value=existing), \
                     patch.object(automation, 'require_unretired_staging'), \
                     patch.object(automation, 'reusable_macos_run', return_value='7'), \
                     patch.object(automation, 'reusable_windows_run', return_value='7'):
                    automation.plan(argparse.Namespace(output=selected))
                result = json.loads(selected.read_text())
                self.assertEqual(result['package'], expected)
                self.assertEqual(result['macos_run'], '7' if expected else '')
                self.assertEqual(result['windows_run'], '7' if expected else '')

    def test_mac_reuse_requires_green_source_and_one_unexpired_artifact(self):
        for artifacts, expected in (
                ([], ''), ([dict(name='DuneCity-macOS-DMG', expired=True)], ''),
                ([dict(name='DuneCity-macOS-DMG', expired=False)], '7'),
                ([dict(name='DuneCity-macOS-DMG', expired=False)] * 2, '')):
            with self.subTest(artifacts=artifacts), \
                 patch.object(automation, 'qualification_for', return_value={'id': 7}) as qualify, \
                 patch.object(automation, 'api', return_value={'artifacts': artifacts}):
                self.assertEqual(automation.reusable_macos_run(SHA), expected)
                qualify.assert_called_once_with(SHA)
        with patch.object(automation, 'qualification_for', side_effect=ValueError('not green')), \
             self.assertRaisesRegex(ValueError, 'not green'):
            automation.reusable_macos_run(SHA)

    def test_windows_reuse_requires_green_source_and_one_unexpired_artifact(self):
        for artifacts, expected in (
                ([], ''), ([dict(name='DuneCity-Windows-Installer', expired=True)], ''),
                ([dict(name='DuneCity-Windows-Installer', expired=False)], '7'),
                ([dict(name='DuneCity-Windows-Installer', expired=False)] * 2, ''),
                ([dict(name='DuneCity-macOS-DMG', expired=False)], '')):
            with self.subTest(artifacts=artifacts), \
                 patch.object(automation, 'qualification_for', return_value={'id': 7}) as qualify, \
                 patch.object(automation, 'api', return_value={'artifacts': artifacts}):
                self.assertEqual(automation.reusable_windows_run(SHA), expected)
                qualify.assert_called_once_with(SHA)
        with patch.object(automation, 'qualification_for', side_effect=ValueError('not green')), \
             self.assertRaisesRegex(ValueError, 'not green'):
            automation.reusable_windows_run(SHA)

    def windows_packages(self, root):
        names = {name for name in automation.desktop_names(VERSION) if '-Windows-' in name}
        for name in names:
            (root / name).write_bytes(('original package ' + name).encode())
        metadata = dict(sourceCommit=SHA, platform='windows-x64', releaseBuild='OFF',
                        sourceRunId='7', sourceRunAttempt='2',
                        configuration={'CMAKE_BUILD_TYPE:STRING': 'Release',
                                       'DUNECITY_RELEASE_BUILD:BOOL': 'OFF',
                                       'DUNECITY_ENABLE_PCH:BOOL': 'OFF'},
                        packageSha256={name: automation.digest(root / name) for name in names})
        automation.write_json(root / 'build-inputs-windows-x64.json', metadata)
        return metadata

    def test_windows_reuse_keeps_original_producer_bytes_and_configuration(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.windows_packages(root)
            before = {path.name: path.read_bytes() for path in root.iterdir()}
            with patch.object(automation, 'qualification_for', return_value={'id': 7, 'run_attempt': 2}) as qualify:
                automation.validate_windows_reuse(argparse.Namespace(sha=SHA, run_id=7, directory=root))
            qualify.assert_called_once_with(SHA)
            self.assertEqual({path.name: path.read_bytes() for path in root.iterdir()}, before)

    def test_windows_producer_records_actual_package_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            expected = self.windows_packages(root)
            (root / 'CMakeCache.txt').write_text(''.join(
                key + '=' + value + '\n' for key, value in expected['configuration'].items()))
            output = root / 'build-inputs-windows-x64.json'
            with patch.dict(os.environ, GITHUB_RUN_ID='7', GITHUB_RUN_ATTEMPT='2',
                            DUNECITY_RELEASE_BUILD='OFF', ImageVersion='test-image'), \
                 patch.object(automation, 'run', side_effect=lambda *cmd:
                              SHA if cmd[:2] == ('git', 'rev-parse') else 'cmake version 3.31.8'):
                automation.record_build(argparse.Namespace(platform='windows-x64', build_root=root, output=output))
            actual = json.loads(output.read_text())
            for key in ('sourceCommit', 'platform', 'releaseBuild', 'sourceRunId',
                        'sourceRunAttempt', 'configuration', 'packageSha256'):
                self.assertEqual(actual[key], expected[key])

    def test_windows_reuse_rejects_wrong_source_run_attempt_configuration_or_bytes(self):
        for change in ('sha', 'platform', 'run', 'attempt', 'official', 'debug', 'pch',
                       'corrupt', 'missing', 'extra', 'digest'):
            with self.subTest(change=change), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                metadata = self.windows_packages(root)
                name = next(iter(metadata['packageSha256']))
                if change == 'sha': metadata['sourceCommit'] = OTHER
                elif change == 'platform': metadata['platform'] = 'windows-arm64'
                elif change == 'run': metadata['sourceRunId'] = 8
                elif change == 'attempt': metadata['sourceRunAttempt'] = 1
                elif change == 'official': metadata['releaseBuild'] = 'ON'
                elif change == 'debug': metadata['configuration']['CMAKE_BUILD_TYPE:STRING'] = 'Debug'
                elif change == 'pch': metadata['configuration']['DUNECITY_ENABLE_PCH:BOOL'] = 'ON'
                elif change == 'corrupt': (root / name).write_bytes(b'changed package')
                elif change == 'missing': (root / name).unlink()
                elif change == 'extra': (root / 'unqualified.exe').write_bytes(b'extra')
                elif change == 'digest': metadata['packageSha256'][name] = '0' * 64
                automation.write_json(root / 'build-inputs-windows-x64.json', metadata)
                with patch.object(automation, 'qualification_for', return_value={'id': 7, 'run_attempt': 2}), \
                     self.assertRaises(ValueError):
                    automation.validate_windows_reuse(argparse.Namespace(sha=SHA, run_id=7, directory=root))

    def test_receipt_requires_every_platform_and_test_job_at_the_exact_source(self):
        source = dict(head_sha=SHA, head_branch=automation.STAGING, event='push')
        names = ['test-linux', 'relay-tests', 'signaling-tests', 'build-emscripten',
                 'build-windows', 'build-linux', 'build-macos']
        jobs = [dict(name=name, conclusion='success') for name in names]
        self.assertTrue(automation.integration_green(source, jobs, SHA))
        self.assertFalse(automation.integration_green(source, jobs[:-1], SHA))
        jobs[-1]['conclusion'] = 'failure'
        self.assertFalse(automation.integration_green(source, jobs, SHA))
        jobs[-1]['conclusion'] = 'success'
        self.assertFalse(automation.integration_green(source, jobs, OTHER))
        source['event'] = 'pull_request'
        self.assertFalse(automation.integration_green(source, jobs, SHA))

    def scheduled_plan(self, directory, nightly=False, existing=None):
        event = Path(directory) / 'event.json'
        automation.write_json(event, {'schedule': '47 3 * * *' if nightly else '17 */2 * * *'})
        selected = Path(directory) / 'selection.json'
        runs = [dict(id=7, head_sha=SHA, head_branch=automation.STAGING,
                     event='push', conclusion='success', display_title='CI integration')]
        with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_EVENT_NAME='schedule',
                        GITHUB_REF='refs/heads/main', GITHUB_SHA=OTHER, GITHUB_RUN_ID='8',
                        GITHUB_OUTPUT='', GITHUB_STEP_SUMMARY=''), \
             patch.object(automation, 'api', return_value={'object': {'sha': SHA}}), \
             patch.object(automation, 'workflow_runs', return_value=runs), \
             patch.object(automation.subprocess, 'run', return_value=subprocess.CompletedProcess([], 1, '', 'HTTP 404')), \
             patch.object(automation, 'reusable_macos_run', return_value='') as reuse, \
             patch.object(automation, 'reusable_windows_run', return_value='') as windows_reuse, \
             patch.object(automation, 'optional_release', return_value=existing):
            automation.plan(argparse.Namespace(output=selected))
            if nightly:
                reuse.assert_not_called()
                windows_reuse.assert_not_called()
        return json.loads(selected.read_text())

    def test_schedule_explicitly_selects_staging_not_default_branch_source(self):
        with tempfile.TemporaryDirectory() as directory:
            selected = self.scheduled_plan(directory)
            self.assertEqual(selected['sha'], SHA)
            self.assertTrue(selected['staging'])
            self.assertTrue(selected['package'])
            self.assertFalse(selected['stable'])

    def test_daily_nightly_still_runs_without_repackaging_unchanged_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            selected = self.scheduled_plan(directory, nightly=True, existing={'draft': False})
            self.assertEqual(selected['sha'], SHA)
            self.assertTrue(selected['run'])
            self.assertFalse(selected['package'])
            self.assertEqual(selected['tier'], 'nightly')

    def test_daily_nightly_keeps_its_mac_coverage_even_when_packaging(self):
        with tempfile.TemporaryDirectory() as directory:
            selected = self.scheduled_plan(directory, nightly=True)
            self.assertTrue(selected['package'])
            self.assertEqual(selected['macos_run'], '')
            self.assertEqual(selected['tier'], 'nightly')

    def nightly_probe_plan(self, directory, **inputs):
        event = Path(directory) / 'event.json'
        automation.write_json(event, {'inputs': dict(nightly_probe='true', **inputs)})
        selected = Path(directory) / 'selection.json'
        with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_EVENT_NAME='workflow_dispatch',
                        GITHUB_REF='refs/heads/' + automation.STAGING, GITHUB_SHA=SHA, GITHUB_RUN_ID='8',
                        GITHUB_OUTPUT='', GITHUB_STEP_SUMMARY=''):
            automation.plan(argparse.Namespace(output=selected))
        return json.loads(selected.read_text())

    def test_nightly_probe_selects_the_nightly_tier_and_never_packages(self):
        with tempfile.TemporaryDirectory() as directory:
            selected = self.nightly_probe_plan(directory)
            self.assertEqual((selected['tier'], selected['run'], selected['package'], selected['staging']),
                             ('nightly', True, False, False))
            self.assertEqual(selected['sha'], SHA)
            with self.assertRaisesRegex(ValueError, 'runs alone'):
                self.nightly_probe_plan(directory, macos_skin_probe='true')

    def test_documentation_filter_does_not_skip_build_or_signing_inputs(self):
        self.assertTrue(automation.docs_only(['docs/release-operations.md', 'HANDOVER.md']))
        self.assertFalse(automation.docs_only(['README.md'] * 300))
        for path in ('CMakeLists.txt', 'cmake/update-public-key.txt', 'config/Game Options.ini',
                     '.github/workflows/build.yml', 'src/main.cpp'):
            self.assertFalse(automation.docs_only([path]))


    def test_mini_admission_requires_active_authority_and_the_actual_source(self):
        state = dict(active=True, id='release-capability', sid=SHA, owner='operator')
        self.assertEqual(automation.release_token(state, SHA, SHA), 'release-capability')
        for invalid in (None, {}, dict(state, active=False), dict(state, active='true'),
                        dict(state, sid=OTHER), dict(state, id=''), dict(state, id='bad\nid')):
            with self.subTest(state=invalid), self.assertRaisesRegex(ValueError, 'admission blocked'):
                automation.release_token(invalid, SHA, SHA)
        with self.assertRaisesRegex(ValueError, 'admission blocked'):
            automation.release_token(state, SHA, OTHER)


class FrozenArtifactTests(unittest.TestCase):
    def test_browser_source_channel_completeness_and_content_are_checked(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build = browser_fixture(root)
            automation.verify_browser(root, 'staging', SHA)
            for channel, sha in [('stable', SHA), ('staging', OTHER)]:
                with self.assertRaisesRegex(ValueError, 'channel/source'):
                    automation.verify_browser(root, channel, sha)
            build['releaseBuild'] = 'ON'
            automation.write_json(root / 'build.json', build)
            with self.assertRaisesRegex(ValueError, 'official identity'):
                automation.verify_browser(root, 'staging', SHA)
            build['releaseBuild'] = 'OFF'
            build['artifacts'].remove('dunecity.js')
            automation.write_json(root / 'build.json', build)
            with self.assertRaisesRegex(ValueError, 'incomplete runtime'):
                automation.verify_browser(root, 'staging', SHA)
            build['artifacts'].append('dunecity.js')
            automation.write_json(root / 'build.json', build)
            (root / 'dunecity.wasm').write_bytes(b'wrong source bytes')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                automation.verify_browser(root, 'staging', SHA)

    def test_archive_unsafe_members_are_rejected_before_extraction(self):
        cases = [('../outside', tarfile.REGTYPE), ('/absolute', tarfile.REGTYPE),
                 ('engine', tarfile.SYMTYPE), ('engine', tarfile.LNKTYPE),
                 ('engine', tarfile.FIFOTYPE), ('engine', tarfile.CHRTYPE)]
        for name, kind in cases:
            with self.subTest(name=name, kind=kind), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                archive = root / 'package.tar.gz'
                with tarfile.open(archive, 'w:gz') as output:
                    safe = tarfile.TarInfo('safe-prefix')
                    safe.size = 4
                    output.addfile(safe, io.BytesIO(b'data'))
                    member = tarfile.TarInfo(name)
                    member.type = kind
                    member.linkname = '/etc/passwd'
                    if member.isfile():
                        member.size = 4
                        output.addfile(member, io.BytesIO(b'data'))
                    else:
                        output.addfile(member)
                with self.assertRaises(ValueError):
                    automation.extract_browser(archive, root / 'restore')
                self.assertFalse((root / 'outside').exists())
                self.assertFalse((root / 'restore/safe-prefix').exists())

    def test_regular_archive_payloads_extract_without_applying_unsafe_modes(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            restore = root / 'restore'
            restore.mkdir(mode=0o700)
            archive = root / 'package.tar.gz'
            payload = b'frozen browser payload' * 65536
            with tarfile.open(archive, 'w:gz') as output:
                for name in ('.', 'runtime'):
                    member = tarfile.TarInfo(name)
                    member.type = tarfile.DIRTYPE
                    member.mode = 0o7777
                    output.addfile(member)
                for name in ('runtime/dunecity.wasm', 'implicit/nested/dunecity.data'):
                    member = tarfile.TarInfo(name)
                    member.size = len(payload)
                    member.mode = 0o7777
                    output.addfile(member, io.BytesIO(payload))
            automation.extract_browser(archive, restore)
            self.assertEqual(restore.stat().st_mode & 0o7777, 0o700)
            for name in ('runtime/dunecity.wasm', 'implicit/nested/dunecity.data'):
                path = restore / name
                self.assertEqual(path.read_bytes(), payload)
                self.assertEqual(path.stat().st_mode & 0o7111, 0)
                self.assertEqual(path.stat().st_mode & 0o022, 0)
            for name in ('runtime', 'implicit', 'implicit/nested'):
                self.assertEqual((restore / name).stat().st_mode & 0o7022, 0)

    def test_archive_cannot_follow_existing_destination_symlinks(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            restore, outside = root / 'restore', root / 'outside'
            restore.mkdir()
            outside.mkdir()
            (restore / 'runtime').symlink_to(outside, target_is_directory=True)
            archive = root / 'package.tar.gz'
            with tarfile.open(archive, 'w:gz') as output:
                member = tarfile.TarInfo('runtime/dunecity.wasm')
                member.size = 4
                output.addfile(member, io.BytesIO(b'data'))
            with self.assertRaises(ValueError):
                automation.extract_browser(archive, restore)
            self.assertEqual(list(outside.iterdir()), [])

    def test_manifest_refuses_partial_platform_success_and_mixed_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            args = argparse.Namespace(directory=root, sha=SHA, stable=False, tag=automation.snapshot_tag(SHA))
            with self.assertRaisesRegex(ValueError, 'Missing required'):
                automation.make_manifest(args)
            for name in automation.desktop_names(VERSION) | {automation.BROWSER, 'DuneCity-p2p-service.tar.gz'}:
                (root / name).write_bytes(('package ' + name).encode())
            for platform in ('windows-x64', 'macos-arm64', 'linux-x86_64', 'emscripten'):
                automation.write_json(root / f'build-inputs-{platform}.json', dict(
                    sourceCommit=SHA if platform != 'macos-arm64' else OTHER,
                    releaseBuild='OFF', configuration={'DUNECITY_RELEASE_BUILD:BOOL': 'OFF'}))
            qualification_fixture(root)
            with self.assertRaisesRegex(ValueError, 'identity mismatch: macos-arm64'):
                automation.make_manifest(args)

    def test_published_set_rejects_corruption_and_a_different_source(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            payload = root / 'package.zip'
            payload.write_bytes(b'frozen source')
            manifest = dict(tag=automation.snapshot_tag(SHA), sourceCommit=SHA,
                            sha256={'package.zip': automation.digest(payload)})
            automation.verify_manifest(root, manifest, manifest['tag'], SHA)
            extra = root / 'unfrozen.zip'
            extra.write_bytes(b'unqualified input')
            with self.assertRaisesRegex(ValueError, 'asset set differs'):
                automation.verify_manifest(root, manifest, manifest['tag'], SHA)
            extra.unlink()
            with self.assertRaisesRegex(ValueError, 'selected commit'):
                automation.verify_manifest(root, manifest, manifest['tag'], OTHER)
            payload.write_bytes(b'replaced data')
            with self.assertRaisesRegex(ValueError, 'hash mismatch'):
                automation.verify_manifest(root, manifest, manifest['tag'], SHA)

    def test_real_updater_signatures_bind_archive_version_url_and_appcast(self):
        key = Ed25519PrivateKey.generate()
        public = key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for platform, name in [('macos-arm64', f'DuneCity-{VERSION}-macOS.zip'),
                                   ('windows-x64', f'DuneCity-{VERSION}-Windows-x64.exe'),
                                   ('linux-x86_64', f'DuneCity-{VERSION}-Linux-x86_64.AppImage')]:
                archive = root / name
                archive.write_bytes(('archive ' + platform).encode())
                updates.prepare(VERSION, platform, archive, 'https://github.com/example/game/releases/download/v' + VERSION, key, root)
            paths = automation.asset_paths(root)
            automation.verify_updates(paths, VERSION, repo='example/game', public_key=public)
            (root / f'DuneCity-{VERSION}-macOS.zip').write_bytes(b'other signed-version package')
            with self.assertRaisesRegex(ValueError, 'disagrees with frozen package'):
                automation.verify_updates(paths, VERSION, repo='example/game', public_key=public)

    def test_failed_build_resume_never_reruns_successful_platforms(self):
        source = dict(path='.github/workflows/build.yml', event='push', head_branch='v' + VERSION,
                      display_title='CI stable')
        with patch.object(automation, 'api', return_value=source), \
             patch.object(automation.subprocess, 'run') as command:
            automation.resume(argparse.Namespace(channel='build', run_id='123', tag=None))
            self.assertIn('--failed', command.call_args.args[0])
            self.assertNotIn('--all', command.call_args.args[0])
            self.assertNotIn('workflow', command.call_args.args[0])
        source['event'] = 'pull_request'
        with patch.object(automation, 'api', return_value=source), \
             patch.object(automation.subprocess, 'run') as command:
            with self.assertRaisesRegex(ValueError, 'not a trusted'):
                automation.resume(argparse.Namespace(channel='build', run_id='123', tag=None))
            command.assert_not_called()


    def test_complete_staging_manifest_persists_frozen_run_artifact_ids_and_hashes(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            dist = base / 'dist'
            dist.mkdir()
            browser = base / 'browser'
            browser_fixture(browser)
            for name in automation.desktop_names(VERSION):
                (dist / name).write_bytes(('platform package ' + name).encode())
            (dist / 'DuneCity-p2p-service.tar.gz').write_bytes(b'frozen matching signaling source')
            with tarfile.open(dist / automation.BROWSER, 'w:gz') as archive:
                for path in browser.iterdir():
                    archive.add(path, arcname=path.name)
            for platform in ('windows-x64', 'macos-arm64', 'linux-x86_64', 'emscripten'):
                automation.write_json(dist / f'build-inputs-{platform}.json', dict(
                    sourceCommit=SHA, releaseBuild='OFF',
                    configuration={'DUNECITY_RELEASE_BUILD:BOOL': 'OFF'}))
            receipt, qualification_read = qualification_fixture(dist)
            artifact = dict(id=71, name='DuneCity-Emscripten', digest='sha256:' + 'c' * 64,
                            size_in_bytes=123, expired=False)
            def response(path):
                return ({'artifacts': [artifact]} if '/artifacts?' in path else
                        {'id': 41, 'run_attempt': 1, 'head_sha': OTHER,
                         'event': 'workflow_dispatch', 'head_branch': automation.STAGING,
                         'path': automation.BUILD_WORKFLOW})
            args = argparse.Namespace(directory=dist, sha=SHA, stable=False, tag=automation.snapshot_tag(SHA))
            with patch.dict(os.environ, GITHUB_RUN_ID='41'), \
                 patch.object(automation, 'api', side_effect=response), \
                 patch.object(automation, 'qualification_for', return_value={
                     'id': 7, 'run_attempt': 1, 'head_sha': SHA}), \
                 patch.object(automation, 'qualification_read', side_effect=qualification_read), \
                 patch.object(automation, 'exception_policy', return_value={}):
                automation.make_manifest(args)
            manifest = json.loads((dist / automation.MANIFEST).read_text())
            self.assertEqual((manifest['sourceCommit'], manifest['releaseBuild'], manifest['runId']), (SHA, 'OFF', 41))
            self.assertEqual(manifest['artifacts'][0]['id'], 71)
            self.assertEqual(manifest['qualificationSourceCommit'], SHA)
            self.assertEqual(manifest['qualificationRunId'], 7)
            self.assertEqual(manifest['headlessQualificationRunId'], int(receipt['qualifyingRunId']))
            self.assertEqual(manifest['headlessQualificationRunAttempt'], 1)
            self.assertTrue(set(automation.QUALIFY_FILES).issubset(manifest['sha256']))
            self.assertEqual(manifest['producerSourceCommit'], OTHER)
            automation.verify_manifest(dist, manifest, args.tag, SHA)

    def test_recovery_after_publication_is_read_only_and_rejects_changed_inputs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            package = root / 'package.zip'
            package.write_bytes(b'frozen bytes')
            manifest = dict(tag=automation.snapshot_tag(SHA), sourceCommit=SHA, releaseBuild='OFF',
                            sha256={'package.zip': automation.digest(package)})
            automation.write_json(root / automation.MANIFEST, manifest)
            original = json.loads(json.dumps(manifest))
            existing = dict(draft=False, prerelease=True, assets=[
                dict(name='package.zip', digest='sha256:' + original['sha256']['package.zip'])])
            def restore(tag, destination, names):
                automation.write_json(destination / automation.MANIFEST, original)
                return existing
            args = argparse.Namespace(directory=root, sha=SHA, tag=manifest['tag'])
            with patch.object(automation, 'optional_release', return_value=existing), \
                 patch.object(automation, 'resolve_tag', return_value=SHA), \
                 patch.object(automation, 'download_release', side_effect=restore), \
                 patch.object(automation.subprocess, 'run') as command:
                automation.publish(args)
                command.assert_not_called()
                package.write_bytes(b'changed bytes')
                manifest['sha256']['package.zip'] = automation.digest(package)
                automation.write_json(root / automation.MANIFEST, manifest)
                with self.assertRaisesRegex(ValueError, 'Refusing to change a published release'):
                    automation.publish(args)
                command.assert_not_called()

    def test_staging_browser_retry_uses_the_exact_published_snapshot_not_latest(self):
        tag = automation.snapshot_tag(SHA)
        release = dict(draft=False, prerelease=True, assets=[dict(name=automation.BROWSER)])
        with patch.object(automation, 'optional_release', return_value=release), \
             patch.object(automation.subprocess, 'run') as command:
            automation.resume(argparse.Namespace(channel='browser', run_id=None, tag=tag))
            argv = command.call_args.args[0]
            self.assertIn('web.yml', argv)
            self.assertIn('tag=' + tag, argv)
            self.assertNotIn('build.yml', argv)
        with patch.object(automation.subprocess, 'run') as command:
            with self.assertRaisesRegex(ValueError, 'exact published'):
                automation.resume(argparse.Namespace(channel='sourceforge', run_id=None, tag=tag))
            command.assert_not_called()

    def test_failed_overall_run_does_not_hide_a_successful_immutable_publication(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tag = 'v' + VERSION
            event = dict(workflow_run=dict(id=42, event='push', conclusion='failure',
                path='.github/workflows/build.yml', head_repository=dict(full_name=automation.repository()),
                head_branch=tag, head_sha=SHA))
            event_path = root / 'event.json'
            automation.write_json(event_path, event)
            output = root / 'inputs'
            def restore(*args, **kwargs):
                automation.write_json(output / automation.MANIFEST,
                    dict(runId=42, tag=tag, sourceCommit=SHA))
            with patch.dict(os.environ, GITHUB_EVENT_NAME='workflow_run',
                            GITHUB_EVENT_PATH=str(event_path), GITHUB_OUTPUT='', GITHUB_STEP_SUMMARY=''), \
                 patch.object(automation, 'api', return_value={'artifacts': [
                     dict(id=71, name='DuneCity-Publication-inputs-1', expired=False)]}), \
                 patch.object(automation, 'optional_release', return_value={'draft': False}), \
                 patch.object(automation.subprocess, 'run', side_effect=restore), \
                 redirect_stdout(io.StringIO()) as text:
                automation.select_publication(argparse.Namespace(tag='', directory=output, stable_only=True))
            self.assertIn('eligible=true', text.getvalue())
            self.assertIn('tag=' + tag, text.getvalue())


    def test_legacy_browser_resume_freezes_existing_website_bytes_without_a_game_build(self):
        release = dict(draft=False, prerelease=False, assets=[])
        build = dict(version=VERSION, sourceCommit=SHA)
        def response(path):
            if '/git/ref/heads/main' in path:
                return {'object': {'sha': OTHER}}
            return {'content': base64.b64encode(json.dumps(build).encode()).decode()}
        args = argparse.Namespace(channel='browser', tag='v' + VERSION, run_id=None)
        with patch.object(automation, 'optional_release', return_value=release), \
             patch.object(automation, 'api', side_effect=response), \
             patch.object(automation, 'resolve_tag', return_value=SHA), \
             patch.object(automation.subprocess, 'run') as command:
            automation.resume(args)
            argv = command.call_args.args[0]
            self.assertIn('deploy-metaserver-droplet.yml', argv)
            self.assertIn('source_sha=' + OTHER, argv)
            self.assertNotIn('build.yml', argv)
            self.assertNotIn('release', argv)
            command.reset_mock()
            build['sourceCommit'] = OTHER
            with self.assertRaisesRegex(ValueError, 'exact legacy release'):
                automation.resume(args)
            command.assert_not_called()

    def test_deploy_retry_requires_a_retained_frozen_receipt(self):
        receipt = dict(name='Website-deployment-inputs-1', expired=False)
        def response(path):
            if '/artifacts?' in path:
                return {'artifacts': [receipt]}
            return dict(path='.github/workflows/deploy-metaserver-droplet.yml', event='push')
        args = argparse.Namespace(channel='deploy', tag=None, run_id='123')
        with patch.object(automation, 'api', side_effect=response), \
             patch.object(automation.subprocess, 'run') as command:
            automation.resume(args)
            self.assertIn('--failed', command.call_args.args[0])
            self.assertIn('VR48/dunelegacy.com', command.call_args.args[0])
            command.reset_mock()
            receipt['expired'] = True
            with self.assertRaisesRegex(ValueError, 'frozen input receipt'):
                automation.resume(args)
            command.assert_not_called()


class DraftPublicationRecoveryTests(unittest.TestCase):
    """Exercise real publisher/consumer code, replacing only GitHub's transport."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        environment = patch.dict(os.environ, GITHUB_ACTIONS='', GITHUB_JOB='',
                                 DUNECITY_STAGING_LIFECYCLE='', RUNNER_TEMP='', GITHUB_STEP_SUMMARY='')
        environment.start()
        self.addCleanup(environment.stop)
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.tag = automation.snapshot_tag(SHA)
        names = automation.desktop_names(VERSION) | {automation.BROWSER, 'DuneCity-p2p-service.tar.gz'}
        names |= {f'build-inputs-{platform}.json' for platform in
                  ('windows-x64', 'macos-arm64', 'linux-x86_64', 'emscripten')}
        for name in names:
            (self.root / name).write_bytes(('frozen package ' + name).encode())
        self.headless, qualification_read = qualification_fixture(self.root)
        names |= set(automation.QUALIFY_FILES)
        qualifier_transport = patch.object(automation, 'qualification_read', side_effect=qualification_read)
        qualifier_transport.start()
        self.addCleanup(qualifier_transport.stop)
        policy = patch.object(automation, 'exception_policy', return_value={})
        policy.start()
        self.addCleanup(policy.stop)
        self.manifest = dict(schema=1, tag=self.tag, sourceCommit=SHA, version=VERSION,
            repository=automation.repository(), releaseBuild='OFF', recipe=automation.RECIPE,
            inputIdentity=hashlib.sha256((SHA + '\n' + automation.RECIPE).encode()).hexdigest(),
            runId=41, runAttempt=1, producerSourceCommit=SHA, producerEvent='workflow_dispatch',
            producerHeadBranch=automation.STAGING, producerWorkflowPath=automation.BUILD_WORKFLOW,
            qualificationRunId=11, qualificationRunAttempt=1, qualificationSourceCommit=SHA,
            headlessQualificationRunId=71, headlessQualificationRunAttempt=1,
            sha256={name: automation.digest(self.root / name) for name in sorted(names)})
        automation.write_json(self.root / automation.MANIFEST, self.manifest)
        (self.root / 'SHA256SUMS').write_text(''.join(
            f'{checksum}  {name}\n' for name, checksum in self.manifest['sha256'].items()))
        self.original_manifest = (self.root / automation.MANIFEST).read_bytes()
        self.release = dict(id=443652159, tag_name=self.tag, target_commitish=SHA,
                            draft=True, prerelease=True,
                            assets=[self.asset(path) for path in sorted(self.root.iterdir())])
        self.assertEqual(len(self.release['assets']), 19)
        self.template = copy.deepcopy(self.release)
        self.pointer = dict(id=442990483, tag_name='latest-dev', target_commitish=OTHER,
                            draft=False, prerelease=True, body='Historical Linux staging from ' + OTHER,
                            assets=[dict(name=f'legacy-linux-{number}', size=10) for number in range(4)])
        self.previous_releases = {}
        self.ref_sha = None
        self.ref_name = 'refs/tags/' + self.tag
        self.pages = None
        self.failures = {}
        self.commands = []
        self.mutations = []
        self.prefix = f'repos/{automation.repository()}/'
        self.qualification = dict(id=11, run_attempt=1, status='completed', conclusion='success',
            path=automation.BUILD_WORKFLOW, head_sha=SHA, head_branch=automation.STAGING,
            event='push', repository={'full_name': automation.repository()})
        self.producer = dict(self.qualification, id=41, conclusion='failure', event='workflow_dispatch',
                             display_title='Staging packages ' + SHA)
        self.retry = dict(self.producer, run_attempt=2, conclusion='success')
        source_jobs = [dict(name=name, conclusion='success') for name in sorted(automation.CI_JOBS)]
        self.input_jobs = source_jobs + [dict(name='staging-nightly', conclusion='success')]
        self.producer_jobs = self.input_jobs + [dict(name='dev-release', conclusion='failure')]
        self.retry_jobs = [dict(name='dev-release', conclusion='success')]
        self.responses = {
            'actions/runs/11/attempts/1': self.qualification,
            'actions/runs/11/attempts/1/jobs?per_page=100': {'jobs': copy.deepcopy(source_jobs)},
            'actions/runs/41/attempts/1': self.producer,
            'actions/runs/41/attempts/1/jobs?per_page=100': {'jobs': self.producer_jobs},
            'actions/runs/41': self.retry,
            'actions/runs/41/attempts/2': self.retry,
            'actions/runs/41/attempts/2/jobs?per_page=100': {'jobs': self.retry_jobs},
        }
        transport = patch.object(automation.subprocess, 'run', side_effect=self.command)
        transport.start()
        self.addCleanup(transport.stop)
        retention = patch.object(automation, 'prune_staging')
        self.retention_patch = retention
        self.retention = retention.start()
        self.addCleanup(retention.stop)

    def asset(self, path):
        return dict(name=path.name, size=path.stat().st_size,
                    digest='sha256:' + automation.digest(path))

    def command(self, argv, **kwargs):
        argv = tuple(str(value) for value in argv)
        self.commands.append(argv)
        value, error, code = {}, '', 0
        if argv[:2] == ('gh', 'api'):
            method = argv[3] if argv[2] == '--method' else 'GET'
            path = argv[4] if method != 'GET' else argv[2]
            suffix = path.removeprefix(self.prefix)
            if method + ' ' + suffix in self.failures:
                code, error = self.failures[method + ' ' + suffix]
            elif method == 'POST':
                self.assertEqual(suffix, 'git/refs')
                self.assertIsNone(self.ref_sha)
                self.assertIn('ref=refs/tags/' + self.tag, argv)
                self.assertIn('sha=' + SHA, argv)
                self.assertNotIn('--force', argv)
                self.ref_sha = SHA
                self.mutations.append((method, suffix))
            elif method == 'PATCH':
                if suffix == 'releases/442990483':
                    self.assertEqual(argv[5], '-f')
                    self.assertEqual(len(argv), 7)
                    self.assertTrue(argv[6].startswith('body='))
                    self.pointer['body'] = argv[6].removeprefix('body=')
                    self.mutations.append(('POINTER', 'latest-dev'))
                    value = self.pointer
                else:
                    self.assertEqual(suffix, 'releases/443652159')
                    self.assertIn('draft=false', argv)
                    self.assertIn('make_latest=false', argv)
                    self.release['draft'] = False
                    self.mutations.append((method, suffix))
                    value = self.release
            elif suffix in self.failures:
                code, error = self.failures[suffix]
            elif suffix == 'releases/tags/' + self.tag:
                if self.release is None or self.release['draft']:
                    code, error = 1, 'gh: Not Found (HTTP 404)'
                else:
                    value = self.release
            elif suffix == 'releases/tags/latest-dev':
                if self.pointer is None:
                    code, error = 1, 'gh: Not Found (HTTP 404)'
                else:
                    value = self.pointer
            elif suffix.startswith('releases/tags/') and suffix.removeprefix('releases/tags/') in self.previous_releases:
                value = self.previous_releases[suffix.removeprefix('releases/tags/')]
            elif suffix.startswith('releases?per_page=100&page='):
                page = int(suffix.rsplit('=', 1)[1])
                if self.pages is None:
                    value = [self.release] if self.release else []
                else:
                    value = self.pages[page - 1] if page <= len(self.pages) else []
            elif suffix == 'git/ref/tags/' + self.tag:
                if self.ref_sha is None:
                    code, error = 1, 'gh: Not Found (HTTP 404)'
                else:
                    value = dict(ref=self.ref_name, object=dict(type='commit', sha=self.ref_sha))
            elif suffix == 'git/ref/heads/' + automation.STAGING:
                value = {'object': {'sha': SHA}}
            else:
                self.assertIn(suffix, self.responses)
                value = self.responses[suffix]
        elif argv[:3] == ('gh', 'release', 'create'):
            if argv[3] == 'latest-dev':
                self.assertIsNone(self.pointer)
                self.assertIn('--prerelease', argv)
                self.assertIn('--latest=false', argv)
                self.assertNotIn('--draft', argv)
                self.assertEqual(argv[argv.index('--target') + 1], SHA)
                self.pointer = dict(id=442990483, tag_name='latest-dev', target_commitish=SHA,
                                    draft=False, prerelease=True, assets=[],
                                    body=argv[argv.index('--notes') + 1])
                self.mutations.append(('CREATE_POINTER', 'latest-dev'))
            else:
                self.assertIsNone(self.release)
                self.assertEqual(self.ref_sha, SHA)
                self.assertIn('--draft', argv)
                self.assertEqual(argv[argv.index('--target') + 1], SHA)
                self.release = copy.deepcopy(self.template)
                self.mutations.append(('CREATE', self.tag))
        elif argv[:3] == ('gh', 'release', 'upload'):
            self.assertNotIn('--clobber', argv)
            for filename in argv[3:]:
                if filename.startswith(str(self.root) + '/'):
                    item = self.asset(Path(filename))
                    self.assertNotIn(item['name'], {asset['name'] for asset in self.release['assets']})
                    self.release['assets'].append(item)
            self.mutations.append(('UPLOAD', self.tag))
        elif argv[:3] == ('gh', 'run', 'rerun'):
            self.assertEqual(argv[3], '41')
            self.assertIn('--failed', argv)
            self.assertNotIn('--all', argv)
            self.mutations.append(('RERUN_FAILED', '41'))
        elif argv[:3] == ('gh', 'release', 'download'):
            self.assertEqual(argv[argv.index('--pattern') + 1], automation.MANIFEST)
            folder = Path(argv[argv.index('--dir') + 1])
            (folder / automation.MANIFEST).write_bytes(self.original_manifest)
        else:
            self.fail('Unexpected GitHub command: ' + repr(argv))
        if code and kwargs.get('check'):
            raise subprocess.CalledProcessError(code, argv, output='', stderr=error)
        return subprocess.CompletedProcess(argv, code, json.dumps(value), error)

    def publish(self):
        return automation.publish(argparse.Namespace(directory=self.root, sha=SHA, tag=self.tag))

    def qualified(self):
        self.release['draft'] = False
        self.ref_sha = SHA
        return automation.qualified_staging_snapshot(self.tag, SHA)[0]

    def admit_pointer_writer(self, attempt=2):
        environment = patch.dict(os.environ, GITHUB_ACTIONS='true', GITHUB_JOB='dev-release',
                                 DUNECITY_STAGING_LIFECYCLE='true', GITHUB_RUN_ID='41',
                                 GITHUB_RUN_ATTEMPT=str(attempt))
        environment.start()
        self.addCleanup(environment.stop)
        live = dict(self.retry, status='in_progress', conclusion=None, run_attempt=attempt)
        self.responses['actions/runs/41'] = live
        self.responses[f'actions/runs/41/attempts/{attempt}'] = live
        jobs = [dict(name='dev-release', status='in_progress', conclusion=None)]
        if attempt == 1:
            jobs = copy.deepcopy(self.input_jobs) + jobs
        self.responses[f'actions/runs/41/attempts/{attempt}/jobs?per_page=100'] = {'jobs': jobs}

    def previous_pointer(self, status='ahead', source=OTHER):
        tag = automation.snapshot_tag(OTHER)
        self.previous_releases[tag] = dict(tag_name=tag, draft=False, prerelease=True)
        self.responses['git/ref/tags/' + tag] = dict(object=dict(type='commit', sha=source))
        self.responses[f'compare/{source}...{SHA}'] = dict(status=status)
        self.pointer['body'] = automation.staging_pointer_body(self.pointer['body'], tag)
        return tag

    def reconcile_pointer(self):
        self.release['draft'] = False
        self.ref_sha = SHA
        with redirect_stdout(io.StringIO()):
            return automation.advance_staging_pointer(self.tag, SHA)

    def test_verified_first_publication_initializes_legacy_pointer_without_relabelling_old_assets(self):
        self.admit_pointer_writer(attempt=1)
        legacy = copy.deepcopy(self.pointer)
        assets = copy.deepcopy(self.release['assets'])
        with redirect_stdout(io.StringIO()):
            result = self.publish()
        self.assertEqual(result['pointer']['status'], 'advanced')
        self.assertEqual(automation.staging_pointer_tag(self.pointer['body']), self.tag)
        self.assertIn(legacy['body'], self.pointer['body'])
        self.assertIn(f'https://github.com/{automation.repository()}/releases/tag/{self.tag}', self.pointer['body'])
        for key in ('id', 'tag_name', 'target_commitish', 'assets'):
            self.assertEqual(self.pointer[key], legacy[key])
        self.assertEqual(self.release['assets'], assets)
        self.assertEqual((self.root / automation.MANIFEST).read_bytes(), self.original_manifest)
        self.assertEqual(self.mutations, [
            ('POST', 'git/refs'), ('PATCH', 'releases/443652159'), ('POINTER', 'latest-dev')])

    def test_existing_published_retry_reconciles_pointer_and_is_idempotent_without_changing_input_bytes(self):
        self.admit_pointer_writer()
        self.release['draft'] = False
        self.ref_sha = SHA
        frozen = copy.deepcopy(self.release)
        # The retry's regenerated local receipt must never replace frozen attempt one.
        self.manifest['runAttempt'] = 2
        automation.write_json(self.root / automation.MANIFEST, self.manifest)
        with redirect_stdout(io.StringIO()):
            first = self.publish()
            body = self.pointer['body']
            second = self.publish()
        self.assertEqual(first['pointer']['status'], 'advanced')
        self.assertEqual(second['pointer']['status'], 'unchanged')
        self.assertEqual(self.pointer['body'], body)
        self.assertEqual(self.pointer['body'].count('dunecity-staging-tag'), 1)
        self.assertEqual(self.release, frozen)
        self.assertEqual(self.mutations, [('POINTER', 'latest-dev')])
        self.assertEqual(json.loads(self.original_manifest)['runAttempt'], 1)

    def test_ahead_source_replaces_managed_link_and_unique_marker_preserving_history(self):
        self.admit_pointer_writer()
        previous = self.previous_pointer()
        legacy_assets = copy.deepcopy(self.pointer['assets'])
        result = self.reconcile_pointer()
        self.assertEqual(result['status'], 'advanced')
        self.assertEqual(result['previousTag'], previous)
        self.assertEqual(automation.staging_pointer_tag(self.pointer['body']), self.tag)
        self.assertNotIn(previous, self.pointer['body'])
        self.assertEqual(self.pointer['body'].count(automation.POINTER_BEGIN), 1)
        self.assertIn('Historical Linux staging from ' + OTHER, self.pointer['body'])
        self.assertEqual(self.pointer['assets'], legacy_assets)

    def test_stale_diverged_unknown_or_misidentified_previous_source_preserves_pointer(self):
        self.admit_pointer_writer()
        for status in ('behind', 'diverged', 'identical', 'unknown'):
            with self.subTest(status=status):
                self.previous_pointer(status)
                frozen = copy.deepcopy(self.pointer)
                result = self.reconcile_pointer()
                self.assertEqual(result['status'], 'held')
                self.assertIn(status, result['reason'])
                self.assertEqual(self.pointer, frozen)
        self.previous_pointer(source='c' * 40)
        frozen = copy.deepcopy(self.pointer)
        self.assertEqual(self.reconcile_pointer()['status'], 'held')
        self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_same_source_different_inputs_or_unpublished_previous_target_is_uncertain_not_replaceable(self):
        self.admit_pointer_writer()
        tag = automation.snapshot_tag(SHA, 'older-input-recipe')
        self.pointer['body'] = f'<!-- dunecity-staging-tag: {tag} -->'
        self.previous_releases[tag] = dict(tag_name=tag, draft=False, prerelease=True)
        self.responses['git/ref/tags/' + tag] = dict(object=dict(type='commit', sha=SHA))
        frozen = copy.deepcopy(self.pointer)
        result = self.reconcile_pointer()
        self.assertEqual(result['status'], 'held')
        self.assertIn('different immutable inputs', result['reason'])
        self.assertEqual(self.pointer, frozen)
        for field, value in (('draft', True), ('prerelease', False)):
            with self.subTest(field=field), patch.dict(self.previous_releases[tag], {field: value}):
                self.assertEqual(self.reconcile_pointer()['status'], 'held')
                self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_malformed_or_multiple_markers_and_managed_blocks_never_initialize_or_overwrite(self):
        self.admit_pointer_writer()
        marker = f'<!-- dunecity-staging-tag: {self.tag} -->'
        for body in (marker + marker, '<!-- dunecity-staging-tag: invalid -->', 0, [],
                     marker + '<!-- dunecity-staging-tag: invalid -->',
                     automation.POINTER_BEGIN, automation.POINTER_END + marker,
                     automation.POINTER_BEGIN + marker + automation.POINTER_BEGIN + automation.POINTER_END):
            with self.subTest(body=body):
                self.pointer['body'] = body
                frozen = copy.deepcopy(self.pointer)
                result = self.reconcile_pointer()
                self.assertEqual(result['status'], 'held')
                self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_pointer_lookup_compare_and_patch_api_failures_preserve_previous_marker_with_actual_reason(self):
        self.admit_pointer_writer()
        self.previous_pointer()
        for endpoint in ('releases/tags/latest-dev', f'compare/{OTHER}...{SHA}',
                         'PATCH releases/442990483'):
            with self.subTest(endpoint=endpoint):
                self.failures = {endpoint: (1, 'gh: Forbidden (HTTP 403)')}
                frozen = copy.deepcopy(self.pointer)
                result = self.reconcile_pointer()
                self.assertEqual(result['status'], 'held')
                self.assertIn('HTTP 403', result['reason'])
                self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_missing_pointer_release_is_created_as_nonlatest_prerelease_only(self):
        self.admit_pointer_writer()
        self.pointer = None
        result = self.reconcile_pointer()
        self.assertEqual(result['status'], 'advanced')
        self.assertTrue(self.pointer['prerelease'])
        self.assertFalse(self.pointer['draft'])
        self.assertEqual(self.pointer['assets'], [])
        self.assertEqual(automation.staging_pointer_tag(self.pointer['body']), self.tag)
        self.assertEqual(self.mutations, [('CREATE_POINTER', 'latest-dev')])

    def test_missing_serialization_or_wrong_lifecycle_owner_holds_pointer_and_all_retention(self):
        self.retention_patch.stop()
        self.release['draft'] = False
        self.ref_sha = SHA
        frozen = copy.deepcopy(self.pointer)
        with redirect_stdout(io.StringIO()):
            result = self.publish()
        self.assertEqual(result['pointer']['status'], 'held')
        self.assertIn('admitted Game staging-lifecycle', result['pointer']['reason'])
        self.assertEqual(result['retention']['deleted'], [])
        self.assertEqual(result['retention']['eligible'], [])
        self.assertIn(result['pointer']['reason'], result['retention']['reason'])
        self.assertEqual(self.pointer, frozen)
        self.admit_pointer_writer()
        for field, value in (('id', 42), ('run_attempt', 3), ('status', 'completed'),
                             ('path', '.github/workflows/other.yml'),
                             ('repository', {'full_name': 'wrong/repository'})):
            with self.subTest(field=field), patch.dict(self.responses['actions/runs/41'], {field: value}):
                self.assertEqual(self.reconcile_pointer()['status'], 'held')
                self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_unverified_snapshot_assets_qualification_and_live_publication_cannot_advance_pointer(self):
        self.admit_pointer_writer()
        frozen = copy.deepcopy(self.pointer)
        for name in (automation.BROWSER, 'DuneCity-p2p-service.tar.gz', 'SHA256SUMS'):
            item = next(asset for asset in self.release['assets'] if asset['name'] == name)
            with self.subTest(name=name), patch.dict(item, digest='sha256:' + '0' * 64):
                self.assertEqual(self.reconcile_pointer()['status'], 'held')
                self.assertEqual(self.pointer, frozen)
        with patch.dict(self.qualification, conclusion='failure'):
            self.assertEqual(self.reconcile_pointer()['status'], 'held')
        live = self.responses['actions/runs/41/attempts/2/jobs?per_page=100']['jobs']
        for conclusion in ('failure', 'skipped', 'success'):
            with self.subTest(conclusion=conclusion), patch.dict(live[0], conclusion=conclusion):
                self.assertEqual(self.reconcile_pointer()['status'], 'held')
        live.append(dict(name='build-linux', conclusion='failure'))
        self.assertEqual(self.reconcile_pointer()['status'], 'held')
        self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_live_first_input_attempt_cannot_publish_pointer_with_failed_skipped_or_missing_inputs(self):
        self.admit_pointer_writer(attempt=1)
        jobs = self.responses['actions/runs/41/attempts/1/jobs?per_page=100']['jobs']
        frozen = copy.deepcopy(self.pointer)
        for conclusion in ('failure', 'skipped', None):
            with self.subTest(conclusion=conclusion), patch.dict(jobs[0], conclusion=conclusion):
                self.assertEqual(self.reconcile_pointer()['status'], 'held')
                self.assertEqual(self.pointer, frozen)
        jobs.pop(0)
        self.assertEqual(self.reconcile_pointer()['status'], 'held')
        self.assertEqual(self.pointer, frozen)
        self.assertEqual(self.mutations, [])

    def test_draft_404_on_later_page_resumes_by_id_without_rewriting_any_frozen_asset(self):
        unrelated = dict(tag_name=automation.snapshot_tag(OTHER), draft=True)
        self.pages = [[unrelated] * 100, [self.release]]
        assets = copy.deepcopy(self.release['assets'])
        self.publish()
        self.assertEqual(self.mutations, [('POST', 'git/refs'), ('PATCH', 'releases/443652159')])
        self.assertEqual(self.release['assets'], assets)
        self.assertEqual((self.root / automation.MANIFEST).read_bytes(), self.original_manifest)
        self.assertFalse(any(argv[:2] == ('gh', 'release') for argv in self.commands))
        self.assertTrue(any('releases?per_page=100&page=2' in argv[-1] for argv in self.commands))

    def test_new_draft_gets_only_its_exact_staging_ref_before_creation(self):
        self.release = None
        self.publish()
        self.assertEqual(self.mutations, [
            ('POST', 'git/refs'), ('CREATE', self.tag), ('PATCH', 'releases/443652159')])
        self.assertEqual(self.ref_sha, SHA)

    def test_duplicate_drafts_on_different_pages_are_an_error_before_any_mutation(self):
        unrelated = dict(tag_name=automation.snapshot_tag(OTHER), draft=True)
        self.pages = [[copy.deepcopy(self.release)] + [unrelated] * 99, [self.release]]
        with self.assertRaisesRegex(ValueError, 'Ambiguous release tag'):
            self.publish()
        self.assertEqual(self.mutations, [])

    def test_unrelated_draft_is_not_selected_and_listing_disagreement_is_not_hidden(self):
        self.pages = [[dict(self.release, tag_name=automation.snapshot_tag(OTHER))]]
        self.assertIsNone(automation.optional_release(self.tag))
        self.pages = [[dict(self.release, draft=False)]]
        with self.assertRaisesRegex(ValueError, 'disagrees'):
            automation.optional_release(self.tag)
        self.assertEqual(self.mutations, [])

    def test_draft_target_or_existing_ref_mismatch_never_retags_or_publishes(self):
        self.release['target_commitish'] = OTHER
        with self.assertRaisesRegex(ValueError, 'source differs'):
            self.publish()
        self.release['target_commitish'] = SHA
        self.ref_sha = OTHER
        with self.assertRaisesRegex(ValueError, 'Immutable staging tag'):
            self.publish()
        self.ref_sha = SHA
        self.ref_name = 'refs/tags/wrong'
        with self.assertRaisesRegex(ValueError, 'Ambiguous immutable staging tag'):
            self.publish()
        self.assertEqual(self.mutations, [])

    def test_auth_network_and_listing_errors_are_not_treated_as_absent_drafts(self):
        endpoint = 'releases/tags/' + self.tag
        for error in ('gh: Forbidden (HTTP 403)', 'dial tcp: network unavailable'):
            with self.subTest(error=error):
                self.commands.clear()
                self.failures[endpoint] = (1, error)
                with self.assertRaisesRegex(RuntimeError, re.escape(error)):
                    self.publish()
                self.assertEqual(len(self.commands), 1)
        self.failures = {'releases?per_page=100&page=1': (1, 'HTTP 401')}
        with self.assertRaises(subprocess.CalledProcessError):
            self.publish()
        self.assertEqual(self.mutations, [])

    def test_existing_ref_auth_error_does_not_authorize_tag_creation(self):
        self.failures['git/ref/tags/' + self.tag] = (1, 'HTTP 403')
        with self.assertRaisesRegex(RuntimeError, 'HTTP 403'):
            self.publish()
        self.assertEqual(self.mutations, [])

    def test_partial_draft_uploads_only_missing_files_without_clobber(self):
        self.ref_sha = SHA
        missing = self.release['assets'].pop()
        retained = copy.deepcopy(self.release['assets'])
        self.publish()
        upload = next(argv for argv in self.commands if argv[:3] == ('gh', 'release', 'upload'))
        self.assertEqual(upload[-1], str(self.root / missing['name']))
        self.assertEqual(self.release['assets'][:-1], retained)
        self.assertEqual(self.mutations, [('UPLOAD', self.tag), ('PATCH', 'releases/443652159')])

    def test_conflicting_frozen_draft_assets_are_not_replaced(self):
        self.ref_sha = SHA
        self.release['assets'][0]['digest'] = 'sha256:' + '0' * 64
        with self.assertRaisesRegex(ValueError, 'Refusing to rewrite a frozen draft asset'):
            self.publish()
        self.assertEqual(self.mutations, [])

    def test_missing_stable_ref_is_never_created_implicitly(self):
        self.tag = 'v' + VERSION
        self.manifest.update(tag=self.tag, releaseBuild='ON')
        automation.write_json(self.root / automation.MANIFEST, self.manifest)
        self.release = None
        with self.assertRaises(subprocess.CalledProcessError):
            self.publish()
        with self.assertRaisesRegex(ValueError, 'Only the expected immutable staging tag'):
            automation.ensure_staging_tag(self.tag, SHA)
        self.assertEqual(self.mutations, [])

    def test_already_published_retry_keeps_input_attempt_one_and_qualifies_retry_two_separately(self):
        self.release['draft'] = False
        self.ref_sha = SHA
        assets = copy.deepcopy(self.release['assets'])
        self.manifest['runAttempt'] = 2
        automation.write_json(self.root / automation.MANIFEST, self.manifest)
        with redirect_stdout(io.StringIO()) as text:
            self.publish()
        self.assertIn('already match', text.getvalue())
        manifest = self.qualified()
        self.assertEqual(manifest['runAttempt'], 1)
        self.assertEqual(self.release['assets'], assets)
        self.assertEqual(self.mutations, [])
        requested = {argv[2] for argv in self.commands if argv[:2] == ('gh', 'api')}
        self.assertIn(self.prefix + 'actions/runs/41/attempts/1/jobs?per_page=100', requested)
        self.assertIn(self.prefix + 'actions/runs/41/attempts/2/jobs?per_page=100', requested)

    def test_publication_retry_cannot_resurrect_failed_or_skipped_original_inputs(self):
        for job in self.input_jobs:
            for conclusion in ('failure', 'skipped'):
                with self.subTest(name=job['name'], conclusion=conclusion), \
                     patch.dict(job, conclusion=conclusion):
                    with self.assertRaisesRegex(ValueError, 'frozen attempt'):
                        self.qualified()
        missing = self.producer_jobs.pop(0)
        with self.assertRaisesRegex(ValueError, 'frozen attempt'):
            self.qualified()
        self.producer_jobs.append(missing)
        self.producer_jobs.append(dict(missing, conclusion='skipped'))
        with self.assertRaisesRegex(ValueError, 'frozen attempt'):
            self.qualified()

    def test_relabelling_inputs_as_retry_two_cannot_inherit_attempt_one_successes(self):
        self.manifest['runAttempt'] = 2
        with self.assertRaisesRegex(ValueError, 'frozen attempt'):
            automation.validate_staging_receipts(self.manifest)

    def test_retry_may_inherit_absent_successes_but_never_override_explicit_failure_or_skip(self):
        for name in sorted(automation.CI_JOBS):
            for conclusion in ('failure', 'skipped'):
                with self.subTest(name=name, conclusion=conclusion):
                    self.retry_jobs[:] = [dict(name='dev-release', conclusion='success'),
                                         dict(name=name, conclusion=conclusion)]
                    with self.assertRaisesRegex(ValueError, 'failed/skipped'):
                        self.qualified()

    def test_retry_must_be_successful_at_the_same_run_source_and_workflow(self):
        for field, value in (('id', 42), ('run_attempt', 1), ('head_sha', OTHER),
                             ('head_branch', 'untrusted'), ('event', 'push'),
                             ('path', '.github/workflows/other.yml'),
                             ('repository', {'full_name': 'wrong/repository'}),
                             ('status', 'in_progress'), ('conclusion', 'failure')):
            with self.subTest(field=field), patch.dict(self.retry, {field: value}):
                with self.assertRaisesRegex(ValueError, 'publication retry'):
                    self.qualified()
        for conclusion in ('failure', 'skipped'):
            self.retry_jobs[:] = [dict(name='dev-release', conclusion=conclusion)]
            with self.assertRaisesRegex(ValueError, 'publication retry'):
                self.qualified()
        self.retry_jobs.clear()
        with self.assertRaisesRegex(ValueError, 'publication retry'):
            self.qualified()

    def test_publication_requires_frozen_aws_receipt_and_original_attempt(self):
        automation.validate_staging_receipts(self.manifest)
        for field in ('headlessQualificationRunId', 'headlessQualificationRunAttempt'):
            changed = dict(self.manifest)
            del changed[field]
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, 'explicit source'):
                automation.validate_staging_receipts(changed)
        for name in automation.QUALIFY_FILES:
            changed = copy.deepcopy(self.manifest)
            changed['sha256'][name] = '0' * 64
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, 'frozen AWS receipt'):
                automation.validate_staging_receipts(changed)

    def test_mac_only_or_unplanned_aws_evidence_cannot_publish_staging(self):
        for change in ('no-aws', 'unplanned-aws', 'wrong-source', 'accepted-failure', 'wrong-workflow'):
            receipt = copy.deepcopy(self.headless)
            if change == 'no-aws':
                receipt['qualification'].pop('linux')
            elif change == 'unplanned-aws':
                receipt['qualification']['linux']['tests'].append('not_in_the_frozen_plan')
            elif change == 'wrong-source':
                receipt['qualification']['linux']['sourceCommit'] = OTHER
            elif change == 'accepted-failure':
                receipt['qualification']['status'] = 'accepted-known-failures'
            else:
                receipt['qualificationWorkflow'] = automation.BUILD_WORKFLOW
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, 'green exact-source AWS'):
                automation.require_staging_qualification(receipt, SHA)


    def test_frozen_staging_producer_recovery_reruns_only_failed_jobs_not_platforms(self):
        self.responses['actions/runs/41'] = self.producer
        automation.resume(argparse.Namespace(channel='build', run_id='41', tag=None))
        self.assertEqual(self.mutations, [('RERUN_FAILED', '41')])
        self.assertEqual(self.producer_jobs[-1], dict(name='dev-release', conclusion='failure'))
        self.assertTrue(all(job['conclusion'] == 'success' for job in self.input_jobs))
        self.assertFalse(any(argv[:3] == ('gh', 'workflow', 'run') for argv in self.commands))


class StagingRetentionTests(unittest.TestCase):
    def setUp(self):
        self.tags = [automation.snapshot_tag(f'{number:040x}') for number in range(10)]
        self.releases = [dict(tag_name=tag, draft=False, prerelease=True, body='',
                              published_at=f'2026-11-{number + 1:02d}T00:00:00Z')
                         for number, tag in enumerate(self.tags)]
        self.game_runs, self.website_runs = [], []

    def test_newest_seven_known_good_current_and_active_consumers_are_preserved(self):
        unrelated = [dict(tag_name='v1.0.865', draft=False, prerelease=False),
                     dict(tag_name='latest-dev', draft=False, prerelease=True)]
        eligible, held = automation.staging_retention_plan(
            self.releases + unrelated, self.tags[-1], self.tags[1], {self.tags[0]})
        self.assertEqual([item['tag_name'] for item in eligible], [self.tags[2]])
        self.assertTrue(set(self.tags[3:]).issubset(held))
        self.assertNotIn('v1.0.865', held)
        self.assertNotIn('latest-dev', held)

    def test_explicit_and_malformed_investigation_holds_both_prevent_deletion(self):
        self.releases[0]['body'] = '<!-- dunecity-retain: investigating packaged GUI -->'
        self.releases[2]['body'] = '<!-- dunecity-retain -->'
        eligible, held = automation.staging_retention_plan(self.releases, self.tags[-1], self.tags[1])
        self.assertEqual(eligible, [])
        self.assertIn('investigation:', held[self.tags[0]])
        self.assertIn('unknown investigation hold syntax', held[self.tags[2]])

    def test_unknown_dates_or_consumer_authority_retain_with_named_reasons(self):
        self.releases[0]['published_at'] = None
        eligible, held = automation.staging_retention_plan(
            self.releases, self.tags[-1], self.tags[-1], uncertain='consumer API unavailable')
        self.assertEqual(eligible, [])
        self.assertIn('unknown publication date', held[self.tags[0]])
        self.assertIn('consumer API unavailable', held[self.tags[1]])

    def request(self, tag):
        return dict(schema=1, repository=automation.repository(), releaseTag=tag,
                    sourceCommit=automation.STAGING_TAG.fullmatch(tag)[1], websiteCodeCommit=OTHER,
                    publicationManifestSha256='c' * 64, browserArchiveSha256='d' * 64,
                    serviceArchiveSha256='e' * 64)

    def api(self, path):
        if '/contents/deploy/staging-browser.json?' in path:
            tag = self.tags[8] if path.endswith('ref=main') else self.tags[0]
            return dict(type='file', encoding='base64',
                        content=base64.b64encode(json.dumps(self.request(tag)).encode()).decode())
        if '/actions/runs?' in path:
            rows = self.website_runs if path.startswith('repos/VR48/dunelegacy.com/') else self.game_runs
            selected = rows if '?status=in_progress&' in path else []
            return dict(total_count=len(selected), workflow_runs=selected)
        raise AssertionError('Unexpected API request: ' + path)

    def test_current_request_queued_game_tag_and_running_website_commit_pin_sources(self):
        self.game_runs = [dict(id=11, status='queued', head_branch=self.tags[1], path=automation.BUILD_WORKFLOW)]
        self.website_runs = [dict(id=22, status='in_progress', head_sha=OTHER,
                                  path='.github/workflows/deploy-metaserver-droplet.yml')]
        with patch.object(automation, 'api', side_effect=self.api):
            self.assertEqual(automation.staging_consumer_pins(), {self.tags[8], self.tags[1], self.tags[0]})

    def test_unresolved_game_browser_dispatch_is_held_not_guessed_from_default_branch(self):
        self.game_runs = [dict(id=11, status='queued', head_branch='main', path='.github/workflows/web.yml')]
        with patch.object(automation, 'api', side_effect=self.api):
            with self.assertRaisesRegex(ValueError, 'unresolved dispatch inputs'):
                automation.staging_consumer_pins()

    def test_truncated_or_unknown_active_status_is_not_a_safe_deletion_view(self):
        for response in (dict(total_count=1001, workflow_runs=[]),
                         dict(total_count=1, workflow_runs=[dict(id=1, status='unknown')])):
            with patch.object(automation, 'api', return_value=response), self.assertRaises(ValueError):
                list(automation.active_runs(automation.repository()))

    def test_api_failure_retains_everything_without_changing_package_qualification(self):
        with patch.dict(os.environ, RUNNER_TEMP='', GITHUB_STEP_SUMMARY=''), \
             patch.object(automation, 'api', side_effect=RuntimeError('consumer API unavailable')), \
             patch.object(automation.subprocess, 'run') as command, redirect_stdout(io.StringIO()):
            result = automation.prune_staging(argparse.Namespace(current=self.tags[-1], dry_run=False))
        self.assertEqual(result['deleted'], [])
        self.assertIn('retention held:', result['reason'])
        command.assert_not_called()

    def test_writer_body_is_consumed_as_exact_known_good_pin_without_touching_legacy_release(self):
        legacy = 'Historical source and attachments remain unchanged.'
        body = automation.staging_pointer_body(legacy, self.tags[0])
        body = automation.staging_pointer_body(body, self.tags[1])
        pointer = dict(tag_name='latest-dev', draft=False, prerelease=True, body=body)
        self.releases[2]['body'] = '<!-- dunecity-retain: active investigation -->'
        with patch.dict(os.environ, RUNNER_TEMP='', GITHUB_STEP_SUMMARY=''), \
             patch.object(automation, 'api', return_value=self.releases), \
             patch.object(automation, 'optional_release', return_value=pointer), \
             patch.object(automation, 'staging_consumer_pins', return_value={self.tags[0]}), \
             patch.object(automation.subprocess, 'run') as command, redirect_stdout(io.StringIO()):
            result = automation.prune_staging(argparse.Namespace(current=self.tags[-1], dry_run=True))
        self.assertEqual(result['eligible'], [])
        self.assertEqual(result['deleted'], [])
        self.assertIn(self.tags[1], result['held'])
        self.assertIn(legacy, pointer['body'])
        self.assertEqual(automation.staging_pointer_tag(pointer['body']), self.tags[1])
        self.assertEqual(pointer['body'].count('dunecity-staging-tag'), 1)
        command.assert_not_called()

    def test_missing_malformed_duplicate_and_nonpublic_pointer_authority_retains_all(self):
        valid = f'<!-- dunecity-staging-tag: {self.tags[0]} -->'
        cases = [None, dict(draft=False, prerelease=True, body='legacy without marker'),
                 dict(draft=False, prerelease=True, body=valid + valid),
                 dict(draft=False, prerelease=True, body='<!-- dunecity-staging-tag: broken -->'),
                 dict(draft=True, prerelease=True, body=valid),
                 dict(draft=False, prerelease=False, body=valid)]
        for pointer in cases:
            with self.subTest(pointer=pointer), \
                 patch.dict(os.environ, RUNNER_TEMP='', GITHUB_STEP_SUMMARY=''), \
                 patch.object(automation, 'api', return_value=self.releases), \
                 patch.object(automation, 'optional_release', return_value=pointer), \
                 patch.object(automation.subprocess, 'run') as command, redirect_stdout(io.StringIO()):
                result = automation.prune_staging(argparse.Namespace(current=self.tags[-1], dry_run=False))
            self.assertEqual(result['eligible'], [])
            self.assertEqual(result['deleted'], [])
            self.assertIn('retention held:', result['reason'])
            command.assert_not_called()

    def test_retired_snapshot_and_unknown_retirement_state_fail_before_expensive_builds(self):
        tag = self.tags[0]
        with patch.object(automation.subprocess, 'run', return_value=subprocess.CompletedProcess(
                [], 0, json.dumps({'ref': 'refs/tags/' + tag}), '')):
            with self.assertRaisesRegex(ValueError, 'Retired staging snapshot'):
                automation.require_unretired_staging(automation.STAGING_TAG.fullmatch(tag)[1], None)
        with patch.object(automation.subprocess, 'run', return_value=subprocess.CompletedProcess([], 1, '', 'HTTP 503')):
            with self.assertRaisesRegex(RuntimeError, 'Cannot establish'):
                automation.require_unretired_staging(SHA, None)
        with patch.object(automation.subprocess, 'run') as command:
            automation.require_unretired_staging(SHA, {'draft': False})
            command.assert_not_called()

    def test_explicit_retired_browser_request_is_red_and_never_builds_a_replacement(self):
        with tempfile.TemporaryDirectory() as directory:
            event = Path(directory) / 'event.json'
            event.write_text('{}')
            with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event), GITHUB_EVENT_NAME='workflow_dispatch'), \
                 patch.object(automation, 'optional_release', return_value=None), \
                 patch.object(automation.subprocess, 'run') as command:
                with self.assertRaisesRegex(ValueError, 'retired or unavailable'):
                    automation.select_publication(argparse.Namespace(tag=self.tags[0], stable_only=False))
            command.assert_not_called()


    def test_frozen_browser_recipe_is_not_reinterpreted_by_current_control_scripts(self):
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory)
            source, inputs = base / 'source', base / 'inputs'
            inputs.mkdir()
            browser_fixture(source)
            recipe = 'previous-pinned-toolchain-recipe'
            tag = automation.snapshot_tag(SHA, recipe)
            self.assertNotEqual(tag, automation.snapshot_tag(SHA))
            with tarfile.open(inputs / automation.BROWSER, 'w:gz') as archive:
                for path in source.iterdir():
                    archive.add(path, arcname=path.name)
            automation.write_json(inputs / automation.MANIFEST, dict(
                tag=tag, sourceCommit=SHA, recipe=recipe, runId=41,
                sha256={automation.BROWSER: automation.digest(inputs / automation.BROWSER)}))
            args = argparse.Namespace(tag=tag, directory=inputs, output=base / 'play-staging',
                                      service_output=base / 'service')
            with patch.dict(os.environ, GITHUB_OUTPUT='', GITHUB_STEP_SUMMARY=''), \
                 patch.object(automation, 'download_release', return_value={'prerelease': True}), \
                 redirect_stdout(io.StringIO()):
                automation.browser_inputs(args)
            self.assertEqual(automation.digest(args.output / 'dunecity.wasm'), automation.digest(source / 'dunecity.wasm'))


    def test_existing_draft_resumes_publication_instead_of_rebuilding_identical_inputs(self):
        selected, reason = automation.package_decision(SHA, True, {'draft': True})
        self.assertFalse(selected)
        self.assertIn('resume its producing workflow', reason)


class StagingQualificationWaitTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.receipt, read = qualification_fixture(self.root / 'evidence')
        transport = patch.object(automation, 'qualification_read', side_effect=read)
        transport.start()
        self.addCleanup(transport.stop)
        policy = patch.object(automation, 'exception_policy', return_value={})
        policy.start()
        self.addCleanup(policy.stop)
        self.args = argparse.Namespace(sha=SHA, directory=self.root / 'restored', timeout_seconds=60)

    def test_ready_receipt_restores_without_another_build_test_or_watch(self):
        with patch.object(automation.subprocess, 'run') as command:
            automation.wait_qualification(self.args)
        command.assert_not_called()
        self.assertEqual({path.name for path in self.args.directory.iterdir()}, set(automation.QUALIFY_FILES))

    def test_mac_only_receipt_cannot_authorize_public_staging(self):
        _, read = qualification_fixture(self.root / 'mac-only', aws=False)
        with patch.object(automation, 'qualification_read', side_effect=read), \
             patch.object(automation.subprocess, 'run') as command, \
             self.assertRaisesRegex(ValueError, 'green exact-source AWS'):
            automation.wait_qualification(self.args)
        command.assert_not_called()

    def route(self, recent, failed=False):
        original = automation.qualification_api
        def response(path):
            if 'runs?status=success' in path:
                return {'workflow_runs': []}
            if path.endswith('/runs?per_page=100'):
                return {'workflow_runs': recent}
            if failed and '/attempts/1/jobs?' in path:
                return {'jobs': [dict(name='qualify', conclusion='failure')]}
            return original(path)
        return response

    def test_running_qualifier_is_watched_then_frozen_evidence_is_authenticated(self):
        producer = automation.qualification_api(f'repos/{automation.repository()}/actions/runs/71/attempts/1')
        pending = dict(producer, status='in_progress', conclusion=None)
        with patch.object(automation, 'qualification_api', side_effect=self.route([pending])), \
             patch.object(automation.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0)) as command, \
             patch.object(automation.time, 'monotonic', side_effect=[0, 0]):
            automation.wait_qualification(self.args)
        command.assert_called_once()
        self.assertEqual(command.call_args.args[0][:4], ['gh', 'run', 'watch', '71'])
        self.assertEqual(command.call_args.kwargs['timeout'], 60)
        for name in automation.QUALIFY_FILES:
            self.assertEqual((self.args.directory / name).read_bytes(), (self.root / 'evidence' / name).read_bytes())

    def test_failed_qualifier_blocks_without_workflow_or_test_retry(self):
        producer = automation.qualification_api(f'repos/{automation.repository()}/actions/runs/71/attempts/1')
        failed = dict(producer, conclusion='failure')
        with patch.object(automation, 'qualification_api', side_effect=self.route([failed], failed=True)), \
             patch.object(automation.subprocess, 'run') as command, \
             self.assertRaisesRegex(ValueError, 'did not succeed'):
            automation.wait_qualification(self.args)
        command.assert_not_called()
        self.assertFalse(self.args.directory.exists())

    def test_missing_workflow_notification_is_bounded_and_never_authorizes_publication(self):
        self.args.timeout_seconds = 1
        with patch.object(automation, 'qualification_api', side_effect=self.route([])), \
             patch.object(automation.time, 'monotonic', side_effect=[0, 0, 1]), \
             patch.object(automation.time, 'sleep') as sleep, \
             self.assertRaisesRegex(ValueError, 'No green AWS receipt observed'):
            automation.wait_qualification(self.args)
        sleep.assert_called_once_with(1)
        self.assertFalse(self.args.directory.exists())


class HostedHeadlessQualificationTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.names = ['quantbot_all_against_atreides', 'quantbot_scenario_matrix', 'quantbot_ffa_army_deploys']
        self.plan = {'tests': [dict(name=name, properties=[dict(name='LABELS', value=['headless', 'nightly', 'macOS'])])
                               for name in self.names]}
        automation.write_json(self.root / automation.HEADLESS_PLAN, self.plan)
        self.xml = '<testsuite>' + ''.join(f'<testcase name="{name}" status="run"/>' for name in self.names) + '</testsuite>'
        (self.root / automation.HEADLESS_RESULTS).write_text(self.xml)
        (self.root / 'CMakeCache.txt').write_text('DUNECITY_RELEASE_BUILD:BOOL=OFF\nDUNECITY_BUILD_TESTS:BOOL=ON\n')
        args = argparse.Namespace(platform='macos-arm64-headless-qualification', build_root=self.root,
                                  output=self.root / automation.HEADLESS_RECEIPT)
        with patch.dict(os.environ, DUNECITY_RELEASE_BUILD='OFF', PACKAGE_BUILD='false',
                        GITHUB_RUN_ID='41', GITHUB_RUN_ATTEMPT='1', RUNNER_NAME='hosted-test',
                        RUNNER_ENVIRONMENT='github-hosted', RUNNER_ARCH='ARM64',
                        ImageOS='macos15', ImageVersion='fixture-image'), \
             patch.object(automation, 'exception_policy', return_value={}), \
             patch.object(automation, 'run', side_effect=lambda *command: SHA if command[0] == 'git' else 'cmake fixture'):
            automation.record_build(args)
        # Keep the historical same-run contract covered for immutable older releases.
        receipt = json.loads(args.output.read_text())
        receipt.pop('qualificationWorkflow')
        automation.write_json(args.output, receipt)
        self.paths = {name: self.root / name for name in
                      (automation.HEADLESS_PLAN, automation.HEADLESS_RESULTS, automation.HEADLESS_RECEIPT)}

    def test_hosted_off_qualification_binds_all_selected_tests_source_and_result_hashes(self):
        with patch.dict(os.environ, GITHUB_RUN_ID='41'):
            automation.verify_headless_qualification(self.paths, SHA)
        receipt = json.loads(self.paths[automation.HEADLESS_RECEIPT].read_text())
        self.assertEqual(receipt['qualification']['tests'], sorted(self.names))
        self.assertEqual(receipt['releaseBuild'], 'OFF')
        self.assertIs(receipt['packageBuild'], False)
        self.assertEqual(receipt['qualification']['resultsSha256'], automation.digest(self.paths[automation.HEADLESS_RESULTS]))

    def test_failed_skipped_and_missing_execution_cannot_qualify_stable(self):
        for kind in ('failure', 'error', 'skipped'):
            tree = automation.ET.fromstring(self.xml)
            automation.ET.SubElement(tree[0], kind)
            self.paths[automation.HEADLESS_RESULTS].write_text(automation.ET.tostring(tree, encoding='unicode'))
            with self.subTest(kind=kind), self.assertRaisesRegex(ValueError, 'failed, skipped'):
                automation.headless_qualification(self.root)
        self.paths[automation.HEADLESS_RESULTS].write_text('<testsuite/>')
        with self.assertRaisesRegex(ValueError, 'missing or incomplete'):
            automation.headless_qualification(self.root)

    def test_wrong_source_identity_run_or_changed_frozen_results_cannot_publish(self):
        with patch.dict(os.environ, GITHUB_RUN_ID='41'):
            with self.assertRaisesRegex(ValueError, 'source/configuration mismatch'):
                automation.verify_headless_qualification(self.paths, OTHER)
            receipt = json.loads(self.paths[automation.HEADLESS_RECEIPT].read_text())
            receipt['configuration']['DUNECITY_RELEASE_BUILD:BOOL'] = 'ON'
            automation.write_json(self.paths[automation.HEADLESS_RECEIPT], receipt)
            with self.assertRaisesRegex(ValueError, 'source/configuration mismatch'):
                automation.verify_headless_qualification(self.paths, SHA)
            receipt['configuration']['DUNECITY_RELEASE_BUILD:BOOL'] = 'OFF'
            automation.write_json(self.paths[automation.HEADLESS_RECEIPT], receipt)
            self.paths[automation.HEADLESS_RESULTS].write_text(self.xml + '\n')
            with self.assertRaisesRegex(ValueError, 'frozen test results'):
                automation.verify_headless_qualification(self.paths, SHA)
        with patch.dict(os.environ, GITHUB_RUN_ID='42'):
            with self.assertRaisesRegex(ValueError, 'different producing run'):
                automation.verify_headless_qualification(self.paths, SHA)

    def test_empty_or_gui_only_inventory_is_not_headless_nightly_coverage(self):
        for tests in ([], [dict(name='gui', properties=[dict(name='LABELS', value=['gui', 'nightly'])])]):
            automation.write_json(self.paths[automation.HEADLESS_PLAN], {'tests': tests})
            with self.assertRaisesRegex(ValueError, 'nonempty headless nightly'):
                automation.headless_qualification(self.root)


class ReleaseReadinessTests(unittest.TestCase):
    def invoke_plan(self, ref, qualified=None, error=None):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            automation.write_json(root / 'event.json', {'before': OTHER})
            with patch.dict(os.environ, GITHUB_EVENT_PATH=str(root / 'event.json'), GITHUB_EVENT_NAME='push',
                            GITHUB_REF=ref, GITHUB_SHA=SHA, GITHUB_OUTPUT='', GITHUB_STEP_SUMMARY=''), \
                 patch.object(automation, 'qualification_for', return_value=qualified, side_effect=error), \
                 patch.object(automation, 'api', return_value={'files': [{'filename': 'src/Game.cpp'}]}), \
                 patch.object(automation, 'reuse_qualification') as reuse:
                automation.plan(argparse.Namespace(output=root / 'selection.json'))
                return json.loads((root / 'selection.json').read_text()), reuse.call_count

    def test_main_reuses_exact_green_integration_and_unknown_evidence_runs_ci(self):
        result, calls = self.invoke_plan('refs/heads/main', qualified={'id': 41})
        self.assertFalse(result['run'])
        self.assertEqual(calls, 0)
        result, _ = self.invoke_plan('refs/heads/main', error=ValueError('no green source'))
        self.assertTrue(result['run'])

    def test_tag_checks_readiness_before_emitting_platform_admission(self):
        result, calls = self.invoke_plan('refs/tags/v' + VERSION)
        self.assertTrue(result['stable'])
        self.assertEqual(calls, 1)


class QualificationAdmissionTests(unittest.TestCase):
    def invoke(self, event, name='workflow_run', ref='refs/heads/main', latest=SHA,
               reusable=False, recipe_matches=True, ci_error=None):
        with tempfile.TemporaryDirectory() as tmp:
            event_path = Path(tmp) / 'event.json'
            automation.write_json(event_path, event)
            def api(path):
                if '/git/ref/heads/' in path:
                    return {'object': {'sha': latest}}
                if '/contents/' in path:
                    return {'sha': 'recipe' if recipe_matches or path.endswith(SHA) else 'changed'}
                raise AssertionError(path)
            with patch.dict(os.environ, GITHUB_EVENT_PATH=str(event_path), GITHUB_EVENT_NAME=name,
                            GITHUB_REF=ref, GITHUB_SHA=OTHER), \
                 patch.object(automation, 'qualification_api', side_effect=api), \
                 patch.object(automation, 'qualification_for', return_value={'id': 41}, side_effect=ci_error) as green, \
                 patch.object(automation, 'reuse_qualification', side_effect=None if reusable else ValueError('none')), \
                 patch.object(automation, 'emit') as emit:
                automation.select_qualification(argparse.Namespace())
                return emit.call_args.args[0], green.call_count

    def event(self, **overrides):
        source = dict(head_branch=automation.STAGING, event='push', conclusion=None, head_sha=SHA,
                      head_repository={'full_name': automation.repository()})
        source.update(overrides)
        return {'action': 'requested', 'workflow_run': source}

    def test_failed_fork_wrong_branch_and_nonpush_never_admit(self):
        for override in [dict(conclusion='failure'), dict(head_branch='release-idea'), dict(event='pull_request'),
                         dict(head_repository={'full_name': 'fork/dunecity'})]:
            with self.subTest(override=override):
                values, checked = self.invoke(self.event(**override))
                self.assertFalse(values['run'])
                self.assertEqual(checked, 0)

    def test_superseded_auto_candidate_coalesces_but_explicit_pin_survives(self):
        values, checked = self.invoke(self.event(), latest=OTHER)
        self.assertFalse(values['run']); self.assertEqual(checked, 0)
        values, checked = self.invoke({'inputs': {'sha': SHA}}, name='workflow_dispatch', latest=OTHER)
        self.assertTrue(values['run']); self.assertEqual(checked, 1)

    def test_already_qualified_candidate_does_not_rerun(self):
        values, checked = self.invoke(self.event(), reusable=True)
        self.assertFalse(values['run']); self.assertEqual(checked, 0)

    def test_requested_push_starts_before_platform_ci_completes(self):
        values, checked = self.invoke(self.event(), ci_error=ValueError('CI still running'))
        self.assertTrue(values['run'])
        self.assertEqual(values['sha'], SHA)
        self.assertEqual(checked, 0)

    def test_completed_notification_cannot_launch_duplicate_qualification(self):
        event = self.event(conclusion='success')
        event['action'] = 'completed'
        values, checked = self.invoke(event)
        self.assertFalse(values['run'])
        self.assertEqual(checked, 0)

    def test_explicit_pin_still_refuses_incomplete_platform_ci(self):
        with self.assertRaisesRegex(ValueError, 'CI still running'):
            self.invoke({'inputs': {'sha': SHA}}, name='workflow_dispatch',
                        ci_error=ValueError('CI still running'))

    def test_control_recipe_drift_and_untrusted_dispatch_ref_fail_closed(self):
        with self.assertRaisesRegex(ValueError, 'recipes differ'):
            self.invoke(self.event(), recipe_matches=False)
        with self.assertRaisesRegex(ValueError, 'trusted main/integration'):
            self.invoke({'inputs': {'sha': SHA}}, name='workflow_dispatch', ref='refs/heads/release-untrusted')


class ReusableQualificationTests(HostedHeadlessQualificationTests):
    def reusable(self):
        receipt = json.loads(self.paths[automation.HEADLESS_RECEIPT].read_text())
        receipt['qualificationWorkflow'] = automation.QUALIFY_WORKFLOW
        automation.write_json(self.paths[automation.HEADLESS_RECEIPT], receipt)
        return receipt

    def producer(self):
        return dict(id=41, run_attempt=1, workflow_id=7, path=automation.QUALIFY_WORKFLOW,
                    status='completed', conclusion='success', event='workflow_run',
                    head_branch='main', head_sha=OTHER,
                    head_repository={'full_name': automation.repository()}, display_title='Qualify ' + SHA)

    def api_for(self, producer):
        def response(path):
            if '/attempts/1/jobs' in path:
                return {'jobs': [dict(name=name, conclusion='success', labels=['macos-15'], runner_name='hosted-test') for name in ('select-candidate', 'qualify')]}
            if '/attempts/1' in path:
                return producer
            if '/contents/' in path:
                return {'sha': 'same-workflow-blob'}
            if path.endswith('/qualify-release.yml'):
                return {'id': 7}
            raise AssertionError(path)
        return response

    def test_cross_run_reuse_authenticates_original_attempt_and_bytes(self):
        receipt = self.reusable()
        producer = self.producer()
        contents = {name: path.read_bytes() for name, path in self.paths.items()}
        with patch.dict(os.environ, GITHUB_RUN_ID='999'), \
             patch.object(automation, 'exception_policy', return_value={}), \
             patch.object(automation, 'qualification_api', side_effect=self.api_for(producer)), \
             patch.object(automation, 'qualification_artifact', return_value=contents):
            automation.verify_headless_qualification(self.paths, SHA)
            receipt['runnerImageVersion'] = 'tampered'
            automation.write_json(self.paths[automation.HEADLESS_RECEIPT], receipt)
            with self.assertRaisesRegex(ValueError, 'immutable producer artifact'):
                automation.verify_headless_qualification(self.paths, SHA)

    def test_wrong_producer_branch_repository_event_attempt_recipe_or_job_is_rejected(self):
        receipt = self.reusable()
        for field, value in [('head_branch', 'release-attacker'), ('event', 'pull_request'),
                             ('head_repository', {'full_name': 'fork/dunecity'}), ('conclusion', 'failure'),
                             ('workflow_id', 99), ('run_attempt', 2), ('id', 42), ('path', automation.BUILD_WORKFLOW)]:
            producer = self.producer(); producer[field] = value
            with self.subTest(field=field), patch.object(automation, 'qualification_api', side_effect=self.api_for(producer)), \
                 self.assertRaisesRegex(ValueError, 'Untrusted'):
                automation.qualification_producer(receipt, SHA)
        base = self.api_for(self.producer())
        for suffix, result in [('/attempts/1/jobs?per_page=100', {'jobs': []}),
                               ('?ref=' + OTHER, {'sha': 'changed-recipe'})]:
            with patch.object(automation, 'qualification_api', side_effect=lambda path: result if path.endswith(suffix) else base(path)), \
                 self.assertRaises(ValueError):
                automation.qualification_producer(receipt, SHA)

    def zip_evidence(self, extra=None):
        buffer = automation.io.BytesIO()
        with automation.zipfile.ZipFile(buffer, 'w') as archive:
            for name, path in self.paths.items():
                archive.writestr(name, path.read_bytes())
            if extra:
                archive.writestr(extra, 'unexpected')
        return buffer.getvalue()

    def test_receipt_binds_hosted_or_mini_runner_to_the_authenticated_job(self):
        receipt = self.reusable()
        base = self.api_for(self.producer())
        def api(path):
            data = base(path)
            if '/attempts/1/jobs' in path:
                data['jobs'][1].update(labels=['self-hosted', 'macOS', 'ARM64', 'dunecity-builder'],
                                       runner_name='mini')
            return data
        with patch.object(automation, 'qualification_api', side_effect=api):
            with self.assertRaisesRegex(ValueError, 'runner identity'):
                automation.qualification_producer(receipt, SHA)
            receipt.update(runnerEnvironment='self-hosted', runnerName='mini')
            automation.qualification_producer(receipt, SHA)
            receipt['runnerName'] = 'different-host'
            with self.assertRaisesRegex(ValueError, 'runner identity'):
                automation.qualification_producer(receipt, SHA)

    def test_mini_image_identity_names_macos_and_active_toolchain(self):
        # Command Line Tools have no xcodebuild; asking for it must fail the test too.
        answers = {('sw_vers', '-buildVersion'): '25G83',
                   ('xcode-select', '-p'): '/Library/Developer/CommandLineTools',
                   ('clang', '--version'): 'Apple clang version 21.0.0 (clang-2100.1.1.101)\nTarget: arm64-apple-darwin25.6.0'}
        with patch.dict(os.environ, RUNNER_ENVIRONMENT='self-hosted'), \
             patch.object(automation, 'run', side_effect=lambda *command: answers[command]):
            self.assertEqual(automation.qualification_image_version(),
                'self-hosted:25G83:/Library/Developer/CommandLineTools:Apple clang version 21.0.0 (clang-2100.1.1.101)')

    def test_artifact_transport_rejects_expiry_digest_substitution_and_extra_files(self):
        raw = self.zip_evidence()
        artifact = dict(id=50, name=automation.QUALIFY_ARTIFACT + '-1', expired=False,
                        size_in_bytes=len(raw), digest='sha256:' + automation.hashlib.sha256(raw).hexdigest())
        listing = {'total_count': 1, 'artifacts': [artifact]}
        with patch.object(automation, 'qualification_api', return_value=listing), \
             patch.object(automation, 'qualification_read', return_value=raw):
            self.assertEqual(set(automation.qualification_artifact(self.producer())), set(automation.QUALIFY_FILES))
            artifact['expired'] = True
            with self.assertRaisesRegex(ValueError, 'expired'):
                automation.qualification_artifact(self.producer())
            artifact['expired'] = False; artifact['digest'] = 'sha256:' + '0' * 64
            with self.assertRaisesRegex(ValueError, 'digest'):
                automation.qualification_artifact(self.producer())
        raw = self.zip_evidence('../escape')
        artifact['digest'] = 'sha256:' + automation.hashlib.sha256(raw).hexdigest()
        with patch.object(automation, 'qualification_api', return_value=listing), \
             patch.object(automation, 'qualification_read', return_value=raw), \
             self.assertRaisesRegex(ValueError, 'contents'):
            automation.qualification_artifact(self.producer())

    def test_missing_qualification_never_starts_a_build(self):
        args = argparse.Namespace(sha=SHA, directory=self.root / 'reuse')
        with patch.object(automation, 'qualification_api', return_value={'workflow_runs': []}), \
             patch.object(automation.subprocess, 'run') as command, \
             self.assertRaisesRegex(ValueError, 'before creating a production tag'):
            automation.reuse_qualification(args)
        command.assert_not_called()
        self.assertFalse(args.directory.exists())

    def test_known_failure_requires_exact_output_and_retains_fail(self):
        tree = automation.ET.fromstring(self.xml)
        automation.ET.SubElement(tree[0], 'failure', {'message': 'fixture failure'})
        automation.ET.SubElement(tree[0], 'system-out').text = 'path=/tmp/run-abc time=123\nPROBE_FAIL: expected=18 actual=21'
        signature = automation.failure_digest(tree[0])
        self.paths[automation.HEADLESS_RESULTS].write_text(automation.ET.tostring(tree, encoding='unicode'))
        decision = dict(test=self.names[0], failureSha256=signature, owner='Stefan',
                        reason='fixture decision', trackingUrl='https://example.test/decision')
        result = automation.headless_qualification(self.root, {self.names[0]: decision})
        self.assertEqual(result['status'], 'accepted-known-failures')
        self.assertEqual(result['acceptedFailures'], [decision])
        self.assertIn('<failure', self.paths[automation.HEADLESS_RESULTS].read_text())
        tree[0].find('system-out').text = 'path=/tmp/run-xyz time=999\nPROBE_FAIL: expected=18 actual=21'
        self.assertEqual(automation.failure_digest(tree[0]), signature)
        tree[0].find('system-out').text = 'PROBE_FAIL: new regression'
        self.paths[automation.HEADLESS_RESULTS].write_text(automation.ET.tostring(tree, encoding='unicode'))
        with self.assertRaisesRegex(ValueError, 'unaccepted failure'):
            automation.headless_qualification(self.root, {self.names[0]: decision})

    def test_exception_scope_drift_or_missing_owner_is_rejected(self):
        item = dict(test='case', failureSha256='a' * 64, owner='Stefan', reason='fixture',
                    trackingUrl='https://example.test/decision', runnerImageVersion='fixture-image',
                    inputTree={p: p + '-tree' for p in automation.EXCEPTION_INPUTS})
        policy = dict(schema=1, exceptions=[item])
        def git(*args):
            return json.dumps(policy) if args[1] == 'show' else args[-1] + '-tree'
        with patch.object(automation, 'run', side_effect=git), patch.dict(os.environ, ImageVersion='fixture-image'):
            self.assertEqual(automation.exception_policy(SHA), {'case': item})
            with self.assertRaisesRegex(ValueError, 'toolchain image changed'):
                automation.exception_policy(SHA, 'new-image')
            item['inputTree']['src'] = 'old-tree'
            with self.assertRaisesRegex(ValueError, 'scope changed'):
                automation.exception_policy(SHA)
            item['owner'] = ''
            with self.assertRaisesRegex(ValueError, 'Incomplete'):
                automation.exception_policy(SHA)

    def test_github_read_retries_only_transient_server_failures_and_is_bounded(self):
        transient = subprocess.CalledProcessError(1, ['gh', 'api'], stderr=b'HTTP 502 Bad Gateway')
        with patch.object(automation.subprocess, 'check_output', side_effect=[transient, b'{"ok":true}']) as request, \
             patch.object(automation.time, 'sleep') as sleep:
            self.assertEqual(automation.qualification_api('fixture'), {'ok': True})
            self.assertEqual(request.call_count, 2); sleep.assert_called_once_with(1)
        with patch.object(automation.subprocess, 'check_output', side_effect=transient) as request, \
             patch.object(automation.time, 'sleep'), self.assertRaises(subprocess.CalledProcessError):
            automation.qualification_api('fixture')
        self.assertEqual(request.call_count, 3)
        for status in (401, 403, 404):
            failure = subprocess.CalledProcessError(1, ['gh', 'api'], stderr=f'HTTP {status}'.encode())
            with patch.object(automation.subprocess, 'check_output', side_effect=failure) as request, \
                 patch.object(automation.time, 'sleep') as sleep, self.assertRaises(subprocess.CalledProcessError):
                automation.qualification_api('fixture')
            self.assertEqual(request.call_count, 1); sleep.assert_not_called()

    def test_unexplained_ctest_failure_cannot_be_hidden_by_green_xml(self):
        with patch.object(automation, 'exception_policy', return_value={}), \
             patch.object(automation, 'run', return_value=SHA):
            for code in (8, 1, 2):
                with self.subTest(code=code), self.assertRaisesRegex(ValueError, 'exit status'):
                    automation.check_headless(argparse.Namespace(directory=self.root, ctest_status=code))

    def test_full_reuse_writes_only_authenticated_exact_source_evidence(self):
        self.reusable()
        producer = self.producer()
        base = self.api_for(producer)
        def response(path):
            if '/runs?status=success' in path:
                return {'workflow_runs': [producer]}
            return base(path)
        contents = {name: path.read_bytes() for name, path in self.paths.items()}
        destination = self.root / 'consumed'
        with patch.object(automation, 'qualification_api', side_effect=response), \
             patch.object(automation, 'qualification_artifact', return_value=contents), \
             patch.object(automation, 'exception_policy', return_value={}):
            automation.reuse_qualification(argparse.Namespace(sha=SHA, directory=destination))
            self.assertEqual({p.name: p.read_bytes() for p in destination.iterdir()}, contents)
            receipt = json.loads(contents[automation.HEADLESS_RECEIPT])
            receipt['sourceCommit'] = OTHER
            contents[automation.HEADLESS_RECEIPT] = json.dumps(receipt).encode()
            with self.assertRaisesRegex(ValueError, 'No reusable'):
                automation.reuse_qualification(argparse.Namespace(sha=SHA, directory=self.root / 'wrong-source'))
            self.assertFalse((self.root / 'wrong-source').exists())

    def test_headless_labels_must_exclude_gui_and_every_test_must_be_nightly(self):
        for labels in (['headless', 'nightly', 'gui'], ['headless']):
            self.plan['tests'][0]['properties'][0]['value'] = labels
            automation.write_json(self.paths[automation.HEADLESS_PLAN], self.plan)
            with self.assertRaisesRegex(ValueError, 'headless nightly'):
                automation.headless_qualification(self.root)


def load_tests(loader, tests, pattern):
    # CI runs this file by name; the AWS-split qualification tests live beside it.
    spec = importlib.util.spec_from_file_location('test_qualification_aws', Path(__file__).with_name('test_qualification_aws.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    tests.addTests(loader.loadTestsFromModule(module))
    return tests


if __name__ == '__main__':
    unittest.main()
