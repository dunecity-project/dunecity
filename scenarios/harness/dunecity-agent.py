#!/usr/bin/env python3
"""Language-model players for Dune City, set up here or in the game (Options, General, AI Models).

Every AI model added here is an entry in the game's AI player lists. When a game starts with one,
the game runs this script's play command for that house: the model plans the house's buildings,
production and research in real time while QuantBot moves its army.

  dunecity-agent providers                     where a model can come from, and the saved keys
  dunecity-agent models PROVIDER               the models a provider offers
  dunecity-agent add --provider P --model M    ask the model one test question, then add it
  dunecity-agent list                          the models the game offers
  dunecity-agent test [ID ...]                 ask each for one trivial decision again
  dunecity-agent remove ID                     remove one
  dunecity-agent key PROVIDER                  save or replace a provider's API key, or --remove it

A model comes from a hosted API on your API key (Anthropic, OpenAI, Google Gemini, OpenRouter, xAI,
Groq, DeepSeek, Mistral), from Ollama, LM Studio or another OpenAI-compatible server, or from Claude
Code, Codex or OMP where installed, on the account they are signed in to. A key is read from standard
input (--api-key-stdin; typed without echo at a terminal), never from the command line.

The models are in "Dune City Agents.ini" in the game's user directory and the API keys in "Dune City
Agent Keys.json" beside it, readable only by you. The game's AI Models screen updates the game's lists
at once; after a change made here, restart a running game.
"""
import sys

sys.dont_write_bytecode = True  # Shipped inside a signed application: never write bytecode beside it.
if sys.version_info < (3, 9):
    sys.exit('dunecity-agent needs Python 3.9 or newer')

import argparse
import configparser
import contextlib
from dataclasses import dataclass
import getpass
import importlib.util
import json
import math
import os
from pathlib import Path
import pwd
import re
import shlex
import shutil
import signal
import socket
import subprocess
import tempfile
import traceback
import urllib.parse

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from agent_seat import AttachedGame, GameClosed  # noqa: E402  (after the harness path is set)


@dataclass(frozen=True)
class Provider:
    """Where a model comes from. kind: api (a hosted API on your key), local (a model server on this
    computer), server (any OpenAI-compatible server), program (a model CLI on its own sign-in) or command
    (a decision command, for scripts). protocol: how a decision is asked, through the anthropic or openai
    API or, for the others, agent-seat-loop's engine of that name."""
    id: str
    name: str
    kind: str
    protocol: str
    base_url: str = ''
    key_variable: str = ''
    key_page: str = ''
    models: tuple = ()  # A program's model names; the others list theirs.
    key_check: str = '/models'  # A GET that fails on a key the provider refuses.


PROVIDERS = {provider.id: provider for provider in (
    Provider('anthropic', 'Anthropic', 'api', 'anthropic', 'https://api.anthropic.com/v1', 'ANTHROPIC_API_KEY',
             'https://console.anthropic.com/settings/keys'),
    Provider('openai', 'OpenAI', 'api', 'openai', 'https://api.openai.com/v1', 'OPENAI_API_KEY',
             'https://platform.openai.com/api-keys'),
    Provider('gemini', 'Google Gemini', 'api', 'openai', 'https://generativelanguage.googleapis.com/v1beta/openai',
             'GEMINI_API_KEY', 'https://aistudio.google.com/apikey'),
    Provider('openrouter', 'OpenRouter', 'api', 'openai', 'https://openrouter.ai/api/v1', 'OPENROUTER_API_KEY',
             'https://openrouter.ai/settings/keys', key_check='/key'),  # Its model list is public.
    Provider('xai', 'xAI (Grok)', 'api', 'openai', 'https://api.x.ai/v1', 'XAI_API_KEY', 'https://console.x.ai'),
    Provider('groq', 'Groq', 'api', 'openai', 'https://api.groq.com/openai/v1', 'GROQ_API_KEY',
             'https://console.groq.com/keys'),
    Provider('deepseek', 'DeepSeek', 'api', 'openai', 'https://api.deepseek.com/v1', 'DEEPSEEK_API_KEY',
             'https://platform.deepseek.com/api_keys'),
    Provider('mistral', 'Mistral', 'api', 'openai', 'https://api.mistral.ai/v1', 'MISTRAL_API_KEY',
             'https://console.mistral.ai/api-keys'),
    Provider('ollama', 'Ollama', 'local', 'openai', 'http://localhost:11434/v1'),
    Provider('lmstudio', 'LM Studio', 'local', 'openai', 'http://localhost:1234/v1'),
    Provider('server', 'Other OpenAI-compatible server', 'server', 'openai'),
    Provider('claude', 'Claude Code', 'program', 'claude', models=('haiku', 'sonnet', 'opus')),
    Provider('codex', 'Codex', 'program', 'codex'),
    Provider('omp', 'OMP', 'program', 'omp'),
    Provider('command', 'Decision command', 'command', 'command'),
)}
API_KINDS = ('api', 'local', 'server')  # Asked through agent_seat_api; programs and commands run as processes.
# Model list entries that cannot hold a chat: embeddings, speech, images, moderation and the like.
NOT_CHAT = re.compile(r'embed|rerank|moderation|whisper|transcri|tts|speech|audio|realtime|-live|dall-e|image|imagen|'
                      r'veo|sora|lyria|aqa|ocr|guard|search|computer-use|davinci|babbage', re.I)
