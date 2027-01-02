"""The last question of a game: what the AI wants to remember in its next one, and what this interface should do better.

It is asked in the game's own chat once the result is safe, in every kind of game. The notes are all an AI takes from one
game to the next: they replace the ones it started with, and its next game starts with them. The improvements are for the
people who make Dune City and join the AI's other remarks in feedback.jsonl.
"""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import tempfile

import agent_seat_platform

ASKED, LONGEST = 3000, 4000  # Characters of notes: what the AI is told, and where longer ones are cut.
IMPROVEMENTS = 3
SHORTEST_GAME = 120  # Game seconds. A shorter game has nothing to teach.
ANSWER_SECONDS = 300  # For the answer: nobody waits for it.
SETTLE_SECONDS = 120  # For the answer that was still on its way when a live game ended.

STARTED_WITH = """
play_knowledge holds YOUR NOTES FROM EARLIER GAMES. Those games may have had another map, house or opponent. Use what fits
this one. Where the notes and the rules or reports of this game disagree, this game is right.
"""

ALONE = ('You have just played a game of Dune City. You chose the buildings, units and upgrades of one house; QuantBot led its '
         'army. The pages below are the record of that game.\n')

QUESTION = """THE GAME IS OVER. {outcome}
{facts}
One last question, about the whole game. No order counts any more. Answer as a JSON object with these fields:

{fields}

Reply ONLY a JSON object, no markdown or prose:
{{"game_id":{game_id},"turn_id":{turn_id},{example}}}
"""
NOTES = """"notes": what you want to remember in your next game. It starts in a new chat, perhaps with another map, house or
opponent, and these notes are all you will have from your earlier games. At most {asked} characters.
- First what decided this game: what won or lost it, what cost you time or money, with the minute and the numbers.
- Then what you will do again and what you will do differently, as steps you can follow from the first minute on.
- Name the map, opponent or starting position when a lesson holds only there.
- No object IDs, and nothing that the rules and reports tell you in every game."""
EARLIER = """
They replace the notes you had before. Keep what still holds, correct what this game disproved. The notes you had:
<<<
{earlier}
>>>"""
WISHES = """"improvements": what would have let you play better, for the people who make this interface: the reports, the orders,
the rules text, the timing, and QuantBot, which led your army. At most {most}, the one that cost you most first. For example
information you lacked or had to work out yourself, an order you needed and did not have, a refusal that did not say what to
do instead, a text that misled you, or something QuantBot did against your plan. Give the evidence from this game, with the
minute and numbers, and the smallest change that would have helped. Leave out your own mistakes and wishes for an easier
game. [] when nothing stood in your way."""
REPORTED = '\nYou have reported these already, so leave them out: '
CORRECTION = ('FORMAT CORRECTION: that answer could not be read: {why}. Send it again as one JSON object with "game_id", "turn_id" '
              'and {names}. Inside a text, write a line break as \\n and a quotation mark as \\". No explanation or markdown.')


def question(outcome, facts, game_id, turn_id, *, earlier=None, reported=()):
    """The question. earlier is what the notes said so far, or None when no game comes after this one."""
    fields = [WISHES.format(most=IMPROVEMENTS) + (REPORTED + ' | '.join(reported) if reported else '')]
    example = ('"improvements":[{"category":"state|orders|timing|rules text|QuantBot|other","severity":"minor|significant|'
               'game-changing","intent":"what you wanted to do","obstacle":"what stood in the way, with the evidence",'
               '"suggestion":"the smallest fix"}]')
    if earlier is not None:
        fields.insert(0, NOTES.format(asked=f'{ASKED:,}') + (EARLIER.format(earlier=earlier) if earlier else ''))
        example = '"notes":"...",' + example
    return QUESTION.format(outcome=outcome, facts='\n'.join(facts), fields='\n\n'.join(fields), example=example,
                           game_id=json.dumps(game_id), turn_id=turn_id)


def correction(why, notes):
    return CORRECTION.format(why=why, names='"notes" and "improvements"' if notes else '"improvements"')


def answer(reply):
    """(the notes or '', the improvements) in a reply; None for a reply with neither field."""
    notes, rows = reply.get('notes'), reply.get('improvements')
    if isinstance(notes, list):  # One line for each lesson.
        notes = '\n'.join(line for line in notes if isinstance(line, str))
    if not isinstance(notes, str) and not isinstance(rows, list):
        return None
    return cut(notes if isinstance(notes, str) else ''), rows[:IMPROVEMENTS] if isinstance(rows, list) else []


def cut(text):
    """The notes as they are kept: no longer than LONGEST, and whole lines or sentences."""
    text = ''.join(c for c in text if c.isprintable() or c == '\n').strip()
    if len(text) <= LONGEST:
        return text
    text = text[:LONGEST]
    end = max(text.rfind('\n'), text.rfind('. ') + 1)
    return text[:end if end > LONGEST * 0.7 else LONGEST].rstrip()


def load(path):
    """The notes in a file, or '' without one."""
    try:
        return cut(Path(path).read_text(encoding='utf-8', errors='replace'))
    except (OSError, TypeError):
        return ''


def save(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    part = tempfile.NamedTemporaryFile('w', dir=path.parent, prefix='.' + path.name, delete=False, encoding='utf-8')
    try:
        with part:
            part.write(text + '\n')
        os.replace(part.name, path)
    finally:
        Path(part.name).unlink(missing_ok=True)


@contextmanager
def held(path):
    """The notes in path, which nobody else rewrites meanwhile: an AI that plays several houses of one game is asked about
    one after the other. None without a path."""
    if path is None:
        yield None
        return
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.with_name(f'.{path.name}.lock').open('a') as handle:
        agent_seat_platform.lock(handle)
        yield load(path)
