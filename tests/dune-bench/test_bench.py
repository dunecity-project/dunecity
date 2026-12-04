#!/usr/bin/env python3
"""Public manifest, score-integrity, resume and reply-reliability regressions."""
import copy
import importlib.util
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / 'tools/dune-bench'
sys.path[:0] = [str(TOOLS), str(ROOT / 'tests/ai')]
import common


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


class ManifestContract(unittest.TestCase):
    def test_public_manifest_and_historical_envelopes_are_consistent(self):
        manifest = common.load(ROOT / 'benchmarks/dune-bench/1.0.0.json')
        common.validate_manifest(manifest)
        for cell in manifest['cells']:
            self.assertIsNotNone(cell['expected_control']['outcome'], cell['id'])
        for path in sorted((ROOT / 'benchmarks/dune-bench/results').glob('*.json')):
            with self.subTest(path=path.name):
                common.validate_result(common.load(path), manifest)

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


class ReplyFormatContract(unittest.TestCase):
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

    def test_exit_zero_no_complete_cli_reply_is_model_failure_not_provider_failure(self):
        loop = module(ROOT / 'tests/ai/agent-seat-loop.py', 'bench_no_reply')
        for engine in ('omp', 'codex'):
            with self.assertRaises(loop.DecisionFormatError):
                loop.decode_reply('', engine)
        raw = json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='error', errorMessage='overloaded')))
        with self.assertRaisesRegex(RuntimeError, 'overloaded'):
            loop.decode_reply(raw, 'omp')


if __name__ == '__main__':
    unittest.main()
