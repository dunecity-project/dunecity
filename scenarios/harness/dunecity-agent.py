#!/usr/bin/env python3
"""LLM players for Dune City, run by your model CLIs (claude, codex, omp) or by API keys.

Every agent profile is an entry in the game's AI menus, named by its label. When a game starts with
one, the game runs this script's play command for that house: the model plans the house's buildings
and production in real time while QuantBot moves its army.

  dunecity-agent setup              find claude, codex, omp and API keys; write the profiles
  dunecity-agent list               the profiles the game offers
  dunecity-agent add --id ID ...    add or replace one profile
  dunecity-agent remove ID          remove one profile and its key
  dunecity-agent test [ID ...]      ask each profile for one trivial decision

The profiles are in "Dune City Agents.ini" in the game's user directory and API keys in
"Dune City Agent Keys.json" beside it, readable only by you. Restart Dune City after a change.
"""
import sys

sys.dont_write_bytecode = True  # Shipped inside a signed application: never write bytecode beside it.
if sys.version_info < (3, 9):
    sys.exit('dunecity-agent needs Python 3.9 or newer')

import argparse
import configparser
import contextlib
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
import subprocess
import tempfile
import traceback

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from agent_seat import AttachedGame, GameClosed  # noqa: E402  (after the harness path is set)

