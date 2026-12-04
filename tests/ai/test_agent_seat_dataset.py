"""Small, isolated curation fixtures: no game process or model invocation."""
import copy
import gzip
import importlib.util
import json
import os
from datetime import datetime, timezone
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('seat_dataset', Path(__file__).with_name('agent-seat-dataset.py'))
dataset = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dataset)


def state(seconds, turn=0, game_id='fixture', delivered=0, army=100, events=()):
    return dict(schema=1, game_id=game_id, turn_id=turn, seconds=seconds, cycle=round(seconds / .016),
                house=0, done=False, outcome=None, fog=False, tech_level=1, alerts=[], buildings=[],
                builders=[dict(id=1, item=2, name='Const Yard', queue=[], upgrade=0, idle=True, at=[0, 0])],
                economy=dict(credits=500, spice_delivered=delivered, tax_received=0, harvesters=1, refineries=1,
                             per_minute=dict(spice=delivered, city_tax=0), army_value_built=0, army_value_lost=0),
                management=dict(army_value=army, events=list(events), combat_types={}), unit_stats=dict(types={}))


def write_lines(path, rows):
    path.write_text(''.join(json.dumps(row) + '\n' for row in rows))


def fixture(root, name='game', game_id='fixture', control=False):
    folder = root / name
    folder.mkdir()
    before = state(0, game_id=game_id)
    added = dict(event='added', id=9, item=18, name='Windtrap', cycle=625, at=[1, 1],
                 structure=True, military=False, price=300)
    after = state(60, turn=1, game_id=game_id, delivered=200, events=[added])
    final = state(360, turn=2, game_id=game_id, delivered=600, events=[added])
    final.update(done=True, outcome='won', run=dict(map='campaign-balance/level-4', seed=42,
                 engine='control' if control else 'omp', model='test-model', preset='none' if control else 'builder',
                 management_report=True, recall_enabled=False), scorecard=dict(agent_calls=0 if control else 1, tokens={'total': 10}))
    order = dict(op='plan', builder=1, item=18, at=[1, 1])
    rows = [dict(kind='state', turn_id=0, data=before),
            dict(kind='orders', turn_id=0, data={'orders': [] if control else [order]}),
            dict(kind='results', turn_id=0, data={'results': [] if control else [{'ok': True}]}),
            dict(kind='state', turn_id=1, data=after), dict(kind='end', turn_id=2, data=final)]
    write_lines(folder / 'turns.jsonl', rows)
    (folder / 'score.json').write_text(json.dumps(final))
    write_lines(folder / 'model-turns.jsonl', [dict(turn_id=0, seconds=0, orders=[order], results=[{'ok': True}],
                 engine='control' if control else 'omp', notes='Build power', goals=['grow'], management_report='Power first')])
    return folder


