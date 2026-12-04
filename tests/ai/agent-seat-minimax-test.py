#!/usr/bin/env python3
"""Isolated paid-engine accounting, secret handling and completion regressions."""
from concurrent.futures import ThreadPoolExecutor
import io
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
from agent_seat_minimax import MiniMaxClient, usage_receipt


def reply(model='MiniMax-M3', text='{"orders":[]}', *, usage=True):
    result = dict(model=model, choices=[dict(message=dict(content=text))], base_resp=dict(status_code=0))
    if usage:
        result['usage'] = dict(prompt_tokens=1000, completion_tokens=100, total_tokens=1100,
                               prompt_tokens_details=dict(cached_tokens=200))
    return result


def response(data):
    return io.BytesIO(json.dumps(data).encode())


class Clock:
    def __init__(self):
        self.now = 0

    def __call__(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds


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

    def test_accounting_total_never_refuses_an_independent_decision(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); ledger_path = root / 'spend.json'
            ledger_path.write_text(json.dumps(dict(spent_nusd=10_000_000_000, in_flight=0,
                                                   unknown_cost=False, games={})))
            client = MiniMaxClient('test-secret', ledger_path)
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=lambda *a, **k: response(reply())):
                for i in range(2):
                    text, usage, model, latency = client.complete('MiniMax-M3', 'instructions', 'state', 1, root / f'{i}.json', 'game')
                    self.assertEqual(json.loads(text), dict(orders=[]))
            ledger = json.loads(ledger_path.read_text())
            self.assertEqual(ledger['spent_nusd'], 10_000_000_000 + 2 * 372000)
            self.assertEqual(ledger['games']['game']['calls'], 2)
            self.assertNotIn('limit_nusd', ledger)
            self.assertEqual(ledger['in_flight'], 0)

    def test_interrupted_transport_recovers_same_decision_and_records_unknown_charge(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json'); clock = Clock()
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=[TimeoutError('socket reset'), response(reply())]) as call, patch('agent_seat_minimax_transport.time.monotonic', clock), patch('agent_seat_minimax_transport.time.sleep', clock.sleep):
                text, usage, model, latency = client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
            self.assertEqual(call.call_args_list[0].args[0].data, call.call_args_list[1].args[0].data)
            self.assertEqual(json.loads(text), dict(orders=[]))
            self.assertEqual(usage['transport_retries'], 1)
            self.assertEqual(usage['transport_wait_seconds'], 2)
            ledger = json.loads((root / 'spend.json').read_text())
            self.assertTrue(ledger['unknown_cost'])
            self.assertEqual(ledger['spent_nusd'], 372000)
            self.assertEqual(ledger['games']['game']['unknown_cost_calls'], 1)

    def test_overload_and_rate_limit_honour_retry_after_without_changing_prompt(self):
        for status, header, wait in ((529, None, 2), (429, '7', 7), (503, None, 2)):
            with self.subTest(status=status), TemporaryDirectory() as directory:
                root = Path(directory); client = MiniMaxClient('unit-secret', root / 'spend.json'); clock = Clock()
                error = HTTPError('https://api.minimax.io', status, 'busy', {'Retry-After': header} if header else {}, io.BytesIO(b'<html>overloaded</html>'))
                with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=[error, response(reply())]) as call, patch('agent_seat_minimax_transport.time.monotonic', clock), patch('agent_seat_minimax_transport.time.sleep', clock.sleep):
                    text, usage, _, _ = client.complete('MiniMax-M3', 'instructions', 'unchanged paused state', 1, root / 'raw.json', 'game')
                self.assertEqual(json.loads(text), dict(orders=[]))
                self.assertEqual(call.call_args_list[0].args[0].data, call.call_args_list[1].args[0].data)
                self.assertEqual(usage['transport_wait_seconds'], wait)
                self.assertEqual(json.loads((root / 'spend.json').read_text())['spent_nusd'], 372000)

    def test_persistent_network_failure_exhausts_bounded_retry_window(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('unit-secret', root / 'spend.json'); clock = Clock()
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=ConnectionResetError('socket reset')) as call, patch('agent_seat_minimax_transport.time.monotonic', clock), patch('agent_seat_minimax_transport.time.sleep', clock.sleep):
                with self.assertRaisesRegex(RuntimeError, 'socket reset'):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
            self.assertLessEqual(clock.now, 300)
            self.assertGreater(clock.now, 240)
            receipt = json.loads((root / 'raw.transport-retries.json').read_text())
            self.assertTrue(receipt['exhausted'])
            self.assertEqual(json.loads((root / 'spend.json').read_text())['games']['game']['unknown_cost_calls'], call.call_count)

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
                with self.assertRaisesRegex(RuntimeError, 'different model'):
                    client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
            self.assertEqual(json.loads((root / 'spend.json').read_text())['spent_nusd'], 960000)

    def test_missing_billing_usage_is_unknown_not_a_free_or_refused_decision(self):
        with TemporaryDirectory() as directory:
            root = Path(directory); client = MiniMaxClient('test-secret', root / 'spend.json')
            with patch('agent_seat_minimax.urllib.request.urlopen', side_effect=[
                    response(reply(usage=False)), response(reply())]):
                text, usage, model, latency = client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw.json', 'game')
                self.assertEqual(json.loads(text), dict(orders=[]))
                self.assertIsNone(usage)
                client.complete('MiniMax-M3', 'instructions', 'state', 1, root / 'raw2.json', 'game')
            ledger = json.loads((root / 'spend.json').read_text())
            self.assertTrue(ledger['unknown_cost'])
            self.assertEqual(ledger['spent_nusd'], 372000)
            self.assertEqual(ledger['games']['game']['calls'], 2)
            self.assertEqual(ledger['games']['game']['unknown_cost_calls'], 1)
            self.assertEqual(ledger['in_flight'], 0)


if __name__ == '__main__':
    unittest.main()
