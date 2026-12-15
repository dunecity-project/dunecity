"""Bounded, evidence-tagged playbooks; one current document per scope in dunecity-play."""
import argparse
from datetime import date
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import sys
from agent_seat import open_trace
import agent_seat_platform

MAX_LESSONS = 5
MAX_TEXT = 260
MAX_GAMES = 12
MAX_BOOK_BYTES = 3200
MAX_PROMPT_BYTES = 6500


def load_module(name, filename):
    spec = importlib.util.spec_from_file_location(name, Path(__file__).with_name(filename))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def scope_for(setup):
    return '|'.join(str(setup.get(k, '')) for k in ('mod', 'map', 'enemy_difficulty'))


def document_id(scope):
    return 'agent-seat-playbook:' + ('general' if scope == 'general' else hashlib.sha256(scope.encode()).hexdigest()[:24])


def status(lesson):
    if lesson['contradicts']:
        return 'demoted'
    return 'supported' if len(lesson['supports']) >= 2 else 'hypothesis'


def update_book(book, proposals, game_id, updated):
    """One game is one vote; keys/text duplicates merge, contradictory evidence demotes."""
    lessons = [dict(row, supports=list(row['supports']), contradicts=list(row['contradicts']))
               for row in book.get('lessons', [])]
    for proposal in proposals:
        key, text, stance = proposal['key'], ' '.join(proposal['text'].split()), proposal['stance']
        if not re.fullmatch(r'[a-z0-9-]{1,48}', key) or not text or len(text) > MAX_TEXT:
            raise ValueError('Lesson requires a short stable key and concrete text <=260 characters')
        if stance not in ('support', 'contradict'):
            raise ValueError('Lesson stance must be support or contradict')
        folded = text.casefold()
        found = next((row for row in lessons if row['key'] == key or row['text'].casefold() == folded), None)
        if found is None:
            if stance == 'contradict':
                raise ValueError('Contradiction must name an existing lesson')
            found = dict(key=key, text=text, supports=[], contradicts=[])
            lessons.append(found)
        side = 'supports' if stance == 'support' else 'contradicts'
        opposite = 'contradicts' if stance == 'support' else 'supports'
        if game_id not in found[opposite] and game_id not in found[side]:
            found[side].append(game_id)
            found[side] = found[side][-MAX_GAMES:]
        found['updated'] = updated
    # Keep useful current lessons ahead of explicitly demoted ones; never accumulate episodes.
    lessons.sort(key=lambda row: (status(row) != 'demoted', len(row['supports']), row['updated']), reverse=True)
    return dict(updated=updated, lessons=lessons[:MAX_LESSONS])


def render_book(scope, book):
    header = f"Curated playbook: {scope}\nUpdated {book.get('updated', 'never')}. Empirical lessons are not rules.\n"
    lines = [header]
    for lesson in book.get('lessons', []):
        line = (f"- [{status(lesson)}; {lesson['updated']}] {lesson['text']} "
                f"Support:{','.join(lesson['supports']) or '-'}; against:{','.join(lesson['contradicts']) or '-'}\n")
        if len((''.join(lines) + line).encode()) > MAX_BOOK_BYTES:
            break  # Keep complete lessons and complete evidence IDs, never a chopped assertion.
        lines.append(line)
    return ''.join(lines)


def read_books(directory):
    path = Path(directory) / 'playbooks.json'
    return json.loads(path.read_text()) if path.exists() else {}


def load_prompt(directory, setup):
    books = read_books(directory)
    text = '\n'.join(render_book(scope, books.get(scope, {})) for scope in ('general', scope_for(setup)))
    if len(text.encode()) > MAX_PROMPT_BYTES:
        raise ValueError('Playbook prompt bound exceeded')
    return text


def frozen_prompt(path):
    text = Path(path).read_text()
    if len(text.encode()) > MAX_PROMPT_BYTES:
        raise ValueError('Frozen playbook prompt bound exceeded')
    return text


