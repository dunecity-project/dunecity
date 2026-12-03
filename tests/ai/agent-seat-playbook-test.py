#!/usr/bin/env python3
"""Curated learning must deduplicate evidence, demote contradictions and bound prompt size."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from agent_seat_playbook import MAX_LESSONS, MAX_PROMPT_BYTES, frozen_prompt, load_prompt, render_book, scope_for, status, update_book


def proposal(key='fund-income', text='Reserve a funded refinery expansion before committing all future income to military.', stance='support'):
    return dict(key=key, text=text, stance=stance)


class PlaybookTests(unittest.TestCase):
    def test_same_game_and_paraphrased_key_do_not_confirm_or_duplicate(self):
        book = update_book({}, [proposal()], 'game-1', '2026-12-04')
        before = json.dumps(book)
        updated = update_book(book, [proposal(), proposal(key='different-key')], 'game-1', '2026-12-04')
        self.assertEqual(len(updated['lessons']), 1)
        self.assertEqual(status(updated['lessons'][0]), 'hypothesis')
        self.assertEqual(updated['lessons'][0]['supports'], ['game-1'])
        self.assertEqual(json.dumps(book), before)
        confirmed = update_book(updated, [proposal()], 'game-2', '2026-12-04')
        self.assertEqual(status(confirmed['lessons'][0]), 'supported')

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


if __name__ == '__main__':
    unittest.main()