CONFIG_NAME = 'Dune City Agents.ini'
KEYS_NAME = 'Dune City Agent Keys.json'
PROFILE_ID = re.compile(r'[A-Za-z0-9._-]{1,40}\Z')
EFFORTS = ('auto', 'low', 'medium', 'high')
MODES = ('timebox', 'relay')
RESERVED_LABELS = ('quantbot', 'smartbot', 'ai player', 'campaign ai')  # The game's own AI entries.
PROFILE_KEYS = ('label', 'provider', 'model', 'effort', 'mode', 'think_seconds', 'poll_seconds', 'base_url', 'command')
EXTRA_PATH = ('~/.local/bin', '/opt/homebrew/bin', '/usr/local/bin', '/usr/bin', '/bin', '/usr/sbin', '/sbin')
KEPT_GAMES = 20  # Result directories kept in agent-games, the current game's among them.
THINK_SECONDS = 60
TEST_SECONDS = 60
TEST_GAME = 'dunecity-agent-test'
HEADER = ("; Dune City AI models: every [Agent ID] section is an entry in the game's AI player lists.",
          "; Written by the game's AI Models screen (Options) and by dunecity-agent.",
          f'; API keys are in "{KEYS_NAME}" beside this file, never here.')


class Problem(Exception):
    """Something the user has to fix; printed without a traceback."""


def user_directory():
    """The game's user directory, found the way the game finds it."""
    override = os.environ.get('DUNECITY_USERDIR')
    if override:
        if not override.startswith('/'):
            raise Problem('DUNECITY_USERDIR must be an absolute path')
        return Path(override)
    home = pwd.getpwuid(os.getuid()).pw_dir
    if sys.platform == 'darwin':
        return Path(home, 'Library', 'Application Support', 'Dune City')
    xdg = os.environ.get('XDG_CONFIG_HOME')
    return Path(home, '.config', 'DuneCity') if xdg is None else Path(xdg + '/DuneCity')


def ini_value(raw):
    """A value as the game's INI parser reads it; None where the game sees a syntax error."""
    text = raw.split('\n', 1)[0].strip(' \t')  # An indented next line is a separate line to the game.
    if text.startswith('"'):
        end = text.find('"', 1)
        rest = text[end + 1:].lstrip(' \t') if end > 0 else None
        return text[1:end] if rest is not None and (not rest or rest[0] in ';#') else None
    for index, char in enumerate(text):
        if char in ';#':
            text = text[:index].rstrip(' \t')
            break
    if not text or any(char in '"[]=' or (char < ' ' and char != '\t') for char in text):
        return None
    return text


def ini_text(value):
    """value written so the game reads it back unchanged: quoted where it must be."""
    value = str(value)
    if any(char in value for char in '"\r\n\0'):
        raise Problem(f'{value!r}: a value cannot hold a double quote or a line break')
    if not value or value != value.strip(' \t') or any(char in ';#[]=' or char < ' ' for char in value):
        return f'"{value}"'
    return value


def number_text(value):
    return str(value) if isinstance(value, int) else f'{value:g}'


def write_atomically(path, text, mode):
    """Replace path with text in one step; the file has mode from its first byte."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f'.{path.name}.{os.getpid()}.tmp')
    fd = os.open(temporary, os.O_CREAT | os.O_WRONLY | os.O_TRUNC | getattr(os, 'O_NOFOLLOW', 0), mode)
    try:
        with open(fd, 'w', encoding='utf-8', errors='surrogateescape') as handle:
            os.fchmod(handle.fileno(), mode)  # A leftover temporary file would keep its own mode.
            handle.write(text)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temporary, path)
    except BaseException:
        with contextlib.suppress(OSError):
            os.unlink(temporary)
        raise


class Keys:
    """Dune City Agent Keys.json: API keys by provider, and by URL for other OpenAI-compatible servers. Only
    this script reads the file, and no message quotes it."""
    def __init__(self, path):
        self.path = Path(path)
        self.providers, self.servers = {}, {}
        try:
            data = json.loads(self.path.read_text(encoding='utf-8'))
        except FileNotFoundError:
            return
        except ValueError as error:
            raise Problem(f'{self.path} is not valid JSON ({error}); fix or remove it') from None
        if not isinstance(data, dict):
            raise Problem(f'{self.path} is not a JSON object; fix or remove it')
        for name, table in (('providers', self.providers), ('servers', self.servers)):
            entries = data.get(name)
            for owner, entry in entries.items() if isinstance(entries, dict) else ():
                if isinstance(entry, dict) and isinstance(entry.get('api_key'), str) and entry['api_key']:
                    table[owner] = entry['api_key']

    def status(self, provider):
        """Where an API provider's key comes from: stored, environment or none."""
        if self.providers.get(provider.id):
            return 'stored'
        return 'environment' if provider.key_variable and os.environ.get(provider.key_variable) else 'none'

    def lookup(self, provider, base_url=None):
        """A provider's API key: an API provider's saved key, else its usual environment variable; the saved
        key of the server at base_url."""
        if provider.kind == 'server':
            return self.servers.get(base_url)
        if provider.kind != 'api':
            return None
        return self.providers.get(provider.id) or os.environ.get(provider.key_variable) or None

    def find(self, settings):
        """A model's API key."""
        return self.lookup(PROVIDERS[settings['provider']], settings['base_url'])

    def save(self):
        data = {name: {owner: dict(api_key=key) for owner, key in sorted(table.items())}
                for name, table in (('providers', self.providers), ('servers', self.servers))}
        write_atomically(self.path, json.dumps(data, indent=2) + '\n', 0o600)


def default_effort(provider):
    """auto asks an API for nothing beyond the model's own defaults; a program thinks briefly."""
    return 'auto' if provider is not None and provider.kind in API_KINDS else 'low'


