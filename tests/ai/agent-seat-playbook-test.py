#!/usr/bin/env python3
"""Curated learning must deduplicate evidence, demote contradictions and bound prompt size."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from agent_seat_playbook import MAX_LESSONS, MAX_PROMPT_BYTES, document_id, frozen_prompt, load_prompt, render_book, review_game, scope_for, status, update_book


def proposal(key='fund-income', text='Reserve a funded refinery expansion before committing all future income to military.', stance='support'):
    return dict(key=key, text=text, stance=stance)


class PlaybookTests(unittest.TestCase):
    def test_same_game_and_duplicate_text_do_not_confirm_or_duplicate(self):
        book = update_book({}, [proposal()], 'game-1', '2026-12-04')
        before = json.dumps(book)
        updated = update_book(book, [proposal(), proposal(key='different-key'),
                                     proposal(key='case-key', text='  RESERVE a funded refinery expansion before committing all future income to military.  ')],
                              'game-1', '2026-12-04')
        self.assertEqual(len(updated['lessons']), 1)
        self.assertEqual(status(updated['lessons'][0]), 'hypothesis')
        self.assertEqual(updated['lessons'][0]['supports'], ['game-1'])
        self.assertEqual(json.dumps(book), before)
        confirmed = update_book(updated, [proposal()], 'game-2', '2026-12-04')
        self.assertEqual(status(confirmed['lessons'][0]), 'supported')

    def test_order_counts_negation_and_faction_are_not_false_confirmation(self):
        pairs = [
            ('Build two refineries before three heavy factories.', 'Build three refineries before two heavy factories.'),
            ('Reserve two refineries and build cheap tanks before upgrading the heavy factory.',
             'Do not reserve two refineries and build cheap tanks before upgrading the heavy factory.'),
            ('Keep tank production >2 while defending the refinery.', 'Keep tank production <2 while defending the refinery.'),
            ('Use Atreides trikes before upgrading the light factory.', 'Use Harkonnen quads before upgrading the light factory.'),
        ]
        for first, second in pairs:
            with self.subTest(first=first):
                book = update_book({}, [proposal(key='first', text=first)], 'game-1', '2026-12-04')
                book = update_book(book, [proposal(key='second', text=second)], 'game-2', '2026-12-04')
                self.assertEqual({row['text'] for row in book['lessons']}, {first, second})
                self.assertTrue(all(status(row) == 'hypothesis' for row in book['lessons']))
                self.assertEqual({tuple(row['supports']) for row in book['lessons']}, {('game-1',), ('game-2',)})

    def test_non_ascii_claims_are_not_empty_duplicate_keys(self):
        first, second = '先建炼油厂再扩兵。', '先造坦克再增加电力。'
        book = update_book({}, [proposal(key='first', text=first)], 'game-1', '2026-12-04')
        book = update_book(book, [proposal(key='second', text=second)], 'game-2', '2026-12-04')
        text = render_book('map|hard', book)
        self.assertIn(first, text)
        self.assertIn(second, text)
        self.assertNotIn('[supported;', text)

    def test_contradiction_demotes_one_claim_instead_of_adding_opposite(self):
        book = update_book({}, [proposal()], 'game-1', '2026-12-04')
        book = update_book(book, [proposal()], 'game-2', '2026-12-04')
        book = update_book(book, [proposal(stance='contradict')], 'game-3', '2026-12-04')
        lesson = book['lessons'][0]
        self.assertEqual(len(book['lessons']), 1)
        self.assertEqual(status(lesson), 'demoted')
        self.assertEqual(lesson['contradicts'], ['game-3'])
        self.assertIn('demoted', render_book('map|hard', book))
        self.assertIn('game-1,game-2', render_book('map|hard', book))

    def test_unknown_contradiction_and_oversize_text_do_not_mutate(self):
        book = update_book({}, [proposal()], 'game-1', '2026-12-04')
        before = json.dumps(book)
        for bad in (proposal(key='unknown', text='An unrelated counterclaim.', stance='contradict'),
                    proposal(text='x' * 261)):
            with self.assertRaises(ValueError):
                update_book(book, [bad], 'game-2', '2026-12-04')
        self.assertEqual(json.dumps(book), before)

    def test_lesson_and_utf8_prompt_bounds_retain_complete_evidence(self):
        book = {}
        for i in range(50):
            book = update_book(book, [proposal(key=f'claim-{i}', text=f'Action {i}: ' + chr(0x4e00 + i) * 180)],
                               str(i).zfill(32), '2026-12-04')
        self.assertLessEqual(len(book['lessons']), MAX_LESSONS)
        setup = dict(mod='vanilla', map='map-a', enemy_difficulty='hard')
        with TemporaryDirectory() as directory:
            Path(directory, 'playbooks.json').write_text(json.dumps({'general': book, scope_for(setup): book}))
            prompt = load_prompt(directory, setup)
            self.assertLessEqual(len(prompt.encode()), MAX_PROMPT_BYTES)
            for line in prompt.splitlines():
                if line.startswith('- '):
                    self.assertRegex(line, r'Support:[0-9]{32}; against:-$')

    def test_map_and_difficulty_scope_cannot_leak_other_playbooks(self):
        setup = dict(mod='vanilla', map='map-a', enemy_difficulty='hard')
        other = dict(setup, enemy_difficulty='easy')
        book = update_book({}, [proposal(text='Unrelated map advice must stay out of this prompt.')], 'game-1', '2026-12-04')
        with TemporaryDirectory() as directory:
            Path(directory, 'playbooks.json').write_text(json.dumps({scope_for(other): book}))
            self.assertNotIn('Unrelated map advice', load_prompt(directory, setup))

    def test_game_id_lists_do_not_grow_without_bound(self):
        book = {}
        for i in range(100):
            book = update_book(book, [proposal()], f'game-{i}', '2026-12-04')
        self.assertLessEqual(len(book['lessons'][0]['supports']), 12)
        self.assertEqual(status(book['lessons'][0]), 'supported')

    def test_frozen_advice_does_not_change_with_future_reviews(self):
        setup = dict(mod='vanilla', map='map-a', enemy_difficulty='hard')
        with TemporaryDirectory() as directory:
            snapshot = Path(directory, 'input.txt')
            original = load_prompt(directory, setup)
            snapshot.write_text(original)
            book = update_book({}, [proposal()], 'future-game', '2026-12-04')
            Path(directory, 'playbooks.json').write_text(json.dumps({'general': book}))
            self.assertEqual(frozen_prompt(snapshot), original)
            self.assertNotIn('future-game', frozen_prompt(snapshot))
            snapshot.write_text('漢' * MAX_PROMPT_BYTES)
            with self.assertRaises(ValueError):
                frozen_prompt(snapshot)


class ReviewTests(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.results, self.books = self.root/'game', self.root/'books'
        self.results.mkdir()
        self.setup = dict(mod='vanilla', map='generated64', enemy_difficulty='hard')
        (self.results/'score.json').write_text(json.dumps(dict(game_id='review-game', run=self.setup)))
        (self.results/'report.md').write_text('## Final period\nObserved native economy and combat.\n')
        self.requests, self.published = [], []

    def run_review(self, replies):
        replies = iter(replies)
        def run(command, unused, destination, stderr, timeout):
            self.requests.append(json.loads(command[-1]))
            raw = json.dumps(next(replies))
            destination.write_text(raw)
            return raw, 1.0
        def publish(name, payload):
            self.published.append(payload)
            return dict(status='completed')
        loop = SimpleNamespace(run_command=run, decode_reply=lambda raw, engine: (json.loads(raw), {}, 'test-reviewer'))
        modules = {'agent-seat-loop.py': loop,
                   'agent-seat-memory.py': SimpleNamespace(PlayMemory=lambda timeout: SimpleNamespace(call=publish))}
        with patch('agent_seat_playbook.game_evidence', return_value=dict(game_id='review-game')), \
             patch('agent_seat_playbook.load_module', side_effect=lambda name, filename: modules[filename]):
            return review_game(self.results, self.books)

    def test_corrected_review_publishes_only_validated_scopes_and_real_game_evidence(self):
        bad = dict(analysis='First proposal is malformed.', general=[proposal('never-publish', 'First draft must not escape.')],
                   match=[proposal('oversize', 'x'*261)])
        good = dict(analysis='Corrected observed review.', general=[proposal()],
                    match=[proposal('protect-repair', 'Rebuild a lost Repair Yard before relying on a main wave.')])
        self.run_review([bad, good])
        books = json.loads((self.books/'playbooks.json').read_text())
        self.assertEqual([row['key'] for row in books['general']['lessons']], ['fund-income'])
        self.assertEqual(books[scope_for(self.setup)]['lessons'][0]['supports'], ['review-game'])
        self.assertTrue(all('First draft must not escape.' not in row['content'] for row in self.published))
        self.assertEqual({row['document_id'] for row in self.published},
                         {document_id('general'), document_id(scope_for(self.setup))})
        self.assertEqual(json.loads((self.results/'review.json').read_text())['analysis'], good['analysis'])
        self.assertIn('260', self.requests[1]['format_feedback']['error'])

    def test_two_bad_reviews_leave_existing_books_and_remote_documents_unchanged(self):
        self.books.mkdir()
        original = dict(general=update_book({}, [proposal()], 'earlier-game', '2026-12-04'))
        text = json.dumps(original)
        (self.books/'playbooks.json').write_text(text)
        first = dict(analysis='Unknown contradiction.', general=[proposal('draft', 'Do not publish this draft.')],
                     match=[proposal('absent', 'Unobserved claim.', 'contradict')])
        second = dict(analysis='Still malformed.', general=[], match=[proposal('oversize', 'x'*261)])
        skipped = self.run_review([first, second])
        self.assertEqual(skipped['status'], 'skipped')
        self.assertIn('260', skipped['error'])
        self.assertEqual((self.books/'playbooks.json').read_text(), text)
        self.assertEqual(self.published, [])
        self.assertEqual(json.loads((self.results/'review.json').read_text())['status'], 'skipped')
        self.assertEqual(len(json.loads((self.results/'review-attempts.json').read_text())), 2)


if __name__ == '__main__':
    unittest.main()
