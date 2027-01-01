"""Sign in with ChatGPT: a player's ChatGPT plan pays for a model's decisions. Standard library only.

This is OpenAI's flow for open-source apps (https://developers.openai.com/siwc/token-sharing-open-source).
Signing in opens the player's browser, where they register Dune City with their ChatGPT account and allow it
to use their plan. The issued client id and the tokens are kept in "Dune City ChatGPT Sign-in.json" beside
the game's model file, readable only by the player and changed under a lock. An access token lasts an hour and
is renewed shortly before it ends; each renewal replaces the refresh token, which then lasts another 30 days.
Decisions stream from the Responses API. No message, log or raw file holds a token."""
import base64
import contextlib
from datetime import datetime, timezone
import hashlib
import hmac
import http.client
import http.server
import json
import os
from pathlib import Path
import re
import secrets
import socket
import ssl
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

from agent_seat_api import Client, RESPONSE_LIMIT, USER_AGENT
import agent_seat_platform
from agent_seat_minimax_transport import transient_error

ISSUER = 'https://auth.openai.com'
API_URL = 'https://api.openai.com/v1'
USAGE_URL = 'https://chatgpt.com/settings/usage'
FILE_NAME = 'Dune City ChatGPT Sign-in.json'
APP_NAME = 'Dune City'
NEW_CLIENT = 'dynamic_agent_client'  # Registers the app with the account; never a client id to keep.
SCOPES = 'openid profile email offline_access resource.invoke chatgpt.tokens.use.direct'
PLAN_SCOPE = 'chatgpt.tokens.use.direct'  # Granted when the player allows use of their plan.
CALLBACK_PATH = '/auth/callback'
SIGN_IN_SECONDS = 300
NETWORK_SECONDS = 30
RENEW_SECONDS = 300  # An access token this close to its end is renewed first.
REFRESH_LIFETIME = 30 * 24 * 3600
LEEWAY = 60  # Clock difference allowed when checking an ID token's times.
CLIENT_ID = re.compile(r'[A-Za-z0-9_-]{1,200}\Z')
ERROR_CODE = re.compile(r'[A-Za-z0-9_][A-Za-z0-9_.:-]{0,99}\Z')
# Renewal errors after which only signing in again helps.
ENDED = ('invalid_grant', 'invalid_refresh_token', 'token_expired', 'refresh_token_expired',
         'refresh_token_invalidated', 'refresh_token_reused')
TOKEN_FIELDS = ('access_token', 'refresh_token', 'expires_at', 'earliest_refresh_at', 'refresh_by', 'saved_at')
SIGNED_OUT = 'not signed in with ChatGPT: Continue with ChatGPT on the Connect Your AI screen (main menu)'
PLAN_OFF = 'Dune City may not use your ChatGPT plan: Continue with ChatGPT on the Connect Your AI screen to allow it'
WELCOME = ("You're using your ChatGPT plan\n\nEligible usage in Dune City uses your ChatGPT plan.\n"
           'Manage usage in your ChatGPT settings.')
# Responses API refusals of plan use: (what the player reads, whether waiting helps).
PLAN_ERRORS = {
    'subscription_sharing_usage_limit_exceeded': (
        "ChatGPT usage limit reached: review your plan or this app's limit in ChatGPT settings, " + USAGE_URL, False),
    'subscription_sharing_usage_unavailable': ("ChatGPT could not check your plan's usage; try again shortly", True),
    'subscription_sharing_user_unavailable': ('your ChatGPT account or workspace is unavailable for now', True),
    'subscription_sharing_user_not_eligible': ('this ChatGPT account or workspace cannot share its plan with apps', False),
    'subscription_sharing_invalid_user': ('ChatGPT could not check this account\'s plan: sign in again', False),
    'subscription_sharing_unsupported_capability': ('ChatGPT plan use does not support this request', False),
    'subscription_sharing_route_not_supported': ('ChatGPT plan use does not support this request', False),
    'model_not_found': ('this model is not available on your ChatGPT plan: list the models and choose another', False),
}


class SignInError(RuntimeError):
    """A sign-in problem the player solves; waiting does not help."""


class Unauthorized(RuntimeError):
    """The API refused the access token."""


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None  # A redirect could take a token elsewhere: it is an error instead.