def check(settings):
    """What keeps settings from being a model the game lists and this script can play."""
    problems = []
    if not PROFILE_ID.match(settings['id']):
        problems.append('the id must be 1..40 letters, digits, dots, dashes or underscores')
    label = settings.get('label')
    if not label:
        problems.append('the name (label) is missing')
    elif len(label) > 32 or label != label.strip() or '"' in label or any(not ' ' <= char <= '~' for char in label):
        problems.append('the name must be 1..32 printable ASCII characters, without double quotes or outer spaces')
    elif label.lower() in RESERVED_LABELS:
        problems.append(f"{label} is the name of one of the game's own AIs")
    provider = PROVIDERS.get(settings.get('provider'))
    if provider is None:
        problems.append(f"the provider must be one of {', '.join(PROVIDERS)}")
    if settings.get('effort') not in EFFORTS:
        problems.append(f"effort must be one of {', '.join(EFFORTS)}")
    if settings.get('mode') not in MODES:
        problems.append(f"mode must be one of {', '.join(MODES)}")
    think, poll = settings.get('think_seconds'), settings.get('poll_seconds')
    if think is not None and not 5 <= think <= 300:
        problems.append('think_seconds must be 5..300')
    if poll is not None and not 0.2 <= poll <= 10:
        problems.append('poll_seconds must be 0.2..10')
    base_url, command = settings.get('base_url'), settings.get('command')
    if base_url is not None:
        if provider is not None and provider.kind not in API_KINDS:
            problems.append(f'{provider.name} takes no base_url')
        elif not re.match(r'https?://[^\s/]+', base_url):
            problems.append('base_url must be an http:// or https:// URL')
    elif provider is not None and provider.kind == 'server':
        problems.append("a server needs its URL (base_url)")
    if provider is not None and provider.kind == 'command':
        try:
            if not shlex.split(command or ''):
                problems.append('the command provider needs a command')
        except ValueError as error:
            problems.append(f'the command cannot be split into words: {error}')
    elif command is not None:
        problems.append('a command belongs to the command provider')
    if provider is not None and provider.kind in API_KINDS and not settings.get('model'):
        problems.append(f'{provider.name} needs a model')
    for key in ('model', 'base_url', 'command'):
        if any(char in (settings.get(key) or '') for char in '"\r\n\0'):
            problems.append(f'{key} cannot hold a double quote or a line break')
    return problems


def read_profile(pid, values):
    """(settings, problems): a model's section as this script plays it; problems keep it from playing."""
    problems = []

    def text(key, default=None):
        if key not in values:
            return default
        value = ini_value(values[key])
        if value is None:
            problems.append(f'the game cannot read {key} (quote the value, or remove the line)')
            return default
        return value

    provider = text('provider')
    settings = dict(id=pid, label=text('label'), provider=provider, model=text('model', ''),
                    effort=text('effort', default_effort(PROVIDERS.get(provider))), mode=text('mode', 'timebox'),
                    think_seconds=None, poll_seconds=None, base_url=text('base_url'), command=text('command'))
    try:
        settings['think_seconds'] = int(text('think_seconds', str(THINK_SECONDS)))
    except ValueError:
        problems.append('think_seconds must be a whole number of seconds')
    try:
        settings['poll_seconds'] = float(text('poll_seconds', '1.0'))
        if not math.isfinite(settings['poll_seconds']):
            raise ValueError
    except ValueError:
        settings['poll_seconds'] = None
        problems.append('poll_seconds must be a number of seconds')
    return settings, problems + check(settings)


class Profiles:
    """Dune City Agents.ini, read the way the game reads it: keys and section names in any case, and
    values cut at an unquoted ; or #. save() rewrites the whole file with [General] first and the other
    sections in their order, keeping keys this script does not know; comments are not kept."""
    def __init__(self, path):
        self.path = Path(path)
        self.keys_path = self.path.with_name(KEYS_NAME)
        self.sections = []  # [name, {key: raw value}] in file order
        try:
            text = self.path.read_text(encoding='utf-8', errors='surrogateescape')
        except FileNotFoundError:
            return
        parser = configparser.ConfigParser(interpolation=None, comment_prefixes=('#', ';'), inline_comment_prefixes=None,
                                           strict=True, delimiters=('=',), empty_lines_in_values=False,
                                           default_section='\0')
        try:
            parser.read_string(text, source=str(self.path))
        except configparser.Error as error:
            raise Problem(f'{self.path} is not an INI file this script can read: {error}') from None
        self.sections = [[name, dict(parser.items(name, raw=True))] for name in parser.sections()]

    def find(self, name):
        return next((section for section in self.sections if section[0].lower() == name.lower()), None)

    def setting(self, key):
        """A [General] value as the game reads it, or None."""
        section = self.find('General')
        return ini_value(section[1][key]) if section is not None and key in section[1] else None

    def values(self, pid):
        return next((values for name, values in self.sections if name[:6].lower() == 'agent ' and name[6:] == pid), None)

    def taken_id(self, pid):
        return any(name[:6].lower() == 'agent ' and name[6:].lower() == pid.lower() for name, _ in self.sections)

    def read_all(self):
        """Every model in file order with its problems; a name repeated later in the file is one."""
        rows, owners = [], {}
        for name, values in self.sections:
            if name[:6].lower() != 'agent ':
                continue
            settings, problems = read_profile(name[6:], values)
            label = (settings['label'] or '').lower()
            if label in owners:
                problems.append(f"model {owners[label]} has the same name; the game shows only the first")
            elif label:
                owners[label] = settings['id']
            rows.append((settings, problems))
        return rows

    def label_owner(self, label, pid):
        """The other model that has label, if any (names are compared without case)."""
        return next((settings['id'] for settings, _ in self.read_all()
                     if settings['id'] != pid and (settings['label'] or '').lower() == label.lower()), None)

    def put(self, settings):
        """Add the model, or replace its known keys and keep the others."""
        values = {}
        for key in PROFILE_KEYS:
            value = settings.get(key)
            if value is not None and value != '':
                values[key] = number_text(value) if isinstance(value, (int, float)) else ini_text(value)
        current = self.values(settings['id'])
        if current is None:
            self.sections.append([f"Agent {settings['id']}", values])
        else:
            unknown = {key: value for key, value in current.items() if key not in PROFILE_KEYS}
            current.clear()
            current.update(values)
            current.update(unknown)

    def remove(self, pid):
        self.sections = [section for section in self.sections
                         if not (section[0][:6].lower() == 'agent ' and section[0][6:] == pid)]

    def save(self):
        general = self.find('General')
        lines = list(HEADER)
        for name, values in ([general] if general else []) + [section for section in self.sections if section is not general]:
            lines += ['', f'[{name}]']
            lines += [f"{key} = {value}".rstrip(' ').replace('\n', '\n    ') for key, value in values.items()]
        write_atomically(self.path, '\n'.join(lines) + '\n', 0o644)


