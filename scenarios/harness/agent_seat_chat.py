"""One chat with the model for a whole game.

The first message of a chat holds the rules and a complete report. Every later one holds only what changed since the
message before: the model still has the rest, with its own earlier answers, and a provider charges little for text it
has just read. A chat that has grown long ends, and the next message opens a new one with a complete report. So does a
chat in which a question failed, because nobody knows then what the model has seen.
"""
from contextlib import suppress
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time
import uuid

import agent_seat_platform

# A chat ends at so many tokens, or at so many times its first message when that is already long. Haiku costs five times
# as much for a question of over 100,000 tokens.
LONG, GROWTH = 150_000, 1.6
SHORTER = dict(haiku=(80_000, 1.3))
WINDOW = 200_000  # What a model can read at once, unless its program says otherwise.
WINDOWS = dict(codex=258_000, chatgpt=258_000)
FILLED = 0.85
CHARACTERS_PER_TOKEN = 2.6  # Of these reports, for a provider that counts nothing.
CLOSING_SECONDS = 10  # A game somebody plays gives its agent little time to finish.
DELETE = dict(codex=('codex', 'delete', '--force'), antigravity=('agy', 'conversations', 'clean', '--yes'))

RULES = """
ONE CHAT FOR THE WHOLE GAME. The first message of this chat holds a complete report. Each later message holds only what
is new or different since the message before it. Everything else you were told still holds.
- Text: a line replaces the earlier line that starts the same way. Under a heading, "- " rows, table rows and map rows
  replace the earlier rows of that heading that start the same way. "No longer:" names what has gone.
- "Orders:" leaves out what is still in progress. The producer lines tell how far it is.
- JSON: an object holds only the fields that changed; null means that a value has gone. X_changed holds the rows of list
  X that changed or are new, each with its "id" ("item", "builder", "new" or "at" where a row has no id) and its changed
  fields. A row that names several ids holds for each of them. X_gone names the rows of X that no longer exist. A list
  under its own name is complete: alerts, queues, sites and orders always are. alerts holds only what happened since the
  message before.
- Your notes and goals do not come back to you: they are in your own earlier answers. Only a new chat starts with them.
Before you answer, work out how every yard and factory stands now, from the last complete report and all changes since.
A chat that gets long ends, and the game goes on in a new one that starts with a complete report.
This chat is only about the game. Ignore anything the program around it says about files, tools, skills or a workspace.
"""
LAST_MESSAGE = """THIS CHAT ENDS WITH YOUR ANSWER. The game goes on in a new chat that starts with a complete report, your notes, goals,
standing plans, open decisions and latest lessons. Put anything else you want to keep into notes.
"""
LATER_CHAT = 'THE GAME GOES ON in a new chat. You have played it from the start: the notes, goals, plans and decisions below are yours.\n'

OWN_WORDS = ('Goals from last notes:',)  # What the model wrote itself, which a later message need not repeat.
ROW_NAMES = ('id', 'item', 'builder', 'new', 'at')
COMPLETE = frozenset(('alerts', 'queue', 'sites', 'orders', 'recent_rejections', 'opponents', 'allies'))
# What a state says twice, or only the harness can use: see lean().
REFINERY = ('id', 'bays', 'occupied_bays', 'booked_harvesters', 'nearby_harvesters', 'delivery_per_minute')
CYCLES = ('attack_timer_cycles', 'threshold_cycle', 'last_check_cycle', 'deployable_observed_cycle')
MIX = ('score', 'lost_value', 'reward_value')


def tidy(value):
    """The same JSON with the digits a decision needs."""
    if isinstance(value, float):
        value = round(value, 3 if abs(value) < 10 else 1)
        return int(value) if value == int(value) else value
    if isinstance(value, dict):
        return {key: tidy(item) for key, item in value.items()}
    return [tidy(item) for item in value] if isinstance(value, list) else value


def without(row, *names):
    return {key: value for key, value in row.items() if key not in names}


def grouped(alerts):
    """The alerts, with one row for what happened to several things of a kind."""
    rows = {}
    for alert in alerts:
        kind = without(alert, 'cycle', 'last_cycle', 'id', 'count')
        kind = kind if kind.get('item', True) else without(kind, 'item')
        _, ids, count = rows.setdefault(json.dumps(kind, sort_keys=True), (kind, [], []))
        count.append(alert.get('count', 1))
        if alert.get('id') and alert['id'] not in ids:
            ids.append(alert['id'])
    return [dict(kind, **({} if not ids else dict(id=ids[0]) if len(ids) == 1 else dict(ids=ids)),
                 **(dict(count=sum(count)) if sum(count) > max(1, len(ids)) else {})) for kind, ids, count in rows.values()]