def game_evidence(directory, score):
    """Read native observations, not accepted intent: first births/sightings and income curve."""
    own_seen, enemy_seen, times = set(), set(), []
    own_built, enemy_built, enemy_peaks = [], [], {}
    last_bucket = -1
    with open_trace(directory) as stream:
        for line in stream:
            state = json.loads(line)['data']
            if 'economy' not in state or 'seconds' not in state:
                continue
            seconds = state['seconds']
            for group, seen, target in (('buildings', own_seen, own_built), ('enemy_buildings', enemy_seen, enemy_built)):
                for building in state.get(group, []):
                    if building['id'] not in seen:
                        seen.add(building['id'])
                        target.append(dict(seconds=round(seconds, 1), name=building['name'], at=building['at']))
            for item, row in state.get('enemy_army', {}).items():
                enemy_peaks[row['name']] = max(enemy_peaks.get(row['name'], 0), row['count'])
            bucket = int(seconds // 120)
            if bucket != last_bucket:
                e = state['economy']
                times.append(dict(seconds=round(seconds, 1), income_per_minute=e['mean_income_per_minute'],
                                  refineries=e['refineries'], harvesters=e['harvesters'],
                                  army_built=e['army_value_built'], army_lost=e['army_value_lost'],
                                  enemy_army=state.get('enemy_army', {})))
                last_bucket = bucket
    return dict(game_id=score['game_id'], setup=score['run'], outcome=score['outcome'],
                execution_status=score['execution_status'], scorecard=score['scorecard'],
                own_building_first_seen=own_built, enemy_building_first_seen=enemy_built,
                enemy_army_peak_counts=enemy_peaks, income_curve=times,
                observation_limits='Birth/sighting timestamps are first native observation, not exact enemy build orders; fog may hide enemy assets.')


REVIEW_INSTRUCTIONS = """You review a real DuneCity builder-seat match. No tools, no invented facts.
Use the management report, score and native first-observation timeline to explain what was built
when, delivered income curve, exchange ratio, enemy composition/actions and why the result occurred.
Distinguish observed facts from causal hypotheses, starting assets from builds, and lost/time_limit
from an infrastructure abort. A high income or surviving army is not victory. Do not infer hidden
opponents or exact orders from sightings. The win condition is native enemy elimination.
Return ONLY JSON: {"analysis":"short evidence-based review", "general":[], "match":[]}.
Each list contains at most 2 lessons: {"key":"stable-short-key","text":"concrete actionable
hypothesis, <=260 characters","stance":"support" or "contradict"}. Keys must be 1..48 lowercase
ASCII letters, digits or hyphens only. Reuse existing keys for the same claim; do not paraphrase
duplicates. Prefer evaluating existing lessons over adding another.
Contradict existing claims when evidence goes against them; do not silently add the opposite claim.
Only mark support if THIS game actually exercised the recommendation with relevant observed evidence.
Native house 0 is Harkonnen and house 1 is Atreides. Qualify faction-dependent advice explicitly; these are not a faction mirror.
Do not claim a lesson is proven. The updater attaches this game's real ID, date and support count.
Empty lists are appropriate when evidence is inconclusive. Never recommend fixed map object IDs.
"""


def review_game(results, directory, *, model='openai-codex/gpt-6.1-sol', timeout=120):
    results, directory = Path(results), Path(directory)
    score = json.loads((results / 'score.json').read_text())
    evidence = game_evidence(results, score)
    (results / 'review-evidence.json').write_text(json.dumps(evidence, indent=2) + '\n')
    report = (results / 'report.md').read_text()
    sections = report.split('## ')
    # Bound reviewer input while retaining the whole trajectory and final report.
    stride = max(1, (len(report.encode()) + 23999) // 24000)
    selected = sections[::stride]
    if sections[-1] not in selected:
        selected.append(sections[-1])
    directory.mkdir(parents=True, exist_ok=True)
    with (directory / '.lock').open('w') as lock:
        agent_seat_platform.lock(lock)
        books = read_books(directory)
        scope = scope_for(score['run'])
        current = {key: books.get(key, {}) for key in ('general', scope)}
        payload = dict(evidence=evidence, current_playbooks=current, management_report='## '.join(selected))
        loop = load_module('seat_review_loop', 'agent-seat-loop.py')
        command = ['omp', '-p', '--mode', 'json', '--no-extensions', '--no-tools', '--tools', '', '--no-session',
                   '--no-context-files', '--no-rules', '--no-skills', '--thinking', 'low', '--model', model,
                   '--cwd', str(results), '--system-prompt', REVIEW_INSTRUCTIONS]
        history_file = results / 'review-attempts.json'
        history = json.loads(history_file.read_text()) if history_file.exists() else []
        today = date.today().isoformat()
        for attempt in range(2):
            number = sum(1 for _ in results.glob('review*.agent.json')) + 1
            stem = 'review' if number == 1 else f'review-attempt-{number}'
            raw, latency = loop.run_command(command + [json.dumps(payload)], None,
                                            results / f'{stem}.agent.json', results / f'{stem}.stderr', timeout)
            review = usage = actual_model = error = None
            try:
                review, usage, actual_model = loop.decode_reply(raw, 'omp')
                if not isinstance(review, dict) or not isinstance(review.get('analysis'), str) or not review['analysis'].strip():
                    raise ValueError('Post-game review requires an object with string analysis')
                for key in ('general', 'match'):
                    if not isinstance(review.get(key), list) or len(review[key]) > 2:
                        raise ValueError('Post-game review allows at most two proposals per scope')
                    if any(not isinstance(proposal, dict) or any(not isinstance(proposal.get(field), str)
                           for field in ('key', 'text', 'stance')) for proposal in review[key]):
                        raise ValueError('Every lesson requires string key, text and stance fields')
                # Validate both scopes before publishing either; malformed lessons are not evidence.
                updates = {key: update_book(books.get(key, {}), proposals, score['game_id'], today)
                           for key, proposals in (('general', review['general']), (scope, review['match']))}
            except ValueError as failure:
                error = failure
            history.append(dict(model=actual_model, usage=usage, latency_seconds=latency,
                                response=f'{stem}.agent.json', error=str(error) if error else None))
            history_file.write_text(json.dumps(history, indent=2) + '\n')
            if error is None:
                break
            if attempt == 1:
                skipped = dict(status='skipped', game_id=score['game_id'],
                               analysis='No lesson published: curator replies remained malformed after correction.',
                               general=[], match=[], error=str(error), model=actual_model, usage=usage,
                               latency_seconds=sum(row['latency_seconds'] for row in history),
                               attempts=history, receipts={})
                (results / 'review.json').write_text(json.dumps(skipped, indent=2) + '\n')
                (results / 'playbook-after.txt').write_text(load_prompt(directory, score['run']))
                return skipped
            payload['format_feedback'] = dict(error=str(error), previous_review=review,
                constraints='Keys: lowercase ASCII letters/digits/hyphens, 1..48 characters; text: 1..260 characters; at most two lessons per scope; contradictions must name an existing key.')
        memory = load_module('seat_play_memory', 'agent-seat-memory.py').PlayMemory(timeout)
        receipts = {}
        # Even an inconclusive review updates the one current dated document, never raw episodes.
        for key, book in updates.items():
            text = render_book(key, book)
            receipt = memory.call('sync_retain', dict(document_id=document_id(key), content=text,
                                  context='Current curated DuneCity builder playbook, replacing the prior document; not raw episodes.',
                                  tags=['kind:curated-playbook'], metadata=dict(scope=key, playbook_state=json.dumps(book))))
            if receipt.get('status') != 'completed':
                raise RuntimeError('Playbook memory write did not complete: ' + json.dumps(receipt))
            books[key] = book
            receipts[key] = receipt
        temporary = directory / 'playbooks.json.new'
        temporary.write_text(json.dumps(books, indent=2) + '\n')
        temporary.replace(directory / 'playbooks.json')
        (results / 'review.json').write_text(json.dumps(dict(**review, game_id=score['game_id'],
                                            model=actual_model, usage=usage,
                                            latency_seconds=sum(row['latency_seconds'] for row in history),
                                            attempts=history, receipts=receipts), indent=2) + '\n')
        (results / 'playbook-after.txt').write_text(load_prompt(directory, score['run']))
    return review


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--playbook-dir', type=Path, required=True)
    parser.add_argument('--model', default='openai-codex/gpt-6.1-sol')
    args = parser.parse_args()
    review_game(args.results, args.playbook_dir, model=args.model)


if __name__ == '__main__':
    main()