def usable(profiles, keys):
    """Every model in file order with what keeps it from playing, a missing API key included."""
    rows = []
    for settings, problems in profiles.read_all():
        provider = PROVIDERS.get(settings['provider'])
        if not problems and provider.kind == 'api' and not keys.find(settings):
            problems = [f'no {provider.name} API key saved']
        rows.append((settings, problems))
    return rows


def summary(settings):
    """One line about a model, never its key."""
    provider = PROVIDERS.get(settings['provider'])
    if provider is None:
        return f"unknown provider {settings['provider'] or '(none)'}"
    if provider.kind == 'command':
        return f"command {settings['command']}"
    parts = [provider.name, settings['model'] or 'its default model']
    if settings['base_url'] and settings['base_url'] != provider.base_url:
        parts.append(settings['base_url'])
    return ', '.join(parts)


def agent_json(settings, problems):
    provider = PROVIDERS.get(settings['provider'])
    return dict(id=settings['id'], label=settings['label'] or '', provider=settings['provider'] or '',
                provider_name=provider.name if provider else settings['provider'] or '', model=settings['model'],
                base_url=settings['base_url'], summary=summary(settings), problems=problems)


def program_path(provider):
    return shutil.which(provider.protocol) if provider.kind == 'program' else None


def hint(provider, keys, found):
    """One line about using a provider, for the game's AI Models screen."""
    if provider.kind == 'api':
        status = keys.status(provider)
        if status == 'stored':
            return f'Your {provider.name} key is saved; type a new one to replace it.'
        if status == 'environment':
            return f'Uses {provider.key_variable} from the environment; type a key to save one for the game.'
        return f'Needs an API key from {provider.name}' + (
            ': Get key opens the page that makes one.' if provider.key_page else '.')
    if provider.kind == 'local':
        return f'Runs models on this computer: start {provider.name}, then list its models.'
    if provider.kind == 'server':
        return 'Any server with an OpenAI-compatible API: its URL (often ending in /v1), and a key if it needs one.'
    if provider.kind == 'program':
        return f'Uses {found}, on the account it is signed in to.' if found else f'{provider.name} is not installed.'
    return 'A command that reads the game state on standard input and writes the decision (for scripts).'


def provider_json(provider, keys):
    found = program_path(provider)
    base_url = provider.base_url if provider.kind in ('api', 'local') else '' if provider.kind == 'server' else None
    return dict(id=provider.id, name=provider.name, kind=provider.kind, needs_key=provider.kind == 'api',
                key=keys.status(provider) if provider.kind == 'api' else 'none', key_page=provider.key_page or None,
                base_url=base_url, available=provider.kind != 'program' or found is not None, program=found,
                hint=hint(provider, keys, found), models=list(provider.models))


def report(options, data, text):
    """A command's result: one JSON object with --json (the game reads it), else text."""
    print(json.dumps(data) if options.json else text, flush=True)


def search_path(given):
    """PATH for the agent and its model programs: as given, else this PATH and the usual places."""
    if given is not None:
        parts = given.split(os.pathsep)
    else:
        parts = os.environ.get('PATH', '').split(os.pathsep) + [os.path.expanduser(part) for part in EXTRA_PATH]
        parts = [part for part in parts if os.path.isabs(part) and os.path.isdir(part)]
    return os.pathsep.join(dict.fromkeys(part for part in parts if part))


def read_secret():
    """An API key from standard input: typed without echo at a terminal, else its first line."""
    key = getpass.getpass('API key: ') if sys.stdin.isatty() else sys.stdin.readline()
    key = key.strip()
    if not key:
        raise Problem('no API key on standard input')
    if any(not '!' <= char <= '~' for char in key):
        raise Problem('an API key is printable ASCII without spaces')
    return key


def given_key(options):
    """The API key a command was given: on standard input, or in a named environment variable."""
    variable = getattr(options, 'api_key_env', None)
    if variable:
        key = os.environ.get(variable, '').strip()
        if not key:
            raise Problem(f'{variable} is not set')
        return key
    return read_secret() if getattr(options, 'api_key_stdin', False) else None