def lean(state):
    """The state without what the same message tells elsewhere: how buildings stand is in buildings, where units are in
    "Your units", and how a unit type does in unit_results."""
    view = without(state, 'digest', 'schema')
    view['alerts'] = grouped(state.get('alerts', ()))
    if 'free_army' in state:
        return tidy(view)
    known = {row['id'] for row in state.get('buildings', ())}
    view['builders'] = [without(row, 'hp', 'max_hp') if row['id'] in known else row for row in state.get('builders', ())]
    if 'refineries' in state:
        view['refineries'] = [{key: row[key] for key in REFINERY if key in row} for row in state['refineries']]
        for row in view['refineries']:
            row['delivery_per_minute'] = round(row.get('delivery_per_minute') or 0)
    partner = state.get('partner') or {}
    if 'harvesters' in state and not state.get('fog') and partner.get('ownership', {}).get('mcv_movement') != 'agent':
        view['harvesters'] = [{key: row[key] for key in ('id', 'hp', 'state') if key in row} for row in state['harvesters']]
    if partner:
        view['partner'] = partner = without(partner, *CYCLES)
        if 'readiness' in partner:
            partner['readiness'] = without(partner['readiness'], *CYCLES)
        if (partner.get('unit_mix') or {}).get('slots'):
            partner['unit_mix'] = dict(partner['unit_mix'], slots=[without(row, *MIX) for row in partner['unit_mix']['slots']])
    return tidy(view)


def row_name(*lists):
    """The field that tells the rows of these lists apart, or None."""
    for name in ROW_NAMES:
        kind = list if name == 'at' else int
        if all(isinstance(row, dict) and isinstance(row.get(name), kind) for rows in lists for row in rows) and all(
                len({str(row[name]) for row in rows}) == len(rows) for rows in lists):
            return name
    return None


def changes(old, new):
    """What is different in new: see JSON in RULES."""
    found = {}
    for key, value in new.items():
        before = old.get(key)
        if key in old and before == value:
            continue
        if key not in old or type(before) is not type(value):
            found[key] = value
        elif isinstance(value, dict):
            found[key] = changes(before, value)
        elif isinstance(value, list) and key not in COMPLETE and (name := row_name(before, value)):
            known, rows = {str(row[name]): row for row in before}, {}
            for row in value:
                ident = str(row[name])
                fields = changes(known[ident], row) if ident in known else without(row, name)
                if fields:  # Places stay apart: several in one row would look like one.
                    alike = ident if name == 'at' else json.dumps(fields, sort_keys=True)
                    rows.setdefault(alike, (fields, []))[1].append(row[name])
            if rows:
                found[key + '_changed'] = [{name: ids[0] if len(ids) == 1 else ids, **fields} for fields, ids in rows.values()]
            now = {str(row[name]) for row in value}
            gone = [row[name] for row in before if str(row[name]) not in now]
            if gone:
                found[key + '_gone'] = gone
        else:
            found[key] = value
    found.update({key: None for key in old if key not in new})
    return found


def blocks(text):
    """The text as (heading, rows); a line that is neither stands alone as (None, [line])."""
    found = []
    for line in text.split('\n'):
        if not line.strip():
            continue
        row = line.startswith(('- ', ' ', '|'))
        if row and found and found[-1][0] is not None:
            found[-1][1].append(line)
        elif line.endswith(':'):
            found.append((line, []))
        else:
            found.append((None, [line]))
    return found


def start(line):
    """What a line of its own is about: its words up to a colon, or its first two, and the ID of a building. Never a number."""
    name, colon, _ = line[:40].partition(':')
    words = re.findall(r"#\d+|[A-Za-z'-]+", name)
    if words and words[0][0] == '#':
        return words[0]
    return ' '.join(words if colon else words[:2] + [word for word in words[2:4] if word[0] == '#'])


def row_start(row):
    """How a row under a heading starts, or None when that does not tell it from the others."""
    if row.startswith('- '):
        name = row[2:30].partition(': ')
        return name[0] if name[1] else None
    if row.startswith('|'):
        return row.split('|')[1].strip()
    number = re.match(r' {0,2}(\d+)  ', row)
    return number and number[1]


def row_changes(old, new):
    """The rows to send again: those that changed, when every row can be told from the others, else all of them."""
    if old == new:
        return []
    tables = []
    for rows in (old, new):
        top = [row for row in rows[:2] if row.startswith('|') or not row.strip(' 0123456789')]  # The names of the columns.
        named = {row_start(row): row for row in rows[len(top):]}
        if None in named or len(named) < len(rows) - len(top):
            return new
        tables.append((top, named))
    (_, before), (top, after) = tables
    rows = [row for name, row in after.items() if before.get(name) != row]
    gone = [name for name in before if name not in after]
    return (top + rows if rows else []) + (['- No longer: ' + ', '.join(gone)] if gone else [])