OPENER = urllib.request.build_opener(_NoRedirect)
_discovered = None


def fetch(url, form=None, timeout=NETWORK_SECONDS):
    """(status, JSON body or None, headers) of a GET, or of a POST of form; a refusal is a status."""
    request = urllib.request.Request(url, data=None if form is None else urllib.parse.urlencode(form).encode(),
                                     headers={'user-agent': USER_AGENT, 'accept': 'application/json'})
    if form is not None:
        request.add_header('content-type', 'application/x-www-form-urlencoded')
    try:
        try:
            with OPENER.open(request, timeout=timeout) as response:
                status, body, headers = response.status, response.read(RESPONSE_LIMIT + 1), response.headers
        except urllib.error.HTTPError as error:
            with error:
                status, body, headers = error.code, error.read(RESPONSE_LIMIT + 1), error.headers
    except (OSError, http.client.HTTPException) as error:
        raise unreachable(error) from None
    if len(body) > RESPONSE_LIMIT:
        raise RuntimeError('ChatGPT response exceeds 8 MiB')
    try:
        data = json.loads(body)
    except ValueError:
        data = None
    return status, data, headers


def unreachable(error):
    """The exception for a request that got no answer."""
    reason = getattr(error, 'reason', error)
    if isinstance(reason, ssl.SSLCertVerificationError):
        return SignInError(f'the ChatGPT certificate check failed ({reason}); a python.org Python needs its '
                           '"Install Certificates.command" run once')
    if isinstance(reason, socket.timeout):
        return transient_error('ChatGPT did not answer in time')
    return transient_error(f'ChatGPT is unreachable: {reason}')


def error_code(data):
    """(code, message) of an error body: OAuth's {error, error_description}, the Responses API's
    {error: {code, message}}, or {detail: ...}."""
    detail = data if isinstance(data, dict) else {}
    for _ in range(4):
        inner = next((detail[key] for key in ('error', 'detail', 'response') if isinstance(detail.get(key), dict)), None)
        if inner is None:
            break
        detail = inner
    code = detail.get('error') if isinstance(detail.get('error'), str) else detail.get('code')
    code = code.replace('subscription_sharing_v2_', 'subscription_sharing_') if isinstance(code, str) else None
    message = detail.get('error_description') or detail.get('message')
    if not message and isinstance(data, dict) and isinstance(data.get('detail'), str):
        message = data['detail']
    return (code if code and ERROR_CODE.match(code) else None), (' '.join(str(message).split())[:300] if message else None)


def discovery():
    """OpenAI's sign-in endpoints, checked to be its own."""
    global _discovered
    if _discovered is None:
        status, data, _ = fetch(ISSUER + '/.well-known/openid-configuration')
        if status != 200 or not isinstance(data, dict) or data.get('issuer') != ISSUER:
            raise transient_error('the ChatGPT sign-in settings could not be read; try again shortly')
        for name in ('authorization_endpoint', 'token_endpoint', 'jwks_uri', 'revocation_endpoint'):
            value = data.get(name)
            if not (value is None and name == 'revocation_endpoint') and not (
                    isinstance(value, str) and value.startswith(ISSUER + '/')):
                raise transient_error('the ChatGPT sign-in settings could not be checked; try again shortly')
        _discovered = data
    return _discovered


def random_text():
    return base64.urlsafe_b64encode(secrets.token_bytes(32)).rstrip(b'=').decode('ascii')


def open_browser(url):
    """Open url in the default browser, whose launcher writes to standard error instead: standard output may
    carry a command's JSON answer."""
    sys.stdout.flush()
    saved = os.dup(1)
    try:
        os.dup2(2, 1)
        return webbrowser.open(url)
    finally:
        os.dup2(saved, 1)
        os.close(saved)


def unpadded(text):
    """The bytes of base64url text without padding."""
    return base64.urlsafe_b64decode(text + '=' * (-len(text) % 4))


def moment(value):
    """A time the token endpoint gave, as seconds since 1970, or None."""
    if type(value) in (int, float):
        return float(value)
    if isinstance(value, str):
        with contextlib.suppress(ValueError):
            return datetime.fromisoformat(value.replace('Z', '+00:00')).timestamp()
    return None