def server_url(text):
    """A server URL the way models keep it: no outer spaces, no closing slash."""
    return (text or '').strip().rstrip('/') or None


def listening(provider, url):
    """Fail at once when nothing listens at a self-hosted server: the API client would retry for 20 s."""
    try:
        parts = urllib.parse.urlsplit(url)
        address = (parts.hostname, parts.port or (443 if parts.scheme == 'https' else 80))
    except ValueError:
        address = None
    if address is None or not address[0] or parts.scheme not in ('http', 'https'):
        raise Problem(f'{url} is not an http:// or https:// URL')
    try:
        socket.create_connection(address, timeout=3).close()
    except OSError as error:
        running = f'; is {provider.name} running?' if provider.kind == 'local' else ''
        raise Problem(f'nothing answers at {url} ({error.strerror or error}){running}') from None


def api_client(provider, key, base_url=None):
    """The client of an API, local or server provider."""
    from agent_seat_api import make_client
    url = base_url or provider.base_url
    if not url:
        raise Problem(f'{provider.name} needs its URL')
    if provider.kind == 'api' and not key:
        raise Problem(f'{provider.name} needs an API key')
    if provider.kind in ('local', 'server'):
        listening(provider, url)
    try:
        client = make_client(provider.protocol, key, url)
    except (RuntimeError, ValueError) as error:
        raise Problem(str(error)) from None
    if provider.kind != 'server':
        client.provider = provider.name  # Messages name the provider rather than its host.
    return client


def asking(provider, call):
    """call(), with an API failure as a Problem the player can read."""
    try:
        return call()
    except subprocess.TimeoutExpired:
        raise Problem(f'{provider.name} did not answer in time') from None
    except (RuntimeError, ValueError, OSError) as error:
        raise Problem(str(error)) from None


def chat_models(ids):
    """The model ids that can chat, without the models/ prefix of Gemini's list."""
    ids = (model[7:] if model.startswith('models/') else model for model in ids)
    return list(dict.fromkeys(model for model in ids if model and not NOT_CHAT.search(model)))


def default_label(provider, model):
    """The name a model gets unless given one; the game's AI Models screen proposes the same."""
    if provider.kind == 'program':
        name = f'{provider.name} {model}' if model else provider.name
    else:
        name = model.rstrip('/').rsplit('/', 1)[-1] if model else provider.name
    name = ''.join(char for char in name if ' ' <= char <= '~' and char != '"')
    return name[:32].strip() or provider.id


def unique_label(profiles, label):
    """label, else label 2, label 3 ...: the first that no model and none of the game's own AIs has."""
    taken = {(settings['label'] or '').lower() for settings, _ in profiles.read_all()} | set(RESERVED_LABELS)
    candidate, number = label, 1
    while candidate.lower() in taken:
        number += 1
        candidate = f'{label[:29].rstrip()} {number}'
    return candidate


def unique_id(profiles, label):
    """An id made from the name, numbered when a model has it."""
    base = re.sub(r'[^a-z0-9._-]+', '-', label.lower()).strip('-.')[:36] or 'model'
    candidate, number = base, 1
    while profiles.taken_id(candidate):
        number += 1
        candidate = f'{base}-{number}'
    return candidate


def list_providers(options):
    keys = Keys(Path(options.config).with_name(KEYS_NAME))
    rows = [provider_json(provider, keys) for provider in PROVIDERS.values()]
    lines = []
    for row in rows:
        if row['kind'] == 'api':
            state = dict(stored='key saved', environment=f"key in {PROVIDERS[row['id']].key_variable}",
                         none=f"needs an API key ({row['key_page']})")[row['key']]
        elif row['kind'] == 'program':
            state = row['program'] or 'not installed'
        elif row['kind'] == 'command':
            state = 'a decision command, for scripts'
        else:
            state = row['base_url'] or 'any URL (--base-url)'
        lines.append(f"{row['id']:<11} {row['name']:<31} {state}")
    report(options, dict(providers=rows), '\n'.join(lines))
    return 0


def list_profiles(options):
    profiles = Profiles(options.config)
    keys = Keys(profiles.keys_path)
    rows = usable(profiles, keys)
    data = dict(config=str(profiles.path), agents=[agent_json(*row) for row in rows],
                providers=[provider_json(provider, keys) for provider in PROVIDERS.values()])
    lines = [str(profiles.path),
             f"  python = {profiles.setting('python') or '(empty: /usr/bin/python3)'}",
             f"  path = {profiles.setting('path') or '(empty: the PATH the game has, and the usual places)'}"]
    if not rows:
        lines.append('No AI models yet: add one in the game (Options, General, AI Models) or with dunecity-agent add.')
    for settings, problems in rows:
        lines.append(f"{settings['id']}: {settings['label'] or '(no name)'}: {summary(settings)}; effort "
                     f"{settings['effort']}, {settings['mode']} {settings['think_seconds']} s")
        lines += [f'  problem: {problem}' for problem in problems]
    report(options, data, '\n'.join(lines))
    return 0


def list_models(options):
    provider = PROVIDERS[options.provider]
    if provider.kind in API_KINDS:
        base_url = server_url(options.base_url)
        key = given_key(options) or Keys(Path(options.config).with_name(KEYS_NAME)).lookup(provider, base_url)
        client = api_client(provider, key, base_url)
        names = chat_models(asking(provider, client.list_models))
    else:
        names = list(provider.models)
    report(options, dict(models=names), '\n'.join(names) or f'{provider.name} takes its own default model')
    return 0


