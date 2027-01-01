"""Bounded availability retries only; never change a paused decision or model."""
from datetime import datetime, timezone
from email.utils import parsedate_to_datetime
from functools import wraps
import json
from pathlib import Path
import time


def transient_error(message, retry_after=None):
    error = RuntimeError(message)
    error.retryable = True
    error.retry_after = retry_after
    return error


def retry_delay(header):
    if header is None:
        return 0
    try:
        return max(0, float(header))
    except ValueError:
        try:
            at = parsedate_to_datetime(header)
            return max(0, (at - datetime.now(timezone.utc)).total_seconds())
        except (ValueError, TypeError, OverflowError):
            return 0


def retry_transient(call):
    @wraps(call)
    def complete(self, model, instructions, prompt, timeout, raw_path, game_id, effort='low', history=None):
        started = time.monotonic()
        retries = []
        waited = 0
        delays = (2, 5, 15, 30, 60)
        trace = Path(raw_path).with_suffix('.transport-retries.json')
        while True:
            try:
                text, usage, actual, latency = call(self, model, instructions, prompt, timeout, raw_path, game_id, effort,
                                                    history)
            except RuntimeError as error:
                if not getattr(error, 'retryable', False):
                    raise
                delay = max(delays[min(len(retries), len(delays) - 1)], retry_delay(error.retry_after))
                allowed = time.monotonic() + delay - started <= 300
                retries.append(dict(error=str(error), wait_seconds=delay if allowed else 0, retried=allowed))
                trace.write_text(json.dumps(dict(attempts=retries, wait_seconds=waited, exhausted=not allowed), indent=2) + '\n')
                if not allowed:
                    error.transport_retries = len(retries) - 1
                    error.transport_wait_seconds = waited
                    raise
                time.sleep(delay)
                waited += delay
                continue
            if retries:
                trace.write_text(json.dumps(dict(attempts=retries, wait_seconds=waited, exhausted=False), indent=2) + '\n')
                if usage is not None:
                    usage['transport_retries'] = len(retries)
                    usage['transport_wait_seconds'] = waited
                latency = time.monotonic() - started
            return text, usage, actual, latency
    return complete