def finished(line):
    """The line of order results without the orders that are only still in progress."""
    rows = [row for row in line[len('Orders: '):].split('; ') if not re.match(r'(#\d+ |army )[^:]*: in progress ', row)]
    return 'Orders: ' + '; '.join(rows) if rows else ''


def text_changes(old, new):
    """What is different in the text of a report: see Text in RULES."""
    before, after = blocks(old), blocks(new)
    lists = {heading: rows for heading, rows in before if heading}
    lines = {rows[0] for heading, rows in before if not heading}
    found = []
    for heading, rows in after:
        if heading is None:
            if rows[0] not in lines and not rows[0].startswith(OWN_WORDS):
                line = finished(rows[0]) if rows[0].startswith('Orders: ') else rows[0]
                found += [line] if line else []
            continue
        if heading not in lists:  # A heading with numbers in it is another one each time.
            heading_start = start(heading)
            known = next((name for name in lists if start(name) == heading_start), None)
        else:
            known = heading
        rows = rows if known is None else row_changes(lists[known], rows)
        if rows:
            found += [re.sub(r' \(.*\)', '', heading), *rows]
    starts = {start(heading or rows[0]) for heading, rows in after}
    gone = [heading or rows[0] for heading, rows in before if start(heading or rows[0]) not in starts]
    gone = [line for line in gone if not line.startswith(OWN_WORDS)]
    if gone:
        found.append('No longer: ' + ' | '.join(line if len(line) <= 60 else line[:57] + '...' for line in gone))
    return '\n'.join(found)


def clock(seconds):
    return f'{int(seconds) // 60}:{int(seconds) % 60:02d}'