def add(options):
    provider = PROVIDERS[options.provider]
    profiles = Profiles(options.config)
    keys = Keys(profiles.keys_path)
    model = options.model.strip()
    label = options.label.strip() if options.label else unique_label(profiles, default_label(provider, model))
    pid = options.id or unique_id(profiles, label)
    replacing = profiles.values(pid) is not None
    if replacing and not options.replace:
        raise Problem(f'there is a model {pid} already; --replace overwrites it')
    base_url = server_url(options.base_url)
    settings = dict(id=pid, label=label, provider=provider.id, model=model,
                    effort=options.effort or default_effort(provider), mode=options.mode,
                    think_seconds=options.think_seconds, poll_seconds=options.poll_seconds,
                    base_url=None if base_url == provider.base_url else base_url, command=options.command)
    owner = profiles.label_owner(label, pid)
    problems = check(settings) + ([f'model {owner} is already called {label}: choose another name'] if owner else [])
    if problems:
        raise Problem('; '.join(problems))
    given = given_key(options)
    if given and provider.kind not in ('api', 'server'):
        raise Problem(f'{provider.name} takes no API key')
    key = given or keys.lookup(provider, base_url)
    if provider.kind == 'api' and not key:
        raise Problem(f'{provider.name} needs an API key: --api-key-stdin, or set {provider.key_variable}')
    detail = 'not tested'
    if not options.no_test:
        if not options.json:
            print(f'Asking {label} ({summary(settings)}) one test question ...', flush=True)
        passed, detail = test_profile(load_live().loop, settings, key)
        if not passed:
            raise Problem(f'{label} did not answer the test question, so it was not added: {detail}')
    if given:
        if provider.kind == 'server':
            keys.servers[base_url] = given
        else:
            keys.providers[provider.id] = given
        keys.save()
    profiles.put(settings)
    profiles.save()
    rows = usable(profiles, keys)
    added = next(agent_json(*row) for row in rows if row[0]['id'] == pid)
    report(options, dict(agent=added, detail=detail, agents=[agent_json(*row) for row in rows]),
           f"{'Replaced' if replacing else 'Added'} {label} ({pid}): {summary(settings)}; {detail}.\n"
           f'It is in {profiles.path}; restart Dune City if it is running.')
    return 0


def remove(options):
    profiles = Profiles(options.config)
    keys = Keys(profiles.keys_path)
    values = profiles.values(options.id)
    if values is None:
        raise Problem(f'there is no model {options.id} in {profiles.path}')
    settings, _ = read_profile(options.id, values)
    profiles.remove(options.id)
    profiles.save()
    server = settings['base_url'] if settings['provider'] == 'server' else None
    if server in keys.servers and not any(other['provider'] == 'server' and other['base_url'] == server
                                          for other, _ in profiles.read_all()):
        del keys.servers[server]  # A server's key goes with the last model on it.
        keys.save()
    report(options, dict(removed=options.id, agents=[agent_json(*row) for row in usable(profiles, keys)]),
           f'Removed {options.id} from {profiles.path}; restart Dune City if it is running.')
    return 0


def key(options):
    provider = PROVIDERS[options.provider]
    keys = Keys(Path(options.config).with_name(KEYS_NAME))
    if options.remove:
        if keys.providers.pop(provider.id, None) is None:
            raise Problem(f'no {provider.name} key is saved')
        keys.save()
        report(options, dict(provider=provider.id, key=keys.status(provider)), f'Removed the {provider.name} key.')
        return 0
    secret = given_key(options)
    if secret is None:
        raise Problem('give the key on standard input (--api-key-stdin) or in a variable (--api-key-env)')
    client = api_client(provider, secret)
    asking(provider, lambda: client.get(provider.key_check))  # A key the provider refuses is not saved.
    keys.providers[provider.id] = secret
    keys.save()
    report(options, dict(provider=provider.id, key='stored'), f'Saved the {provider.name} key in {keys.path}.')
    return 0