def rsa_verifies(key, message, signature):
    """Whether signature is key's RS256 (RSASSA-PKCS1-v1_5, SHA-256) signature of message."""
    modulus = int.from_bytes(unpadded(key['n']), 'big')
    exponent = int.from_bytes(unpadded(key['e']), 'big')
    size = (modulus.bit_length() + 7) // 8
    if modulus.bit_length() < 2048 or len(signature) != size or int.from_bytes(signature, 'big') >= modulus:
        return False
    digest = bytes.fromhex('3031300d060960864801650304020105000420') + hashlib.sha256(message).digest()
    expected = b'\x00\x01' + b'\xff' * (size - 3 - len(digest)) + b'\x00' + digest
    return hmac.compare_digest(pow(int.from_bytes(signature, 'big'), exponent, modulus).to_bytes(size, 'big'), expected)


def verified_identity(token, client_id, nonce):
    """The claims of an ID token OpenAI signed for client_id in this sign-in."""
    unreadable = SignInError('ChatGPT returned an identity Dune City cannot read: sign in again')
    try:
        head, body, signature = token.split('.')
        header, claims = json.loads(unpadded(head)), json.loads(unpadded(body))
        signature = unpadded(signature)
    except (AttributeError, ValueError, TypeError):
        raise unreadable from None
    if not isinstance(header, dict) or not isinstance(claims, dict) or header.get('alg') != 'RS256':
        raise unreadable
    status, data, _ = fetch(discovery()['jwks_uri'])
    keys = data.get('keys') if status == 200 and isinstance(data, dict) else None
    if not isinstance(keys, list):
        raise transient_error("ChatGPT's signing keys could not be read; try again shortly")
    key = next((key for key in keys if isinstance(key, dict) and key.get('kid') == header.get('kid')
                and key.get('kty') == 'RSA' and isinstance(key.get('n'), str) and isinstance(key.get('e'), str)), None)
    try:
        signed = key is not None and rsa_verifies(key, (head + '.' + body).encode('ascii'), signature)
    except (ValueError, TypeError):
        signed = False
    audience = claims.get('aud')
    audiences = audience if isinstance(audience, list) else [audience]
    now = time.time()
    if (not signed or claims.get('iss') != ISSUER or client_id not in audiences
            or (claims.get('azp') is not None or len(audiences) > 1) and claims.get('azp') != client_id
            or type(claims.get('exp')) not in (int, float) or claims['exp'] + LEEWAY < now
            or type(claims.get('iat')) not in (int, float) or claims.get('nonce') != nonce
            or not isinstance(claims.get('sub'), str) or not claims['sub']):
        raise SignInError('ChatGPT returned an identity that did not check out: sign in again')
    return claims


