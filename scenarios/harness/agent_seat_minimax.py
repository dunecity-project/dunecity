"""Direct MiniMax completions with a shared, cache-aware USD ledger (no fallback)."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import time
import urllib.error
import urllib.request
import agent_seat_platform
from agent_seat_minimax_transport import retry_transient, transient_error

ENDPOINT = 'https://api.minimax.io/v1/chat/completions'
# Nano-USD per token: uncached input, output, cache read. Owner-approved prices.
PRICES = {'MiniMax-M4': (800, 3100, 50), 'MiniMax-M3.1-Flash': (150, 600, 15),
          'MiniMax-M3': (300, 1200, 60)}

def usage_receipt(model, usage):
    prompt, output = usage['prompt_tokens'], usage['completion_tokens']
    cached = usage.get('prompt_tokens_details', {}).get('cached_tokens', 0)
    if any(type(n) is not int or n < 0 for n in (prompt, output, cached)) or cached > prompt:
        raise ValueError('MiniMax returned invalid token accounting')
    input_price, output_price, cache_price = PRICES[model]
    cost = (prompt - cached) * input_price + output * output_price + cached * cache_price
    return dict(usage, input_tokens=prompt - cached, output_tokens=output, cache_read_tokens=cached,
                total_tokens=usage.get('total_tokens', prompt + output), cost_usd=cost / 1_000_000_000), cost


class SpendLedger:
    def __init__(self, path):
        self.path = Path(path)
        self.path.parent.mkdir(parents=True, exist_ok=True)

    @contextmanager
    def locked(self):
        # Lock a stable inode; the JSON replacement must not replace the lock.
        with self.path.with_suffix('.lock').open('a') as lock:
            agent_seat_platform.lock(lock)
            state = json.loads(self.path.read_text()) if self.path.exists() else dict(
                spent_nusd=0, in_flight=0, unknown_cost=False, games={})
            yield state
            temporary = self.path.with_suffix('.new')
            temporary.write_text(json.dumps(state, indent=2) + '\n')
            temporary.replace(self.path)

    def admit(self):
        with self.locked() as state:
            state['in_flight'] += 1

    def finish(self, game_id, model, usage=None, cost=0, *, unknown=False):
        with self.locked() as state:
            state['in_flight'] -= 1
            state['unknown_cost'] |= unknown
            game = state['games'].setdefault(game_id, dict(calls=0, spent_nusd=0, input_tokens=0,
                output_tokens=0, cache_read_tokens=0, unknown_cost_calls=0, models={}))
            game['calls'] += 1
            game['models'][model] = game['models'].get(model, 0) + 1
            if unknown:
                game['unknown_cost_calls'] = game.get('unknown_cost_calls', 0) + 1
            if usage is not None:
                game['spent_nusd'] += cost
                for key in ('input_tokens', 'output_tokens', 'cache_read_tokens'):
                    game[key] += usage[key]
                state['spent_nusd'] += cost


class MiniMaxClient:
    def __init__(self, key, budget):
        if not key:
            raise RuntimeError('MiniMax requires MINIMAX_API_KEY in the environment')
        self._key = key
        self.ledger = SpendLedger(budget)

    @classmethod
    def from_environment(cls, budget):
        # Native games and subscription-review subprocesses must not inherit it.
        return cls(os.environ.pop('MINIMAX_API_KEY', ''), budget)

    @retry_transient
    def complete(self, model, instructions, prompt, timeout, raw_path, game_id, effort='low', history=None):
        if model not in PRICES:
            raise ValueError('MiniMax model is not in the owner-approved price table')
        payload = dict(model=model, messages=[dict(role='system', content=instructions), *(history or ()),
                       dict(role='user', content=prompt)], stream=False, reasoning_split=True,
                       max_completion_tokens=32768 if model == 'MiniMax-M3' else 8192)
        if effort != 'auto':
            payload['reasoning_effort'] = effort
        request = urllib.request.Request(ENDPOINT, data=json.dumps(payload).encode(),
                  headers={'Authorization': 'Bearer ' + self._key, 'Content-Type': 'application/json'})
        self.ledger.admit()
        settled = False
        started = time.monotonic()
        retry_after = None
        try:
            try:
                with urllib.request.urlopen(request, timeout=timeout) as response:
                    raw = response.read().decode()
                http_status = 200
            except urllib.error.HTTPError as error:
                with error:
                    raw, http_status = error.read().decode(), error.code
                    retry_after = error.headers.get('Retry-After') if error.headers else None
            except OSError as error:
                raise transient_error(str(error).replace(self._key, '[redacted]')) from error
            raw = raw.replace(self._key, '[redacted]')
            Path(raw_path).write_text(raw)
            try:
                data = json.loads(raw)
            except json.JSONDecodeError:
                if http_status == 200:
                    raise
                data = {}
            base_code = data.get('base_resp', {}).get('status_code', 0)
            if http_status != 200 or data.get('error') or base_code:
                self.ledger.finish(game_id, model)
                settled = True
                kind = data.get('error', {}).get('type', 'provider_error')
                message = f'MiniMax HTTP {http_status}: {str(kind)[:80]} ({base_code})'
                if http_status == 429 or 500 <= http_status < 600:
                    raise transient_error(message, retry_after)
                raise RuntimeError(message)
            actual_model = data.get('model')
            if not isinstance(actual_model, str):
                raise RuntimeError('MiniMax omitted its model identity')
            try:
                usage, cost = usage_receipt(actual_model, data['usage'])
            except (KeyError, TypeError, ValueError):
                usage, cost = None, 0
            self.ledger.finish(game_id, actual_model, usage, cost, unknown=usage is None)
            settled = True
            if actual_model != model:
                error = RuntimeError('MiniMax returned a different model; no fallback is allowed')
                error.usage, error.model = usage, actual_model
                raise error
            try:
                text = data['choices'][0]['message'].get('content') or ''
                if not isinstance(text, str):
                    raise TypeError('completion content is not text')
            except (KeyError, IndexError, TypeError) as cause:
                error = RuntimeError('MiniMax returned an invalid completion envelope')
                error.usage, error.model = usage, actual_model
                raise error from cause
            # Legacy M3 may return inline thinking even when split was requested.
            if model == 'MiniMax-M3' and '</think>' in text:
                text = text.partition('</think>')[2].lstrip()
            if history is not None:
                history += [dict(role='user', content=prompt), dict(role='assistant', content=text or '(no answer)')]
            return text, usage, actual_model, time.monotonic() - started
        finally:
            if not settled:
                # A transport interruption/missing usage cannot be called a free request.
                self.ledger.finish(game_id, model, unknown=True)
