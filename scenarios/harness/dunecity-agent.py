#!/usr/bin/env python3
"""Language-model players for Dune City, set up here or in the game (main menu, Connect Your AI).

Every AI model added here is an entry in the game's AI player lists. When a game starts with one,
the game runs this script's play command for that house: the model plans the house's buildings,
production and research in real time while QuantBot moves its army. After a game it writes short notes for its
next one: agent-notes/ID.txt in the game's user directory, plain text you may read, change or delete.

  dunecity-agent providers                     where a model can come from, the saved keys and sign-ins
  dunecity-agent login PROVIDER                sign in to your Claude, ChatGPT or Antigravity plan, in your browser
  dunecity-agent logout chatgpt                sign out of ChatGPT
  dunecity-agent models PROVIDER               the models a provider offers
  dunecity-agent add --provider P --model M    ask the model one test question, then add it
  dunecity-agent list                          the models the game offers
  dunecity-agent test [ID ...]                 ask each for one trivial decision again
  dunecity-agent bench                         benchmark an AI and put the result on the leaderboard
  dunecity-agent feedback                      read what the AIs said about the game's interface
  dunecity-agent remove ID                     remove one
  dunecity-agent key PROVIDER                  save or replace a provider's API key, or --remove it

A model plays on your Claude subscription through Claude Code, which keeps its own sign-in (login claude
runs it), on your ChatGPT subscription once signed in here (login chatgpt), or on your Google plan through
Antigravity (login antigravity). It can also use a hosted
API on your API key (Anthropic, OpenAI, Google Gemini, OpenRouter, xAI, Groq, DeepSeek, Mistral), Ollama,
LM Studio or another OpenAI-compatible server, or Codex or OMP where installed, on the account they are
signed in to. A key is read from standard input (--api-key-stdin; typed without echo at a terminal),
never from the command line.

The models are in "Dune City Agents.ini" in the game's user directory. The API keys in "Dune City Agent
Keys.json" and the ChatGPT sign-in in "Dune City ChatGPT Sign-in.json" beside it are readable only by
you. The game's Connect Your AI screen updates the game's lists at once; after a change made here, restart a
running game.

The guide, for players and the AI assistants that help them: https://dunelegacy.com/ai-models.html
(plain text: https://dunelegacy.com/ai-models.md; installed as README.md beside this command).
"""
import sys

sys.dont_write_bytecode = True  # Shipped inside a signed application: never write bytecode beside it.
if sys.version_info < (3, 9):
    sys.exit('dunecity-agent needs Python 3.9 or newer')

import argparse
import configparser
import contextlib
from dataclasses import dataclass
import functools
import getpass
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import tempfile
import time
import traceback
import urllib.error
import urllib.parse
import urllib.request

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from agent_seat import GameClosed, HostedGame  # noqa: E402  (after the harness path is set)
import agent_seat_platform  # noqa: E402


@dataclass(frozen=True)
class Provider:
    """Where a model comes from. kind: subscription (a Claude or ChatGPT plan, signed in to), api (a hosted
    API on your key), local (a model server on this computer), server (any OpenAI-compatible server),
    program (a model CLI on its own sign-in) or command (a decision command, for scripts). protocol: how a
    decision is asked, through the anthropic, openai or chatgpt API or, for the others, agent-seat-loop's
    engine of that name."""
    id: str
    name: str
    kind: str
    protocol: str
    base_url: str = ''
    key_variable: str = ''
    key_page: str = ''
    models: tuple = ()  # The model names of a provider that lists none.
    key_check: str = '/models'  # A GET that fails on a key the provider refuses.
    stem: str = ''  # A model's suggested name: this and the model, for a provider with short model names.

    @property
    def direct(self):
        """Asked through an API client in this process, which lists the provider's models."""
        return self.protocol in ('anthropic', 'openai', 'chatgpt')

    @property
    def lists_models(self):
        """Whether the provider can list its available models."""
        return self.direct or self.protocol == 'antigravity'


PROVIDERS = {provider.id: provider for provider in (
    Provider('claude', 'Claude subscription', 'subscription', 'claude', models=('haiku', 'sonnet', 'opus'),
             stem='Claude'),  # Through Claude Code, the one way its terms allow a plan's use.
    Provider('chatgpt', 'ChatGPT subscription', 'subscription', 'chatgpt'),
    Provider('antigravity', 'Google Antigravity', 'subscription', 'antigravity'),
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
    Provider('codex', 'Codex', 'program', 'codex', stem='Codex'),
    Provider('omp', 'OMP', 'program', 'omp', stem='OMP'),
    Provider('command', 'Decision command', 'command', 'command'),
)}
API_KINDS = ('api', 'local', 'server')  # Reached at a base URL; their effort is the model's own unless set.
# Model list entries that cannot hold a chat: embeddings, speech, images, moderation and the like.
NOT_CHAT = re.compile(r'embed|rerank|moderation|whisper|transcri|tts|speech|audio|realtime|-live|dall-e|image|imagen|'
                      r'veo|sora|lyria|aqa|ocr|guard|search|computer-use|davinci|babbage', re.I)
CONFIG_NAME = 'Dune City Agents.ini'
KEYS_NAME = 'Dune City Agent Keys.json'
PROFILE_ID = re.compile(r'[A-Za-z0-9._-]{1,40}\Z')
EFFORTS = ('auto', 'low', 'medium', 'high')
RESERVED_LABELS = ('quantbot', 'smartbot', 'ai player', 'campaign ai')  # The game's own AI entries.
PROFILE_KEYS = ('label', 'provider', 'model', 'effort', 'think_seconds', 'base_url', 'command')
# Where model programs install themselves (Claude Code, Antigravity, npm, Homebrew): a game started from the
# Finder or the Start menu may not have them on its PATH.
EXTRA_PATH = (('~/.local/bin', '~/.local/share/antigravity/bin', '~/AppData/Local/Programs/Antigravity/bin',
               '~/AppData/Roaming/npm', '~/AppData/Local/Programs/Ollama') if os.name == 'nt' else
              ('~/.local/bin', '~/.local/share/antigravity/bin', '/opt/homebrew/bin', '/usr/local/bin',
               '/usr/bin', '/bin', '/usr/sbin', '/sbin'))
CLI_BINARIES = {'claude': 'claude', 'codex': 'codex', 'omp': 'omp', 'antigravity': 'agy'}
KEPT_GAMES = 20  # Result directories kept in agent-games, the current game's among them.
THINK_SECONDS = 120
TEST_SECONDS = 60
TEST_GAME = 'dunecity-agent-test'
SIGN_IN_SECONDS = 300  # A browser sign-in's limit.
BENCH_NOTICE = ('This uses your plan or API credit. Stop with Ctrl-C; the same command continues after the last '
                'finished game.')
BENCH_STOPPED = 'Dune Bench cancelled; existing evidence is retained. Repeat the same command to resume.'
BENCH_CHANGED = 'The game, the model or the benchmark changed: starting over'
BENCH_WINDOW_CLOSED = 3  # The runner's exit code when the person watching closed the game window.
BENCH_BOARD = 'https://dunelegacy.com/dune-bench.html#player-runs'
BENCH_SUBMIT = 'https://dunelegacy.com/metaserver/dune-bench.php'
CLAUDE_CODE_PAGE = 'https://code.claude.com/docs/en/quickstart'
ANTIGRAVITY_PAGE = 'https://antigravity.google/docs/getting-started'
HEADER = ("; Dune City AI models: every [Agent ID] section is an entry in the game's AI player lists.",
          "; Written by the game's Connect Your AI screen and by dunecity-agent.",
          f'; API keys are in "{KEYS_NAME}" beside this file, never here.')