def token_fields(data, scopes=None):
    """The credentials of a token response; none for a sign-in that allowed neither renewal nor plan use.
    scopes: those granted before, which a renewal may leave out."""
    granted = data.get('scope').split() if isinstance(data.get('scope'), str) else scopes
    if granted is None:
        raise SignInError('ChatGPT did not say what it allowed: sign in again')
    access, refresh, lifetime = data.get('access_token'), data.get('refresh_token'), data.get('expires_in')
    renewing = scopes is not None
    if not isinstance(access, str) or not access:
        if renewing or 'offline_access' in granted or PLAN_SCOPE in granted:
            raise SignInError('ChatGPT did not return the credentials it allowed: sign in again')
        return dict(scopes=list(granted))
    if (str(data.get('token_type', '')).lower() != 'bearer' or type(lifetime) not in (int, float) or lifetime <= 0
            or ('offline_access' in granted or renewing) and (not isinstance(refresh, str) or not refresh)):
        raise SignInError('ChatGPT returned incomplete credentials: sign in again')
    now = time.time()
    return dict(access_token=access, refresh_token=refresh if isinstance(refresh, str) and refresh else None,
                expires_at=now + lifetime, earliest_refresh_at=moment(data.get('earliest_refresh_at')),
                refresh_by=now + (REFRESH_LIFETIME if refresh else lifetime), scopes=list(granted),
                saved_at=datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'))


def forget_tokens(account):
    """Sign out an account; its registration and identity stay for signing in again."""
    for name in TOKEN_FIELDS:
        account.pop(name, None)
    account['scopes'] = []


class _Callback(http.server.BaseHTTPRequestHandler):
    """The browser's return from ChatGPT, to http://127.0.0.1:PORT/auth/callback."""

    def log_message(self, *args):
        pass  # The query holds the one-time code.

    def reply(self, status, title, text):
        page = (f'<!doctype html><html lang="en"><meta charset="utf-8"><title>{title}</title><style>body{{font:17px '
                f'system-ui;max-width:32rem;margin:18vh auto;padding:24px}}</style><h1>{title}</h1><p>{text}</p></html>')
        self.send_response(status)
        for name, value in (('Content-Type', 'text/html; charset=utf-8'), ('Cache-Control', 'no-store'),
                            ('Referrer-Policy', 'no-referrer'), ('Content-Security-Policy', "default-src 'none'; "
                             "style-src 'unsafe-inline'; frame-ancestors 'none'"), ('Content-Length', str(len(page.encode())))):
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(page.encode())

    def do_GET(self):
        waiting = self.server.waiting
        parts = urllib.parse.urlsplit(self.path)
        if (parts.path != CALLBACK_PATH or self.headers.get('Host') != f'127.0.0.1:{self.server.server_port}'
                or waiting.done.is_set()):
            return self.reply(404, 'Not found', 'Nothing is waiting here.')
        query = urllib.parse.parse_qs(parts.query, keep_blank_values=True)
        states = query.get('state', [])
        if len(states) != 1 or not hmac.compare_digest(states[0].encode(), waiting.state.encode()):
            # Another page's request must not end the sign-in.
            return self.reply(400, 'Wrong sign-in', 'Return to the browser tab where Dune City started signing in.')
        if 'error' in query:
            waiting.finish(error=query['error'][0])
            return self.reply(200, 'Not signed in', 'You can close this tab and return to Dune City.')
        codes, returned = query.get('code', []), query.get('client_id', [])
        client_id = returned[0] if len(returned) == 1 else waiting.client_id if not returned else None
        if (len(codes) != 1 or not codes[0] or client_id is None or not CLIENT_ID.match(client_id)
                or client_id == NEW_CLIENT or waiting.client_id not in (None, client_id)):
            waiting.finish(error='registration_incomplete')
            return self.reply(200, 'Not signed in', 'ChatGPT did not finish registering Dune City. Return to Dune '
                                                     'City and try again.')
        waiting.finish(code=codes[0], client_id=client_id)
        self.reply(200, 'Return to Dune City', 'Dune City is finishing signing in. You can close this tab.')


class _Waiting:
    """One sign-in's loopback listener, started before the browser opens."""

    def __init__(self, state, client_id):
        self.state, self.client_id = state, client_id
        self.done, self.result = threading.Event(), None
        self.server = http.server.HTTPServer(('127.0.0.1', 0), _Callback)
        self.server.waiting = self
        self.redirect_uri = f'http://127.0.0.1:{self.server.server_port}{CALLBACK_PATH}'
        self.thread = threading.Thread(target=self.server.serve_forever, kwargs=dict(poll_interval=0.2), daemon=True)
        self.thread.start()

    def finish(self, **result):
        if not self.done.is_set():
            self.result = result
            self.done.set()

    def wait(self, seconds):
        if not self.done.wait(seconds):
            raise SignInError(f'the ChatGPT sign-in did not finish within {seconds // 60} minutes')
        return self.result

    def close(self):
        self.server.shutdown()
        self.server.server_close()


class Account:
    """The ChatGPT sign-in of this computer's player, kept in path."""

    def __init__(self, path):
        self.path = Path(path)
        self.lock_path = self.path.with_name(f'.{self.path.name}.lock')
        self.thread_lock = threading.Lock()

    @contextlib.contextmanager
    def locked(self):
        """Hold the sign-in against this process's other threads and other processes."""
        with self.thread_lock:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            descriptor = os.open(self.lock_path, os.O_CREAT | os.O_RDWR, 0o600)
            try:
                agent_seat_platform.lock(descriptor)
                yield
            finally:
                os.close(descriptor)

    def read(self):
        try:
            data = json.loads(self.path.read_text(encoding='utf-8'))
        except FileNotFoundError:
            return dict(accounts=[])
        except ValueError as error:
            raise SignInError(f'{self.path} is not valid JSON ({error}): remove it and sign in again') from None
        if not isinstance(data, dict) or not isinstance(data.get('accounts'), list):
            raise SignInError(f'{self.path} is not a ChatGPT sign-in: remove it and sign in again')
        return data

    def write(self, data):
        """Replace the file in one step, readable only by the player from its first byte."""
        temporary = self.path.with_name(f'.{self.path.name}.{os.getpid()}.tmp')
        descriptor = os.open(temporary, os.O_CREAT | os.O_WRONLY | os.O_TRUNC | getattr(os, 'O_NOFOLLOW', 0), 0o600)
        try:
            with open(descriptor, 'w', encoding='utf-8') as handle:
                os.fchmod(handle.fileno(), 0o600)
                handle.write(json.dumps(data, indent=2) + '\n')
                handle.flush()
                os.fsync(handle.fileno())
            os.replace(temporary, self.path)
        except BaseException:
            with contextlib.suppress(OSError):
                os.unlink(temporary)
            raise

    @staticmethod
    def entry(data, client_id, create=False):
        """The saved account of a client id."""
        found = next((account for account in data['accounts']
                      if isinstance(account, dict) and account.get('client_id') == client_id), None)
        if found is None and create:
            found = dict(client_id=client_id, scopes=[])
            data['accounts'].append(found)
        return found

    def status(self):
        """registered (a sign-in to return to), signed_in, plan (may play on the plan), declined (plan use
        was refused at the last sign-in) and email."""
        data = self.read()  # Written in one step: no lock needed to read it.
        account = self.entry(data, data.get('active'))
        signed_in = bool(account and account.get('access_token') and (account.get('refresh_by') or 0) > time.time())
        return dict(registered=account is not None, signed_in=signed_in,
                    plan=signed_in and PLAN_SCOPE in account.get('scopes', ()),
                    declined=bool(account and account.get('declined')), email=account.get('email') if account else None)

    def sign_in(self, new=False, announce=None, open_browser=open_browser, seconds=SIGN_IN_SECONDS):
        """Sign in in the player's browser: dict(email, plan, welcome), welcome the first time this account
        allows plan use. new: register another ChatGPT account instead of returning to the saved one."""
        data = self.read()
        previous = None if new else self.entry(data, data.get('active'))
        endpoints = discovery()
        state, nonce, verifier = random_text(), random_text(), random_text()
        waiting = _Waiting(state, previous['client_id'] if previous else None)
        try:
            query = dict(client_id=previous['client_id'] if previous else NEW_CLIENT, response_type='code',
                         redirect_uri=waiting.redirect_uri, scope=SCOPES, resource=API_URL, state=state, nonce=nonce,
                         code_challenge_method='S256',
                         code_challenge=base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest())
                         .rstrip(b'=').decode('ascii'))
            if previous is None:
                query['agent_name_hint'] = APP_NAME
            elif previous.get('email'):
                query['login_hint'] = previous['email']
            if previous is not None and (previous.get('declined') or
                                         previous.get('access_token') and PLAN_SCOPE not in previous.get('scopes', ())):
                query['prompt'] = 'consent'  # Plan use was refused before: ask again.
            endpoint = endpoints['authorization_endpoint']
            url = endpoint + ('&' if '?' in endpoint else '?') + urllib.parse.urlencode(query, quote_via=urllib.parse.quote)
            if announce is not None:
                announce(url)
            if not open_browser(url) and announce is None:
                raise SignInError('Dune City could not open your browser; sign in from a terminal with: '
                                  'dunecity-agent login chatgpt')
            result = waiting.wait(seconds)
        finally:
            waiting.close()
        if 'error' in result:
            if result['error'] == 'access_denied':
                if previous is not None:
                    self.update(previous['client_id'], dict(declined=True))
                raise SignInError('ChatGPT sign-in was cancelled or Dune City was not allowed in the browser')
            if result['error'] == 'registration_incomplete':
                raise SignInError('ChatGPT did not finish registering Dune City: try again')
            raise SignInError(f"ChatGPT did not sign in ({result['error'][:100]})")
        client_id = result['client_id']
        if previous is None:
            # Keep the issued registration before its one-time code is spent: trying again must not register again.
            self.update(client_id, {}, activate=True)
        status, body, _ = fetch(endpoints['token_endpoint'], dict(
            grant_type='authorization_code', client_id=client_id, code=result['code'], code_verifier=verifier,
            redirect_uri=waiting.redirect_uri, resource=API_URL))
        if status != 200 or not isinstance(body, dict):
            code, message = error_code(body)
            if status >= 500 or status == 429:
                raise transient_error(f'ChatGPT could not finish signing in (HTTP {status}): try again shortly')
            raise SignInError(f"ChatGPT did not accept the sign-in ({code or f'HTTP {status}'}"
                              f"{': ' + message if message else ''}): try again")
        fields = token_fields(body)
        identity = verified_identity(body.get('id_token'), client_id, nonce)
        if previous is not None and previous.get('subject') not in (None, identity['sub']):
            raise SignInError('that is a different ChatGPT account from the one this sign-in belongs to: choose that '
                              'account, or sign in with Other account')
        plan = PLAN_SCOPE in fields['scopes']
        with self.locked():
            data = self.read()
            account = self.entry(data, client_id, create=True)
            welcome = plan and not account.get('welcomed')
            forget_tokens(account)  # A sign-in that allowed less leaves no credentials of one that allowed more.
            account.update(fields, subject=identity['sub'], declined=not plan,
                           email=identity.get('email') if isinstance(identity.get('email'), str) else account.get('email'))
            account['welcomed'] = account.get('welcomed', False) or plan
            data['active'] = client_id
            self.write(data)
        return dict(email=account.get('email'), plan=plan, welcome=welcome)

    def update(self, client_id, values, activate=False):
        with self.locked():
            data = self.read()
            self.entry(data, client_id, create=True).update(values)
            if activate:
                data['active'] = client_id
            self.write(data)

    def sign_out(self):
        """Revoke the active account's sign-in at ChatGPT and forget its tokens; True when ChatGPT confirmed it."""
        with self.locked():
            data = self.read()
            account = self.entry(data, data.get('active'))
            if account is None or not account.get('access_token'):
                raise SignInError('not signed in with ChatGPT')
            confirmed = self.revoke(account)
            forget_tokens(account)
            self.write(data)
        return confirmed

    @staticmethod
    def revoke(account):
        """Ask ChatGPT to end the refresh token's session, twice when it fails on its side."""
        with contextlib.suppress(RuntimeError):
            endpoint = discovery().get('revocation_endpoint')
            for attempt in range(2):
                if not endpoint or not account.get('refresh_token'):
                    break
                with contextlib.suppress(RuntimeError):
                    status, _, _ = fetch(endpoint, dict(token=account['refresh_token'], token_type_hint='refresh_token',
                                                        client_id=account['client_id']), timeout=10)
                    if status == 200:
                        return True
                    if status < 500:
                        break
                time.sleep(0.3)
        return False

    def access_token(self, refused=None):
        """An access token that may use the plan, renewed shortly before it ends, or when ChatGPT refused
        `refused` unless another call has renewed it since."""
        with self.locked():
            data = self.read()
            account = self.entry(data, data.get('active'))
            if account is None or not account.get('access_token'):
                raise SignInError(SIGNED_OUT)
            if PLAN_SCOPE not in account.get('scopes', ()):
                raise SignInError(PLAN_OFF)
            now, token = time.time(), account['access_token']
            if refused is not None:
                if token != refused:
                    return token
            elif account['expires_at'] - RENEW_SECONDS > now:
                return token
            elif (account.get('earliest_refresh_at') or 0) > now:
                if account['expires_at'] > now:
                    return token
                raise transient_error('ChatGPT does not renew the sign-in yet; trying again shortly')
            self.renew(data, account)
            return account['access_token']

    def renew(self, data, account):
        """Replace the account's tokens with a renewal's (under the lock)."""
        if not account.get('refresh_token'):
            forget_tokens(account)
            self.write(data)
            raise SignInError('your ChatGPT sign-in has ended: Continue with ChatGPT on the Connect Your AI screen')
        status, body, headers = fetch(discovery()['token_endpoint'], dict(
            grant_type='refresh_token', client_id=account['client_id'], refresh_token=account['refresh_token'],
            resource=API_URL))
        if status == 200 and isinstance(body, dict):
            account.update(token_fields(body, account.get('scopes', [])))
            self.write(data)  # The old refresh token is spent: keep the new one before anything else can fail.
            return
        code, message = error_code(body)
        if code in ENDED:
            forget_tokens(account)
            self.write(data)
            raise SignInError('your ChatGPT sign-in has ended: Continue with ChatGPT on the Connect Your AI screen')
        if status >= 500 or status == 429:
            raise transient_error(f'ChatGPT could not renew the sign-in (HTTP {status}); trying again',
                                  headers.get('Retry-After') if headers else None)
        if code == 'invalid_client':
            raise SignInError('ChatGPT no longer knows this sign-in: sign in with Other account on the Connect Your AI screen')
        raise SignInError(f"ChatGPT did not renew the sign-in ({code or f'HTTP {status}'}"
                          f"{': ' + message if message else ''})")


