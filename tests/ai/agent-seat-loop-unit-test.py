#!/usr/bin/env python3
"""Consumer-visible CLI-envelope and provider accounting regressions from real trials."""
import importlib.util
import json
from pathlib import Path
import unittest
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch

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

    def test_format_error_keeps_usage_for_retry_accounting(self):
        raw = json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='stop',
                         model='claude-opus-5-5', content=[dict(type='text', text='Explanation\n\n{"orders":[]}')],
                         usage=dict(input=4, output=215, totalTokens=10206))))
        with self.assertRaises(loop.DecisionFormatError) as caught:
            loop.decode_reply(raw, 'omp')
        self.assertEqual(caught.exception.usage['totalTokens'], 10206)
        self.assertEqual(caught.exception.model, 'claude-opus-5-5')

    def test_standing_rejection_waits_for_revision_without_skipping_agent_choice(self):
        state = dict(builders=[dict(id=9, idle=True, options=[dict(item=41, at_unit_cap=False),
                                                            dict(item=36, at_unit_cap=False)])])
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='queue', item=41), dict(op='queue', item=36)])], state)
        orders = plan.ready(state)
        plan.accept(orders, [dict(ok=False, reason='site or production state changed')])
        self.assertEqual(plan.ready(state), [])
        self.assertEqual(plan.context()[0]['orders'][0]['item'], 41)
        plan.update([dict(builder=9, orders=[dict(op='queue', item=36)])], state)
        orders = plan.ready(state)
        self.assertEqual(orders[0]['item'], 36)
        plan.accept(orders, [dict(ok=True)])
        self.assertEqual(plan.ready(state), [])

    def test_standing_unavailable_head_is_not_substituted_and_dead_producer_is_retired(self):
        state = dict(builders=[dict(id=9, idle=True, options=[dict(item=36, at_unit_cap=False)])])
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='queue', item=41), dict(op='queue', item=36)])], state)
        self.assertEqual(plan.ready(state), [])
        with self.assertRaisesRegex(ValueError, 'owned producer'):
            plan.update([dict(builder=10, orders=[dict(op='queue', item=36)])], state)
        self.assertEqual(plan.context()[0]['orders'][0]['item'], 41)
        self.assertEqual(plan.ready(dict(builders=[])), [])
        self.assertEqual(plan.context(), [])

    def test_format_correction_uses_same_state_and_keeps_both_receipts(self):
        state = dict(game_id='g', turn_id=47, seconds=754, economy={}, partner={}, builders=[], refineries=[])
        decision = dict(game_id='g', turn_id=47, orders=[dict(op='queue', builder=94, item=41)])
        def raw(text):
            return json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='stop',
                              model='claude-opus-5-5', content=[dict(type='text', text=text)],
                              usage=dict(input=10, output=20, totalTokens=30))))
        args = SimpleNamespace(command=None, engine='omp', model='anthropic/claude-opus-5-5',
                               effort='low', agent_timeout=5, planning_guidance='baseline', observation_detail=6)
        with TemporaryDirectory() as directory, patch.object(loop, 'run_command',
                side_effect=[(raw('Explanation\\n\\n' + json.dumps(decision)), 1.0),
                             (raw(json.dumps(decision)), 2.0)]) as run:
            orders, metadata = loop.invoke(args, state, Path(directory), '')
        self.assertEqual(orders, decision['orders'])
        self.assertEqual(run.call_count, 2)
        self.assertEqual(metadata['latency_seconds'], 3)
        self.assertEqual(sum(a['tokens']['totalTokens'] for a in metadata['attempts']), 60)
        self.assertEqual(state['turn_id'], 47)

    def test_cache_tokens_are_not_omitted_or_double_counted(self):
        claude = loop.token_counts(dict(input_tokens=2, output_tokens=30, cache_creation_input_tokens=3362,
                                        cache_read_input_tokens=649))
        codex = loop.token_counts(dict(input_tokens=23972, output_tokens=20, cached_input_tokens=12288))
        self.assertEqual(claude['total'], 4043)
        self.assertEqual(codex['total'], 23992)
        self.assertIsNone(loop.token_counts(None))


if __name__ == '__main__':
    unittest.main()