class Problem(Exception):
    """Something the user has to fix; printed without a traceback."""


def portable_directory():
    """UserData beside the game when portable.txt is there (fnkdatPortableDir in src/misc/fnkdat.cpp), or None."""
    if os.name == 'nt':
        game = HERE.parent
    elif sys.platform == 'darwin':
        game = next((folder.parent for folder in HERE.parents if folder.suffix == '.app'), None)
    elif os.environ.get('APPIMAGE'):
        game = Path(os.environ['APPIMAGE']).parent
    else:
        game = HERE.parents[2] / 'bin'  # <prefix>/share/DuneCity/agent and <prefix>/bin/dunecity
    for name in ('portable.txt', 'portable.txt.txt'):
        if game and (game / name).exists():
            # "import" is a request for the game's next start (src/misc/PortableMode.cpp).
            requested = (game / name).read_text(errors='replace').split()[:1] == ['import']
            return None if requested else game / 'UserData'
    return None


def user_directory():
    """The game's user directory, found the way the game finds it."""
    override = os.environ.get('DUNECITY_USERDIR')
    if override:
        if not os.path.isabs(override):
            raise Problem('DUNECITY_USERDIR must be an absolute path')
        return Path(override)
    portable = portable_directory()
    if portable:
        return portable
    if os.name == 'nt':
        if not os.environ.get('APPDATA'):
            raise Problem('APPDATA is not set: the game keeps its files in %APPDATA%\\dunecity')
        return Path(os.environ['APPDATA'], 'dunecity')
    import pwd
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
    """auto asks an API (or Antigravity, whose model ids include effort) for nothing beyond the model's own
    defaults; other programs think briefly."""
    return 'auto' if provider is not None and (provider.kind in API_KINDS or provider.id == 'antigravity') else 'low'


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
    think = settings.get('think_seconds')
    if think is not None and not 5 <= think <= 300:
        problems.append('think_seconds must be 5..300')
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
            if not agent_seat_platform.split(command or ''):
                problems.append('the command provider needs a command')
        except ValueError as error:
            problems.append(f'the command cannot be split into words: {error}')
    elif command is not None:
        problems.append('a command belongs to the command provider')
    if provider is not None and provider.direct and not settings.get('model'):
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
                    effort=text('effort', default_effort(PROVIDERS.get(provider))), think_seconds=None,
                    base_url=text('base_url'), command=text('command'))
    try:
        settings['think_seconds'] = int(text('think_seconds', str(THINK_SECONDS)))
    except ValueError:
        problems.append('think_seconds must be a whole number of seconds')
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

    def set(self, key, value):
        section = self.find('General')
        if section is None:
            section = ['General', {}]
            self.sections.insert(0, section)
        section[1][key] = ini_text(value)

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
    """Every model in file order with what keeps it from playing, a missing API key or sign-in included."""
    rows = []
    for settings, problems in profiles.read_all():
        provider = PROVIDERS.get(settings['provider'])
        if not problems and provider.kind == 'api' and not keys.find(settings):
            problems = [f'no {provider.name} API key saved']
        elif not problems and provider.kind == 'subscription':
            state = sign_in_state(provider, profiles.path.parent)
            problems = [] if state['ready'] else [state['problem']]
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
    """Where the model CLI a provider runs is installed, or None."""
    binary = CLI_BINARIES.get(provider.protocol)
    return shutil.which(binary) if binary else None


def hint(provider, keys, found):
    """One line about using a provider, for the game's Connect Your AI screen."""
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


