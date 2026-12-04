#!/usr/bin/env python3
"""Compressed replay keeps command receipts; strategic analysis selects only real states."""
import gzip
import importlib.util
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from agent_seat import trace_rows

spec = importlib.util.spec_from_file_location('anti_rush', Path(__file__).with_name('anti-rush-study.py'))
anti = importlib.util.module_from_spec(spec)
spec.loader.exec_module(anti)


class RecordedConsumers(unittest.TestCase):
    def test_replay_retains_rejected_batch_while_analysis_filters_envelopes(self):
        rows = [dict(kind='state', data=dict(seconds=0, digest='start')),
                dict(kind='orders', turn_id=0, data=dict(orders=[dict(op='plan', builder=1, item=18, at=[1, 1])])),
                dict(kind='results', turn_id=0, data=dict(results=[dict(ok=False, reason='invalid site')])),
                dict(kind='observed', data=dict(seconds=1, digest='after-rejection')),
                dict(kind='end', data=dict(seconds=60, digest='terminal'))]
        payload = ''.join(json.dumps(row) + '\n' for row in rows).encode()
        for compressed in (False, True):
            with self.subTest(compressed=compressed), TemporaryDirectory() as directory:
                folder = Path(directory)
                name = 'turns.jsonl.gz' if compressed else 'turns.jsonl'
                (folder / name).write_bytes(gzip.compress(payload, mtime=0) if compressed else payload)
                replay = list(trace_rows(folder))
                self.assertEqual([row['kind'] for row in replay], ['state', 'orders', 'results', 'observed', 'end'])
                self.assertEqual(replay[2]['data']['results'], [dict(ok=False, reason='invalid site')])
                self.assertEqual([row['seconds'] for row in anti.states(folder)], [0, 1, 60])
                self.assertEqual(list(anti.states(folder))[-1]['digest'], 'terminal')


if __name__ == '__main__':
    unittest.main()
