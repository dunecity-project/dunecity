"""Direct model APIs for an agent seat: Anthropic's Messages API and OpenAI's (or any compatible
endpoint's) Chat Completions, standard library only.

complete() matches agent_seat_minimax.MiniMaxClient.complete: (text, usage, reported model, latency). With
history, the list of a chat's earlier messages, it goes on with that chat and adds the question and its answer.
A call, its availability retries included, ends within its timeout or raises subprocess.TimeoutExpired,
as a model CLI out of time would. The raw response is kept at raw_path. The key never appears in a raw
file or an error."""
import http.client
import ipaddress
import json
import os
from pathlib import Path
import re
import socket
import ssl
import subprocess
import time
import urllib.error
import urllib.parse
import urllib.request

from agent_seat_minimax_transport import retry_delay, transient_error

ANTHROPIC_URL = 'https://api.anthropic.com/v1'
ANTHROPIC_VERSION = '2023-06-01'
OPENAI_URL = 'https://api.openai.com/v1'
KEY_VARIABLES = dict(anthropic='ANTHROPIC_API_KEY', openai='OPENAI_API_KEY')
OUTPUT_TOKENS = 8192
THINKING_BUDGET = dict(low=1024, medium=4096, high=16384)  # Claude before 4.6.
THINKING_ROOM = 24_576  # A later Claude decides itself how long it thinks; this is the most it can take.
RETRY_DELAYS = (1, 2, 4, 8)
RESPONSE_LIMIT = 8 * 1024 * 1024
LIST_TIMEOUT = 20
USER_AGENT = 'dunecity-agent'


def error_detail(data, raw):
    """The provider's own error message, else the start of the body."""
    if isinstance(data, list) and data:  # Gemini's OpenAI-compatible API wraps its error in a list.
        data = data[0]
    error = data.get('error') if isinstance(data, dict) else None
    if isinstance(error, dict):
        detail = error.get('message') or error.get('type') or error.get('code')
    else:
        detail = error
    text = str(detail) if detail else ' '.join(raw.split())[:200] or 'empty response'
    return text[:300]


