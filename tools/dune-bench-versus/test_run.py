#!/usr/bin/env python3
"""Consumer-facing schedule/result validation for the separate versus envelope."""
import argparse
import copy
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('versus_public_runner', HERE / 'run.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)
MANIFEST_PATH = runner.ROOT / 'benchmarks/dune-bench-versus/0.2.0.json'


def metadata(manifest, models=('builder-a', 'builder-b'), billing='pay_per_use'):
    return {side: runner.common.harness_block(
        dict(name='script', version='1', repository='local-fixture', description='deterministic command',
             learns_across_games=False, human_in_the_loop=False, seat_route='observer'),
        engine='command', model_id=model, thinking_effort='low', configuration=dict(billing=billing),
        game_order=[cell['id'] for cell in manifest['cells']])
        for side, model in zip(runner.SIDES, models)}


def native_score(cell, *, winner=None, outcome='time_limit', status='completed', models=('builder-a', 'builder-b')):
    a_house = 0 if cell['house'] == 'harkonnen' else 1
    seats = []
    for house in (0, 1):
        model_index = 0 if house == a_house else 1
        seats.append(dict(side='primary' if house == 0 else 'opponent', engine='command',
            model=models[model_index], house=house,
            start_slot=cell['start_slot'] if model_index == 0 else 1 - cell['start_slot'],
            points=.5 if winner is None else float(winner == house), calls=7 if house == 0 else 11,
            tokens=None, cost_usd=None, cost_basis='unreported', charge_type='usage',
            cash_cost_usd=None, reported_model_ids=[]))
    return dict(game_id='match-' + cell['id'], execution_status=status, outcome=outcome,
                forfeit_reasons=[], void_reasons=[], final_native_state=dict(seconds=cell['time_limit_seconds']),
                final_digest='123', seats=seats)


def attempt(score):
    return dict(index=1, classification='resolved', outcome=score['outcome'],
                evidence=[dict(path='score.json', sha256='d' * 64)], accounting=[
                    dict(side='primary', calls=7, cost_usd=None, cash_cost_usd=None),
                    dict(side='opponent', calls=11, cost_usd=None, cash_cost_usd=None)])


def result_for(manifest, meta, matches):
    game = dict(version=None, source_sha='a' * 40, binary_sha256='b' * 64,
                data_sha256='c' * 64, platform='fixture', build_description='deterministic unit fixture')
    integrity = dict(verified=True, seat_route='observer', fixture='unit', ordinary_native_digest='1',
                     seat_none_digest='1', expected_digest=None, match=True, evidence=[],
                     limitations='Unit fixture, not native evidence')
    ids = {row['cell_id'] for row in matches}
    result = dict(schema_version=1, mode='versus', experimental=True, run_id='unit',
        created_at='2026-12-05T00:00:00Z', status='partial' if len(ids) < len(manifest['cells']) else 'completed',
        self_reported=True, suite=dict(id='dune-bench-versus', version=manifest['suite_version'],
        manifest_sha256=runner.common.object_digest(manifest)),
        seats=[dict(side=side, game=game, integrity=integrity, harness=meta[side]) for side in runner.SIDES],
        matches=matches, pending_cells=[cell['id'] for cell in manifest['cells'] if cell['id'] not in ids],
        pending_attempts=[], summary={}, notes=[])
    result['summary'] = runner.summarize_results([result], manifest)
    return result


class VersusContract(unittest.TestCase):
    def setUp(self):
        self.manifest = runner.common.load(MANIFEST_PATH)
        self.cell = self.manifest['cells'][0]
        self.metadata = metadata(self.manifest)
        self.score = native_score(self.cell)
        row = runner.match_row(self.cell, self.score, [attempt(self.score)], self.metadata)
        self.result = result_for(self.manifest, self.metadata, [row])
        self.result['suite']['manifest_sha256'] = runner.common.sha256(MANIFEST_PATH)
        self.result['summary'] = runner.summarize_results([self.result], self.manifest)

    def test_missing_house_or_slot_cannot_be_called_balanced(self):
        altered = copy.deepcopy(self.manifest)
        altered['cells'][3]['start_slot'] = altered['cells'][2]['start_slot']
        with self.assertRaisesRegex(ValueError, 'shared-game-seed block'):
            runner.validate_manifest(altered)

    def test_house_seed_confound_is_not_balanced_despite_equal_marginal_counts(self):
        altered = copy.deepcopy(self.manifest)
        for cell in altered['cells']:
            cell['game_seed'] = 42 if cell['house'] == 'harkonnen' else 43
        with self.assertRaisesRegex(ValueError, 'shared-game-seed block'):
            runner.validate_manifest(altered)

    def test_time_limit_preserves_unknown_cost_and_awards_no_win(self):
        runner.validate_result(self.result, self.manifest, MANIFEST_PATH)
        row = self.result['matches'][0]
        self.assertIsNone(row['winner_side'])
        self.assertEqual([side['points'] for side in row['sides']], [.5, .5])
        self.assertTrue(all(side['cost_usd'] is None for side in row['sides']))
        row['winner_side'] = 'primary'
        with self.assertRaisesRegex(ValueError, 'Winner disagrees'):
            runner.validate_result(self.result, self.manifest, MANIFEST_PATH)

    def test_resolved_match_cannot_be_replayed_for_a_better_outcome(self):
        self.result['matches'][0]['attempts'].append(dict(index=2, classification='resolved', outcome='elimination'))
        with self.assertRaisesRegex(ValueError, 'first resolved'):
            runner.validate_result(self.result, self.manifest, MANIFEST_PATH)

    def test_resume_cannot_substitute_an_unhashed_or_changed_score(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / 'results'
            cell_dir = root / 'cells' / self.cell['id']
            score_path = cell_dir / 'score.json'
            runner.common.atomic_json(score_path, self.score)
            retained = [dict(classification='resolved', score_path=str(score_path.relative_to(root)),
                             evidence=[dict(path=str(score_path.relative_to(root)),
                                            sha256=runner.common.sha256(score_path))])]
            journal = cell_dir / 'attempts.json'
            runner.common.atomic_json(journal, retained)
            args = argparse.Namespace(results=root)
            score, _ = runner.play(self.cell, {}, args, self.manifest, {}, {})
            self.assertEqual(score['outcome'], 'time_limit')
            forged = native_score(self.cell, winner=0, outcome='elimination')
            for replacement in ('unlisted.json', '../outside.json'):
                with self.subTest(replacement=replacement):
                    runner.common.atomic_json(root / replacement, forged)
                    altered = copy.deepcopy(retained)
                    altered[0]['score_path'] = replacement
                    runner.common.atomic_json(journal, altered)
                    with self.assertRaisesRegex(ValueError, 'hashed evidence'):
                        runner.play(self.cell, {}, args, self.manifest, {}, {})
            runner.common.atomic_json(journal, retained)
            runner.common.atomic_json(score_path, forged)
            with self.assertRaisesRegex(ValueError, 'evidence changed'):
                runner.play(self.cell, {}, args, self.manifest, {}, {})

    def test_time_limit_cannot_be_relabelled_as_elimination(self):
        self.result['matches'][0]['outcome'] = 'elimination'
        self.result['matches'][0]['attempts'][-1]['outcome'] = 'elimination'
        with self.assertRaisesRegex(ValueError, 'scored as a different'):
            runner.validate_result(self.result, self.manifest, MANIFEST_PATH)

    def test_declared_house_slot_is_not_only_display_metadata(self):
        self.result['matches'][0]['sides'][0]['start_slot'] = 1
        with self.assertRaisesRegex(ValueError, 'different house or starting slot'):
            runner.validate_result(self.result, self.manifest, MANIFEST_PATH)

    def test_version_one_blocks_remain_closed_inside_each_side(self):
        self.result['seats'][1]['harness']['unreported_tools'] = ['shell']
        with self.assertRaisesRegex(ValueError, 'unknown fields'):
            runner.validate_result(self.result, self.manifest, MANIFEST_PATH)

    def test_custom_subscription_command_cannot_claim_reference_harness_metadata(self):
        args = argparse.Namespace(engine='claude', model='sonnet', harness=None, harness_file=None, command='custom-builder')
        with self.assertRaisesRegex(ValueError, 'Custom commands need'):
            runner.harness_metadata(args, self.manifest, 'primary')

    def test_native_model_cannot_be_relabelled_as_requested_model(self):
        score = copy.deepcopy(self.score)
        score['seats'][1]['model'] = 'another-model'
        with self.assertRaisesRegex(ValueError, 'Native model/engine identity'):
            runner.match_row(self.cell, score, [attempt(score)], self.metadata)

    def test_swapped_atreides_model_gets_its_win_calls_tokens_and_cash(self):
        cell = next(cell for cell in self.manifest['cells'] if cell['house'] == 'atreides')
        score = native_score(cell, winner=1, outcome='elimination')
        score['seats'][0].update(cost_usd=.1, tokens=dict(input=10, output=1))
        score['seats'][1].update(cost_usd=.2, tokens=dict(input=20, output=2))
        row = runner.match_row(cell, score, [attempt(score)], self.metadata)
        self.assertEqual(row['winner_side'], 'primary')
        self.assertEqual((row['sides'][0]['house'], row['sides'][0]['native_side']), (1, 'opponent'))
        self.assertEqual((row['sides'][0]['calls'], row['sides'][0]['tokens']['input'], row['sides'][0]['cash_cost_usd']), (11, 20, .2))
        self.assertEqual(row['sides'][1]['cash_cost_usd'], .1)

    def test_equal_model_mirror_attribution_uses_house_not_model_name(self):
        cell = next(cell for cell in self.manifest['cells'] if cell['house'] == 'atreides')
        score = native_score(cell, winner=1, outcome='elimination', models=('same', 'same'))
        row = runner.match_row(cell, score, [attempt(score)], metadata(self.manifest, ('same', 'same')))
        self.assertEqual(row['winner_side'], 'primary')
        self.assertEqual(row['sides'][0]['calls'], 11)

    def test_atreides_forfeit_blames_the_stable_model_not_native_role(self):
        cell = next(cell for cell in self.manifest['cells'] if cell['house'] == 'atreides')
        score = native_score(cell, winner=0, outcome='forfeit', status='forfeit')
        score['forfeit_reasons'] = [dict(side='opponent', house=1, kind='model_format', reason='Two bad replies')]
        row = runner.match_row(cell, score, [attempt(score)], self.metadata)
        self.assertEqual(row['winner_side'], 'opponent')
        self.assertEqual(row['forfeit_reasons'][0]['side'], 'primary')
        self.assertEqual(row['forfeit_reasons'][0]['native_side'], 'opponent')

    def test_subscription_api_equivalent_is_not_zero_or_cash(self):
        self.score['seats'][0]['cost_usd'] = .25
        meta = metadata(self.manifest, billing='subscription')
        row = runner.match_row(self.cell, self.score, [attempt(self.score)], meta)
        self.assertEqual(row['sides'][0]['cost_usd'], .25)
        self.assertIsNone(row['sides'][0]['cash_cost_usd'])

    def test_all_playing_engines_require_explicit_models_before_any_prepare(self):
        for engine in ('minimax', 'claude', 'omp', 'codex', 'command'):
            with self.subTest(engine=engine), patch.object(sys, 'argv', ['run.py', '--engine', engine]):
                with self.assertRaises(SystemExit) as failure:
                    runner.main()
                self.assertEqual(failure.exception.code, 2)

    def test_http402_is_a_retained_void_not_a_loss(self):
        with tempfile.TemporaryDirectory() as directory:
            args = argparse.Namespace(results=Path(directory), agent_timeout=1, infrastructure_retries=2,
                spend_ledger=Path(directory) / 'spend.json', engine='command', model='builder-a', command='stub-a',
                opponent_engine='command', opponent_model='builder-b', opponent_command='stub-b',
                billing='pay_per_use', opponent_billing='pay_per_use')
            def unavailable(command, output, env):
                score = native_score(self.cell, outcome='void', status='void')
                score['void_reasons'] = [dict(kind='provider_outage', reason='HTTP 402 account balance exhausted')]
                runner.common.atomic_json(output / 'score.json', score)
                return dict(returncode=2, wall_seconds=.1)
            runtime = dict(build_dir='unused', probe='unused', source_sha='a' * 40)
            with patch.object(runner, 'invoke', side_effect=unavailable) as invoked:
                score, attempts = runner.play(self.cell, runtime, args, self.manifest,
                                              dict(primary={}, opponent={}), {})
            self.assertIsNone(score)
            self.assertEqual(invoked.call_count, 1)
            self.assertEqual(attempts[0]['classification'], 'void')
            self.assertIn('402', attempts[0]['reason']['voids'][0]['reason'])

    def test_incomplete_blocks_cannot_skew_equal_weight_start_scores(self):
        manifest = copy.deepcopy(self.manifest)
        templates = [cell for cell in manifest['cells'] if cell['game_seed'] == 42]
        manifest['cells'] = [dict(copy.deepcopy(cell), id=cell['id'] + f'-block{seed}', game_seed=seed)
                             for seed in range(100, 106) for cell in templates]
        meta = metadata(manifest)
        matches = []
        for cell in manifest['cells']:
            if cell['game_seed'] == 105 and not (cell['starting_kit']['base'] == 'medium' and cell['house'] == 'harkonnen' and cell['start_slot'] == 0):
                continue
            a_house = 0 if cell['house'] == 'harkonnen' else 1
            winner = a_house if cell['starting_kit']['base'] == 'medium' else 1 - a_house
            score = native_score(cell, winner=winner, outcome='elimination')
            matches.append(runner.match_row(cell, score, [attempt(score)], meta))
        result = result_for(manifest, meta, matches)
        summary = result['summary']
        a = next(key for key, value in summary['systems'].items() if value['model_id'] == 'builder-a')
        self.assertEqual(sum(row['scored_games'] for row in summary['strata']), 40)
        self.assertEqual(sum(row['pending_games'] for row in summary['strata']), 1)
        self.assertEqual(summary['pairings'][0]['points_rates'][a], .5)
        self.assertEqual(next(row for row in summary['model_summary'] if row['model'] == a)['points_rate'], .5)

    def test_distinct_runs_cannot_reuse_a_native_match_even_with_conflicting_copies(self):
        for changed in ('identical', 'final_digest', 'calls', 'cost'):
            with self.subTest(changed=changed):
                duplicate = copy.deepcopy(self.result)
                duplicate['run_id'] = 'unit-copy'
                row = duplicate['matches'][0]
                if changed == 'final_digest':
                    row['final_digest'] = '456'
                elif changed == 'calls':
                    row['sides'][0]['calls'] = 13
                    row['attempts'][0]['accounting'][0]['calls'] = 13
                elif changed == 'cost':
                    row['sides'][0].update(cost_usd=.25, cash_cost_usd=.25,
                                           cost_basis='reported usage receipt')
                    row['attempts'][0]['accounting'][0].update(cost_usd=.25, cash_cost_usd=.25)
                duplicate['summary'] = runner.summarize_results([duplicate], self.manifest)
                runner.validate_result(duplicate, self.manifest, MANIFEST_PATH)
                with self.assertRaisesRegex(ValueError, 'Overlapping native match ID'):
                    runner.summarize_results([self.result, duplicate], self.manifest)

    def test_four_games_never_print_a_rating(self):
        cells = [cell for cell in self.manifest['cells'] if cell['game_seed'] == 42 and cell['starting_kit']['base'] == 'medium']
        rows = [runner.match_row(cell, native_score(cell), [attempt(native_score(cell))], self.metadata) for cell in cells]
        summary = result_for(self.manifest, self.metadata, rows)['summary']
        self.assertEqual(summary['matches'], 4)
        self.assertTrue(all(not row['summary_available'] for row in summary['pairings']))
        self.assertTrue(all(row['points_rate'] is None for row in summary['model_matrix']))


if __name__ == '__main__':
    unittest.main()
