#!/usr/bin/env python3
"""Public manifest, score-integrity, resume and reply-reliability regressions."""
import copy
import importlib.util
import io
import json
import os
from pathlib import Path
import selectors
import subprocess
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import threading
import time
import unittest
from unittest.mock import Mock, patch

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / 'tools/dune-bench'
sys.path[:0] = [str(TOOLS), str(ROOT / 'tests/ai')]
import common
from agent_seat import Game, NativeShutdownError


def module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


runner = module(TOOLS / 'run.py', 'dune_bench_runner')


def attempt(outcome, index=1, cost=.1):
    return dict(index=index, classification='resolved' if outcome else 'infrastructure_failure',
                outcome=outcome, wall_seconds=1.0, model_calls=2, reply_failures=int(outcome == 'reply_failure'),
                cost_usd=cost, reason=None, evidence=[])


def result_cell(outcome='won', attempts=None):
    attempts = attempts or [attempt(outcome)]
    return dict(cell_id='one', outcome=outcome, simulated_seconds=60, wall_seconds=1,
                model_calls=2, reply_failures=int(outcome == 'reply_failure'), cost_usd=.1,
                control=dict(outcome='lost', simulated_seconds=90, digest='123', evidence=[]),
                attempts=attempts, evidence=[], reported_model_ids=['model'], harness_revision='5311')