@functools.lru_cache(maxsize=None)
def claude_status():
    """Claude Code's own report of its sign-in (claude auth status --json): loggedIn and, signed in to
    claude.ai, email; None when it cannot say. Claude Code keeps its credentials to itself."""
    try:
        done = subprocess.run(agent_seat_platform.command(['claude', 'auth', 'status', '--json']),
                              stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return None
    try:
        status = json.loads(done.stdout)  # Signed out, it exits with status 1 and the same report.
    except ValueError:
        return None
    return status if isinstance(status, dict) and isinstance(status.get('loggedIn'), bool) else None


@functools.lru_cache(maxsize=None)
def agy_status():
    """Antigravity's own report of its sign-in (agy login --status): loggedIn and email, or None when it
    cannot say. Antigravity keeps its credentials to itself."""
    try:
        done = subprocess.run(agent_seat_platform.command(['agy', 'login', '--status']),
                              stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        return None
    if done.returncode == 0:
        match = re.search(r'Signed in as\s+([^\s(]+)', (done.stdout or '').strip())
        return dict(loggedIn=True, email=match.group(1) if match else None)
    return dict(loggedIn=False, email=None)


def agy_models():
    """The model ids Antigravity reports (`agy models`, first column of each non-empty line)."""
    done = subprocess.run(agent_seat_platform.command(['agy', 'models']),
                          stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=30)
    if done.returncode != 0:
        said = ' '.join(((done.stderr or '').strip() or done.stdout or '').split())[-200:]
        raise RuntimeError(said or f'agy models exited with status {done.returncode}')
    names = []
    for line in done.stdout.splitlines():
        parts = line.strip().split()
        if parts:
            names.append(parts[0])
    return list(dict.fromkeys(names))


def sign_in_state(provider, directory):
    """A subscription's sign-in, the ChatGPT one kept in directory: ready (a model may play on it), problem
    (else why not), hint, and the buttons that change it, each running a command of this script or opening
    a page."""
    def sign_in(label, *extra):
        return dict(label=label, run=['login', provider.id, *extra], progress=(
            f'Finish signing in to {provider.name.split()[0]} in your browser (up to {SIGN_IN_SECONDS // 60} minutes)...'))

    if provider.id == 'claude':
        if program_path(provider) is None:
            return dict(ready=False, problem='Claude Code is not installed: Get Claude Code on the Connect Your AI screen',
                        hint='Plays on your Claude plan through Claude Code, which is not installed: Get Claude Code '
                             'shows how.', buttons=[dict(label='Get Claude Code', url=CLAUDE_CODE_PAGE)])
        status = claude_status()
        if status is None or not status['loggedIn']:
            # A report Claude Code could not give keeps no model from playing.
            return dict(ready=status is None, problem='Claude Code is not signed in. Choose Claude subscription and click Sign in.',
                        hint="Plays on your Claude plan through Claude Code: Sign in opens Claude's sign-in in your "
                             'browser.', buttons=[sign_in('Sign in')])
        email = status.get('email') if isinstance(status.get('email'), str) else None
        # A local account can outlive its session. Always offer Claude Code's browser login.
        return dict(ready=True, problem=None, buttons=[sign_in('Sign in again')],
                    hint=f'Claude Code account: {email}' if email else 'Using your Claude Code account.')
    if provider.id == 'antigravity':
        if program_path(provider) is None:
            return dict(ready=False, problem='Antigravity is not installed: Get Antigravity on the Connect Your AI screen',
                        hint='Plays on your Google plan through Antigravity, which is not installed: Get Antigravity '
                             'shows how.', buttons=[dict(label='Get Antigravity', url=ANTIGRAVITY_PAGE)])
        status = agy_status()
        if status is None or not status['loggedIn']:
            return dict(ready=status is None, problem='Antigravity is not signed in: Sign in on the Connect Your AI screen',
                        hint="Plays on your Google plan through Antigravity: Sign in opens Google's sign-in in your "
                             'browser.', buttons=[sign_in('Sign in')])
        email = status.get('email') if isinstance(status.get('email'), str) else None
        return dict(ready=True, problem=None, buttons=[], hint=f'Plays through Antigravity, signed in as {email}.' if email
                    else 'Plays through Antigravity, on the account it is signed in to.')
    from agent_seat_chatgpt import Account, FILE_NAME, PLAN_OFF, SIGNED_OUT, USAGE_URL
    try:
        status = Account(Path(directory) / FILE_NAME).status()
    except RuntimeError as error:
        return dict(ready=False, problem=str(error), hint=f'{str(error)[:1].upper()}{str(error)[1:]}.', buttons=[])
    email, carry_on, other = status['email'], sign_in('Continue with ChatGPT'), sign_in('Other account', '--new-account')
    sign_out = dict(label='Sign out', run=['logout', provider.id], progress='Signing out of ChatGPT...')
    if status['plan']:
        return dict(ready=True, problem=None, hint=f'Using ChatGPT plan as {email}.' if email else 'Using ChatGPT plan.',
                    buttons=[sign_out, dict(label='Manage usage', url=USAGE_URL)])
    if status['signed_in']:
        return dict(ready=False, problem=PLAN_OFF, buttons=[carry_on, sign_out],
                    hint=f"Signed in{' as ' + email if email else ''}, but Dune City may not use your ChatGPT plan: "
                         'Continue with ChatGPT allows it.')
    if status['declined']:
        return dict(ready=False, problem=PLAN_OFF, buttons=[carry_on, other],
                    hint=f"Dune City was not allowed to use your ChatGPT plan{' (' + email + ')' if email else ''}: "
                         'Continue with ChatGPT allows it; Other account adds another.')
    if status['registered']:
        return dict(ready=False, problem=SIGNED_OUT, buttons=[carry_on, other],
                    hint=f"Signed out of ChatGPT{' (' + email + ')' if email else ''}. Continue with ChatGPT signs in "
                         'again; Other account adds another.')
    return dict(ready=False, problem=SIGNED_OUT, buttons=[carry_on],
                hint='Plays on your ChatGPT plan: Continue with ChatGPT signs in, in your browser.')


def provider_json(provider, keys):
    found = program_path(provider)
    base_url = provider.base_url if provider.kind in ('api', 'local') else '' if provider.kind == 'server' else None
    state = sign_in_state(provider, keys.path.parent) if provider.kind == 'subscription' else None
    data = dict(id=provider.id, name=provider.name, kind=provider.kind, needs_key=provider.kind == 'api',
                key=keys.status(provider) if provider.kind == 'api' else 'none', key_page=provider.key_page or None,
                base_url=base_url, available=provider.kind != 'program' or found is not None, program=found,
                hint=state['hint'] if state else hint(provider, keys, found), models=list(provider.models),
                lists_models=provider.lists_models, stem=provider.stem or None)
    if state:
        data['account'] = dict(ready=state['ready'], buttons=state['buttons'])
    return data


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


def api_client(provider, key, base_url=None, directory=None):
    """The client of a provider asked directly: an API, local or server provider's, or the ChatGPT plan's
    signed in to beside the model file in directory."""
    if provider.protocol == 'chatgpt':
        state = sign_in_state(provider, directory)
        if not state['ready']:
            raise Problem(state['problem'])
        from agent_seat_chatgpt import Account, FILE_NAME, PlanClient
        return PlanClient(Account(Path(directory) / FILE_NAME))
    from agent_seat_api import make_client
    url = base_url or provider.base_url
    if not url:
        raise Problem(f'{provider.name} needs its URL')
    if provider.kind == 'api' and not key:
        raise Problem(f'{provider.name} needs an API key')
    if provider.kind in ('local', 'server'):
        listening(provider, url)
    try:
        client = make_client(provider.protocol, key, url, provider_id=provider.id)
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
    """The name a model gets unless given one; the game's Connect Your AI screen proposes the same."""
    if provider.stem:
        name = f'{provider.stem} {model}' if model else provider.stem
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
        elif row['kind'] == 'subscription':
            state = row['hint']
        elif row['kind'] == 'program':
            state = row['program'] or 'not installed'
        elif row['kind'] == 'command':
            state = 'a decision command, for scripts'
        else:
            state = row['base_url'] or 'any URL (--base-url)'
        lines.append(f"{row['id']:<11} {row['name']:<31} {state}")
    report(options, dict(providers=rows), '\n'.join(lines))
    return 0


def listing(profiles, keys, rows=None):
    """What the list command answers: the model file, its models and every provider."""
    rows = usable(profiles, keys) if rows is None else rows
    return dict(config=str(profiles.path), agents=[agent_json(*row) for row in rows],
                providers=[provider_json(provider, keys) for provider in PROVIDERS.values()])


def list_profiles(options):
    profiles = Profiles(options.config)
    keys = Keys(profiles.keys_path)
    rows = usable(profiles, keys)
    data = listing(profiles, keys, rows)
    lines = [str(profiles.path),
             f"  python = {profiles.setting('python') or '(empty: the Python shipped with the game on Windows, else /usr/bin/python3)'}",
             f"  path = {profiles.setting('path') or '(empty: the PATH the game has, and the usual places)'}"]
    if not rows:
        lines.append('No AI models yet: add one in the game (main menu, Connect Your AI) or with dunecity-agent add.')
    for settings, problems in rows:
        lines.append(f"{settings['id']}: {settings['label'] or '(no name)'}: {summary(settings)}; effort "
                     f"{settings['effort']}, {settings['think_seconds']} s to answer")
        lines += [f'  problem: {problem}' for problem in problems]
    report(options, data, '\n'.join(lines))
    return 0


def list_models(options):
    provider = PROVIDERS[options.provider]
    if provider.direct:
        base_url = server_url(options.base_url)
        key = given_key(options) or Keys(Path(options.config).with_name(KEYS_NAME)).lookup(provider, base_url)
        client = api_client(provider, key, base_url, Path(options.config).parent)
        names = asking(provider, client.list_models)
        if provider.kind in API_KINDS:
            names = chat_models(names)  # A subscription lists only models it plays.
    elif provider.protocol == 'antigravity':
        state = sign_in_state(provider, Path(options.config).parent)
        if not state['ready']:
            raise Problem(state['problem'])
        names = asking(provider, agy_models)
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
                    effort=options.effort or default_effort(provider), think_seconds=options.think_seconds,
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
    if provider.kind == 'subscription':
        state = sign_in_state(provider, profiles.path.parent)
        if not state['ready']:
            raise Problem(state['problem'])
    detail = 'not tested'
    if not options.no_test:
        if not options.json:
            print(f'Asking {label} ({summary(settings)}) one test question ...', flush=True)
        passed, detail, _ = test_profile(load_loop(), settings, key, profiles.path.parent)
        if not passed:
            raise Problem(f'{label} did not answer the test question, so it was not added: {detail}')
        # The question takes up to minutes: read both files again, so a model added meanwhile stays.
        profiles, keys = Profiles(options.config), Keys(profiles.keys_path)
        if not options.id:
            settings['id'] = pid = unique_id(profiles, label)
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
    notes = notes_file(profiles.path.parent, options.id)
    for path in (notes, notes.with_name(f'.{notes.name}.lock')):
        with contextlib.suppress(OSError):
            path.unlink()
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


def signed(options, detail, welcome=None):
    """A sign-in command's answer: the list command's, with what happened and, the first time a plan may be
    used, a welcome to show."""
    claude_status.cache_clear()
    agy_status.cache_clear()
    profiles = Profiles(options.config)
    report(options, dict(listing(profiles, Keys(profiles.keys_path)), detail=detail, welcome=welcome),
           detail + (f'\n\n{welcome}' if welcome else ''))
    return 0


def login(options):
    """Sign in to a subscription in the player's browser: ChatGPT here; Claude with Claude Code's own sign-in
    and Antigravity with its own, which keep their credentials to themselves."""
    provider = PROVIDERS[options.provider]
    if provider.id == 'chatgpt':
        from agent_seat_chatgpt import Account, FILE_NAME, WELCOME
        announce = None if options.json else lambda url: print(
            f'Opening the ChatGPT sign-in in your browser. If it does not open, visit:\n{url}', flush=True)
        try:
            result = Account(Path(options.config).with_name(FILE_NAME)).sign_in(
                new=options.new_account, announce=announce, seconds=SIGN_IN_SECONDS)
        except RuntimeError as error:
            raise Problem(str(error)) from None
        email = result['email'] or 'your ChatGPT account'
        return signed(options, f'Using ChatGPT plan as {email}.' if result['plan'] else
                      f'Signed in as {email}, without allowing Dune City to use your ChatGPT plan: Continue with '
                      'ChatGPT allows it.', WELCOME if result['welcome'] else None)
    if provider.id == 'antigravity':
        if options.new_account:
            raise Problem('--new-account is for ChatGPT; Antigravity changes accounts after agy logout')
        if program_path(provider) is None:
            raise Problem(f'Antigravity is not installed: {ANTIGRAVITY_PAGE} shows how')
        try:
            done = subprocess.run(agent_seat_platform.command(['agy', 'login']),
                                  stdin=subprocess.DEVNULL if options.json else None,
                                  capture_output=options.json, text=True, timeout=SIGN_IN_SECONDS)
        except subprocess.TimeoutExpired:
            raise Problem(f'the Google sign-in did not finish within {SIGN_IN_SECONDS // 60} minutes') from None
        except OSError as error:
            raise Problem(f'Antigravity did not start: {error}') from None
        agy_status.cache_clear()
        status = agy_status()
        if done.returncode != 0 or (status is not None and not status['loggedIn']):
            said = re.sub(r'\S+://\S+', ' ', (done.stderr or '').strip() or done.stdout or '')
            said = ' '.join(said.split())[-200:]
            raise Problem('Antigravity did not sign in' + (f': {said}' if said else f' (exit status {done.returncode})'))
        email = (status or {}).get('email')
        return signed(options, f'Antigravity is signed in as {email}.' if isinstance(email, str) and email
                      else 'Antigravity is signed in.')
    if options.new_account:
        raise Problem('--new-account is for ChatGPT; Claude Code changes accounts after claude auth logout')
    if program_path(provider) is None:
        raise Problem(f'Claude Code is not installed: {CLAUDE_CODE_PAGE} shows how')
    try:
        # At a terminal, Claude Code's own prompts show and a code can be pasted; the game reads JSON only.
        done = subprocess.run(agent_seat_platform.command(['claude', 'auth', 'login', '--claudeai']),
                              stdin=subprocess.DEVNULL if options.json else None,
                              capture_output=options.json, text=True, timeout=SIGN_IN_SECONDS)
    except subprocess.TimeoutExpired:
        raise Problem(f'the Claude sign-in did not finish within {SIGN_IN_SECONDS // 60} minutes') from None
    except OSError as error:
        raise Problem(f'Claude Code did not start: {error}') from None
    claude_status.cache_clear()
    status = claude_status()
    if done.returncode != 0 or (status is not None and not status['loggedIn']):
        said = re.sub(r'\S+://\S+|Paste code here if prompted >', ' ', (done.stderr or '').strip() or done.stdout or '')
        said = ' '.join(said.split())[-200:]
        raise Problem('Claude Code did not sign in' + (f': {said}' if said else f' (exit status {done.returncode})'))
    email = (status or {}).get('email')
    return signed(options, f'Claude Code is signed in as {email}.' if isinstance(email, str) and email
                  else 'Claude Code is signed in.')


def logout(options):
    """Sign out of ChatGPT, at ChatGPT too when it answers."""
    from agent_seat_chatgpt import Account, FILE_NAME
    try:
        confirmed = Account(Path(options.config).with_name(FILE_NAME)).sign_out()
    except RuntimeError as error:
        raise Problem(str(error)) from None
    return signed(options, 'Signed out of ChatGPT.' if confirmed else
                  'Signed out of ChatGPT on this computer; ChatGPT did not confirm it ended the sign-in.')


def load_loop():
    """agent-seat-loop.py, which plays every game with a model (its file name cannot be imported)."""
    spec = importlib.util.spec_from_file_location('agent_seat_loop', HERE / 'agent-seat-loop.py')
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


def test_profile(loop, settings, key, home):
    """(passed, detail, reported model): one trivial decision, asked the way a game asks; home is the model file's directory."""
    provider = PROVIDERS[settings['provider']]
    expected = dict(game_id=TEST_GAME, turn_id=0, orders=[])
    system = ('This is a connection check for a Dune City AI model, not a game. Reply with exactly this JSON '
              'object and nothing else, no Markdown: ' + json.dumps(expected, separators=(',', ':')))
    prompt = 'Reply with the JSON object now.'
    with tempfile.TemporaryDirectory(prefix='dunecity-agent-test-') as directory:
        directory = Path(directory)
        try:
            if provider.direct:
                client = api_client(provider, key, settings['base_url'], home)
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
            return False, str(error), None
        except subprocess.TimeoutExpired:
            return False, f'no reply within {TEST_SECONDS} s', None
        except FileNotFoundError as error:
            return False, f'{error.filename} is not installed on the path the game uses', None
        except (ValueError, RuntimeError, OSError) as error:
            stderr = directory / 'reply.stderr'
            # An error with a cause already says why (a CLI's own message, bad JSON); a bare exit status gets stderr.
            tail = stderr.read_text(errors='replace').strip()[-300:] if stderr.exists() and error.__cause__ is None else ''
            detail = str(error).replace(f'; see {stderr}', '')
            return False, detail + (f" ({' '.join(tail.split())})" if tail else ''), None
    if reply.get('game_id') != TEST_GAME or reply.get('turn_id') != 0 or not isinstance(reply.get('orders'), list):
        return False, 'it replied, but not with the requested JSON: ' + json.dumps(reply)[:200], None
    return True, f"answered in {latency:.1f} s, model {model or 'not reported'}", model


def test(options):
    profiles = Profiles(options.config)
    keys = Keys(profiles.keys_path)
    rows = {settings['id']: (settings, problems) for settings, problems in usable(profiles, keys)}
    ids = options.ids or list(rows)
    if not ids:
        raise Problem(f'no AI models in {profiles.path} yet: add one in the game (main menu, Connect Your AI) or '
                      'with dunecity-agent add')
    loop, results = None, []
    for pid in ids:
        settings, problems = rows.get(pid, (None, [f'there is no model {pid}']))
        if problems:
            passed, detail = False, '; '.join(problems)
        else:
            if not options.json:
                print(f"{pid}: asking {settings['label']} ({summary(settings)}) ...", flush=True)
            loop = loop or load_loop()
            passed, detail, _ = test_profile(loop, settings, keys.find(settings), profiles.path.parent)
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


def notes_file(directory, pid):
    """What a model remembers from the normal games it has played."""
    return directory / 'agent-notes' / f'{pid}.txt'


def keep_feedback(directory, settings, final, results, started):
    """What the model said about the interface in a normal game, apart from the results: of those only the newest stay."""
    with contextlib.suppress(OSError, ValueError):
        said = [json.loads(line) for line in (results / 'feedback.jsonl').read_text(encoding='utf-8').splitlines()]
        setup = final['run']
        report = dict(suite=None, version=setup['version'], cell='normal game', map=setup['map'],
                      model=settings['model'] or settings['label'], effort=setup['effort'],
                      reported_models=[setup['reported_model']] if setup.get('reported_model') else [],
                      engine=settings['provider'], live=True, started_at=started, outcome=final['result'], feedback=said)
        write_atomically(directory / 'agent-feedback' / f'{results.name}.json', json.dumps(report) + '\n', 0o644)


def play(options):
    """The game ran this for one house of a game a player started: play it until the game ends or goes
    away. Startup problems go to standard error (the game's bridge.log) and exit 1."""
    results, started = Path(options.results).resolve(), time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())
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
        if provider.direct:
            client = api_client(provider, Keys(profiles.keys_path).find(settings), settings['base_url'],
                                profiles.path.parent)
        loop = load_loop()
        token = os.environ.pop('DUNECITY_AGENT_TOKEN', '')  # Model programs this starts need not see it.
        if not token:
            raise Problem('DUNECITY_AGENT_TOKEN is not set: only the game runs play')
        game = HostedGame(options.port, token, options.game_id, results)
    except GameClosed as error:
        print(f'dunecity-agent: {error} before play began', file=sys.stderr)
        return 0
    except (Problem, ValueError, RuntimeError, OSError) as error:
        print(f'dunecity-agent: cannot play: {error}', file=sys.stderr)
        return 1
    args = loop.build_parser().parse_args(['--results', str(results)])
    args.engine, args.model = provider.protocol, settings['model'] or None
    args.effort = options.effort or settings['effort']
    args.command = settings['command'] if provider.kind == 'command' else None
    args.agent_timeout, args.api_client = settings['think_seconds'], client
    args.house, args.profile, args.label = options.house, settings['id'], settings['label']
    args.game_notes = notes_file(profiles.path.parent, settings['id'])
    print(f"{settings['label']} ({settings['id']}: {summary(settings)}) plays {options.house} in game "
          f'{options.game_id}', flush=True)
    try:
        final = loop.play_hosted(args, game)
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
    keep_feedback(profiles.path.parent, settings, final, results, started)
    card = final['scorecard']
    print(json.dumps(dict(result=final['result'], outcome=final['outcome'], seconds=final['seconds'],
                          execution_status=final['execution_status'], decisions=card['turns'],
                          agent_calls=card['agent_calls'], chats=card.get('chats'), score=str(results / 'score.json')),
                     separators=(',', ':')), flush=True)
    return 0


def ask(question, default=''):
    """One typed answer; only at a terminal."""
    if not sys.stdin.isatty():
        raise Problem('nobody is here to answer: name the AI with --provider and --model, or --agent')
    try:
        return input(question).strip() or default
    except EOFError:
        raise Problem('stopped') from None


def choose(title, names):
    """The index of the option picked from a numbered list."""
    print(f'\n{title}')
    for number, name in enumerate(names, 1):
        print(f'  {number}. {name}')
    while True:
        answer = ask(f'Number (1-{len(names)}): ')
        if answer.isdigit() and 1 <= int(answer) <= len(names):
            return int(answer) - 1


def connect(options):
    """Set up an AI at the terminal and add it to the game's models: sign in or paste a key, pick a model."""
    offered = [provider for provider in PROVIDERS.values()
               if provider.kind != 'command' and (provider.kind != 'program' or program_path(provider))]
    provider = offered[choose('Which AI do you want to test?', [provider.name for provider in offered])]
    keys = Keys(Path(options.config).with_name(KEYS_NAME))
    base_url = None
    if provider.kind == 'subscription' and not sign_in_state(provider, keys.path.parent)['ready']:
        login(argparse.Namespace(provider=provider.id, config=options.config, json=False, new_account=False))
    if provider.kind == 'server':
        base_url = server_url(ask('Server URL (often ending in /v1): '))
    if provider.kind == 'api' and not keys.lookup(provider):
        print(f'\nGet a {provider.name} key: {provider.key_page}')
        keys.providers[provider.id] = read_secret()
        asking(provider, lambda: api_client(provider, keys.lookup(provider)).get(provider.key_check))
        keys.save()
    names = list(provider.models)
    if provider.direct:
        names = asking(provider, api_client(provider, keys.lookup(provider, base_url), base_url, keys.path.parent).list_models)
        names = chat_models(names) if provider.kind in API_KINDS else names
    elif provider.protocol == 'antigravity':
        names = asking(provider, agy_models)
    model = names[choose('Which model?', names)] if names else ask('Model name (empty: its default): ')
    return bench_profile(options, provider.id, model, base_url)


def bench_profile(options, provider, model, base_url=None):
    """The id of the saved model for this provider and model, adding it when there is none."""
    for settings, _ in Profiles(options.config).read_all():
        if (settings['provider'], settings['model'], settings['base_url']) == (provider, model, base_url):
            return settings['id']
    arguments = ['add', '--config', str(options.config), '--provider', provider, '--model', model, '--no-test']
    added = parser().parse_args(arguments + (['--base-url', base_url] if base_url else []))
    with contextlib.redirect_stdout(io.StringIO()):  # The benchmark says what matters here.
        add(added)
    return Profiles(options.config).read_all()[-1][0]['id']


def bench_model(options):
    """The saved model to benchmark: the one named, else the one picked at the terminal."""
    if options.agent:
        return options.agent
    if options.provider:
        return bench_profile(options, options.provider, options.model or '')
    rows = [settings for settings, problems in usable(*bench_files(options)) if not problems]
    if not rows:
        return connect(options)
    picked = choose('Which AI do you want to test?',
                    [f"{settings['label']} ({summary(settings)})" for settings in rows] + ['Connect another AI'])
    return rows[picked]['id'] if picked < len(rows) else connect(options)


def bench_files(options):
    profiles = Profiles(options.config)
    return profiles, Keys(profiles.keys_path)


def bench_tools():
    """The benchmark's own programs: beside this one in the game, in tools/dune-bench of a checkout."""
    for folder in (HERE / 'bench/tools', HERE.parents[1] / 'tools/dune-bench'):
        if (folder / 'run.py').is_file():
            return folder
    raise Problem('this copy of Dune City comes without Dune Bench')


@functools.cache
def bench_suite():
    """The newest suite of games."""
    sys.path.insert(0, str(bench_tools()))
    import common
    return common.load(common.BENCHMARKS_DIR / (common.suite_versions(common.BENCHMARKS_DIR)[-1] + '.json'))


def bench_tests():
    """What a player can run: the suite's sets of games (the default first), then every game by itself."""
    manifest = bench_suite()
    from common import scenario_sides
    cells = {cell['id']: cell for cell in manifest['cells']}
    tests = []
    for tier in manifest['player_tests']:
        games = [cell for cell in manifest['cells'] if tier in cell['tiers']]
        test = dict(id=tier, name=tier.title(), games=[cell['id'] for cell in games],
                    answers=manifest['tiers'][tier]['estimated_calls'],
                    minutes=max(cell['time_limit_seconds'] for cell in games) // 60)
        if tier in cells:
            cell = cells[tier]
            enemies = [side.split(':') for side, seat in zip(scenario_sides(cell).split(','), cell['roster'])
                       if seat['controller'] != 'seat']
            test.update(name=cell['map']['name'].split(' - ')[-1], level=cell['difficulty'], enemies=len(enemies),
                        opponent=enemies[0][2], allied=len(enemies) > 1 and len({team for _, team, _ in enemies}) == 1)
        tests.append(test)
    return tests


def test_title(test):
    if 'level' not in test:
        return f"{test['name']} ({len(test['games'])} games)"
    ai = 'AI Player' if test['opponent'].startswith('AIPlayer') else 'QuantBot'
    return (f"{test['name']} ({test['enemies']} {'allied ' if test['allied'] else ''}{test['level'].title()} "
            f"{ai}{'' if test['enemies'] == 1 else 's'})")


def bench_test(options, tests):
    """The test this command is about: the one named, the one picked at the terminal, else the first."""
    if options.tier is None:
        picking = sys.stdin.isatty() and not (options.background or options.stop or options.status)
        options.tier = tests[choose('Which test?', [test_title(test) for test in tests]) if picking else 0]['id']
    return options.tier


def bench_directory(options, pid, tier=None, live=None):
    """Where the runs of one test are: live ones are a category of their own."""
    live = options.live if live is None else live
    return Path(options.config).parent / 'bench' / (f'{pid}-{tier or options.tier}' + ('-live' if live else ''))


def read_json(path):
    try:
        return json.loads(Path(path).read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return None


@contextlib.contextmanager
def bench_lock(directory, name='bench.lock'):
    """Held for as long as a benchmark (or one game of it) runs; yields False when another process holds it."""
    directory.mkdir(parents=True, exist_ok=True)
    with open(directory / name, 'a+') as handle:
        yield agent_seat_platform.try_lock(handle)


def only_reply_failures(result):
    """True when a result has games and every single one ended in reply_failure."""
    cells = result.get('cells') if isinstance(result, dict) else None
    return isinstance(cells, list) and bool(cells) and all(
        isinstance(cell, dict) and cell.get('outcome') == 'reply_failure' for cell in cells)


def outdated_run(directory):
    """Whether this folder holds a run of older games, which the leaderboard no longer has."""
    run = read_json(directory / 'run.json')
    return run is not None and run['identity']['suite']['version'] != bench_suite()['suite_version']


def unusable_bench_result(result):
    return only_reply_failures(result) and result.get('status') == 'completed'


def games_now(directory, pending):
    """The games a running benchmark is playing, with the minutes played so far (null: QuantBot is still playing the
    same game first, for comparison), and the process of the window someone watches one in, else 0."""
    playing, window = [], 0
    for cell in pending:
        folder = directory / 'cells' / cell
        if not folder.is_dir():
            continue
        with bench_lock(folder, '.lock') as waiting:
            if waiting:
                continue  # Left from an earlier run; its turn is still to come.
        attempt = max(folder.glob('attempt-*'), default=None)
        if attempt is None or (attempt / 'process.json').is_file():
            playing.append(dict(id=cell, minutes=None))
            continue
        turns = attempt / 'model-turns.jsonl'
        lines = turns.read_bytes().split(b'\n')[:-1] if turns.is_file() else []
        playing.append(dict(id=cell, minutes=int(json.loads(lines[-1])['seconds'] // 60) if lines else 0))
        window = window or read_json(attempt / 'window.pid') or 0
    return playing, window


def bench_status(options, pid=None, tier=None, live=None):
    """How far one test of a model is, for the game's Dune Bench screen."""
    directory = bench_directory(options, options.agent if pid is None else pid, tier, live)
    status = dict(state='none', played=0, total=0, wins=0, losses=0, draws=0, submitted=False, message='',
                  games=[], playing=[], window=0)
    if not directory.is_dir():
        return status
    with bench_lock(directory) as free:
        running = not free
    if not running and outdated_run(directory):
        return status
    result = read_json(directory / 'result.json') or {}
    cells = result.get('cells', [])
    outcomes = [cell['outcome'] for cell in cells]
    submitted = read_json(directory / 'submitted.json')
    done = result.get('status') == 'completed'
    log = directory / 'bench.log'
    last = (log.read_text(encoding='utf-8', errors='replace').strip() if log.exists() else '').rpartition('\n')[2]
    if done:  # Only sending the result can still have failed.
        problem = last.startswith('dunecity-agent: ')
    else:     # What the test last said, unless that is how it began or went.
        problem = last and last not in (BENCH_NOTICE, BENCH_STOPPED, BENCH_CHANGED) and not last.startswith('Asking ') \
            and last.split()[0] not in {*result.get('pending_cells', []), *(cell['cell_id'] for cell in cells)}
    last = last.replace('dunecity-agent: ', '')
    status.update(state='running' if running else 'finished' if done else 'stopped',
                  played=len(outcomes), total=result.get('summary', {}).get('total', 0), wins=outcomes.count('won'),
                  losses=outcomes.count('lost') + outcomes.count('reply_failure'), draws=outcomes.count('time_limit'),
                  submitted=bool(submitted), message=last[:1].upper() + last[1:300] if problem and not running and not submitted else '',
                  games=[dict(id=cell['cell_id'], outcome=cell['outcome'], minutes=int(cell['simulated_seconds'] // 60),
                              **cell.get('draw', {})) for cell in cells])
    if running:
        status['playing'], status['window'] = games_now(directory, result.get('pending_cells', []))
    return status


def bench_running(options, pid, tests):
    """The test this model is playing now and whether it is live, or None. It plays one at a time."""
    names = dict.fromkeys([*(test['id'] for test in tests), *([options.tier] if options.tier else [])])
    return next(((name, live) for name in names for live in (False, True)
                 if bench_status(options, pid, name, live)['state'] == 'running'), None)


def bench_feedback(options):
    """Summarise the local reports, counting each category at most once per game."""
    folder = Path(options.config).parent
    places = ([(options.results, 'feedback/*.json'), (options.results, '*/feedback/*.json')] if options.results else
              [(folder / 'bench', '*/feedback/*.json'), (folder / 'agent-feedback', '*.json')])
    games = []
    for root, pattern in places:
        for path in root.glob(pattern):
            report = read_json(path)
            if isinstance(report, dict) and isinstance(report.get('feedback'), list):
                games.append(report)
    games.sort(key=lambda game: game['started_at'], reverse=True)
    categories = {}
    for game in games:
        for category in sorted({item['category'] for item in game['feedback']}):
            categories[category] = categories.get(category, 0) + 1
    reports = [game for game in games if game['feedback']]
    if options.json:
        print(json.dumps(dict(games=len(games), reporting=len(reports), categories=categories, reports=reports)))
        return
    print(f"{len(reports)} of {len(games)} finished games reported limitations.")
    for category, count in sorted(categories.items(), key=lambda pair: (-pair[1], pair[0])):
        print(f"  {category}: {count} game(s)")
    for game in reports:
        mode = 'live' if game['live'] else 'headless'
        print(f"\n{game['started_at']}  {game['model']} ({game['effort']})  {game['cell']}  {mode}  "
              f"{game['outcome']}  Dune City {game['version']}" + (f" / Bench {game['suite']}" if game['suite'] else f"  {game['map']}"))
        for item in game['feedback']:
            minutes, seconds = divmod(int(item['seconds']), 60)
            print(f"  {minutes}:{seconds:02d}  {item['category']} ({item['severity']})")
            print(f"    Wanted: {item['intent']}\n    Blocked by: {item['obstacle']}\n    Suggestion: {item['suggestion']}")


def sharing(options):
    """Whether what an AI says about the interface goes to the makers of the game together with its score. It does unless
    the player has switched that off, which is kept."""
    profiles = Profiles(options.config)
    share = (profiles.setting('share_feedback') or 'yes').lower() not in ('no', 'off', 'false', '0')
    if options.share_feedback not in (None, share):
        share = options.share_feedback
        profiles.set('share_feedback', 'yes' if share else 'no')
        profiles.save()
    return share


def shared_feedback(directory, result):
    """What the AI said about the interface in the games of this result, without this computer's folder names."""
    bench_suite()  # It makes the benchmark's own modules importable.
    from common import public_reason
    games = {(cell['cell_id'], cell['attempts'][-1]['started_at']) for cell in result['cells']}
    reports = [report for report in map(read_json, sorted((directory / 'feedback').glob('*.json')))
               if report and report['feedback'] and (report['cell'], report['started_at']) in games]
    return [dict(report, feedback=[{key: public_reason(value, directory) if isinstance(value, str) else value
                                    for key, value in row.items()} for row in report['feedback']]) for report in reports]


def bench_submit(directory, name, share):
    """Send the finished games of a result to the public leaderboard. Sending them twice is harmless. share: what the AI
    said about the interface goes along, which is never published."""
    result = read_json(directory / 'result.json')
    if only_reply_failures(result):
        raise Problem('every game ended in a reply failure — the AI did not return valid JSON orders, '
                      'so the result was not sent to the leaderboard')
    body = json.dumps(dict(name=name, result=result,
                           **(dict(feedback=shared_feedback(directory, result)) if share else {}))).encode()
    request = urllib.request.Request(os.environ.get('DUNE_BENCH_SUBMIT_URL', BENCH_SUBMIT), data=body,
                                     headers={'Content-Type': 'application/json', 'User-Agent': 'dune-bench'})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            answer = json.load(response)
    except urllib.error.HTTPError as error:
        try:
            reason = json.load(error)['error']
        except (ValueError, KeyError, TypeError):
            reason = f'HTTP {error.code}'
        raise Problem(f'the leaderboard did not take the result: {reason}') from None
    except (OSError, ValueError) as error:
        raise Problem(f'the leaderboard could not be reached ({getattr(error, "reason", error)}). '
                      'Your result is kept: send it again later') from None
    if result['status'] == 'completed':
        write_atomically(directory / 'submitted.json', json.dumps(answer) + '\n', 0o644)
        print(f'Submitted as {name}: {BENCH_BOARD}', flush=True)


def bench_control(options):
    """The game's Run and Stop buttons, and how far every test is."""
    tests = bench_tests()
    if options.status and not options.agent and not options.stop and not options.background:
        profiles, keys = bench_files(options)
        rows = usable(profiles, keys)
        statuses = {settings['id']: {test['id'] + ('-live' if live else ''): bench_status(options, settings['id'], test['id'], live)
                                     for test in tests for live in (False, True)} for settings, _ in rows}
        print(json.dumps(dict(agents=[agent_json(*row) for row in rows], tests=tests, statuses=statuses,
                              share_feedback=sharing(options))), flush=True)
        return 0
    if not options.agent:
        raise Problem('--stop and --background need --agent')
    running = bench_running(options, options.agent, tests)
    if options.stop and running and not options.tier:
        options.tier, options.live = running
    bench_test(options, tests)
    directory = bench_directory(options, options.agent)
    if options.stop and bench_status(options)['state'] == 'running':
        try:
            pid = int((directory / 'bench.pid').read_text().strip())
        except (OSError, ValueError):
            pid = None
        if pid is not None:
            agent_seat_platform.end(argparse.Namespace(pid=pid, poll=lambda: None))
            for _ in range(200):
                if bench_status(options)['state'] != 'running':
                    break
                time.sleep(0.1)
        if bench_status(options)['state'] == 'stopped':
            with open(directory / 'bench.log', 'a', encoding='utf-8') as log:
                log.write(BENCH_STOPPED + '\n')
    if options.background and running != (options.tier, options.live):
        sharing(options)  # Keep the choice for the program started here.
        profiles, keys = bench_files(options)
        found = next(((settings, problems) for settings, problems in usable(profiles, keys)
                      if settings['id'] == options.agent), None)
        if found is None:
            raise Problem(f'there is no model {options.agent} in {profiles.path}')
        if found[1]:
            raise Problem(f"{found[0]['label'] or options.agent}: {'; '.join(found[1])}")
        if running:
            raise Problem(f"{found[0]['label']} is playing {running[0]} now: stop that first")
        directory.mkdir(parents=True, exist_ok=True)
        command = [sys.executable, '-B', '-u', '-X', 'utf8', str(HERE / 'dunecity-agent.py'), 'bench',
                   f'--config={options.config}', f'--agent={options.agent}', f'--tier={options.tier}',
                   f'--name={options.name or ""}', *(['--live'] if options.live else []),
                   *(['--again'] if options.again else []), *([f'--jobs={options.jobs}'] if options.jobs else [])]
        with open(directory / 'bench.log', 'wb') as log:
            streams = dict(stdin=subprocess.DEVNULL, stdout=log, stderr=log)
            try:
                started = subprocess.Popen(command, **streams, **agent_seat_platform.DETACHED)
            except PermissionError:  # Windows: whatever started the game keeps its programs together.
                started = subprocess.Popen(command, **streams, **agent_seat_platform.NEW_GROUP)
        while started.poll() is None and bench_status(options)['state'] != 'running':
            time.sleep(0.1)
    print(json.dumps(bench_status(options)), flush=True)
    return 0


def stay_awake():
    """No sleep while this process plays; the display may turn off."""
    if sys.platform == 'darwin':
        subprocess.Popen(['/usr/bin/caffeinate', '-i', '-w', str(os.getpid())])
    elif os.name == 'nt':
        import ctypes
        ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)  # ES_CONTINUOUS | ES_SYSTEM_REQUIRED


def bench_jobs(options, settings):
    """Games at once. The model's thinking takes most of the time, so several games share a computer well. One when
    they are live, or when the model itself runs on this computer or is a program of the player's own."""
    if options.live or PROVIDERS[settings['provider']].kind not in ('subscription', 'api'):
        return 1
    processors = os.cpu_count() or 1
    return options.jobs or (3 if processors >= 6 else 2 if processors >= 4 else 1)


def bench(options):
    """Connect an AI if needed, play a benchmark test on this game and submit every finished game. Running it again
    continues."""
    if options.status or options.stop or options.background:
        return bench_control(options)
    runner, tests = bench_tools() / 'run.py', bench_tests()
    pid = bench_model(options)
    profiles, keys = bench_files(options)
    values = profiles.values(pid)
    if values is None:
        raise Problem(f'there is no model {pid} in {profiles.path}')
    settings, problems = read_profile(pid, values)
    if problems:
        raise Problem(f"{pid}: {'; '.join(problems)}")
    ranked, share = bench_test(options, tests) != 'smoke', sharing(options)
    name = options.name
    if name is None and ranked:
        name = ask('\nYour name on the public leaderboard (empty: do not submit): ') if sys.stdin.isatty() else ''
    if running := bench_running(options, pid, tests):
        raise Problem(f"{settings['label']} is playing {running[0]} now: stop that first")
    directory = bench_directory(options, pid)
    with bench_lock(directory) as free:
        if not free:
            raise Problem(f"{settings['label']} is already being benchmarked")
        # The whole group: Stop ends the runner and its game too.
        (directory / 'bench.pid').write_text(str(os.getpid() if os.name == 'nt' else os.getpgrp()))
        outdated = outdated_run(directory)
        again = options.again or not outdated and (read_json(directory / 'submitted.json') or unusable_bench_result(
            read_json(directory / 'result.json')))
        if again or outdated:  # That run is over (or of no use any more): play every game afresh.
            shutil.rmtree(directory / 'cells', ignore_errors=True)
            for done in ('submitted.json', 'run.json', 'result.json'):
                (directory / done).unlink(missing_ok=True)
        finished = (read_json(directory / 'result.json') or {}).get('status') == 'completed'
        if finished and not (ranked and name):
            print('Every game of this test is already played. --name puts them on the leaderboard, --again starts over.')
            return 0
        if not finished:  # Otherwise only sending the result is left to do.
            print(f"Asking {settings['label']} one test question ...", flush=True)
            passed, detail, reported = test_profile(load_loop(), settings, keys.find(settings), profiles.path.parent)
            if not passed:
                raise Problem(f"{settings['label']} did not answer: {detail}")
            kind = PROVIDERS[settings['provider']].kind
            command = [sys.executable, '-B', '-u', '-X', 'utf8', str(runner), '--tier', options.tier,
                       '--results', str(directory), '--control-cache', str(directory.parent / 'controls'),
                       '--restart-changed', '--agent', pid, '--agent-config', str(options.config), '--billing',
                       dict(subscription='subscription', api='pay_per_use').get(kind, 'unreported'),
                       '--jobs', str(bench_jobs(options, settings))]
            if options.live:
                command += ['--watch', settings['label'], '--watch-settings', str(Path(options.config).with_name('Dune City.ini'))]
            if not again:
                command += ['--reuse', *(str(bench_directory(options, pid, test['id'])) for test in tests)]
            if settings['provider'] == 'claude' and reported:
                command += ['--model', reported]  # "sonnet" is whichever is newest; the result names the exact one.
            elif not settings['model']:
                if kind != 'command':
                    raise Problem(f"give {settings['label']} a model first, so the leaderboard can say what played")
                command += ['--model', settings['label']]
            if ranked:
                print(BENCH_NOTICE, flush=True)
            stay_awake()
            # Stop and Ctrl-C reach the runner too, which first ends its game: the lock is held until then.
            for stop in (signal.SIGTERM, signal.SIGINT):
                signal.signal(stop, lambda *_: None)
            playing, sent = subprocess.Popen(command), 0
            while playing.poll() is None:
                time.sleep(1)
                games = len((read_json(directory / 'result.json') or {}).get('cells', []))
                if ranked and name and games > sent:  # Every finished game counts, also when the test is stopped later.
                    sent = games
                    with contextlib.suppress(Problem):
                        bench_submit(directory, name, share)
            if playing.returncode:
                if playing.returncode == BENCH_WINDOW_CLOSED:
                    print(BENCH_STOPPED, flush=True)
                return playing.returncode
        if ranked and name and not read_json(directory / 'submitted.json'):
            bench_submit(directory, name, share)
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
                                        "input and writing the decision JSON; '{model}' and '{effort}' expand")
    keys = item.add_mutually_exclusive_group()
    keys.add_argument('--api-key-stdin', action='store_true', help='save the API key read from standard input')
    keys.add_argument('--api-key-env', metavar='VARIABLE', help='save the API key held in this environment variable')
    item.add_argument('--effort', choices=EFFORTS, help='reasoning effort (default: auto for APIs, low for programs)')
    item.add_argument('--think-seconds', type=int, default=THINK_SECONDS,
                      help='in games somebody plays: how long it may take for an answer (5..300)')
    item.add_argument('--replace', action='store_true', help='overwrite the model with this id')
    item.add_argument('--no-test', action='store_true', help='add it without the test question')
    item.set_defaults(run=add)
    item = commands.add_parser('test', parents=[common], help='one trivial decision from each model (or the ones named)')
    item.add_argument('ids', nargs='*', metavar='ID')
    item.set_defaults(run=test)
    item = commands.add_parser('feedback', parents=[common], help="read what the AIs said about the game's interface, in "
                                                                  'Dune Bench and in normal games')
    item.add_argument('--results', type=Path, help='a benchmark result directory or its parent (default: all installed runs)')
    item.set_defaults(run=bench_feedback)
    item = commands.add_parser('bench', parents=[common], help='benchmark an AI and put the result on the leaderboard')
    item.add_argument('--agent', metavar='ID', help='a saved model (default: asks)')
    item.add_argument('--provider', choices=PROVIDERS, metavar='PROVIDER', help='with --model: an AI not saved yet')
    item.add_argument('--model', help="the provider's model id")
    item.add_argument('--name', help='your name on the leaderboard; empty does not submit (default: asks)')
    item.add_argument('--share-feedback', action=argparse.BooleanOptionalAction, default=None,
                      help="with a name: also send what the AI says about the game's interface to its makers. It is not "
                           'published (default: yes, or what you last chose)')
    item.add_argument('--tier', metavar='TEST', help='lite (default), medium, or one game such as penny-easy '
                                                     '(default: asks); smoke is a quick check')
    item.add_argument('--live', action='store_true', help='play live, in a window at normal speed: the game does not wait for '
                                                           'the AI. Live games have their own leaderboard')
    item.add_argument('--again', action='store_true', help='play every game afresh, also the finished ones')
    item.add_argument('--jobs', type=int, help='games at once (default: up to three, by the number of processors)')
    item.add_argument('--background', action='store_true', help=argparse.SUPPRESS)  # These three are the game's.
    item.add_argument('--status', action='store_true', help=argparse.SUPPRESS)
    item.add_argument('--stop', action='store_true', help=argparse.SUPPRESS)
    item.set_defaults(run=bench)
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
    item = commands.add_parser('login', parents=[common], help='sign in to your Claude, ChatGPT or Antigravity plan, '
                               'in your browser')
    item.add_argument('provider', choices=[pid for pid, provider in PROVIDERS.items() if provider.kind == 'subscription'],
                      metavar='PROVIDER', help='claude (through Claude Code), chatgpt or antigravity')
    item.add_argument('--new-account', action='store_true', help='chatgpt: add another ChatGPT account')
    item.set_defaults(run=login)
    item = commands.add_parser('logout', parents=[common], help='sign out of ChatGPT (Claude Code: claude auth logout; Antigravity: agy logout)')
    item.add_argument('provider', choices=['chatgpt'], metavar='PROVIDER')
    item.set_defaults(run=logout)
    item = commands.add_parser('play', parents=[common], help='(run by the game) play one house of a running game')
    item.add_argument('--profile', required=True)
    item.add_argument('--effort', choices=EFFORTS, help='reasoning for this house only (default: saved profile)')
    item.add_argument('--house', required=True)
    item.add_argument('--game-id', required=True)
    item.add_argument('--results', required=True, type=Path)
    item.add_argument('--port', type=int, required=True, help='the loopback port the game listens on')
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
