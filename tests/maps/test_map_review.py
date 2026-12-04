#!/usr/bin/env python3
"""Offline integrity and selection regression tests for the community-map review tool."""
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'scripts/review-community-maps.py'
SPEC = importlib.util.spec_from_file_location('map_review', SCRIPT)
review = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(review)


class MapReviewTests(unittest.TestCase):
    def fixture(self, path='map.ini', size=None):
        data = b'[BASIC]\nAuthor=Fixture author\nLicense=CC-BY-SA\n[MAP]\nSizeX=32\nSizeY=32\n'
        digest = hashlib.sha256(data).hexdigest()
        raw = ('DUNEWORKSHOP1\nkind=map\nid=' + 'a' * 32 + '\nname=' + b'Fixture'.hex()
               + '\nbase=\nmod=\nfile=' + digest + ',' + str(len(data) if size is None else size)
               + ',' + path.encode().hex() + '\n').encode('ascii')
        row = dict(item_id='a' * 32, version=2, revision=hashlib.sha256(raw).hexdigest(),
                   catalogue_name='Fixture', base='', catalogue_mod_revision='')
        return row, raw, data, digest

    def transport(self, raw, data):
        def respond(route, fields):
            if route == 'manifest':
                return [('version', '2'), ('manifest', raw.hex())]
            self.assertEqual(route, 'blob')
            start = fields['offset']
            return [('data', data[start:start + fields['count']].hex())]
        return respond

    def test_selection_requires_both_population_and_start_thresholds(self):
        self.assertTrue(review.meets_popularity_rule(dict(plays=30, distinct_humans=10)))
        self.assertFalse(review.meets_popularity_rule(dict(plays=29, distinct_humans=10)))
        self.assertFalse(review.meets_popularity_rule(dict(plays=300, distinct_humans=9)))
        self.assertFalse(review.meets_popularity_rule(dict(plays=28, distinct_humans=1)))

    def test_latest_revision_does_not_depend_on_publication_order(self):
        old = 'map,' + 'a' * 32 + ',1,' + '1' * 64 + ',46697874757265,,'
        new = old.replace(',1,' + '1' * 64, ',2,' + '2' * 64)
        with patch.object(review, 'envelope', side_effect=[
                [('item', new), ('next', '50')], [('item', old), ('next', '0')]]):
            rows = review.catalogue()
        self.assertEqual([(r['version'], r['revision']) for r in rows], [(2, '2' * 64)])

    def test_download_verifies_and_reuses_exact_cached_bytes(self):
        row, raw, data, digest = self.fixture()
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            with patch.object(review, 'envelope', side_effect=self.transport(raw, data)):
                result = review.download(row, out)
            self.assertEqual(result['sha256'], digest)
            self.assertEqual((out / row['revision'] / 'map.ini').read_bytes(), data)
            self.assertEqual((out / row['revision'] / 'manifest.txt').read_bytes(), raw)
            with patch.object(review, 'envelope', side_effect=self.transport(raw, b'wrong')) as calls:
                review.download(row, out)
            self.assertEqual([c.args[0] for c in calls.call_args_list], ['manifest'])

    def test_corrupt_manifest_and_blob_never_produce_a_map(self):
        row, raw, data, _ = self.fixture()
        for manifest, blob in ((raw + b'bad', data), (raw, b'x' * len(data)), (raw, b'')):
            with self.subTest(manifest=manifest == raw, empty=not blob), tempfile.TemporaryDirectory() as temp:
                with patch.object(review, 'envelope', side_effect=self.transport(manifest, blob)):
                    with self.assertRaises(ValueError):
                        review.download(row, Path(temp))
                self.assertFalse(list(Path(temp).rglob('map.ini')))

    def test_unsafe_manifest_file_path_and_wrong_identity_are_rejected(self):
        row, raw, data, _ = self.fixture('../map.ini')
        with tempfile.TemporaryDirectory() as temp:
            with patch.object(review, 'envelope', side_effect=self.transport(raw, data)):
                with self.assertRaisesRegex(ValueError, 'Invalid map file'):
                    review.download(row, Path(temp))
            row, raw, data, _ = self.fixture()
            row['item_id'] = 'b' * 32
            with patch.object(review, 'envelope', side_effect=self.transport(raw, data)):
                with self.assertRaisesRegex(ValueError, 'identity mismatch'):
                    review.download(row, Path(temp))

    def test_cached_map_requires_both_hash_and_length(self):
        row, raw, data, digest = self.fixture()
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            (out / 'blobs').mkdir()
            (out / 'blobs' / digest).write_bytes(data + b'corruption')
            with patch.object(review, 'envelope', side_effect=self.transport(raw, data)):
                with self.assertRaisesRegex(ValueError, 'Cached map SHA-256/length mismatch'):
                    review.download(row, out)
            self.assertFalse((out / row['revision'] / 'map.ini').exists())

    def test_replay_outputs_only_review_evidence_and_never_installs(self):
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            statistics = dict(generated='2026-12-04T12:31:03+00:00', windows={'90': dict(
                since='2026-09-05T12:31:03+00:00', ranking=[
                    dict(name='New candidate', plays=30, distinct_humans=10),
                    dict(name='Single-person map', plays=100, distinct_humans=1)])})
            (temp / 'stats.json').write_text(json.dumps(statistics))
            (temp / 'catalogue.json').write_text('[]')
            result = subprocess.run([sys.executable, str(SCRIPT), '--output', str(temp / 'review'),
                                     '--usage-snapshot', str(temp / 'stats.json'),
                                     '--catalogue-snapshot', str(temp / 'catalogue.json')],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads((temp / 'review/popularity.json').read_text())
            self.assertEqual([r['meets_popularity_rule'] for r in report['ranking']], [True, False])
            self.assertTrue(report['review_required'])
            self.assertEqual(json.loads((temp / 'review/verified.json').read_text()), [])
            self.assertFalse(list((temp / 'review').rglob('map.ini')))
            result = subprocess.run([sys.executable, str(SCRIPT), '--output', str(ROOT / 'data/maps')],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('outside the source checkout', result.stderr)


if __name__ == '__main__':
    unittest.main()