class Client:
    """One provider, keyed once; safe to share between planner threads."""
    provider, default_url, endpoint = 'API', None, None
    chats = True  # Whether it can read a long chat, and its provider keeps what it has read before.

    def __init__(self, api_key, base_url=None):
        self._key = api_key or ''
        url = (base_url or self.default_url).rstrip('/')
        if not url.startswith(('https://', 'http://')):
            raise ValueError(f'The API base URL must start with https:// or http://: {url}')
        self.base_url = url

    def redact(self, text):
        return text.replace(self._key, '[redacted]') if self._key else text

    @staticmethod
    def exchange(prompt, data, text):
        """A question and its answer, as the next one in this chat has to repeat them."""
        return [dict(role='user', content=prompt), dict(role='assistant', content=text if text.strip() else '(no answer)')]

    def complete(self, model, instructions, prompt, timeout, raw_path, game_id, effort='low', history=None):
        started = time.monotonic()
        data, retries = self.call('POST', self.endpoint, self.payload(model, instructions, prompt, effort, history),
                                  started + timeout, raw_path, f'{self.provider} {model}', timeout)
        usage = self.usage(data)
        if usage is not None and retries:
            usage['transport_retries'] = retries
        reported = data.get('model') if isinstance(data.get('model'), str) else None
        try:
            text = self.text(data)
        except (KeyError, IndexError, TypeError, AttributeError) as cause:
            error = RuntimeError(f'{self.provider} returned an invalid response envelope')
            error.usage, error.model = usage, reported
            raise error from cause
        if history is not None:
            history += self.exchange(prompt, data, text)
        return text, usage, reported, time.monotonic() - started

    def call(self, method, path, payload, deadline, raw_path, label, timeout):
        """The response object and how many availability retries it took; a retry waits 1, 2, 4, 8 s or
        what the provider asks, and is not tried when it cannot finish before the deadline."""
        retries = 0
        while True:
            try:
                return self.attempt(method, path, payload, deadline, raw_path, label, timeout), retries
            except RuntimeError as error:
                if not getattr(error, 'retryable', False):
                    raise
                delay = max(RETRY_DELAYS[min(retries, len(RETRY_DELAYS) - 1)], retry_delay(error.retry_after))
                if time.monotonic() + delay >= deadline:
                    raise
                retries += 1
                time.sleep(delay)

    def request_url(self, path):
        return self.base_url + path

    def attempt(self, method, path, payload, deadline, raw_path, label, timeout):
        left = deadline - time.monotonic()
        if left <= 0:
            raise subprocess.TimeoutExpired(label, timeout)
        request = urllib.request.Request(self.request_url(path), method=method, headers=self.headers(),
                                         data=None if payload is None else json.dumps(payload).encode())
        retry_after = None
        try:
            try:
                with urllib.request.urlopen(request, timeout=left) as response:
                    status, body = response.status, response.read(RESPONSE_LIMIT + 1)
            except urllib.error.HTTPError as error:
                with error:
                    status, body = error.code, error.read(RESPONSE_LIMIT + 1)
                    retry_after = error.headers.get('Retry-After') if error.headers else None
        except socket.timeout as error:
            raise subprocess.TimeoutExpired(label, timeout) from error
        except urllib.error.URLError as error:
            if isinstance(error.reason, socket.timeout):
                raise subprocess.TimeoutExpired(label, timeout) from error
            if isinstance(error.reason, ssl.SSLCertVerificationError):
                raise RuntimeError(self.redact(
                    f'{self.provider} certificate check failed ({error.reason}); a python.org Python needs its '
                    '"Install Certificates.command" run once')) from error
            raise transient_error(self.redact(f'{self.provider} is unreachable: {error.reason}')) from error
        except (OSError, http.client.HTTPException) as error:
            raise transient_error(self.redact(f'{self.provider} connection failed: {error!r}')) from error
        if time.monotonic() > deadline:
            raise subprocess.TimeoutExpired(label, timeout)
        if len(body) > RESPONSE_LIMIT:
            raise RuntimeError(f'{self.provider} response exceeds 8 MiB')
        raw = self.redact(body.decode('utf-8', errors='replace'))
        if raw_path is not None:
            Path(raw_path).write_text(raw)
        try:
            data = json.loads(raw)
        except ValueError:
            data = None
        if status == 200:
            if isinstance(data, dict):
                return data
            raise RuntimeError(f'{self.provider} returned a response that is not a JSON object')
        message = self.redact(f'{self.provider} HTTP {status}: {error_detail(data, raw)}')
        if self.retryable(status, data):
            raise transient_error(message, retry_after)
        raise RuntimeError(message)

    def retryable(self, status, data):
        return status in (408, 409, 429) or status >= 500  # 529: Anthropic overloaded

    def get(self, path):
        deadline = time.monotonic() + LIST_TIMEOUT
        return self.call('GET', path, None, deadline, None, f'{self.provider} model list', LIST_TIMEOUT)[0]


def chooses_thinking(model):
    """Claude 4.6 and later think as long as they see fit, guided by the effort, and refuse a number of tokens."""
    version = re.search(r'claude-(?:[a-z]+-)?(\d+)(?:-(\d{1,2}))?(?!\d)', model)
    return version is None or (int(version[1]), int(version[2] or 0)) >= (4, 6)


class AnthropicClient(Client):
    provider, default_url, endpoint = 'Anthropic', ANTHROPIC_URL, '/messages'

    def headers(self):
        return {'x-api-key': self._key, 'anthropic-version': ANTHROPIC_VERSION,
                'content-type': 'application/json', 'user-agent': USER_AGENT}

    @staticmethod
    def payload(model, instructions, prompt, effort, history=None):
        body = dict(model=model, max_tokens=OUTPUT_TOKENS, system=instructions,
                    messages=[dict(role='user', content=prompt)])
        if history is not None:  # The marks make the next question of this chat read all of it from the cache.
            mark = dict(cache_control=dict(type='ephemeral'))
            body.update(system=[dict(type='text', text=instructions, **mark)],
                        messages=[*history, dict(role='user', content=[dict(type='text', text=prompt, **mark)])])
        if effort != 'auto' and chooses_thinking(model):
            body.update(max_tokens=THINKING_ROOM + OUTPUT_TOKENS, thinking=dict(type='adaptive'), output_config=dict(effort=effort))
        elif effort != 'auto':
            budget = THINKING_BUDGET[effort]
            body.update(max_tokens=budget + OUTPUT_TOKENS, thinking=dict(type='enabled', budget_tokens=budget))
        return body

    @staticmethod
    def exchange(prompt, data, text):
        """With the answer's thinking unchanged, as Anthropic wants it back. An answer has to end in text."""
        answer = [block for block in data['content'] if block.get('type') in ('thinking', 'redacted_thinking')
                  or block.get('type') == 'text' and block['text'].strip()]
        if not answer or answer[-1]['type'] != 'text':
            answer = [dict(type='text', text='(no answer)')]
        return [dict(role='user', content=[dict(type='text', text=prompt)]), dict(role='assistant', content=answer)]

    @staticmethod
    def text(data):
        return ''.join(block['text'] for block in data['content'] if block.get('type') == 'text')

    @staticmethod
    def usage(data):
        usage = data.get('usage')
        return {key: value for key, value in usage.items() if value is not None} if isinstance(usage, dict) else None

    def list_models(self):
        """Model ids, newest first."""
        ids, after = [], None
        for _ in range(20):
            query = dict(limit=100, **({} if after is None else dict(after_id=after)))
            data = self.get('/models?' + urllib.parse.urlencode(query))
            page = [row['id'] for row in data.get('data') or [] if isinstance(row, dict) and isinstance(row.get('id'), str)]
            ids += page
            after = data.get('last_id') or (page[-1] if page else None)
            if not data.get('has_more') or after is None:
                break
        return ids