class AdapterConfiguration(unittest.TestCase):
    def test_model_study_requires_an_explicit_environment_key(self):
        anti = module(ROOT / 'tests/ai/anti-rush-study.py', 'bench_anti_credentials')
        with TemporaryDirectory() as directory:
            root = Path(directory)
            ledger = root / 'ledger.json'
            ledger.write_text('{}')
            arguments = [anti.__file__, '--phase', 'models', '--results', str(root / 'results'),
                         '--build-dir', str(root / 'build'), '--prebuilt-probe', str(root / 'probe'),
                         '--ledger', str(ledger)]
            error = io.StringIO()
            with patch.dict(os.environ, {'MINIMAX_API_KEY': ''}), \
                    patch.object(sys, 'argv', arguments), patch.object(sys, 'stderr', error), \
                    patch.object(anti.subprocess, 'check_output',
                                 side_effect=AssertionError('external credential lookup is forbidden')), \
                    self.assertRaises(SystemExit) as stopped:
                anti.main()
            self.assertEqual(stopped.exception.code, 2)
            self.assertIn('MINIMAX_API_KEY', error.getvalue())

    def test_hermes_requires_host_before_reading_turn_state(self):
        adapter = module(ROOT / 'tests/ai/agent-seat-hermes.py', 'bench_hermes_configuration')
        error = io.StringIO()
        with patch.dict(os.environ, {'DUNECITY_HERMES_HOST': ''}), \
                patch.object(sys, 'argv', [adapter.__file__]), \
                patch.object(sys, 'stdin', io.StringIO('')), patch.object(sys, 'stderr', error), \
                self.assertRaises(SystemExit) as stopped:
            adapter.main()
        self.assertEqual(stopped.exception.code, 2)
        self.assertIn('--host', error.getvalue())
        self.assertIn('DUNECITY_HERMES_HOST', error.getvalue())

    def test_native_report_rejects_empty_collections_without_starting_preparation(self):
        with TemporaryDirectory() as directory:
            for selection in (['--prepare-only'], ['--tier', 'smoke']):
                with self.subTest(selection=selection):
                    result = subprocess.run(
                        [sys.executable, str(ROOT / 'tests/ai/dune-bench-controls.py'),
                         '--results', directory, '--report', *selection],
                        cwd=directory, capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn('missing successful completion', result.stderr)


class ManifestContract(unittest.TestCase):
    def test_public_manifest_and_compact_control_index_are_consistent(self):
        manifest = common.load(ROOT / 'benchmarks/dune-bench/1.0.0.json')
        common.validate_manifest(manifest)
        index = common.load(ROOT / manifest['control_reference']['path'])
        broken = copy.deepcopy(index)
        broken['controls'][1] = copy.deepcopy(broken['controls'][0])
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            common.validate_control_index(broken, manifest)
        manifest['control_reference']['sha256'] = '0' * 64
        with self.assertRaisesRegex(ValueError, 'checksum'):
            common.validate_manifest(manifest)

    def test_small_synthetic_envelopes_validate_scoring_and_censored_attempts(self):
        manifest = dict(suite_id='dune-bench', suite_version='0.0.1', seat_route='observer',
                        cells=[dict(id='one', tiers=['core'])])
        fixtures = ROOT / 'tests/dune-bench/fixtures'
        completed = common.load(fixtures / 'completed.json')
        pending = common.load(fixtures / 'provider-cutoff.json')
        common.validate_result(completed, manifest)
        common.validate_result(pending, manifest)
        completed['cells'][0]['outcome'] = 'lost'
        with self.assertRaisesRegex(ValueError, 'first resolved'):
            common.validate_result(completed, manifest)
        pending['status'] = 'completed'
        with self.assertRaisesRegex(ValueError, 'unfinished'):
            common.validate_result(pending, manifest)

    def test_frozen_regeneration_rejects_corruption_and_keeps_relative_evidence(self):
        history = module(TOOLS / 'import_history.py', 'bench_frozen_checksums')
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            frozen = root / 'frozen'
            output = root / 'regenerated'
            manifest = root / 'suite.json'
            controls = root / 'controls.json'
            result = common.load(ROOT / 'tests/dune-bench/fixtures/completed.json')
            result['run_before_release'] = True
            result['integrity']['evidence'] = [dict(path='../evidence/cohort.json', sha256='0' * 64)]
            common.atomic_json(frozen / 'example/result.json', result)
            common.atomic_json(frozen / 'evidence/cohort.json', {})
            common.atomic_json(controls, {})
            common.atomic_json(manifest, dict(suite_id='dune-bench', suite_version='0.0.1',
                                             seat_route='observer', cells=[dict(id='one', tiers=['core'])]))
            with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
                history.regenerate_frozen(frozen, manifest, output, controls)
            self.assertFalse((output / 'example/result.json').exists())
            result['integrity']['evidence'][0]['sha256'] = common.sha256(frozen / 'evidence/cohort.json')
            common.atomic_json(frozen / 'example/result.json', result)
            history.regenerate_frozen(frozen, manifest, output, controls)
            exported = common.load(output / 'example/result.json')
            reference = exported['integrity']['evidence'][0]
            self.assertEqual(reference['path'], '../evidence/cohort.json')
            self.assertEqual(common.sha256(output / 'example' / reference['path']), reference['sha256'])

    def test_exported_locations_and_benchmark_docs_never_include_absolute_machine_paths(self):
        import re
        history = module(TOOLS / 'import_history.py', 'bench_evidence_roots')
        forbidden = re.compile(r'/(?:Users|home)/|/(?:private/)?tmp/|(?<![A-Za-z0-9])[A-Za-z]:[\\/]')
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            locations = history.EvidenceRoots(
                {'evidence': root}, location_roots=[('source', '/home/example/source'),
                                                    ('runtime', r'C:\scratch\run')])
            exported = locations.public_document({
                'known': str(root / 'case/score.json'),
                'source': '/home/example/source/native.cpp',
                'runtime': r'C:\scratch\run\control.json',
                'unknown': '/Users/example/Desktop/personal-save',
                '/home/example/private-key': 'private-key entry',
                'historical_path_provenance': {'old': '/private/tmp/private-run'}})
            self.assertEqual(exported['known'], 'evidence://evidence/case/score.json')
            self.assertEqual(exported['source'], 'evidence://source/native.cpp')
            self.assertEqual(exported['runtime'], 'evidence://runtime/control.json')
            self.assertNotIn('historical_path_provenance', exported)
            self.assertIsNone(forbidden.search(json.dumps(exported)))
        for path in (ROOT / 'docs/dune-bench').glob('*.md'):
            with self.subTest(path=path.name):
                self.assertIsNone(forbidden.search(path.read_text()))


    def test_native_roster_rejects_extra_seats_humans_or_changed_permissions(self):
        proof = module(TOOLS / 'prepare.py', 'bench_native_roster_proof')
        row = proof.native_roster(
            'AGENT_SEAT_ROSTER: match_id=g game_id=g house=1 team=1 player_id=17 '
            'class=qBotHard preset=none registered_humans=0 observing=1 '
            'plan_building_sites=1 plain_control=0')
        expected = dict(house=1, player_class='qBotHard', preset='none', game_id='g')
        self.assertIs(proof.observer_roster([row], **expected), row)
        for key, value in (('house', '0'), ('class', 'qBotEasy'), ('preset', 'builder'),
                           ('registered_humans', '1'), ('observing', '0'),
                           ('plan_building_sites', '0'), ('plain_control', '1'),
                           ('match_id', 'other'), ('game_id', 'other')):
            with self.subTest(key=key), self.assertRaises(ValueError):
                proof.observer_roster([dict(row, **{key: value})], **expected)
        with self.assertRaises(ValueError):
            proof.observer_roster([row, dict(row, house='0')], **expected)
        with self.assertRaises(ValueError):
            proof.observer_roster([], **expected)

    def test_core_reproduces_the_eight_published_settings_not_just_a_count(self):
        manifest = common.load(ROOT / 'benchmarks/dune-bench/1.0.0.json')
        cells = [cell for cell in manifest['cells'] if 'core' in cell['tiers']]
        roster = set()
        for cell in cells:
            self.assertEqual(cell['map'], dict(source='generated', name='Random 64x64 seed7301', size=64, seed=7301, symmetric=True))
            self.assertEqual((cell['mode'], cell['credits'], cell['tech'], cell['fog'], cell['time_limit_seconds'], cell['cadence']),
                             ('vanilla', 3000, 9, False, 1800, '5311'))
            self.assertEqual(cell['starting_kit'], dict(base='medium', army_selector=0, army_budget=0, city_selector=0))
            roster.add((cell['difficulty'], cell['house'], cell['game_seed'], cell['start_slot']))
        self.assertEqual(roster, {(difficulty, house, seed, slot) for difficulty in ('hard', 'brutal')
                                 for house, seed in (('harkonnen', 42), ('atreides', 43)) for slot in (0, 1)})

    def test_altered_manifest_cannot_hide_duplicate_cells_or_fog(self):
        manifest = common.load(ROOT / 'benchmarks/dune-bench/1.0.0.json')
        duplicate = copy.deepcopy(manifest)
        duplicate['cells'][1]['id'] = duplicate['cells'][0]['id']
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            common.validate_manifest(duplicate)
        manifest['cells'][0]['fog'] = True
        with self.assertRaisesRegex(ValueError, 'authority boundary'):
            common.validate_manifest(manifest)

    def test_schema_rejects_boolean_call_counts_and_unknown_result_fields(self):
        schema = common.load(TOOLS / 'result.schema.json')['properties']['cells']['items']
        cell = result_cell()
        common.validate(cell, schema)
        cell['model_calls'] = True
        with self.assertRaises(ValueError):
            common.validate(cell, schema)
        cell['model_calls'] = 2
        cell['secret_score_override'] = 1
        with self.assertRaises(ValueError):
            common.validate(cell, schema)


    def test_external_prompt_and_memory_configuration_are_not_lost_from_identity(self):
        metadata = dict(name='external', version='1', repository='https://example.org/harness',
                        description='Isolated test harness', learns_across_games=False, human_in_the_loop=False)
        with TemporaryDirectory() as temporary:
            path = Path(temporary) / 'harness.json'
            args = SimpleNamespace(engine='command', model='model', effort='low',
                                   command='external', harness_file=path, billing='unreported')
            common.atomic_json(path, dict(metadata, configuration=dict(prompt='A', memory='frozen-book')))
            first = runner.harness_metadata(args, [dict(id='one', cadence='cadence-v2')])
            common.atomic_json(path, dict(metadata, configuration=dict(prompt='B', memory='frozen-book')))
            second = runner.harness_metadata(args, [dict(id='one', cadence='cadence-v2')])
            self.assertEqual(first['configuration']['external']['memory'], 'frozen-book')
            self.assertNotEqual(first['configuration_sha256'], second['configuration_sha256'])


    def test_every_engine_requires_an_explicit_model_before_any_preparation(self):
        for engine in ('omp', 'claude', 'codex', 'minimax', 'command'):
            with self.subTest(engine=engine):
                command = [sys.executable, str(TOOLS / 'run.py'), '--engine', engine]
                if engine == 'command':
                    command.extend(('--command', 'false'))
                process = subprocess.run(command, capture_output=True, text=True, timeout=3)
                self.assertEqual(process.returncode, 2)
                self.assertIn(f'--engine {engine} requires --model', process.stderr)


class ScoringContract(unittest.TestCase):
    def test_reply_failure_resolves_before_later_win_while_infrastructure_does_not(self):
        failed = attempt('reply_failure', 2)
        attempts = [attempt(None), failed, attempt('won', 3)]
        self.assertIs(common.first_resolved(attempts), failed)
        self.assertEqual(common.first_resolved([attempt(None), attempt('lost', 2)])['outcome'], 'lost')
        with self.assertRaisesRegex(ValueError, 'censored'):
            common.first_resolved([dict(attempt(None), outcome='lost')])

    def test_partial_and_smoke_are_unranked_and_unknown_cost_is_not_zero(self):
        cell = result_cell(attempts=[attempt(None), attempt('won', 2)])
        for tier, total in (('core', 2), ('smoke', 1)):
            summary = common.summarize([cell], total, tier)
            self.assertFalse(summary['ranked'])
            self.assertIsNone(summary['win_rate'])
            self.assertIsNone(summary['control_win_rate'])
        pending = [dict(cell_id='two', attempts=[attempt(None, cost=None)])]
        summary = common.summarize([cell], 2, 'standard', pending)
        self.assertEqual(summary['infrastructure_attempts'], 2)
        self.assertEqual(summary['model_calls'], 6)
        self.assertIsNone(summary['cost_usd'])
        self.assertEqual(common.summarize([result_cell('reply_failure')], 1, 'core')['wins'], 0)

    def test_decimal_costs_include_censored_prefix_without_float_sum_drift(self):
        cell = result_cell(attempts=[attempt(None, cost=.1), attempt('won', 2, cost=.2)])
        summary = common.summarize([cell], 1, 'core')
        self.assertEqual(summary['cost_usd'], .3)
        self.assertEqual(summary['infrastructure_attempts'], 1)

    def test_account_balance_failure_is_censored_without_automatic_retry(self):
        import agent_seat_minimax as minimax
        import urllib.error
        client = minimax.MiniMaxClient.__new__(minimax.MiniMaxClient)
        client._key, client.ledger = 'test-not-a-credential', Mock()
        error = urllib.error.HTTPError(minimax.ENDPOINT, 402, 'Payment Required', {},
                    io.BytesIO(b'{"error":{"type":"insufficient_balance_error"}}'))
        with TemporaryDirectory() as temporary:
            directory = Path(temporary)
            with patch.object(minimax.urllib.request, 'urlopen', side_effect=error) as provider:
                with self.assertRaisesRegex(RuntimeError, 'HTTP 402') as rejected:
                    client.complete('MiniMax-M4', 'instructions', '{}', 1,
                                    directory / 'provider-error.json', 'g')
            provider.assert_called_once()
            self.assertTrue(error.closed)
            failure = dict(type=type(rejected.exception).__name__, message=str(rejected.exception),
                           attempts=[dict(error=str(rejected.exception), tokens=None)])
            score = dict(game_id='g', execution_status='failed', outcome='time_limit',
                         failure=failure, scorecard=dict(agent_calls=1))
            self.assertIsNone(runner.classify(score))
            self.assertFalse(runner.retryable_infrastructure(score, dict(returncode=1), False))
            self.assertEqual(runner.accounting(directory, score, directory / 'ledger.json')[:2], (1, 0))
            history = module(TOOLS / 'import_history.py', 'bench_history_provider_failure')
            self.assertEqual(history.classify(score, failure)[:2], ('infrastructure_failure', None))

    def test_provider_response_closes_before_retryable_availability_failure(self):
        import agent_seat_minimax as minimax
        import urllib.error
        client = minimax.MiniMaxClient.__new__(minimax.MiniMaxClient)
        client._key, client.ledger = 'test-not-a-credential', Mock()
        body = io.BytesIO(b'{"error":{"type":"overloaded"}}')
        error = urllib.error.HTTPError(minimax.ENDPOINT, 503, 'Unavailable', {'Retry-After': '2'}, body)
        with TemporaryDirectory() as temporary:
            with patch.object(minimax.urllib.request, 'urlopen', side_effect=error):
                with self.assertRaisesRegex(RuntimeError, 'HTTP 503') as rejected:
                    minimax.MiniMaxClient.complete.__wrapped__(
                        client, 'MiniMax-M4', 'instructions', '{}', 1,
                        Path(temporary) / 'provider-error.json', 'g')
        self.assertTrue(body.closed)
        self.assertTrue(rejected.exception.retryable)
        self.assertEqual(rejected.exception.retry_after, '2')

    def test_native_end_game_after_a_provider_cutoff_is_not_a_scored_timeout(self):
        score = dict(execution_status='failed', outcome='time_limit', failure=dict(type='TimeoutError'))
        self.assertIsNone(runner.classify(score))
        score['failure']['type'] = 'DecisionFormatError'
        self.assertEqual(runner.classify(score), 'reply_failure')

    def test_native_arguments_preserve_actual_army_selector_and_slot(self):
        manifest = common.load(ROOT / 'benchmarks/dune-bench/1.0.0.json')
        cell = next(cell for cell in manifest['cells'] if cell['starting_kit']['army_budget'] == 10000 and cell['start_slot'])
        args = runner.game_arguments(cell)
        specification = args[args.index('--skirmish') + 1]
        self.assertIn('army=4', specification)
        self.assertNotIn('army=10000', specification)
        self.assertIn('--swap-starts', args)
        self.assertEqual(args[args.index('--seed') + 1], str(cell['game_seed']))


    def test_provider_cutoff_is_not_counted_as_a_bad_model_reply(self):
        failure = dict(type='TimeoutError', attempts=[dict(error='bad JSON', tokens=None),
                                                     dict(error='provider timeout', tokens=None)])
        with TemporaryDirectory() as temporary:
            path = Path(temporary)
            score = dict(game_id='g', scorecard=dict(agent_calls=2), failure=failure)
            calls, replies, cost, _ = runner.accounting(path, score, path / 'ledger.json')
            self.assertEqual((calls, replies, cost), (2, 1, None))
            score['failure'] = dict(type='RuntimeError', attempts=[dict(error='overload', tokens=None)])
            score['scorecard']['agent_calls'] = 1
            self.assertEqual(runner.accounting(path, score, path / 'ledger.json')[:2], (1, 0))

    def test_interrupted_first_paid_call_is_recovered_from_its_notes_game_id(self):
        with TemporaryDirectory() as temporary:
            path = Path(temporary)
            common.atomic_json(path / 'notes.json', dict(game_id='inflight'))
            common.atomic_json(path / 'ledger.json', dict(games={
                'inflight': dict(calls=2, spent_nusd=30000000, unknown_cost_calls=0)}))
            calls, failures, cost, _ = runner.accounting(path, None, path / 'ledger.json')
            self.assertEqual((calls, failures, cost), (2, 0, .03))

    def test_availability_is_replayed_but_credentials_and_invalid_configuration_are_not(self):
        for failure, expected in (
                (dict(type='RuntimeError', message='Provider overloaded'), True),
                (dict(type='RuntimeError', message='network outage', retryable=True), True),
                (dict(type='TimeoutError', message='provider cutoff'), True),
                (dict(type='RuntimeError', message='Invalid API key'), False),
                (dict(type='ValueError', message='Unsupported model'), False)):
            with self.subTest(failure=failure):
                self.assertEqual(runner.retryable_infrastructure(
                    dict(failure=failure), dict(returncode=0), False), expected)

    def test_legacy_uncorrected_helper_defect_does_not_forfeit_the_cell(self):
        history = module(TOOLS / 'import_history.py', 'bench_history_classification')
        score = dict(game_id='old', outcome='ended', seconds=0)
        failure = dict(type='ValueError', message='standing plan permits at most ten next items per producer',
                       attempts=[])
        self.assertEqual(history.classify(score, failure)[:2], ('infrastructure_failure', None))
        self.assertFalse(history.reply_error(failure['type'], failure['message']))
        failure['type'] = 'DecisionFormatError'
        self.assertEqual(history.classify(score, failure)[:2], ('resolved', 'reply_failure'))


class ResumeAndCancellation(unittest.TestCase):
    def test_acknowledged_native_outcome_survives_the_configured_shutdown_deadline(self):
        with TemporaryDirectory() as temporary:
            game = Game.__new__(Game)
            game.closed, game.timeout, game.trace = False, .02, None
            game.results = Path(temporary)
            game.state = dict(done=False, outcome='playing')
            acknowledged = dict(done=True, outcome='won', cycle=3750, seconds=60, digest='314159')
            game.request = lambda _method: acknowledged
            game.selector = selectors.DefaultSelector()
            game.read_fd, game.write_fd = os.pipe()
            game.log = (game.results / 'launcher.log').open('w')
            game.process = subprocess.Popen(
                [sys.executable, '-c', 'import time;time.sleep(5)'],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
            try:
                with self.assertRaises(NativeShutdownError) as caught:
                    game.end_game()
                self.assertEqual(caught.exception.final_state['outcome'], 'won')
                self.assertEqual(caught.exception.final_state['cycle'], 3750)
                self.assertTrue(game.closed)
                self.assertIsNotNone(game.process.poll())
            finally:
                game.close()

    def test_existing_runtime_uses_its_prepared_build_not_the_runner_default(self):
        with TemporaryDirectory() as temporary:
            root = Path(temporary)
            runtime, native = root / 'runtime', root / 'explicit-native-build'
            common.atomic_json(runtime / 'runtime.json', dict(native_build_dir=str(native)))
            self.assertEqual(runner.configured_build_dir(None, runtime), native.resolve())
            override = root / 'explicit-override'
            self.assertEqual(runner.configured_build_dir(override, runtime), override.resolve())

    def test_resolved_evidence_cannot_be_changed_before_resume(self):
        with TemporaryDirectory() as temporary:
            results = Path(temporary).resolve()
            score_path = results / 'score.json'
            common.atomic_json(score_path, dict(scorecard=dict(game_seconds=60)))
            resolved = dict(attempt('won'), score_path='score.json', reported_model_ids=['model'],
                            evidence=[common.evidence(score_path, results)])
            cell = dict(id='one', tiers=['core'], cadence='5311')
            control = dict(outcome='lost', simulated_seconds=90, digest='123', evidence=[])
            self.assertEqual(runner.resolved_cell(cell, [resolved], control, results)['outcome'], 'won')
            common.atomic_json(score_path, dict(scorecard=dict(game_seconds=1)))
            with self.assertRaisesRegex(ValueError, 'evidence changed'):
                runner.resolved_cell(cell, [resolved], control, results)

    def test_cancellation_reaps_the_owned_external_process(self):
        processes = []
        popen = runner.subprocess.Popen
        def launch(*args, **kwargs):
            process = popen(*args, **kwargs)
            processes.append(process)
            return process
        with TemporaryDirectory() as temporary:
            timer = threading.Timer(.2, runner.STOP.set)
            timer.start()
            started = time.monotonic()
            try:
                with patch.object(runner.subprocess, 'Popen', side_effect=launch):
                    with self.assertRaises(InterruptedError):
                        runner.subprocess_game([sys.executable, '-c', 'import time; time.sleep(100)'],
                                               Path(temporary), dict(__import__('os').environ))
                self.assertIsNotNone(processes[0].poll())
                self.assertLess(time.monotonic() - started, 5)
            finally:
                timer.join()
                runner.STOP.clear()


class ReplyFormatContract(unittest.TestCase):
    def test_invalid_cli_envelopes_correct_once_but_provider_errors_never_do(self):
        state = dict(game_id='g', turn_id=7, seconds=0, economy={}, partner={}, builders=[], refineries=[])
        decision = dict(game_id='g', turn_id=7, orders=[dict(op='queue', builder=9, item=41)])
        valid = {
            'claude': json.dumps(dict(result=json.dumps(decision), model='model', usage={'input_tokens': 10})),
            'omp': json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='stop',
                model='model', content=[dict(type='text', text=json.dumps(decision))], usage={'input': 10}))),
            'codex': json.dumps(dict(type='item.completed', item=dict(type='agent_message', text=json.dumps(decision))))}
        errors = {
            'claude': json.dumps(dict(is_error=True, result='overloaded')),
            'omp': json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='error', errorMessage='overloaded'))),
            'codex': json.dumps(dict(type='error', message='overloaded'))}
        for revision, path in (('v2', ROOT / 'tests/ai/agent-seat-loop.py'),
                               ('legacy', TOOLS / 'reference/5311/agent-seat-loop.py')):
            loop = module(path, 'bench_cli_' + revision)
            for engine, bad in [('claude', ''), ('claude', '{"result":null}'), ('omp', 'broken'), ('codex', '[]')]:
                args = SimpleNamespace(command=None, engine=engine, model='model', effort='low',
                                       agent_timeout=5, planning_guidance='baseline', observation_detail=6)
                with self.subTest(revision=revision, engine=engine, bad=bad), TemporaryDirectory() as directory:
                    with patch.object(loop, 'run_command', side_effect=[(bad, 1.0), (valid[engine], 2.0)]):
                        orders, receipt = loop.invoke(args, state, Path(directory), '')
                    self.assertEqual(orders, decision['orders'])
                    self.assertEqual(len(receipt['attempts']), 2)
                    with patch.object(loop, 'run_command', return_value=(bad, 1.0)):
                        with self.assertRaises(loop.DecisionFormatError) as caught:
                            loop.invoke(args, state, Path(directory), '')
                    self.assertEqual(len(caught.exception.attempts), 2)
                    with patch.object(loop, 'run_command', return_value=(errors[engine], 1.0)) as invoke:
                        with self.assertRaisesRegex(RuntimeError, 'overloaded'):
                            loop.invoke(args, state, Path(directory), '')
                    self.assertEqual(invoke.call_count, 1)
                    self.assertEqual((state['turn_id'], state['seconds']), (7, 0))

    def test_exit_zero_bad_command_gets_one_correction_and_one_order_batch(self):
        for name, path in (('v2', ROOT / 'tests/ai/agent-seat-loop.py'),
                           ('legacy', TOOLS / 'reference/5311/agent-seat-loop.py')):
            loop = module(path, 'bench_reply_' + name)
            state = dict(game_id='g', turn_id=7, seconds=0, economy={}, partner={}, builders=[], refineries=[])
            decision = dict(game_id='g', turn_id=7, orders=[dict(op='queue', builder=9, item=41)])
            args = SimpleNamespace(command='external-harness', engine='omp', model='model', effort='low',
                                   agent_timeout=5, planning_guidance='baseline', observation_detail=6)
            with self.subTest(cadence=name), TemporaryDirectory() as directory:
                with patch.object(loop, 'run_command', side_effect=[('', 1.0), (json.dumps(decision), 2.0)]) as invoke:
                    orders, receipt = loop.invoke(args, state, Path(directory), '')
                self.assertEqual(orders, decision['orders'])
                self.assertEqual(len(receipt['attempts']), 2)
                self.assertIn('format_correction', json.loads(invoke.call_args.args[1])['decision_context'])
                self.assertEqual(state['turn_id'], 7)
                with patch.object(loop, 'run_command', return_value=('not JSON', 1.0)) as invoke:
                    with self.assertRaises(loop.DecisionFormatError) as caught:
                        loop.invoke(args, state, Path(directory), '')
                self.assertEqual(invoke.call_count, 2)
                self.assertEqual(len(caught.exception.attempts), 2)
                self.assertEqual(state['seconds'], 0)
                with patch.object(loop, 'run_command', side_effect=TimeoutError('provider timeout')) as invoke:
                    with self.assertRaises(TimeoutError):
                        loop.invoke(args, state, Path(directory), '')
                self.assertEqual(invoke.call_count, 1)

    def test_oversized_order_batch_is_corrected_before_any_native_submission(self):
        state = dict(game_id='g', turn_id=7, seconds=0, economy={}, partner={}, builders=[], refineries=[])
        valid = dict(game_id='g', turn_id=7, orders=[dict(op='queue', builder=9, item=41)])
        invalid = (
            dict(valid, orders=valid['orders'] * 65),
            dict(valid, orders=['not an order object']),
            dict(valid, orders=[dict(valid['orders'][0], extra='x' * 65536)]),
            dict(valid, orders=[dict(valid['orders'][0], item=float('nan'))]),
            dict(valid, turn_id=7.0))
        args = SimpleNamespace(command='external-harness', engine='omp', model='model', effort='low',
                               agent_timeout=5, planning_guidance='baseline', observation_detail=6)
        for revision, path in (('v2', ROOT / 'tests/ai/agent-seat-loop.py'),
                               ('legacy', TOOLS / 'reference/5311/agent-seat-loop.py')):
            loop = module(path, 'bench_batch_' + revision)
            for bad in invalid:
                with self.subTest(revision=revision, invalid=str(bad)[:100]), TemporaryDirectory() as directory:
                    with patch.object(loop, 'run_command', side_effect=[(json.dumps(bad), 1.0), (json.dumps(valid), 2.0)]):
                        orders, receipt = loop.invoke(args, state, Path(directory), '')
                    self.assertEqual(orders, valid['orders'])
                    self.assertEqual(len(receipt['attempts']), 2)
                    with patch.object(loop, 'run_command', return_value=(json.dumps(bad), 1.0)):
                        with self.assertRaises(loop.DecisionFormatError) as caught:
                            loop.invoke(args, state, Path(directory), '')
                    self.assertEqual(len(caught.exception.attempts), 2)
                    self.assertEqual((state['turn_id'], state['seconds']), (7, 0))

    def test_successful_oversized_or_nontext_cli_stdout_is_a_correctable_reply_failure(self):
        for revision, path in (('v2', ROOT / 'tests/ai/agent-seat-loop.py'),
                               ('legacy', TOOLS / 'reference/5311/agent-seat-loop.py')):
            loop = module(path, 'bench_stdout_' + revision)
            for script in ("import sys;sys.stdout.buffer.write(b'\\xff')",
                           "import sys;sys.stdout.write('x'*(2*1024*1024+1))"):
                with self.subTest(revision=revision, script=script), TemporaryDirectory() as directory:
                    directory = Path(directory)
                    with self.assertRaises(loop.DecisionFormatError):
                        loop.admitted_command([sys.executable, '-c', script], None,
                                              directory / 'stdout', directory / 'stderr', 5)

    def test_exit_zero_no_complete_cli_reply_is_model_failure_not_provider_failure(self):
        loop = module(ROOT / 'tests/ai/agent-seat-loop.py', 'bench_no_reply')
        for engine in ('omp', 'codex'):
            with self.assertRaises(loop.DecisionFormatError):
                loop.decode_reply('', engine)
        raw = json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='error', errorMessage='overloaded')))
        with self.assertRaisesRegex(RuntimeError, 'overloaded'):
            loop.decode_reply(raw, 'omp')


def load_tests(loader, tests, _pattern):
    tests.addTests(loader.loadTestsFromModule(module(ROOT / 'tests/ai/agent-seat-loop-unit-test.py',
                                                   'bench_existing_loop_contract')))
    return tests


if __name__ == '__main__':
    unittest.main()