class DatasetTests(unittest.TestCase):
    def test_compressed_native_provenance_date_and_incremental_refresh(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'sources'
            root.mkdir()
            folder = fixture(root)
            plain = folder / 'turns.jsonl'
            compressed = folder / 'turns.jsonl.gz'
            compressed.write_bytes(gzip.compress(plain.read_bytes(), mtime=0))
            plain.write_text('stale plaintext from an earlier recording')
            output = Path(temp) / 'dataset'
            for day in (2, 3):
                timestamp = datetime(2026, 12, day, tzinfo=timezone.utc).timestamp()
                os.utime(compressed, (timestamp, timestamp))
                dataset.build_dataset([root], output)
                game = json.loads((output / 'games.jsonl').read_text())
                order = json.loads((output / 'orders.jsonl').read_text())
                self.assertEqual(game['date'], f'2026-12-{day:02}')
                self.assertEqual(order['source_path'], str(compressed.resolve()))
                self.assertTrue(order['completed'])
            before = dataset.fingerprint(folder)
            plain.write_text('changing an unused stale recording must not invalidate current input')
            self.assertEqual(dataset.fingerprint(folder), before)

    def test_incremental_dedup_and_changed_game_replaces_children(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'source'
            root.mkdir()
            output = Path(temp) / 'dataset'
            folder = fixture(root)
            first = dataset.build_dataset([root, folder], output)
            second = dataset.build_dataset([root], output)
            self.assertEqual((first['games'], first['decisions'], first['orders']), (1, 1, 1))
            self.assertEqual((second['games'], second['decisions'], second['orders']), (1, 1, 1))
            order = json.loads((output / 'orders.jsonl').read_text())
            self.assertTrue(order['completed'])
            self.assertEqual(order['completed_seconds'], 10)
            score = json.loads((folder / 'score.json').read_text())
            score['outcome'] = 'lost'
            (folder / 'score.json').write_text(json.dumps(score))
            fixture(root, 'control', 'control', control=True)
            third = dataset.build_dataset([root], output)
            self.assertEqual((third['games'], third['decisions'], third['orders']), (2, 1, 1))
            games = [json.loads(line) for line in (output / 'games.jsonl').read_text().splitlines()]
            self.assertEqual({r['game_id']: r['outcome'] for r in games}, {'fixture': 'lost', 'control': 'won'})
            self.assertEqual(third['build_order'], 2)  # Control completions use the same table.

    def test_labels_are_left_endpoint_and_censored_not_terminal_zero(self):
        states = [state(0), state(50, delivered=100, army=130), state(70, delivered=900, army=999),
                  state(180, delivered=400, army=80), state(299, delivered=500, army=90)]
        labels = dataset.window_labels(states, 0, dataset.situation(states[0]))
        self.assertEqual(labels['1m']['observed_seconds'], 50)
        self.assertEqual(labels['1m']['income_delta'], 100)
        self.assertEqual(labels['1m']['army_value_delta'], 30)
        self.assertEqual(labels['3m']['income_delta'], 400)
        self.assertEqual(labels['3m']['army_value_delta'], -20)
        self.assertEqual(labels['5m']['coverage'], 'right_censored')
        self.assertIsNone(labels['5m']['income_delta'])

    def test_invalid_games_kept_and_reasons_distinct(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'sources'
            root.mkdir()
            folder = fixture(root, 'pilot-smoke')
            score = json.loads((folder / 'score.json').read_text())
            score.update(execution_status='failed', failure={'message': '429 rate limit reached'})
            (folder / 'score.json').write_text(json.dumps(score))
            summary = dataset.build_dataset([root], Path(temp) / 'dataset')
            self.assertEqual(summary['games'], 1)
            self.assertEqual(summary['flagged'], 1)
            self.assertEqual(set(summary['invalid_reasons']), {'pilot', 'smoke', 'aborted', 'rate_limited'})

    def test_provider_receipt_and_explicit_pilot_identity_flag_unnamed_game(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'sources'
            root.mkdir()
            folder = fixture(root)
            (folder / 'failure.json').write_text(json.dumps({'turn_id': 2, 'message': 'CLI failed'}))
            write_lines(folder / 'turn-2.agent.json', [{'errorMessage': 'turn_rate_limit_exceeded'}])
            (root / 'pilot-proof.json').write_text(json.dumps({'requested_game_id': 'fixture'}))
            summary = dataset.build_dataset([root], Path(temp) / 'dataset')
            self.assertEqual(summary['invalid_reasons'], {'aborted': 1, 'pilot': 1, 'rate_limited': 1})

    def test_original_cycle_only_decisions_use_exact_native_turn(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = fixture(Path(temp))
            row = json.loads((folder / 'model-turns.jsonl').read_text())
            row.pop('seconds')
            row['cycle'] = 0
            write_lines(folder / 'model-turns.jsonl', [row])
            _, decisions, _, _, issues = dataset.parse_game(folder)
            self.assertEqual(issues, [])
            self.assertEqual(decisions[0]['seconds'], 0)
            self.assertEqual(decisions[0]['situation']['credits'], 500)

    def test_post_order_observation_does_not_zero_the_income_rate_label(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = fixture(Path(temp))
            rows = [json.loads(line) for line in (folder / 'turns.jsonl').read_text().splitlines()]
            observed = copy.deepcopy(rows[3])
            observed['kind'] = 'observed'
            observed['data']['economy']['per_minute'] = {'spice': 0, 'city_tax': 0}
            rows.insert(4, observed)
            write_lines(folder / 'turns.jsonl', rows)
            _, decisions, _, _, issues = dataset.parse_game(folder)
            self.assertEqual(issues, [])
            self.assertEqual(decisions[0]['labels']['1m']['income_rate_delta'], 200)

    def test_bad_rows_reported_and_old_fields_not_fabricated(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = fixture(Path(temp))
            with (folder / 'model-turns.jsonl').open('a') as log:
                log.write('{broken json\n')
            game, decisions, _, _, issues = dataset.parse_game(folder)
            self.assertEqual(len(decisions), 1)
            self.assertEqual(len(issues), 1)
            self.assertEqual(issues[0]['source_line'], 2)
            self.assertFalse(game['valid'])
            self.assertIn('unparsed_rows', game['invalid_reasons'])
            self.assertIsNone(game['strategy'])
            old = state(0)
            del old['management']
            old['partner'] = {'military_value': 100}
            self.assertIsNone(dataset.situation(old)['value_killed'])
            self.assertIsNone(dataset.situation(old)['value_lost'])

    def test_squad_objects_do_not_complete_the_next_queue_order(self):
        base = dict(accepted=True, operation='queue', seconds=0, producer=1, item=44, site=None, count=1,
                    repeat=False, completion_ids=[], completed=None, completed_seconds=None)
        orders = [copy.deepcopy(base), copy.deepcopy(base)]
        builds = [dict(seconds=10, kind='unit', timing='exact_event', producer=1, ordered_item=44,
                       completion_id=str(i), item=44) for i in range(3)]
        dataset.link_completions(orders, builds)
        self.assertTrue(orders[0]['completed'])
        self.assertEqual(orders[0]['completion_ids'], ['0', '1', '2'])
        self.assertIsNone(orders[1]['completed'])

    def test_upgrade_intervals_and_legacy_unit_counter_bounds(self):
        before, after = state(0), state(60, turn=1)
        for s in (before, after):
            del s['management']
        after['tech_level'] = 2
        after['builders'][0]['upgrade'] = 1
        after['unit_stats']['types'] = {'41': {'built': 2, 'name': 'Tank'}}
        rows = dataset.completions([(before, Path('fixture'), 1), (after, Path('fixture'), 2)], 'fixture', [])
        self.assertEqual({r['evidence'] for r in rows}, {'tech_level', 'builder.upgrade', 'unit_stats.built'})
        self.assertTrue(all(r['timing'] == 'observation_interval' and r['not_before_seconds'] == 0 and r['seconds'] == 60 for r in rows))
        self.assertEqual(next(r for r in rows if r['kind'] == 'unit')['count'], 2)

    def test_verified_replay_is_not_an_extra_game(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / 'sources'
            root.mkdir()
            original = fixture(root)
            replay = fixture(root, 'replay', 'new-native-id')
            for folder in (original, replay):
                plain = folder / 'turns.jsonl'
                (folder / 'turns.jsonl.gz').write_bytes(gzip.compress(plain.read_bytes(), mtime=0))
                plain.unlink()
            (replay / 'replay-proof.json').write_text(json.dumps({'original': str(original), 'all_native_digests_equal': True}))
            # The replay can have been imported first, before its original root was supplied.
            first = dataset.build_dataset([replay], Path(temp) / 'dataset')
            self.assertEqual(first['games'], 1)
            summary = dataset.build_dataset([root], Path(temp) / 'dataset')
            self.assertEqual((summary['games'], summary['decisions']), (1, 1))


if __name__ == '__main__':
    unittest.main()