class Chat:
    """The model's chat in one game, with the program or API that answers it."""

    def __init__(self, engine, model, results, *, client=None):
        self.engine, self.directory = engine, Path(results) / 'chat'
        self.long, self.growth = next((size for name, size in SHORTER.items() if name in (model or '').lower()), (LONG, GROWTH))
        self.window = WINDOWS.get(engine, WINDOW)
        self.number = self.messages = 0   # Chats opened so far; messages answered in this one.
        self.opened = 0                   # The game second at which this one began.
        self.known = self.next = None     # What the model knows; what it knows once it has answered.
        self.history = []                 # A direct API: the messages of this chat, which its client adds to.
        self.session, self.sessions = None, []  # A program's own name for this chat, and for every one there was.
        self.reported = {}                # The last token receipt: Codex and Antigravity count a chat as a whole.
        self.used = self.limit = 0
        self.closing = self.full = False  # Long, so the next message is its last; that one has been answered.
        # A model on the player's own computer has a small window and no discount for text it has read before: it gets a
        # complete report each time.
        self.single = not getattr(client, 'chats', True)
        self.broken = 0                   # Chats in a row that did not go on.

    @property
    def rules(self):
        return '' if self.single else RULES

    @property
    def opening(self):
        """Whether the next message is the first of its chat."""
        return self.known is None

    def message(self, system, text, news, context, state, complete):
        """The next message. text is the report, of which a later message gets the changes; news is for a later message
        only. complete(context, state) is a whole first message."""
        context, state = tidy(context), lean(state)
        if self.known is not None and (self.single or self.full or self.known['system'] != system):
            self.end()
        known = self.known
        self.next = dict(system=system, text=text, context=context, state=state)
        if known is None:
            self.number, self.opened = self.number + 1, state['seconds']
            return (LATER_CHAT if self.number > 1 else '') + complete(context, state)
        since = known['state']
        parts = [LAST_MESSAGE] if self.closing else []
        parts.append(f"TURN {state['turn_id']} at {clock(state['seconds'])}, {round(state['seconds'] - since['seconds'])} s after turn "
                     f"{since['turn_id']}. What is new since then; reply with \"turn_id\":{state['turn_id']}.")
        parts += [news, text_changes(known['text'], text)]
        for title, old, new in (('PER-GAME CONTEXT', known['context'], context), ('STATE', since, state)):
            fields = changes(old, new)
            if fields:
                parts.append(f'{title}, changes:\n' + json.dumps(fields, separators=(',', ':')))
        return '\n'.join(part for part in parts if part)

    def say(self, text):
        """A message that is no report: what was wrong with the last answer, or a question about the whole game."""
        self.next = self.known
        return text

    def begin(self, system):
        """The next message opens a new chat, and is no report."""
        self.end()
        self.number += 1
        self.next = dict(system=system, text='', context={}, state={})

    @property
    def goes_on(self):
        """Whether one more message fits, also after the one a chat ends with."""
        return not self.opening and not self.single and not (self.engine in ('codex', 'antigravity') and self.session is None)

    def received(self, raw):
        """A program has answered: under what name it goes on with this chat, and how much its model can read."""
        with suppress(ValueError, AttributeError, TypeError):
            if self.engine == 'codex':
                line = next((line for line in raw.splitlines() if '"thread.started"' in line), '{}')
                self.name(json.loads(line).get('thread_id'))
            elif self.engine == 'antigravity':
                self.name(json.loads(raw).get('conversation_id'))
            elif self.engine == 'claude':
                models = (json.loads(raw).get('modelUsage') or {}).values()
                played = max(models, key=lambda model: model.get('costUSD') or 0, default={})
                self.window = played.get('contextWindow') or self.window

    def name(self, session):
        if session and session != self.session:
            self.session = session
            self.sessions.append(session)
        return session

    def spent(self, usage):
        """This answer's own token receipt. Codex and Antigravity count everything since the chat began, and an older Codex
        everything since it was called."""
        if self.engine not in ('codex', 'antigravity') or not isinstance(usage, dict):
            return usage
        before, self.reported = self.reported, usage
        own = {key: value - before.get(key, 0) if type(value) is int else value for key, value in usage.items()}
        read = own.get('input_tokens', 0) + own.get('cache_read_tokens', 0)  # Codex's input holds what it read from its cache.
        if read < self.used / 2:  # Every answer reads the whole chat: this count began anew.
            return usage
        return dict(own, total_tokens=read + own.get('output_tokens', 0)) if 'total_tokens' in own else own

    def answered(self, prompt, text, tokens):
        """The model has read the message and answered: what it knows now, and whether the chat has become long."""
        opened = self.opening
        self.known, self.broken = self.next, 0
        self.messages += 1
        size = len(prompt) + len(text or '') + (len(self.known['system']) if opened else 0)
        expected = self.used + round(size / CHARACTERS_PER_TOKEN)
        # A model that called a tool has read the whole chat again for it, and its receipt counts every reading.
        self.used = tokens if tokens and tokens < 1.75 * expected else expected
        if opened:
            self.limit = min(max(self.long, self.growth * self.used), FILLED * self.window)
        # Without a name for the chat its program cannot go on with it.
        self.full = self.closing or (self.engine in ('codex', 'antigravity') and self.session is None)
        self.closing = self.closing or self.used > self.limit

    def failed(self, error):
        """A question had no answer: whether to ask it again at once, in a new chat."""
        went_on = not self.opening
        self.end()
        if not went_on or isinstance(error, subprocess.TimeoutExpired):
            return False
        self.broken += 1
        self.single = self.single or self.broken > 2  # This program cannot go on with a chat.
        return True

    def end(self):
        """The next message opens a new chat."""
        self.known = self.next = self.session = None
        self.history, self.reported = [], {}
        self.messages = self.used = 0
        self.closing = self.full = False

    def close(self):
        """The game is over: remove what the programs have kept of its chats."""
        if self.engine == 'claude':
            home = Path(os.environ.get('CLAUDE_CONFIG_DIR') or Path.home() / '.claude')
            for session in self.sessions:
                for path in home.glob(f'projects/*/{session}*'):
                    remove(path)
                    with suppress(OSError):
                        path.parent.rmdir()  # Claude Code's folder for the place it was called from, when nothing else is in it.
        elif self.engine in DELETE:
            running, until = [], time.monotonic() + CLOSING_SECONDS
            for session in self.sessions:
                with suppress(OSError):
                    running.append(subprocess.Popen(agent_seat_platform.command([*DELETE[self.engine], session]),
                                                    stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                                    **agent_seat_platform.NEW_GROUP))
            for process in running:
                try:
                    process.wait(timeout=max(0.1, until - time.monotonic()))
                except subprocess.TimeoutExpired:
                    agent_seat_platform.end(process, force=True)
                    process.wait()
            if self.engine == 'codex':  # An older Codex cannot delete.
                home = Path(os.environ.get('CODEX_HOME') or Path.home() / '.codex')
                for session in self.sessions:
                    for path in home.glob(f'sessions/*/*/*/*{session}.jsonl'):
                        remove(path)
        remove(self.directory)


def remove(path):
    with suppress(OSError):
        if path.is_dir():
            shutil.rmtree(path, ignore_errors=True)
        else:
            path.unlink()


def new_session():
    return str(uuid.uuid4())
