"""Direct MiniMax completions with a shared, cache-aware USD ledger (no fallback)."""
from contextlib import contextmanager
import fcntl
import json
import os
from pathlib import Path
import time
import urllib.error
import urllib.request

ENDPOINT = 'https://api.minimax.io/v1/chat/completions'
# Nano-USD per token: uncached input, output, cache read. Owner-approved prices.
PRICES = {'MiniMax-M4': (800, 3100, 50), 'MiniMax-M3.1-Flash': (150, 600, 15),
          'MiniMax-M3': (300, 1200, 60)}
LIMIT_NUSD = 10_000_000_000


class BudgetStopped(RuntimeError):
    pass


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
            fcntl.flock(lock, fcntl.LOCK_EX)
            state = json.loads(self.path.read_text()) if self.path.exists() else dict(
                limit_nusd=LIMIT_NUSD, spent_nusd=0, in_flight=0, unknown_cost=False, games={})
            yield state
            temporary = self.path.with_suffix('.new')
            temporary.write_text(json.dumps(state, indent=2) + '\n')
            temporary.replace(self.path)

    def admit(self, reserved=0):
        with self.locked() as state:
            if state['unknown_cost']:
                raise BudgetStopped('MiniMax stopped: a prior request has unaccounted cost')
            if state['limit_nusd'] is not None and state['spent_nusd'] + state.get('reserved_nusd', 0) + reserved > state['limit_nusd']:
                raise BudgetStopped('MiniMax USD limit cannot cover this request’s maximum cost')
            state['in_flight'] += 1
            state['reserved_nusd'] = state.get('reserved_nusd', 0) + reserved

    def finish(self, game_id, model, usage=None, cost=0, *, unknown=False, reserved=0):
        with self.locked() as state:
            state['in_flight'] -= 1
            state['reserved_nusd'] = state.get('reserved_nusd', 0) - reserved
            state['unknown_cost'] |= unknown
            if usage is not None:
                game = state['games'].setdefault(game_id, dict(calls=0, spent_nusd=0, input_tokens=0,
                    output_tokens=0, cache_read_tokens=0, models={}))
                game['calls'] += 1
                game['spent_nusd'] += cost
                game['models'][model] = game['models'].get(model, 0) + 1
                for key in ('input_tokens', 'output_tokens', 'cache_read_tokens'):
                    game[key] += usage[key]
                state['spent_nusd'] += cost
            exceeded = state['limit_nusd'] is not None and state['spent_nusd'] > state['limit_nusd']
        return exceeded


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

    def complete(self, model, instructions, prompt, timeout, raw_path, game_id, effort='low'):
        if model not in PRICES:
            raise ValueError('MiniMax model is not in the owner-approved price table')
        payload = dict(model=model, messages=[dict(role='system', content=instructions),
                       dict(role='user', content=prompt)], stream=False, reasoning_split=True,
                       max_completion_tokens=8192)
        if effort != 'auto':
            payload['reasoning_effort'] = effort
        request = urllib.request.Request(ENDPOINT, data=json.dumps(payload).encode(),
                  headers={'Authorization': 'Bearer ' + self._key, 'Content-Type': 'application/json'})
        # UTF-8 bytes upper-bound BPE input tokens; allow a generous protocol envelope too.
        # Reserve the worst uncached input plus the explicit output cap, across concurrent games.
        input_price, output_price, _ = PRICES[model]
        reserved = (len(request.data) + 4096) * input_price + payload['max_completion_tokens'] * output_price
        self.ledger.admit(reserved)
        settled = False
        started = time.monotonic()
        try:
            try:
                with urllib.request.urlopen(request, timeout=timeout) as response:
                    raw = response.read().decode()
                http_status = 200
            except urllib.error.HTTPError as error:
                raw, http_status = error.read().decode(), error.code
            raw = raw.replace(self._key, '[redacted]')
            Path(raw_path).write_text(raw)
            data = json.loads(raw)
            base_code = data.get('base_resp', {}).get('status_code', 0)
            if http_status != 200 or data.get('error') or base_code:
                self.ledger.finish(game_id, model, reserved=reserved)
                settled = True
                kind = data.get('error', {}).get('type', 'provider_error')
                raise RuntimeError(f'MiniMax HTTP {http_status}: {str(kind)[:80]} ({base_code})')
            try:
                actual_model = data['model']
                usage, cost = usage_receipt(actual_model, data['usage'])
            except (KeyError, TypeError, ValueError) as error:
                raise RuntimeError('MiniMax omitted usable billing tokens; paid work halted') from error
            exceeded = self.ledger.finish(game_id, actual_model, usage, cost, reserved=reserved)
            settled = True
            if exceeded or actual_model != model:
                error = BudgetStopped('MiniMax shared USD limit exceeded' if exceeded else
                                      'MiniMax returned a different model; no fallback is allowed')
                error.usage, error.model = usage, actual_model
                raise error
            try:
                text = data['choices'][0]['message']['content']
                if not isinstance(text, str):
                    raise TypeError('completion content is not text')
            except (KeyError, IndexError, TypeError) as cause:
                error = RuntimeError('MiniMax returned no completion text')
                error.usage, error.model = usage, actual_model
                raise error from cause
            # Legacy M3 may return inline thinking even when split was requested.
            if model == 'MiniMax-M3' and '</think>' in text:
                text = text.partition('</think>')[2].lstrip()
            return text, usage, actual_model, time.monotonic() - started
        finally:
            if not settled:
                # A transport interruption/missing usage cannot be called a free request.
                self.ledger.finish(game_id, model, unknown=True, reserved=reserved)