def set_read_timeout(response, seconds):
    """Bound a streamed response's next read; urllib's timeout was fixed when it connected."""
    sock = getattr(getattr(getattr(response, 'fp', None), 'raw', None), '_sock', None)
    if sock is not None:
        sock.settimeout(max(seconds, 0.05))


class PlanClient(Client):
    """Decisions on the signed-in player's ChatGPT plan, streamed from the Responses API; safe to share
    between planner threads."""
    provider, endpoint = 'ChatGPT subscription', '/responses'

    def __init__(self, account):
        super().__init__('', API_URL)
        self.account = account

    @staticmethod
    def payload(model, instructions, prompt, effort, history=None):
        body = dict(model=model, instructions=instructions, input=[*(history or ()), dict(role='user', content=prompt)],
                    store=False, stream=True)
        if effort != 'auto':
            body['reasoning'] = dict(effort=effort)
        return body

    @staticmethod
    def text(data):
        parts = [part['text'] for item in data.get('output') or [] if isinstance(item, dict) and item.get('type') == 'message'
                 for part in item.get('content') or []
                 if isinstance(part, dict) and part.get('type') == 'output_text' and isinstance(part.get('text'), str)]
        return ''.join(parts) if parts else data.get('output_text', '')

    @staticmethod
    def usage(data):
        """The receipt with the counts the harness reads: input excludes cached input."""
        usage = data.get('usage')
        if not isinstance(usage, dict):
            return None
        given, made = usage.get('input_tokens'), usage.get('output_tokens')
        if type(given) is not int or type(made) is not int:
            return None
        details = usage.get('input_tokens_details')
        cached = details.get('cached_tokens') if isinstance(details, dict) else None
        cached = cached if type(cached) is int else 0
        total = usage.get('total_tokens')
        return dict(usage, input_tokens=given - cached, output_tokens=made, cache_read_tokens=cached,
                    total_tokens=total if type(total) is int else given + made)

    def list_models(self):
        """The models of the signed-in plan, in ChatGPT's order."""
        rows = self.get('/models').get('models')
        if not isinstance(rows, list):
            raise RuntimeError('ChatGPT returned an unexpected model list')
        return [row['slug'] for row in rows if isinstance(row, dict) and row.get('visibility') == 'list'
                and isinstance(row.get('slug'), str) and row['slug'].strip()]

    def attempt(self, method, path, payload, deadline, raw_path, label, timeout):
        """One request; a refused access token is renewed once."""
        token = self.account.access_token()
        try:
            return self.send(token, method, path, payload, deadline, raw_path, label, timeout)
        except Unauthorized:
            pass
        try:
            return self.send(self.account.access_token(refused=token), method, path, payload, deadline, raw_path,
                             label, timeout)
        except Unauthorized as error:
            raise SignInError(f'ChatGPT did not accept the sign-in ({error}): Continue with ChatGPT on the Connect Your AI '
                              'screen to sign in again') from None

    def send(self, token, method, path, payload, deadline, raw_path, label, timeout):
        left = deadline - time.monotonic()
        if left <= 0:
            raise subprocess.TimeoutExpired(label, timeout)
        headers = {'authorization': 'Bearer ' + token, 'user-agent': USER_AGENT,
                   'accept': 'application/json' if payload is None else 'text/event-stream'}
        if payload is not None:
            headers['content-type'] = 'application/json'
        request = urllib.request.Request(self.base_url + path, method=method, headers=headers,
                                         data=None if payload is None else json.dumps(payload).encode())
        try:
            response = OPENER.open(request, timeout=left)
        except urllib.error.HTTPError as error:
            with error:
                try:
                    body = error.read(RESPONSE_LIMIT + 1)
                except (OSError, http.client.HTTPException):
                    body = b''
                raise self.refusal(error.code, body, error.headers) from None
        except (OSError, http.client.HTTPException) as error:
            if isinstance(getattr(error, 'reason', error), socket.timeout):
                raise subprocess.TimeoutExpired(label, timeout) from error
            raise unreachable(error) from None
        with response:
            try:
                if payload is None:
                    body = response.read(RESPONSE_LIMIT + 1)
                    data = json.loads(body) if len(body) <= RESPONSE_LIMIT else None
                    if not isinstance(data, dict):
                        raise RuntimeError('ChatGPT returned a response that is not a JSON object')
                    return data
                return self.events(response, deadline, raw_path, label, timeout)
            except socket.timeout as error:
                raise subprocess.TimeoutExpired(label, timeout) from error
            except (OSError, http.client.HTTPException) as error:
                raise transient_error(f'the ChatGPT stream broke off: {error!r}') from None
            except ValueError as error:
                raise transient_error(f'ChatGPT sent a response Dune City cannot read: {error}') from None

    def refusal(self, status, body, headers):
        """The exception for a request ChatGPT refused before answering."""
        try:
            data = json.loads(body)
        except ValueError:
            data = None
        code, message = error_code(data)
        request = headers.get('x-request-id') if headers else None
        suffix = f' (request {request})' if request and ERROR_CODE.match(request) else ''
        if code in PLAN_ERRORS:
            text, retryable = PLAN_ERRORS[code]
            if retryable:
                return transient_error(text + suffix, headers.get('Retry-After') if headers else None)
            return RuntimeError(text + suffix)
        detail = f"{code or 'refused'}{': ' + message if message else ''}"
        if status == 401:
            return Unauthorized(detail)
        if status == 429 or status >= 500:
            return transient_error(f'ChatGPT HTTP {status}: {detail}{suffix}', headers.get('Retry-After') if headers else None)
        return RuntimeError(f'ChatGPT HTTP {status}: {detail}{suffix}')

    def events(self, response, deadline, raw_path, label, timeout):
        """The completed response of a Responses API event stream; its text falls back to the streamed deltas."""
        deltas, lines, size = [], [], 0
        while True:
            left = deadline - time.monotonic()
            if left <= 0:
                raise subprocess.TimeoutExpired(label, timeout)
            set_read_timeout(response, left)
            line = response.readline(RESPONSE_LIMIT + 1)
            size += len(line)
            if size > RESPONSE_LIMIT:
                raise RuntimeError('ChatGPT response exceeds 8 MiB')
            if not line:
                raise transient_error('the ChatGPT stream ended before the answer was complete')
            line = line.decode('utf-8', errors='replace').rstrip('\r\n')
            if line.startswith('data:'):
                lines.append(line[6:] if line.startswith('data: ') else line[5:])
                continue
            if line or not lines:
                continue  # A field other than data, a comment, or a blank line without data.
            text, lines = '\n'.join(lines), []
            if text == '[DONE]':
                raise transient_error('the ChatGPT stream ended before the answer was complete')
            event = json.loads(text)
            kind = event.get('type') if isinstance(event, dict) else None
            if kind == 'response.output_text.delta' and isinstance(event.get('delta'), str):
                deltas.append(event['delta'])
            elif kind in ('response.failed', 'error'):
                code, message = error_code(event)
                if code in PLAN_ERRORS:
                    text, retryable = PLAN_ERRORS[code]
                    raise transient_error(text) if retryable else RuntimeError(text)
                raise RuntimeError(f"ChatGPT failed the answer ({code or 'no code'}{': ' + message if message else ''})")
            elif kind == 'response.incomplete':
                details = (event.get('response') or {}).get('incomplete_details') or {}
                raise RuntimeError(f"ChatGPT stopped before the answer was complete ({details.get('reason') or 'no reason given'})")
            elif kind == 'response.completed':
                completed = event.get('response') if isinstance(event.get('response'), dict) else {}
                if not self.text(completed):
                    completed['output_text'] = ''.join(deltas)
                if raw_path is not None:
                    Path(raw_path).write_text(json.dumps(completed))
                return completed