def load_live():
    """agent-seat-live.py: the real-time seat (its file name cannot be imported)."""
    spec = importlib.util.spec_from_file_location('agent_seat_live', HERE / 'agent-seat-live.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def test_state(instructions):
    """The smallest state a decision command reads: nothing to build and nothing to pay with."""
    return dict(game_id=TEST_GAME, turn_id=0, cycle=0, seconds=0, done=False, outcome='running',
                economy=dict(credits=0), buildings=[], builders=[], units=[], research=dict(target=None, next_cost=0),
                match=dict(hosted=True, deadline_seconds=None, remaining_seconds=None, opponents=[], allies=[],
                           objective='A connection check, not a game.'),
                management_report='', decision_context=dict(instructions=instructions))


def test_profile(loop, settings, key):
    """(passed, detail): one trivial decision, asked the way a game asks."""
    provider = PROVIDERS[settings['provider']]
    expected = dict(game_id=TEST_GAME, turn_id=0, orders=[])
    system = ('This is a connection check for a Dune City AI model, not a game. Reply with exactly this JSON '
              'object and nothing else, no Markdown: ' + json.dumps(expected, separators=(',', ':')))
    prompt = 'Reply with the JSON object now.'
    with tempfile.TemporaryDirectory(prefix='dunecity-agent-test-') as directory:
        directory = Path(directory)
        try:
            if provider.kind in API_KINDS:
                client = api_client(provider, key, settings['base_url'])
                text, usage, model, latency = client.complete(settings['model'], system, prompt, TEST_SECONDS,
                                                              directory / 'reply.json', TEST_GAME, settings['effort'])
                reply = loop.parse_decision(text, usage, model)
            else:
                call = argparse.Namespace(command=settings['command'], engine=provider.protocol,
                                          model=settings['model'] or None, effort=settings['effort'])
                command, stdin, kind = loop.engine_command(call, system, prompt, directory,
                                                           lambda: json.dumps(test_state(system)))
                raw, latency = loop.run_cli(command, stdin, directory / 'reply.json', directory / 'reply.stderr',
                                            TEST_SECONDS, kind)
                reply, usage, model = loop.decode_reply(raw, kind)
        except Problem as error:
            return False, str(error)
        except subprocess.TimeoutExpired:
            return False, f'no reply within {TEST_SECONDS} s'
        except FileNotFoundError as error:
            return False, f'{error.filename} is not installed on the path the game uses'
        except (ValueError, RuntimeError, OSError) as error:
            stderr = directory / 'reply.stderr'
            # An error with a cause already says why (a CLI's own message, bad JSON); a bare exit status gets stderr.
            tail = stderr.read_text(errors='replace').strip()[-300:] if stderr.exists() and error.__cause__ is None else ''
            detail = str(error).replace(f'; see {stderr}', '')
            return False, detail + (f" ({' '.join(tail.split())})" if tail else '')
    if reply.get('game_id') != TEST_GAME or reply.get('turn_id') != 0 or not isinstance(reply.get('orders'), list):
        return False, 'it replied, but not with the requested JSON: ' + json.dumps(reply)[:200]
    return True, f"answered in {latency:.1f} s, model {model or 'not reported'}"


def test(options):
    profiles = Profiles(options.config)
    keys = Keys(profiles.keys_path)
    rows = {settings['id']: (settings, problems) for settings, problems in usable(profiles, keys)}
    ids = options.ids or list(rows)
    if not ids:
        raise Problem(f'no AI models in {profiles.path} yet: add one in the game (Options, General, AI Models) or '
                      'with dunecity-agent add')
    loop, results = None, []
    for pid in ids:
        settings, problems = rows.get(pid, (None, [f'there is no model {pid}']))
        if problems:
            passed, detail = False, '; '.join(problems)
        else:
            if not options.json:
                print(f"{pid}: asking {settings['label']} ({summary(settings)}) ...", flush=True)
            loop = loop or load_live().loop
            passed, detail = test_profile(loop, settings, keys.find(settings))
        results.append(dict(id=pid, label=settings['label'] if settings else pid, ok=passed, detail=detail))
        if not options.json:
            print(f"{'ok' if passed else 'FAILED'} {pid}: {detail}", flush=True)
    if options.json:
        print(json.dumps(dict(results=results)), flush=True)
    return 0 if all(result['ok'] for result in results) else 1


def prune(results):
    """Keep the newest KEPT_GAMES result directories in agent-games, this game's among them."""
    parent = results.parent
    if parent.name != 'agent-games':
        return
    others = []
    with os.scandir(parent) as entries:
        for entry in entries:
            if entry.name != results.name and entry.is_dir(follow_symlinks=False):
                others.append((entry.stat(follow_symlinks=False).st_mtime, entry.name, entry.path))
    others.sort(reverse=True)
    for _, _, path in others[KEPT_GAMES - 1:]:
        shutil.rmtree(path, ignore_errors=True)


def play(options):
    """The game ran this for one house of a game a player started: play it until the game ends or goes
    away. Startup problems go to standard error (the game's bridge.log) and exit 1."""
    results = Path(options.results).resolve()
    try:
        results.mkdir(parents=True, exist_ok=True)
        prune(results)
        profiles = Profiles(options.config)
        values = profiles.values(options.profile)
        if values is None:
            raise Problem(f'no model {options.profile} in {profiles.path}')
        settings, problems = read_profile(options.profile, values)
        if problems:
            raise Problem(f"model {options.profile}: {'; '.join(problems)}")
        provider = PROVIDERS[settings['provider']]
        client = None
        if provider.kind in API_KINDS:
            client = api_client(provider, Keys(profiles.keys_path).find(settings), settings['base_url'])
        live = load_live()
        game = AttachedGame(options.read_fd, options.write_fd, options.game_id, results)
    except GameClosed as error:
        print(f'dunecity-agent: {error} before play began', file=sys.stderr)
        return 0
    except (Problem, ValueError, RuntimeError, OSError) as error:
        print(f'dunecity-agent: cannot play: {error}', file=sys.stderr)
        return 1
    args = live.build_parser().parse_args(['--results', str(results)])
    args.engine, args.model, args.effort = provider.protocol, settings['model'] or None, settings['effort']
    args.command = settings['command'] if provider.kind == 'command' else None
    args.mode, args.think_seconds, args.poll_seconds = settings['mode'], settings['think_seconds'], settings['poll_seconds']
    args.strategy, args.api_client = 'standing', client
    args.house, args.profile, args.label = options.house, settings['id'], settings['label']
    print(f"{settings['label']} ({settings['id']}: {summary(settings)}) plays {options.house} in game "
          f'{options.game_id}', flush=True)
    try:
        final = live.play_hosted(args, game)
    except GameClosed as error:  # The game went away before play began.
        print(f'Stopping: {error}.', flush=True)
        return 0
    except Exception:
        traceback.print_exc()
        signal.signal(signal.SIGTERM, signal.SIG_DFL)  # The game may stop this process while it hands back.
        for request in (lambda: game.announce('stopped after an internal error; QuantBot plays on'), game.end_game):
            with contextlib.suppress(Exception):
                request()  # The house goes back to QuantBot now rather than when this process ends.
        return 1
    card = final['scorecard']
    print(json.dumps(dict(result=final['result'], outcome=final['outcome'], seconds=final['seconds'],
                          execution_status=final['execution_status'], decisions=card['decisions'],
                          timeouts=card['timeouts'], errors=card['errors'], score=str(results / 'score.json')),
                     separators=(',', ':')), flush=True)
    return 0


def parser():
    top = argparse.ArgumentParser(prog='dunecity-agent', description=__doc__,
                                  formatter_class=argparse.RawDescriptionHelpFormatter)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument('--config', type=Path, help=f"the model file (default: {CONFIG_NAME} in the game's user directory)")
    common.add_argument('--json', action='store_true', help='print one JSON object, a failure as {"error": ...}')
    commands = top.add_subparsers(dest='action', metavar='COMMAND', required=True)
    commands.add_parser('providers', parents=[common], help='where a model can come from, and the saved keys'
                        ).set_defaults(run=list_providers)
    commands.add_parser('list', parents=[common], help='the models the game offers').set_defaults(run=list_profiles)
    item = commands.add_parser('models', parents=[common], help='the models a provider offers')
    item.add_argument('provider', choices=PROVIDERS, metavar='PROVIDER', help=', '.join(PROVIDERS))
    item.add_argument('--base-url', help="local and server providers: the server's URL")
    keys = item.add_mutually_exclusive_group()
    keys.add_argument('--api-key-stdin', action='store_true', help='use the key on standard input, not the saved one')
    keys.add_argument('--api-key-env', metavar='VARIABLE', help='use the key in this environment variable')
    item.set_defaults(run=list_models)
    item = commands.add_parser('add', parents=[common], help='ask a model one test question, then add it to the game')
    item.add_argument('--provider', required=True, choices=PROVIDERS, metavar='PROVIDER', help=', '.join(PROVIDERS))
    item.add_argument('--model', default='', help="the provider's model id (a program: optional, else its default)")
    item.add_argument('--label', help="its name in the game's AI lists, 1..32 characters (default: from the model)")
    item.add_argument('--id', help='letters, digits, dots, dashes or underscores (default: from the name)')
    item.add_argument('--base-url', help="local and server providers: the server's URL, e.g. http://localhost:11434/v1")
    item.add_argument('--command', help="the command provider: a decision command reading the state on standard "
                                        "input and writing the decision JSON; '{model}' expands")
    keys = item.add_mutually_exclusive_group()
    keys.add_argument('--api-key-stdin', action='store_true', help='save the API key read from standard input')
    keys.add_argument('--api-key-env', metavar='VARIABLE', help='save the API key held in this environment variable')
    item.add_argument('--effort', choices=EFFORTS, help='reasoning effort (default: auto for APIs, low for programs)')
    item.add_argument('--mode', choices=MODES, default='timebox',
                      help='timebox: one decision at a time; relay: up to four overlapping planners')
    item.add_argument('--think-seconds', type=int, default=THINK_SECONDS, help='timebox: the cap on each model call (5..300)')
    item.add_argument('--poll-seconds', type=float, help='seconds between standing-plan checks (0.2..10, default 1)')
    item.add_argument('--replace', action='store_true', help='overwrite the model with this id')
    item.add_argument('--no-test', action='store_true', help='add it without the test question')
    item.set_defaults(run=add)
    item = commands.add_parser('test', parents=[common], help='one trivial decision from each model (or the ones named)')
    item.add_argument('ids', nargs='*', metavar='ID')
    item.set_defaults(run=test)
    item = commands.add_parser('remove', parents=[common], help='remove one model (and a server model\'s key)')
    item.add_argument('id')
    item.set_defaults(run=remove)
    item = commands.add_parser('key', parents=[common], help="save, replace or remove an API provider's key")
    item.add_argument('provider', choices=[pid for pid, provider in PROVIDERS.items() if provider.kind == 'api'],
                      metavar='PROVIDER')
    keys = item.add_mutually_exclusive_group()
    keys.add_argument('--api-key-stdin', action='store_true', help='the key on standard input (checked before it is saved)')
    keys.add_argument('--api-key-env', metavar='VARIABLE', help='the key in this environment variable')
    keys.add_argument('--remove', action='store_true', help='forget the saved key')
    item.set_defaults(run=key)
    item = commands.add_parser('play', parents=[common], help='(run by the game) play one house of a running game')
    item.add_argument('--profile', required=True)
    item.add_argument('--house', required=True)
    item.add_argument('--game-id', required=True)
    item.add_argument('--results', required=True, type=Path)
    item.add_argument('--read-fd', type=int, required=True)
    item.add_argument('--write-fd', type=int, required=True)
    item.set_defaults(run=play)
    return top


def main():
    options = parser().parse_args()
    try:
        if options.config is None:
            options.config = user_directory() / CONFIG_NAME
        # Model programs are found on the game's [General] path or, unset, on this PATH and in the usual
        # places: a game started from the Finder has only the system's.
        os.environ['PATH'] = search_path(Profiles(options.config).setting('path'))
        code = options.run(options)
    except Problem as error:
        if options.json:
            print(json.dumps(dict(error=str(error))), flush=True)
        else:
            print(f'dunecity-agent: {error}', file=sys.stderr)
        code = 1
    if options.run is play:
        # A direct API call still running cannot be stopped, and its worker thread would hold up a normal exit.
        sys.stdout.flush()
        sys.stderr.flush()
        os._exit(code)
    return code


if __name__ == '__main__':
    sys.exit(main())
