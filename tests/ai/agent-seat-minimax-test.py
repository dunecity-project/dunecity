#!/usr/bin/env python3
"""Isolated paid-engine accounting, secret handling and completion regressions."""
from concurrent.futures import ThreadPoolExecutor
import io
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event
import unittest
from unittest.mock import patch
from agent_seat_minimax import BudgetStopped, LIMIT_NUSD, MiniMaxClient, usage_receipt


def reply(model='MiniMax-M3', text='{"orders":[]}', *, usage=True):
    result = dict(model=model, choices=[dict(message=dict(content=text))], base_resp=dict(status_code=0))
    if usage:
        result['usage'] = dict(prompt_tokens=1000, completion_tokens=100, total_tokens=1100,
                               prompt_tokens_details=dict(cached_tokens=200))
    return result


def response(data):
    return io.BytesIO(json.dumps(data).encode())


class MiniMaxTests(unittest.TestCase):
    def test_cache_aware_prices_and_nonduplicated_token_counts(self):
        for model, expected in (('MiniMax-M4', 960000), ('MiniMax-M3.1-Flash', 183000), ('MiniMax-M3', 372000)):
            with self.subTest(model=model):
                usage, cost = usage_receipt(model, reply(model)['usage'])
                self.assertEqual(cost, expected)
                self.assertEqual((usage['input_tokens'], usage['cache_read_tokens'], usage['output_tokens']), (800, 200, 100))
                self.assertEqual(usage['total_tokens'], 1100)

    def test_legacy_inline_thinking_is_not_parsed_as_the_decision(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json')
            with patch('agent_seat_minimax.urllib.request.urlopen', return_value=response(reply(
                    text='Reasoning about production. </think>\n{"orders":[{"op":"queue","builder":9,"item":41}]}'))):
                text, usage, model, latency = client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
            self.assertEqual(json.loads(text)['orders'], [dict(op='queue', builder=9, item=41)])
            self.assertEqual(json.loads((root / 'spend.json').read_text())['games']['game']['calls'], 1)
            self.assertEqual(usage['cost_usd'], .000372)

    def test_concurrent_completions_do_not_lose_charges(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json')
            def run(i):
                return client.complete('MiniMax-M3', 'instructions', 'state', 1, root / f'{i}.json', f'game-{i}')
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=lambda *a, **k: response(reply())):
                with ThreadPoolExecutor(max_workers=4) as pool:
                    list(pool.map(run, range(8)))
            ledger = json.loads((root / 'spend.json').read_text())
            self.assertEqual(ledger['spent_nusd'], 8 * 372000)
            self.assertEqual(ledger['in_flight'], 0)
            self.assertEqual(sum(g['calls'] for g in ledger['games'].values()), 8)

    def test_explicit_record_only_ledger_has_no_spending_ceiling(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); budget = root / 'spend.json'
            already_spent = LIMIT_NUSD + 1
            budget.write_text(json.dumps(dict(limit_nusd=None, spent_nusd=already_spent,
                in_flight=0, reserved_nusd=0, unknown_cost=False, games={})))
            client = MiniMaxClient('test-secret', budget)
            with patch('agent_seat_minimax.urllib.request.urlopen', return_value=response(reply())):
                client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
            ledger = json.loads(budget.read_text())
            self.assertEqual(ledger['spent_nusd'], already_spent + 372000)
            self.assertEqual(ledger['games']['game']['calls'], 1)
            self.assertEqual((ledger['in_flight'], ledger['reserved_nusd']), (0, 0))

    def test_insufficient_remaining_budget_blocks_before_the_paid_request(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); budget = root / 'spend.json'
            budget.write_text(json.dumps(dict(limit_nusd=LIMIT_NUSD, spent_nusd=LIMIT_NUSD-1,
                                             in_flight=0, unknown_cost=False, games={})))
            client = MiniMaxClient('test-secret', budget)
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=lambda *a, **k: response(reply())) as call:
                for i in range(2):
                    with self.assertRaises(BudgetStopped):
                        client.complete('MiniMax-M3', 'instructions', 'state', 1, root / f'{i}.json', 'game')
                self.assertEqual(call.call_count, 0)
            ledger = json.loads(budget.read_text())
            self.assertEqual(ledger['spent_nusd'], LIMIT_NUSD - 1)
            self.assertEqual(ledger['in_flight'], 0)

    def test_inflight_maximum_cost_blocks_overlap_then_releases_unused_reservation(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            budget = root / 'spend.json'
            budget.write_text(json.dumps(dict(limit_nusd=15_000_000, spent_nusd=0,
                                             in_flight=0, unknown_cost=False, games={})))
            client = MiniMaxClient('test-secret', budget)
            started, release = Event(), Event()
            def pending_response(*args, **kwargs):
                started.set()
                if not release.wait(2):
                    raise TimeoutError('test did not release its request')
                return response(reply())
            def complete(name):
                return client.complete('MiniMax-M3', 'instructions', 'state', 1, root / f'{name}.json', name)
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=pending_response) as call:
                with ThreadPoolExecutor(max_workers=1) as pool:
                    first = pool.submit(complete, 'first')
                    try:
                        self.assertTrue(started.wait(2))
                        with self.assertRaises(BudgetStopped):
                            complete('overlap')
                        self.assertEqual(call.call_count, 1)
                    finally:
                        release.set()
                    first.result(timeout=2)
                complete('after-release')
                self.assertEqual(call.call_count, 2)
            state = json.loads(budget.read_text())
            self.assertEqual(state['spent_nusd'], 2 * 372000)
            self.assertEqual(state['in_flight'], 0)
            self.assertEqual(state['reserved_nusd'], 0)

    def test_unknown_transport_cost_halts_paid_work_instead_of_assuming_free(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json')
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=TimeoutError) as call:
                with self.assertRaises(TimeoutError):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
                with self.assertRaises(BudgetStopped):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw2.json', 'game')
                self.assertEqual(call.call_count, 1)
            self.assertTrue(json.loads((root / 'spend.json').read_text())['unknown_cost'])

    def test_provider_error_redacts_key_and_does_not_retry(self):
        secret = 'unit-secret-must-not-be-recorded'
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient(secret, root / 'spend.json')
            error = dict(base_resp=dict(status_code=1008, status_msg='rejected ' + secret))
            with patch('agent_seat_minimax.urllib.request.urlopen', return_value=response(error)) as call:
                with self.assertRaisesRegex(RuntimeError, '1008') as caught:
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
                self.assertEqual(call.call_count, 1)
            self.assertNotIn(secret, str(caught.exception))
            self.assertNotIn(secret, (root / 'raw.json').read_text())
            self.assertEqual(json.loads((root / 'spend.json').read_text())['spent_nusd'], 0)

    def test_api_key_is_consumed_before_spawning_native_or_review_processes(self):
        with TemporaryDirectory() as directory, patch.dict(os.environ, MINIMAX_API_KEY='unit-secret'):
            client = MiniMaxClient.from_environment(Path(directory) / 'spend.json')
            self.assertNotIn('MINIMAX_API_KEY', os.environ)
            self.assertNotIn('unit-secret', repr(client))

    def test_a_silent_model_switch_is_charged_but_never_used_as_a_fallback(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json')
            with patch('agent_seat_minimax.urllib.request.urlopen', return_value=response(reply('MiniMax-M4'))):
                with self.assertRaisesRegex(BudgetStopped, 'different model'):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
            self.assertEqual(json.loads((root / 'spend.json').read_text())['spent_nusd'], 960000)

    def test_missing_billing_usage_stops_further_paid_requests(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json')
            with patch('agent_seat_minimax.urllib.request.urlopen', return_value=response(reply(usage=False))) as call:
                with self.assertRaisesRegex(RuntimeError, 'billing tokens'):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
                with self.assertRaises(BudgetStopped):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw2.json', 'game')
                self.assertEqual(call.call_count, 1)
            ledger = json.loads((root / 'spend.json').read_text())
            self.assertTrue(ledger['unknown_cost'])
            self.assertEqual(ledger['in_flight'], 0)


if __name__ == '__main__':
    unittest.main()