def at_home(url):
    """Whether this address is on the player's own computer or network."""
    host = urllib.parse.urlsplit(url).hostname or ''
    try:
        address = ipaddress.ip_address(host)
    except ValueError:
        return '.' not in host or host.endswith(('.local', '.lan', '.ts.net'))
    return address.is_loopback or address.is_private or address in ipaddress.ip_network('100.64.0.0/10')


class OpenAIClient(Client):
    provider, default_url, endpoint = 'OpenAI', OPENAI_URL, '/chat/completions'

    def __init__(self, api_key, base_url=None):
        super().__init__(api_key, base_url)
        self.chats = not at_home(self.base_url)
        if base_url:
            self.provider = urllib.parse.urlsplit(self.base_url).netloc or self.base_url

    def headers(self):
        headers = {'content-type': 'application/json', 'user-agent': USER_AGENT}
        if self._key:
            headers['authorization'] = 'Bearer ' + self._key
        return headers

    @staticmethod
    def payload(model, instructions, prompt, effort, history=None):
        body = dict(model=model, messages=[dict(role='system', content=instructions), *(history or ()),
                                           dict(role='user', content=prompt)])
        if effort != 'auto':
            body['reasoning_effort'] = effort
        return body

    @staticmethod
    def text(data):
        text = data['choices'][0]['message'].get('content') or ''
        if not isinstance(text, str):
            raise TypeError('completion content is not text')
        if text.lstrip().startswith('<think>') and '</think>' in text:
            text = text.partition('</think>')[2]  # A local reasoning model may think inline.
        return text

    @staticmethod
    def usage(data):
        """The receipt with the counts the harness reads: input excludes cached input, as Anthropic counts it."""
        usage = data.get('usage')
        if not isinstance(usage, dict):
            return None
        prompt, completion = usage.get('prompt_tokens'), usage.get('completion_tokens')
        if type(prompt) is not int or type(completion) is not int:
            return None
        details = usage.get('prompt_tokens_details')
        cached = details.get('cached_tokens') if isinstance(details, dict) else None
        cached = cached if type(cached) is int else 0
        total = usage.get('total_tokens')
        return dict(usage, input_tokens=prompt - cached, output_tokens=completion, cache_read_tokens=cached,
                    total_tokens=total if type(total) is int else prompt + completion)

    def retryable(self, status, data):
        error = data.get('error') if isinstance(data, dict) else None
        if status == 429 and isinstance(error, dict) and 'insufficient_quota' in (error.get('code'), error.get('type')):
            return False  # Out of credit: waiting does not help.
        return super().retryable(status, data)

    def list_models(self):
        """Model ids, newest first where the endpoint dates them."""
        rows = [row for row in self.get('/models').get('data') or []
                if isinstance(row, dict) and isinstance(row.get('id'), str)]
        if all(type(row.get('created')) is int for row in rows):
            rows.sort(key=lambda row: -row['created'])
        return [row['id'] for row in rows]


def is_ollama_url(base_url):
    if not base_url:
        return False
    parts = urllib.parse.urlsplit(base_url)
    return parts.port == 11434 and parts.path.rstrip('/') == '/v1'


