#!/usr/bin/env python3
"""Consumer-visible CLI-envelope and provider accounting regressions from real trials."""
import importlib.util
import json
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('seat_loop', Path(__file__).with_name('agent-seat-loop.py'))
loop = importlib.util.module_from_spec(spec)
spec.loader.exec_module(loop)


class HarnessReceipts(unittest.TestCase):
    def test_recovered_provider_error_does_not_discard_final_decision(self):
        raw = '\n'.join(json.dumps(row) for row in [
            dict(type='message_end', message=dict(role='assistant', stopReason='error', content=[],
                                                 errorMessage='turn_rate_limit_exceeded')),
            dict(type='message_end', message=dict(role='assistant', stopReason='stop', model='gpt-6-astra',
                 content=[dict(type='text', text='{"game_id":"g","turn_id":7,"orders":[]}')],
                 usage=dict(input=100, output=20, totalTokens=120)))])
        decision, usage, model = loop.decode_reply(raw, 'omp')
        self.assertEqual(decision['turn_id'], 7)
        self.assertEqual(model, 'gpt-6-astra')
        self.assertEqual(usage['totalTokens'], 120)
        with self.assertRaisesRegex(RuntimeError, 'turn_rate_limit_exceeded'):
            loop.decode_reply(raw.splitlines()[0], 'omp')

    def test_fenced_json_is_unwrapped_but_prose_and_nonobjects_are_not_admitted(self):
        raw = dict(result='```json\n{"game_id":"g","turn_id":8,"orders":[]}\n```',
                   modelUsage={'claude-sonnet-5-5': {}}, usage={'output_tokens': 12})
        decision, _, model = loop.decode_reply(json.dumps(raw), 'claude')
        self.assertEqual(decision['game_id'], 'g')
        self.assertEqual(model, 'claude-sonnet-5-5')
        for bad in ('Here is JSON: {}', '[]', raw['result'] + ' extra text'):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                loop.decision_json(bad)

    def test_cache_tokens_are_not_omitted_or_double_counted(self):
        claude = loop.token_counts(dict(input_tokens=2, output_tokens=30, cache_creation_input_tokens=3362,
                                        cache_read_input_tokens=649))
        codex = loop.token_counts(dict(input_tokens=23972, output_tokens=20, cached_input_tokens=12288))
        self.assertEqual(claude['total'], 4043)
        self.assertEqual(codex['total'], 23992)
        self.assertIsNone(loop.token_counts(None))


if __name__ == '__main__':
    unittest.main()
