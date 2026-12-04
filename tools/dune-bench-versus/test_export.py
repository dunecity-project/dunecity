#!/usr/bin/env python3
"""Isolated public-consumer privacy, transfer-integrity and escape contracts."""
import copy
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import stat
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('versus_export_contract', HERE / 'export.py')
exporter = importlib.util.module_from_spec(spec)
spec.loader.exec_module(exporter)
runner = exporter.runner


def write_json(path, value):
    path.write_text(json.dumps(value, sort_keys=True, indent=2, allow_nan=False) + '\n', encoding='utf-8')


def digest(data):
    return hashlib.sha256(data).hexdigest()


class PortableExportContract(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='versus-export-contract-')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.raw = self.root / 'private-worker'
        self.raw.mkdir()
        self.source = self.root / 'private-checkout'
        self.source.mkdir()
        self.output = self.root / 'public'
        self.manifest = runner.common.load(runner.ROOT / 'benchmarks/dune-bench-versus/0.2.0.json')
        self.manifest_path = self.root / 'suite.json'
        write_json(self.manifest_path, self.manifest)
        self.cell = self.manifest['cells'][0]
        self.trace = self.raw / 'native.log'
        self.trace.write_text('public diagnostic\nopen /unmapped-private/log\n' + str(self.raw) + '\n', encoding='utf-8')
        self.turns = self.raw / 'turns.jsonl'
        self.turns.write_text(json.dumps(dict(turn=1, workdir=str(self.raw), tokens=None,
                                              receipt=dict(status=402, error='balance required'))) + '\n', encoding='utf-8')
        self.command = self.raw / 'command.json'
        write_json(self.command, ['python', str(self.source / 'builder.py'), '--output', str(self.raw)])
        self.failure = self.raw / 'provider-failure.json'
        write_json(self.failure, dict(execution_status='void', outcome='provider_error',
                                     reason=dict(type='HTTPError', status=402, message='balance required'),
                                     receipt=None, workdir=str(self.raw)))
        self.score = self.raw / 'score.json'
        write_json(self.score, dict(execution_status='completed', outcome='time_limit',
                                   source=str(self.score), workdir=str(self.raw),
                                   command='builder --output ' + str(self.raw),
                                   remote=r'C:\Operators\PrivateWorker\receipts\turn.json',
                                   unknown='/unmapped-private/native-state',
                                   trace=self.reference(self.trace)))
        integrity = dict(verified=True, seat_route='observer', fixture='isolated-unit-fixture',
                         ordinary_native_digest='1', seat_none_digest='1', expected_digest=None,
                         match=True, evidence=[self.reference(self.trace)],
                         limitations='Deterministic unit fixture; not native execution or external attestation.')
        game = dict(version=None, source_sha='a' * 40, binary_sha256='b' * 64, data_sha256='c' * 64,
                    platform='fixture', build_description='fixture compiler --source ' + str(self.source))
        seats = []
        for index, side in enumerate(runner.SIDES):
            harness = runner.common.harness_block(
                dict(name='export-fixture', version='1', repository='https://example.test/fixture',
                     description='Deterministic fixture only.', learns_across_games=False,
                     human_in_the_loop=False, seat_route='observer'),
                engine='command', model_id=('builder-a', 'builder-b')[index], thinking_effort='low',
                configuration=dict(billing=('subscription', 'unreported')[index],
                                   command=['python', str(self.source / 'builder.py')],
                                   directory=str(self.raw), unknown='/unmapped-private/harness',
                                   remote=r'C:\Operators\PrivateWorker\receipts'),
                game_order=[cell['id'] for cell in self.manifest['cells']])
            seats.append(dict(side=side, game=copy.deepcopy(game), integrity=copy.deepcopy(integrity), harness=harness))
        void = dict(index=1, classification='void', outcome=None, score_path=self.failure.name,
                    reason=dict(type='HTTPError', status=402, message='balance required'), wall_seconds=.01,
                    accounting=[dict(side=side, calls=1, tokens=None, cost_usd=None,
                                     cost_basis='unreported', charge_type=('subscription', 'unreported')[index],
                                     cash_cost_usd=None) for index, side in enumerate(runner.SIDES)],
                    evidence=[self.reference(self.failure), self.reference(self.turns)])
        resolved = dict(index=2, classification='resolved', outcome='time_limit', score_path=self.score.name,
                        reason=dict(forfeits=[], voids=[]), wall_seconds=.02,
                        evidence=[self.reference(self.score), self.reference(self.command)])
        sides = []
        first_house = 0 if self.cell['house'] == 'harkonnen' else 1
        for index, side in enumerate(runner.SIDES):
            house = first_house if index == 0 else 1 - first_house
            sides.append(dict(side=side, native_side='primary' if house == 0 else 'opponent', house=house,
                              start_slot=self.cell['start_slot'] if index == 0 else 1 - self.cell['start_slot'],
                              model_id=seats[index]['harness']['model_id'], reported_model_ids=[], points=.5,
                              calls=3 + index, tokens=None, cost_usd=None, cost_basis='unreported',
                              charge_type=('subscription', 'unreported')[index], cash_cost_usd=None,
                              outcome='time_limit'))
        resolved['accounting'] = [{key: side[key] for key in
                                  ('side', 'calls', 'tokens', 'cost_usd', 'cost_basis', 'charge_type', 'cash_cost_usd')}
                                 for side in sides]
        row = dict(cell_id=self.cell['id'], match_id='fixture-match', block_id=runner.block_id(self.cell),
                   stratum=runner.stratum_id(self.cell), difficulty=self.cell['difficulty'], seed=self.cell['game_seed'],
                   execution_status='completed', outcome='time_limit', winner_side=None, forfeit_reasons=[],
                   simulated_seconds=self.cell['time_limit_seconds'], final_digest='123', sides=sides,
                   attempts=[void, resolved], evidence=copy.deepcopy(resolved['evidence']))
        self.result = dict(schema_version=1, mode='versus', experimental=True, run_id='fixture-run',
                           created_at='2026-12-05T00:00:00Z', status='partial', self_reported=True,
                           suite=dict(id=self.manifest['suite_id'], version=self.manifest['suite_version'],
                                      manifest_sha256=runner.common.sha256(self.manifest_path)),
                           seats=seats, matches=[row], pending_cells=[cell['id'] for cell in self.manifest['cells'][1:]],
                           pending_attempts=[], summary={}, notes=['Self-reported unit fixture only.'])
        self.result_path = self.raw / 'result.json'
        self.save_result()

    def reference(self, path):
        return dict(path=path.relative_to(self.raw).as_posix(), sha256=runner.common.sha256(path))

    def save_result(self):
        self.result['summary'] = runner.summarize_results([self.result], self.manifest)
        write_json(self.result_path, self.result)

    def export(self, **kwargs):
        options = dict(evidence_roots={'native': self.raw},
                       location_roots=[('source', str(self.source)), ('windows-worker', r'C:\Operators\PrivateWorker')])
        options.update(kwargs)
        return exporter.export_results([self.result_path], self.manifest_path, self.output, **options)

    def public_result(self, index):
        entry = index['results'][0]
        return self.output / entry['path'], runner.common.load(self.output / entry['path'])

    def assert_references(self, value, declaring, visited=None):
        visited = set() if visited is None else visited
        if isinstance(value, dict):
            if 'path' in value and 'sha256' in value:
                self.assertNotIn('..', value['path'].split('/'))
                path = (declaring.parent / value['path']).resolve()
                self.assertTrue(path.is_relative_to(self.output))
                data = path.read_bytes()
                self.assertEqual(value['sha256'], digest(data))
                if path.suffix == '.json' and path not in visited:
                    visited.add(path)
                    self.assert_references(json.loads(data), path, visited)
            for item in value.values():
                self.assert_references(item, declaring, visited)
        elif isinstance(value, list):
            for item in value:
                self.assert_references(item, declaring, visited)

    def test_public_consumer_fetches_checksums_without_machine_paths(self):
        original_sha = runner.common.sha256(self.score)
        index = self.export(base_url='https://records.example.test/arena')
        public_path, public = self.public_result(index)
        index_bytes = (self.output / 'index.json').read_bytes()
        self.assertTrue(index_bytes.endswith(b'\n'))
        self.assertEqual(index_bytes.count(b'\n'), 1)
        self.assertEqual(json.loads(index_bytes), index)
        self.assertNotIn('matches', index['results'][0])
        self.assertEqual(index['results'][0]['suite'], public['suite'])
        self.assertEqual(index['results'][0]['run_id'], public['run_id'])
        self.assertEqual(index['results'][0]['sha256'], digest(public_path.read_bytes()))
        self.assertTrue(public_path.read_bytes().endswith(b'\n'))
        self.assertEqual(index['manifest']['sha256'], runner.common.sha256(self.output / 'suite.json'))
        self.assertEqual(index['results'][0]['url'], 'https://records.example.test/arena/' + index['results'][0]['path'])
        self.assertEqual(index['publication'], 'not_claimed')
        self.assertIs(index['experimental'], True)
        self.assertIs(index['self_reported'], True)
        runner.validate_result(public, runner.common.load(self.output / 'suite.json'), self.output / 'suite.json')
        self.assert_references(public, public_path)
        public_bytes = b'\n'.join(path.read_bytes() for path in self.output.rglob('*') if path.is_file())
        for private in (str(self.raw), str(self.source), '/unmapped-private', r'C:\Operators\PrivateWorker'):
            self.assertNotIn(private.encode(), public_bytes)
        self.assertNotIn(original_sha.encode(), public_bytes)
        self.assertIn(b'evidence://source/builder.py', public_bytes)
        self.assertIn(b'evidence://windows-worker/receipts', public_bytes)
        self.assertIn(b'<unknown-location>', public_bytes)
        for index, seat in enumerate(public['seats']):
            self.assertEqual(seat['harness']['configuration_sha256'],
                             runner.common.object_digest(seat['harness']['configuration']))
            self.assertNotEqual(seat['harness']['configuration_sha256'],
                                self.result['seats'][index]['harness']['configuration_sha256'])
        private_path = exporter.inventory_path(self.output)
        self.assertFalse(private_path.is_relative_to(self.output))
        inventory = runner.common.load(private_path)
        score = next(row for row in inventory['evidence'] if row['source_path'] == str(self.score))
        self.assertEqual(score['source_sha256'], original_sha)
        self.assertNotEqual(score['source_sha256'], score['copy_sha256'])
        self.assertEqual(score['copy_sha256'], runner.common.sha256(self.output / score['copy_path']))
        self.assertEqual(inventory['index']['copy_sha256'], digest(index_bytes))
        if os.name == 'posix':
            self.assertEqual(stat.S_IMODE(private_path.stat().st_mode), 0o600)

    def test_copied_json_jsonl_text_and_score_aliases_remain_usable(self):
        index = self.export()
        public_path, public = self.public_result(index)
        row = public['matches'][0]
        score_path = public_path.parent / row['attempts'][-1]['score_path']
        self.assertEqual(row['attempts'][-1]['score_path'], row['attempts'][-1]['evidence'][0]['path'])
        score = runner.common.load(score_path)
        self.assertEqual(score['execution_status'], 'completed')
        self.assertEqual(score['source'], 'evidence://native/score.json')
        trace = score_path.parent / score['trace']['path']
        self.assertEqual(score['trace']['sha256'], runner.common.sha256(trace))
        self.assertEqual(trace.read_text(), 'public diagnostic\n<unknown-location>\nevidence://native/\n')
        command = runner.common.load(public_path.parent / row['attempts'][-1]['evidence'][1]['path'])
        self.assertEqual(command, ['python', 'evidence://source/builder.py', '--output', 'evidence://native/'])
        turns_path = public_path.parent / row['attempts'][0]['evidence'][1]['path']
        turns = [json.loads(line) for line in turns_path.read_text().splitlines()]
        self.assertEqual(turns[0]['workdir'], 'evidence://native/')
        self.assertEqual(turns[0]['receipt']['status'], 402)
        self.assertIsNone(turns[0]['tokens'])
        self.assertEqual(row['attempts'][0]['classification'], 'void')
        self.assertEqual(row['attempts'][0]['reason']['status'], 402)
        self.assertEqual(row['outcome'], 'time_limit')
        self.assertEqual([side['points'] for side in row['sides']], [.5, .5])
        self.assertTrue(all(side['cash_cost_usd'] is None for side in row['sides']))
        self.assertTrue(all(side['cost_usd'] is None for side in row['sides']))

    def test_an_export_can_be_reexported_with_identical_sanitized_records(self):
        first = self.export()
        original, _ = self.public_result(first)
        second_output = self.root / 'second-public'
        second = exporter.export_results([original], self.output / 'suite.json', second_output,
                                         evidence_roots={'archive': self.output})
        self.assertEqual(first['results'][0]['sha256'], second['results'][0]['sha256'])
        self.assertEqual(original.read_bytes(), (second_output / second['results'][0]['path']).read_bytes())
        second_result = runner.common.load(second_output / second['results'][0]['path'])
        runner.validate_result(second_result, runner.common.load(second_output / 'suite.json'), second_output / 'suite.json')

    def test_changed_source_bytes_are_rejected_before_any_export(self):
        self.score.write_text('{"changed": true}\n', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
            self.export()
        self.assertFalse(self.output.exists())
        self.assertFalse(exporter.inventory_path(self.output).exists())

    def test_tampered_harness_configuration_digest_cannot_be_repaired_silently(self):
        self.result['seats'][0]['harness']['configuration']['injected'] = True
        self.save_result()
        with self.assertRaisesRegex(ValueError, '[Cc]onfiguration|checksum'):
            self.export()
        self.assertFalse(self.output.exists())

    def test_nested_source_digest_mismatch_is_not_hidden_by_sanitization(self):
        self.trace.write_text('changed after recording\n', encoding='utf-8')
        # Remove the direct integrity reference so only the nested score reference catches it.
        for seat in self.result['seats']:
            seat['integrity']['evidence'] = []
        self.save_result()
        with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
            self.export()
        self.assertFalse(self.output.exists())

    def test_relative_and_encoded_traversal_are_rejected(self):
        for locator in ('../private-worker/score.json', 'evidence://native/%2e%2e/private-worker/score.json'):
            with self.subTest(locator=locator):
                self.result['matches'][0]['attempts'][-1]['evidence'][0]['path'] = locator
                self.result['matches'][0]['evidence'][0]['path'] = locator
                self.save_result()
                with self.assertRaisesRegex(ValueError, '[Tt]raversal'):
                    self.export()
                self.assertFalse(self.output.exists())

    def test_symlink_cannot_escape_its_declared_root_even_into_another_root(self):
        outside = self.root / 'external'
        outside.mkdir()
        target = outside / 'stolen.json'
        write_json(target, dict(private='not an authorized native artifact'))
        link = self.raw / 'escape.json'
        link.symlink_to(target)
        reference = dict(path=link.name, sha256=runner.common.sha256(target))
        self.result['matches'][0]['evidence'] = [reference]
        self.save_result()
        with self.assertRaisesRegex(ValueError, 'evidence locator'):
            self.export(evidence_roots={'native': self.raw, 'other': outside})
        self.assertFalse(self.output.exists())

    def test_public_output_cannot_overlap_inputs_or_live_in_game_checkout(self):
        for output in (self.raw / 'published', self.root, runner.ROOT / 'versus-contract-public'):
            with self.subTest(output=output), self.assertRaisesRegex(ValueError, '[Dd]isjoint|outside the game checkout'):
                exporter.export_results([self.result_path], self.manifest_path, output,
                                         evidence_roots={'native': self.raw})
        self.assertFalse(self.output.exists())

    def test_duplicate_runs_cannot_inflate_the_index(self):
        duplicate = self.raw / 'duplicate.json'
        write_json(duplicate, self.result)
        with self.assertRaisesRegex(ValueError, 'Duplicate run ID'):
            exporter.export_results([self.result_path, duplicate], self.manifest_path, self.output,
                                     evidence_roots={'native': self.raw})
        self.assertFalse(self.output.exists())

    def test_distinct_run_ids_cannot_publish_the_same_native_match(self):
        duplicate = copy.deepcopy(self.result)
        duplicate['run_id'] = 'fixture-run-overlap'
        runner.validate_result(duplicate, self.manifest, self.manifest_path)
        duplicate_path = self.raw / 'overlapping-result.json'
        write_json(duplicate_path, duplicate)
        with self.assertRaisesRegex(ValueError, 'Overlapping native match ID'):
            exporter.export_results([self.result_path, duplicate_path], self.manifest_path, self.output,
                                     evidence_roots={'native': self.raw})
        self.assertFalse((self.output / 'index.json').exists())

    def test_compatible_run_index_sums_receipts_and_retains_voids_and_unknown_cash(self):
        harness = self.result['seats'][0]['harness']
        harness['configuration']['billing'] = 'pay_per_use'
        harness['configuration_sha256'] = runner.common.object_digest(harness['configuration'])
        row = self.result['matches'][0]
        row['sides'][0].update(cost_usd=.1, cash_cost_usd=.1, charge_type='usage', cost_basis='reported usage receipt')
        row['attempts'][0]['accounting'][0].update(cost_usd=.025, cash_cost_usd=.025, charge_type='usage',
                                                  cost_basis='reported usage receipt')
        row['attempts'][-1]['accounting'][0].update(cost_usd=.1, cash_cost_usd=.1, charge_type='usage',
                                                   cost_basis='reported usage receipt')
        self.save_result()
        second = copy.deepcopy(self.result)
        second['run_id'] = 'fixture-run-two'
        row = second['matches'][0]
        row['match_id'] = 'fixture-match-two'
        row['sides'][0].update(cost_usd=.2, cash_cost_usd=.2)
        row['attempts'] = [row['attempts'][-1]]
        row['attempts'][0]['index'] = 1
        row['attempts'][0]['accounting'][0].update(cost_usd=.2, cash_cost_usd=.2)
        second['summary'] = runner.summarize_results([second], self.manifest)
        second_path = self.raw / 'second-result.json'
        write_json(second_path, second)
        index = exporter.export_results([self.result_path, second_path], self.manifest_path, self.output,
                                         evidence_roots={'native': self.raw},
                                         location_roots=[('source', str(self.source))])
        self.assertEqual(index['summary']['matches'], 2)
        self.assertEqual({entry['run_id'] for entry in index['results']}, {'fixture-run', 'fixture-run-two'})
        ids = {value['model_id']: key for key, value in index['summary']['systems'].items()}
        reported = index['summary']['accounting'][ids['builder-a']]
        unknown = index['summary']['accounting'][ids['builder-b']]
        self.assertEqual(reported, dict(calls=7, cost_usd=.325, cash_cost_usd=.325, void_attempts=1))
        self.assertEqual(unknown, dict(calls=9, cost_usd=None, cash_cost_usd=None, void_attempts=1))
        for pairing in index['summary']['pairings']:
            self.assertTrue(all(value is None for value in pairing['points_rates'].values()))

    def test_non_https_or_ambiguous_public_locators_are_rejected(self):
        for url in ('http://example.test/', 'https://user:secret@example.test/',
                    'https://example.test/path?token=private', 'https://example.test/%2e%2e/elsewhere'):
            with self.subTest(url=url), self.assertRaisesRegex(ValueError, 'HTTPS'):
                self.export(base_url=url)
        self.assertFalse(self.output.exists())


if __name__ == '__main__':
    unittest.main()