class OllamaClient(OpenAIClient):
    """Ollama via native /api/chat so JSON mode and a prompt-sized num_ctx apply (Ollama's /v1/chat/completions
    uses its small default context window and silently truncates long Dune Bench prompts)."""
    provider = 'Ollama'
    ANSWER_TOKENS = 8192  # With its thinking. In JSON mode a small model can repeat itself without end.

    def __init__(self, api_key, base_url=None):
        super().__init__(api_key, base_url)
        self.chats, self.context = False, 0
        self.ollama_root = self.base_url[:-3] if self.base_url.endswith('/v1') else self.base_url

    def request_url(self, path):
        return (self.ollama_root + path) if path.startswith('/api/') else (self.base_url + path)

    def context_tokens(self, instructions, prompt):
        # Llama, Qwen and Gemma make up to 0.34 tokens of a character of instructions and 0.48 of the state, which is
        # mostly digits. When the size changes, Ollama loads the model again and rereads the whole prompt: only grow.
        needed = int(len(instructions) * 0.36 + len(prompt) * 0.5) + self.ANSWER_TOKENS
        self.context = max(self.context, min(131072, -(-needed // 8192) * 8192))
        return self.context

    def chat_payload(self, model, instructions, prompt):
        return dict(
            model=model,
            messages=[dict(role='system', content=instructions), dict(role='user', content=prompt)],
            stream=False,
            format='json',
            options=dict(num_ctx=self.context_tokens(instructions, prompt), num_predict=self.ANSWER_TOKENS),
        )

    @staticmethod
    def chat_text(data):
        text = data['message'].get('content') or ''
        if not isinstance(text, str):
            raise TypeError('completion content is not text')
        if text.lstrip().startswith('<think>') and '</think>' in text:
            text = text.partition('</think>')[2]
        return text

    @staticmethod
    def chat_usage(data):
        prompt, completion = data.get('prompt_eval_count'), data.get('eval_count')
        if type(prompt) is not int or type(completion) is not int:
            return None
        return dict(input_tokens=prompt, output_tokens=completion, cache_read_tokens=0, total_tokens=prompt + completion)

    def complete(self, model, instructions, prompt, timeout, raw_path, game_id, effort='low', history=None):
        started = time.monotonic()
        try:
            data, retries = self.call('POST', '/api/chat', self.chat_payload(model, instructions, prompt),
                                      started + timeout, raw_path, f'{self.provider} {model}', timeout)
        except RuntimeError as error:
            if 'HTTP 404:' in str(error):
                # Non-Ollama OpenAI-compatible server sharing port 11434: fall back to /v1/chat/completions.
                return super().complete(model, instructions, prompt, max(1, timeout - (time.monotonic() - started)),
                                        raw_path, game_id, effort)
            raise
        usage = self.chat_usage(data)
        if usage is not None and retries:
            usage['transport_retries'] = retries
        reported = data.get('model') if isinstance(data.get('model'), str) else None
        try:
            text = self.chat_text(data)
        except (KeyError, IndexError, TypeError, AttributeError) as cause:
            error = RuntimeError(f'{self.provider} returned an invalid response envelope')
            error.usage, error.model = usage, reported
            raise error from cause
        return text, usage, reported, time.monotonic() - started


def make_client(engine, api_key, base_url=None, *, provider_id=None):
    """The client of an anthropic or openai profile; an OpenAI-compatible endpoint may take no key."""
    if engine == 'anthropic':
        if not api_key:
            raise RuntimeError('The anthropic engine needs an API key')
        return AnthropicClient(api_key, base_url)
    if engine == 'openai':
        if not api_key and not base_url:
            raise RuntimeError('The openai engine needs an API key unless it uses a base URL that takes none')
        if provider_id == 'ollama' or is_ollama_url(base_url):
            return OllamaClient(api_key, base_url)
        return OpenAIClient(api_key, base_url)
    raise ValueError(f'{engine} is not a direct-API engine')


def client_from_environment(engine, base_url=None, key_var=None):
    """A harness run's client, keyed from key_var or ANTHROPIC_API_KEY / OPENAI_API_KEY. The key leaves
    the environment: the game and the processes started after it never inherit it."""
    name = key_var or KEY_VARIABLES[engine]
    key = os.environ.pop(name, '') if name else ''
    try:
        return make_client(engine, key, base_url)
    except RuntimeError as error:
        raise RuntimeError(f'--engine {engine} needs {name} in the environment') from error