CONFIG_NAME = 'Dune City Agents.ini'
KEYS_NAME = 'Dune City Agent Keys.json'
PROFILE_ID = re.compile(r'[A-Za-z0-9._-]{1,40}\Z')
ENGINES = ('claude', 'codex', 'omp', 'anthropic', 'openai', 'command')
API_ENGINES = ('anthropic', 'openai')
KEY_VARIABLES = dict(anthropic='ANTHROPIC_API_KEY', openai='OPENAI_API_KEY')
EFFORTS = ('auto', 'low', 'medium', 'high')
MODES = ('timebox', 'relay')
RESERVED_LABELS = ('quantbot', 'smartbot', 'ai player', 'campaign ai')  # The game's own AI entries.
PROFILE_KEYS = ('label', 'engine', 'model', 'effort', 'mode', 'think_seconds', 'poll_seconds', 'base_url', 'command')
EXTRA_PATH = ('~/.local/bin', '/opt/homebrew/bin', '/usr/local/bin', '/usr/bin', '/bin', '/usr/sbin', '/sbin')
KEPT_GAMES = 20  # Result directories kept in agent-games, the current game's among them.
TEST_SECONDS = 60
TEST_GAME = 'dunecity-agent-test'
HEADER = ("; Dune City LLM agent profiles: every [Agent ID] section is an entry in the game's AI menus.",
          '; Written by dunecity-agent (setup, add, remove); restart Dune City after a change.',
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
        raise Problem(f'{value!r}: a profile value cannot hold a double quote or a line break')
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


def read_keys(path):
    """API keys by profile id. Only this script reads the file; errors never quote it."""
    try:
        data = json.loads(Path(path).read_text(encoding='utf-8'))
    except FileNotFoundError:
        return {}
    except ValueError as error:
        raise Problem(f'{path} is not valid JSON ({error}); fix or remove it') from None
    profiles = data.get('profiles') if isinstance(data, dict) else None
    if not isinstance(profiles, dict):
        raise Problem(f'{path} has no "profiles" object; fix or remove it')
    return {pid: entry['api_key'] for pid, entry in profiles.items()
            if isinstance(entry, dict) and isinstance(entry.get('api_key'), str) and entry['api_key']}


def write_keys(path, keys):
    profiles = {pid: dict(api_key=key) for pid, key in sorted(keys.items())}
    write_atomically(path, json.dumps(dict(profiles=profiles), indent=2) + '\n', 0o600)


def check(settings):
    """What keeps settings from being a profile the game lists and this script can play."""
    problems = []
    if not PROFILE_ID.match(settings['id']):
        problems.append('the id must be 1..40 letters, digits, dots, dashes or underscores')
    label = settings.get('label')
    if not label:
        problems.append('the label is missing')
    elif len(label) > 32 or label != label.strip() or '"' in label or any(not ' ' <= char <= '~' for char in label):
        problems.append('the label must be 1..32 printable ASCII characters, without double quotes or outer spaces')
    elif label.lower() in RESERVED_LABELS:
        problems.append(f'{label} is the name of one of the game\'s own AIs')
    engine = settings.get('engine')
    if engine not in ENGINES:
        problems.append(f"the engine must be one of {', '.join(ENGINES)}")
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
        if engine != 'openai':
            problems.append('base_url belongs to the openai engine')
        elif not re.match(r'https?://[^\s/]+', base_url):
            problems.append('base_url must be an http:// or https:// URL')
    if engine == 'command':
        try:
            if not shlex.split(command or ''):
                problems.append('the command engine needs a command')
        except ValueError as error:
            problems.append(f'the command cannot be split into words: {error}')
    elif command is not None:
        problems.append('a command belongs to the command engine')
    if engine in API_ENGINES and not settings.get('model'):
        problems.append(f'the {engine} engine needs a model')
    for key in ('model', 'base_url', 'command'):
        if any(char in (settings.get(key) or '') for char in '"\r\n\0'):
            problems.append(f'{key} cannot hold a double quote or a line break')
    return problems


def read_profile(pid, values):
    """(settings, problems): a profile section as this script plays it; problems keep it from playing."""
    problems = []

    def text(key, default=None):
        if key not in values:
            return default
        value = ini_value(values[key])
        if value is None:
            problems.append(f'the game cannot read {key} (quote the value, or remove the line)')
            return default
        return value

    settings = dict(id=pid, label=text('label'), engine=text('engine'), model=text('model', ''),
                    effort=text('effort', 'low'), mode=text('mode', 'timebox'), think_seconds=None, poll_seconds=None,
                    base_url=text('base_url'), command=text('command'))
    try:
        settings['think_seconds'] = int(text('think_seconds', '30'))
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

    def general(self):
        section = self.find('General')
        if section is None:
            section = ['General', {}]
            self.sections.insert(0, section)
        return section[1]

    def setting(self, key):
        """A [General] value as the game reads it, or None."""
        section = self.find('General')
        return ini_value(section[1][key]) if section is not None and key in section[1] else None

    def values(self, pid):
        return next((values for name, values in self.sections if name[:6].lower() == 'agent ' and name[6:] == pid), None)

    def read_all(self):
        """Every profile in file order with its problems; a label repeated later in the file is one."""
        rows, owners = [], {}
        for name, values in self.sections:
            if name[:6].lower() != 'agent ':
                continue
            settings, problems = read_profile(name[6:], values)
            label = (settings['label'] or '').lower()
            if label in owners:
                problems.append(f"profile {owners[label]} has the same label; the game shows only the first")
            elif label:
                owners[label] = settings['id']
            rows.append((settings, problems))
        return rows

    def label_owner(self, label, pid):
        """The other profile that has label, if any (labels are compared without case)."""
        return next((settings['id'] for settings, _ in self.read_all()
                     if settings['id'] != pid and (settings['label'] or '').lower() == label.lower()), None)

    def put(self, settings):
        """Add the profile, or replace its known keys and keep the others."""
        values = {}
        for key in PROFILE_KEYS:
            value = settings.get(key)
            if value is not None:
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
        kept = [section for section in self.sections if not (section[0][:6].lower() == 'agent ' and section[0][6:] == pid)]
        removed = len(kept) < len(self.sections)
        self.sections = kept
        return removed

    def save(self):
        general = self.find('General')
        lines = list(HEADER)
        for name, values in ([general] if general else []) + [section for section in self.sections if section is not general]:
            lines += ['', f'[{name}]']
            lines += [f"{key} = {value}".rstrip(' ').replace('\n', '\n    ') for key, value in values.items()]
        write_atomically(self.path, '\n'.join(lines) + '\n', 0o644)


def describe(settings, key=None):
    """One line about a profile; never the key itself."""
    engine = settings['engine']
    parts = [f"command {settings['command']}" if engine == 'command' else engine or 'no engine']
    parts.append(f"model {settings['model']}" if settings['model'] else 'default model')
    parts.append(f"effort {settings['effort']}")
    parts.append(f"{settings['mode']} {settings['think_seconds']} s")
    if settings.get('base_url'):
        parts.append(settings['base_url'])
    if engine in API_ENGINES:
        parts.append('key stored' if key else 'no key stored')
    return ', '.join(parts)


def search_path(given):
    """PATH for the agent and its model CLIs: as given, else this shell's PATH and the usual places."""
    if given is not None:
        parts = given.split(os.pathsep)
    else:
        parts = os.environ.get('PATH', '').split(os.pathsep) + [os.path.expanduser(part) for part in EXTRA_PATH]
        parts = [part for part in parts if os.path.isabs(part) and os.path.isdir(part)]
    return os.pathsep.join(dict.fromkeys(part for part in parts if part))


def ask(question, default=''):
    try:
        answer = input(question).strip()
    except EOFError:
        print()
        return default
    return answer or default


def offer(profiles, keys, settings, key, interactive, replace, added):
    """Add settings as a profile unless one with its id exists (without --replace) or the user declines."""
    pid = settings['id']
    if profiles.values(pid) is not None and not replace:
        print(f'  {pid} exists already; kept it (--replace overwrites it)')
        return
    while interactive:
        print(f"  {settings['label']} ({pid}): {describe(settings, key)}")
        answer = ask('  Add it? [Y]es, [n]o, or change the [m]odel: ', 'y').lower()
        if answer in ('n', 'no'):
            print('  skipped')
            return
        if answer in ('m', 'model'):
            default = 'none: the engine chooses' if settings['engine'] not in API_ENGINES else 'required'
            settings['model'] = ask(f'  Model ({default}): ', '')
            settings['label'] = ask(f"  Label in the game's menus [{settings['label']}]: ", settings['label'])
            continue
        if answer in ('y', 'yes'):
            break
    owner = profiles.label_owner(settings['label'], pid)
    problems = check(settings) + ([f"profile {owner} already has the label {settings['label']}"] if owner else [])
    if problems:
        print(f"  skipped {pid}: {'; '.join(problems)}")
        return
    profiles.put(settings)
    if key:
        keys[pid] = key
    else:
        keys.pop(pid, None)
    added.append(pid)
    if not interactive:
        print(f"  {settings['label']} ({pid}): {describe(settings, key)}")


def profile_settings(pid, label, engine, model='', think_seconds=30, effort='low', **extra):
    return dict(dict(id=pid, label=label, engine=engine, model=model, effort=effort, mode='timebox',
                     think_seconds=think_seconds, poll_seconds=None, base_url=None, command=None), **extra)


def setup(options):
    profiles = Profiles(options.config)
    keys = read_keys(profiles.keys_path)
    interactive = not options.yes
    if interactive and not sys.stdin.isatty():
        print('Standard input is not a terminal: using the defaults, as with --yes.')
        interactive = False
    path = search_path(options.path)
    general = profiles.general()
    general['python'] = ini_text(sys.executable)
    general['path'] = ini_text(path)
    print(f'Dune City runs agents with {sys.executable} and this PATH:\n  {path}')
    added = []
    clis = (('claude', 'Claude Code', [profile_settings('claude-haiku', 'Claude Haiku', 'claude', 'haiku'),
                                       profile_settings('claude-sonnet', 'Claude Sonnet', 'claude', 'sonnet', 60)]),
            ('codex', 'Codex', [profile_settings('codex', 'Codex', 'codex', think_seconds=60)]),
            ('omp', 'OMP', [profile_settings('omp', 'OMP', 'omp', think_seconds=60)]))
    for command, name, offers in clis:
        found = shutil.which(command, path=path)
        if not found:
            print(f'{name}: no {command} on that PATH')
            continue
        print(f'{name}: {found}')
        for settings in offers:
            offer(profiles, keys, settings, None, interactive, options.replace, added)
    from agent_seat_api import AnthropicClient, OpenAIClient
    key = os.environ.get('ANTHROPIC_API_KEY')
    if not key:
        print('Anthropic API: ANTHROPIC_API_KEY is not set')
    else:
        print('Anthropic API: ANTHROPIC_API_KEY is set; profiles that use it keep a copy in the key file')
        try:
            model = next((model for model in AnthropicClient(key).list_models() if 'sonnet' in model), None)
        except (RuntimeError, OSError, subprocess.TimeoutExpired) as error:
            model = None
            print(f'  could not list the Anthropic models: {error}')
        if model is None and interactive:
            model = ask('  Anthropic model for a profile (empty: none): ') or None
        if model is None:
            print('  no Anthropic profile added; dunecity-agent add --engine anthropic --model ... adds one')
        else:
            offer(profiles, keys, profile_settings('anthropic-sonnet', 'Claude Sonnet API', 'anthropic', model, 60),
                  key, interactive, options.replace, added)
    key = os.environ.get('OPENAI_API_KEY')
    if not key:
        print('OpenAI API: OPENAI_API_KEY is not set' + (', so --openai-model adds nothing' if options.openai_model else ''))
    else:
        print('OpenAI API: OPENAI_API_KEY is set; profiles that use it keep a copy in the key file')
        model = options.openai_model
        if model is None and interactive:
            try:
                recent = [model for model in OpenAIClient(key).list_models() if model.startswith(('gpt-', 'o'))][:8]
                print(f"  recent models: {', '.join(recent)}")
            except (RuntimeError, OSError, subprocess.TimeoutExpired) as error:
                print(f'  could not list the OpenAI models: {error}')
            model = ask('  OpenAI model for a profile (empty: none): ') or None
        if model is None:
            print('  no OpenAI profile added; --openai-model MODEL adds one')
        else:
            offer(profiles, keys, profile_settings('openai', f'OpenAI {model}'[:32].rstrip(), 'openai', model, 60,
                                                   effort='auto'), key, interactive, options.replace, added)
    write_keys(profiles.keys_path, keys)
    profiles.save()
    print(f"\nWrote {profiles.path}" + (f": added {', '.join(added)}" if added else ''))
    if not profiles.read_all():
        print('No profiles yet: dunecity-agent add --id ID --label LABEL --engine ENGINE adds one.')
    print('Restart Dune City to see the new AI entries.')
    return 0


def list_profiles(options):
    profiles = Profiles(options.config)
    keys = read_keys(profiles.keys_path)
    if not profiles.path.exists():
        print(f'{profiles.path} does not exist yet: run dunecity-agent setup')
        return 0
    print(f'{profiles.path}')
    print(f"  python = {profiles.setting('python') or '(empty: /usr/bin/python3)'}")
    print(f"  path = {profiles.setting('path') or '(empty: the PATH the game has)'}")
    rows = profiles.read_all()
    if not rows:
        print('No profiles: dunecity-agent setup or dunecity-agent add creates them.')
    for settings, problems in rows:
        print(f"{settings['id']}: {settings['label'] or '(no label)'}: {describe(settings, keys.get(settings['id']))}")
        for problem in problems:
            print(f'  problem: {problem}')
    return 0


def read_secret():
    """An API key from standard input: typed without echo at a terminal, else its first line."""
    key = getpass.getpass('API key: ') if sys.stdin.isatty() else sys.stdin.readline()
    key = key.strip()
    if not key:
        raise Problem('no API key on standard input')
    if any(not '!' <= char <= '~' for char in key):
        raise Problem('an API key is printable ASCII without spaces')
    return key


def add(options):
    profiles = Profiles(options.config)
    keys = read_keys(profiles.keys_path)
    pid = options.id
    replacing = profiles.values(pid) is not None
    if replacing and not options.replace:
        raise Problem(f'profile {pid} exists; --replace overwrites it')
    settings = dict(id=pid, label=options.label, engine=options.engine, model=options.model, effort=options.effort,
                    mode=options.mode, think_seconds=options.think_seconds, poll_seconds=options.poll_seconds,
                    base_url=options.base_url, command=options.command)
    owner = profiles.label_owner(options.label, pid)
    problems = check(settings) + ([f'profile {owner} already has the label {options.label}'] if owner else [])
    if problems:
        raise Problem('; '.join(problems))
    key = None
    if options.api_key_env:
        key = os.environ.get(options.api_key_env)
        if not key:
            raise Problem(f'{options.api_key_env} is not set')
    elif options.api_key_stdin:
        key = read_secret()
    if key and options.engine not in API_ENGINES:
        raise Problem('only anthropic and openai profiles take an API key')
    if options.engine in API_ENGINES and key is None:
        # A stored key stays; the usual variable is used only for the provider's own endpoint.
        key = keys.get(pid) if replacing else None
        if key is None and not options.base_url:
            key = os.environ.get(KEY_VARIABLES[options.engine]) or None
        if key is None and not (options.engine == 'openai' and options.base_url):
            raise Problem(f'the {options.engine} engine needs an API key: --api-key-env {KEY_VARIABLES[options.engine]} '
                          'or --api-key-stdin')
    if key:
        keys[pid] = key
    else:
        keys.pop(pid, None)
    write_keys(profiles.keys_path, keys)
    profiles.put(settings)
    profiles.save()
    print(f"{'Replaced' if replacing else 'Added'} {pid}: {options.label}: {describe(settings, key)}")
    print(f'in {profiles.path}. Restart Dune City to see it.')
    return 0


def remove(options):
    profiles = Profiles(options.config)
    keys = read_keys(profiles.keys_path)
    if not profiles.remove(options.id):
        raise Problem(f'no profile {options.id} in {profiles.path}')
    profiles.save()
    if keys.pop(options.id, None) is not None:
        write_keys(profiles.keys_path, keys)
    print(f'Removed {options.id} from {profiles.path}. Restart Dune City to update its menus.')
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
    """(passed, detail): one trivial decision, through the engine the game would use."""
    expected = dict(game_id=TEST_GAME, turn_id=0, orders=[])
    system = ('This is a connection check for a Dune City agent profile, not a game. Reply with exactly this JSON '
              'object and nothing else, no Markdown: ' + json.dumps(expected, separators=(',', ':')))
    prompt = 'Reply with the JSON object now.'
    engine = settings['engine']
    with tempfile.TemporaryDirectory(prefix='dunecity-agent-test-') as directory:
        directory = Path(directory)
        try:
            if engine in API_ENGINES:
                from agent_seat_api import make_client
                client = make_client(engine, key, settings['base_url'])
                text, usage, model, latency = client.complete(settings['model'], system, prompt, TEST_SECONDS,
                                                              directory / 'reply.json', TEST_GAME, settings['effort'])
                reply = loop.parse_decision(text, usage, model)
            else:
                call = argparse.Namespace(command=settings['command'], engine=engine, model=settings['model'] or None,
                                          effort=settings['effort'])
                command, stdin, kind = loop.engine_command(call, system, prompt, directory,
                                                           lambda: json.dumps(test_state(system)))
                raw, latency = loop.run_cli(command, stdin, directory / 'reply.json', directory / 'reply.stderr',
                                            TEST_SECONDS, kind)
                reply, usage, model = loop.decode_reply(raw, kind)
        except subprocess.TimeoutExpired:
            return False, f'no reply within {TEST_SECONDS} s'
        except FileNotFoundError as error:
            return False, f'{error.filename} is not on the configured path'
        except (ValueError, RuntimeError, OSError) as error:
            stderr = directory / 'reply.stderr'
            # An error with a cause already says why (a CLI's own message, bad JSON); a bare exit status gets stderr.
            tail = stderr.read_text(errors='replace').strip()[-400:] if stderr.exists() and error.__cause__ is None else ''
            detail = str(error).replace(f'; see {stderr}', '')
            return False, detail + (f'\n    {tail}' if tail else '')
    if reply.get('game_id') != TEST_GAME or reply.get('turn_id') != 0 or not isinstance(reply.get('orders'), list):
        return False, 'it replied, but not with the requested JSON: ' + json.dumps(reply)[:200]
    return True, f"{latency:.1f} s, model {model or 'not reported'}"


def test(options):
    profiles = Profiles(options.config)
    keys = read_keys(profiles.keys_path)
    rows = {settings['id']: (settings, problems) for settings, problems in profiles.read_all()}
    ids = options.ids or list(rows)
    if not ids:
        raise Problem(f'no profiles in {profiles.path}: run dunecity-agent setup')
    path = profiles.setting('path')
    if path:
        os.environ['PATH'] = path  # The model CLIs are found the way the game finds them.
    loop = load_live().loop
    failed = 0
    for pid in ids:
        settings, problems = rows.get(pid, (None, ['no such profile']))
        if not problems and settings['engine'] in API_ENGINES and not keys.get(pid) and not settings['base_url']:
            problems = ['no API key stored: dunecity-agent add --replace with --api-key-env or --api-key-stdin']
        if problems:
            passed, detail = False, '; '.join(problems)
        else:
            print(f"{pid}: {settings['label']}: asking {describe(settings, keys.get(pid))} ...", flush=True)
            passed, detail = test_profile(loop, settings, keys.get(pid))
        print(f"{'ok' if passed else 'FAILED'} {pid}: {detail}", flush=True)
        failed += not passed
    return 1 if failed else 0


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
            raise Problem(f'no profile {options.profile} in {profiles.path}')
        settings, problems = read_profile(options.profile, values)
        if problems:
            raise Problem(f"profile {options.profile}: {'; '.join(problems)}")
        engine, key, client = settings['engine'], None, None
        if engine in API_ENGINES:
            from agent_seat_api import make_client
            key = read_keys(profiles.keys_path).get(options.profile)
            if not key and not settings['base_url']:
                raise Problem(f'no API key stored for profile {options.profile}: dunecity-agent add --replace '
                              '--api-key-env VARIABLE stores one')
            client = make_client(engine, key, settings['base_url'])
        live = load_live()
        game = AttachedGame(options.read_fd, options.write_fd, options.game_id, results)
    except GameClosed as error:
        print(f'dunecity-agent: {error} before play began', file=sys.stderr)
        return 0
    except (Problem, ValueError, RuntimeError, OSError) as error:
        print(f'dunecity-agent: cannot play: {error}', file=sys.stderr)
        return 1
    args = live.build_parser().parse_args(['--results', str(results)])
    args.engine, args.model, args.effort = engine, settings['model'] or None, settings['effort']
    args.command = settings['command'] if engine == 'command' else None
    args.mode, args.think_seconds, args.poll_seconds = settings['mode'], settings['think_seconds'], settings['poll_seconds']
    args.strategy, args.api_client = 'standing', client
    args.house, args.profile, args.label = options.house, settings['id'], settings['label']
    print(f"{settings['label']} ({settings['id']}: {describe(settings, key)}) plays {options.house} in game "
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
    common.add_argument('--config', type=Path, help=f'the profile file (default: {CONFIG_NAME} in the game\'s user directory)')
    commands = top.add_subparsers(dest='action', metavar='COMMAND', required=True)
    item = commands.add_parser('setup', parents=[common], help='find model CLIs and API keys; write the profiles',
                               description='Write [General] (this Python and a PATH) and a profile for each model CLI '
                                           'found on that PATH and each API key in the environment.')
    item.add_argument('--yes', action='store_true', help='take every default without asking')
    item.add_argument('--path', help='the PATH the game gives the agent (default: this PATH and the usual places)')
    item.add_argument('--replace', action='store_true', help='overwrite profiles with the same ids')
    item.add_argument('--openai-model', help='with OPENAI_API_KEY set: add an OpenAI profile for this model')
    item.set_defaults(run=setup)
    commands.add_parser('list', parents=[common], help='show the profiles').set_defaults(run=list_profiles)
    item = commands.add_parser('add', parents=[common], help='add or replace one profile')
    item.add_argument('--id', required=True, help='letters, digits, dots, dashes or underscores (1..40)')
    item.add_argument('--label', required=True, help="the name in the game's AI menus (1..32 characters)")
    item.add_argument('--engine', required=True, choices=ENGINES)
    item.add_argument('--model', default='', help="the engine's model (empty: the CLI's default; API engines need one)")
    item.add_argument('--effort', choices=EFFORTS, default='low')
    item.add_argument('--mode', choices=MODES, default='timebox',
                      help='timebox: one decision at a time; relay: up to four overlapping planners')
    item.add_argument('--think-seconds', type=int, default=30, help='timebox: the cap on each model call (5..300)')
    item.add_argument('--poll-seconds', type=float, help='seconds between standing-plan checks (0.2..10, default 1)')
    item.add_argument('--base-url', help='openai: an OpenAI-compatible endpoint instead of https://api.openai.com/v1')
    item.add_argument('--command', help="command engine: a decision command reading the state on standard input and "
                                        "writing the decision JSON; '{model}' expands")
    keys = item.add_mutually_exclusive_group()
    keys.add_argument('--api-key-env', metavar='VARIABLE', help='store the API key held in this environment variable')
    keys.add_argument('--api-key-stdin', action='store_true', help='store the API key read from standard input')
    item.add_argument('--replace', action='store_true', help='overwrite a profile with this id')
    item.set_defaults(run=add)
    item = commands.add_parser('remove', parents=[common], help='remove one profile and its key')
    item.add_argument('id')
    item.set_defaults(run=remove)
    item = commands.add_parser('test', parents=[common], help='one trivial decision from each profile (or the ones named)')
    item.add_argument('ids', nargs='*', metavar='ID')
    item.set_defaults(run=test)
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
        code = options.run(options)
    except Problem as error:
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
