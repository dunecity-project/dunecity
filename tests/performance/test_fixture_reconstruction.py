"""A saved benchmark must remain reproducible after artwork and config replacements."""
import gzip
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/performance'))
spec = importlib.util.spec_from_file_location('game_perf', ROOT / 'tests/performance/game-perf.py')
benchmark = importlib.util.module_from_spec(spec)
spec.loader.exec_module(benchmark)


class SavedBenchmarkTests(unittest.TestCase):
    def test_exact_saved_revisions_survive_current_art_and_config_replacement(self):
        with tempfile.TemporaryDirectory() as temporary:
            # Production defaults may change; the saved revision must supply its own configs.
            with mock.patch.object(benchmark, 'EIGHT_HOUSE_SOURCES',
                                   ('mods/dunecity/graphics_skins',)):
                save, profile = benchmark.build_eight_house_fixture(Path(temporary))
            self.assertEqual(save.read_bytes(), gzip.decompress(
                (benchmark.EIGHT_HOUSE / 'fpsstillfucked.dls.gz').read_bytes()))
            versions = json.loads((benchmark.EIGHT_HOUSE / 'versions.json').read_text())
            for revision in versions:
                root = profile / 'workshop/revisions' / revision
                manifest = (root / 'manifest').read_bytes()
                self.assertEqual(hashlib.sha256(manifest).hexdigest(), revision)
                count = 0
                for line in manifest.decode().splitlines():
                    if not line.startswith('file='):
                        continue
                    digest, size, encoded = line[5:].split(',', 2)
                    data = (root / 'files' / bytes.fromhex(encoded).decode()).read_bytes()
                    self.assertEqual(len(data), int(size))
                    self.assertEqual(hashlib.sha256(data).hexdigest(), digest)
                    count += 1
                self.assertGreater(count, 0)


class RepeatedEightHouseGateTests(unittest.TestCase):
    """perf_regression --eight-house-repeats: one run's slow cycles must not move the gated p99."""

    def runs(self, directory, count=5, cycles=1000, digests=None):
        clean = [5.0 + i / 100.0 if i % 50 == 0 else 1.0 for i in range(cycles)]
        results, paths = [], []
        for run in range(count):
            # Every cycle is slowed (x1.3) in exactly one of the runs: timing noise, not work.
            cpu = [value * 1.3 if (i // 50 + i + run) % count == 0 else value for i, value in enumerate(clean)]
            path = Path(directory) / ('run-%d.csv' % run)
            path.write_text('cycle,sim,cpu,ai_cpu\n' + ''.join(
                '%d,0,%g,0\n' % (100 + i, value) for i, value in enumerate(cpu)))
            paths.append(str(path))
            results.append(dict(mode='stepped', scenario='eight-house', label='gate', cycles=cycles,
                                frame_cycles=10, calibration_ms=6.4 + run / 100.0,
                                digests=(digests or {}).get(run, ['cycle=750 digest=ab']),
                                cpu={'p99': benchmark.percentile(cpu, 0.99)}))
        return clean, results, paths

    def test_per_cycle_median_removes_single_run_noise(self):
        with tempfile.TemporaryDirectory() as temporary:
            clean, results, paths = self.runs(temporary)
            merged = benchmark.median_of_repeats(results, paths)
            self.assertEqual(merged['cpu']['p99'], benchmark.percentile(clean, 0.99))
            self.assertGreater(max(r['cpu']['p99'] for r in results), merged['cpu']['p99'])
            frames = [sum(clean[i:i + 10]) for i in range(0, len(clean), 10)]
            self.assertAlmostEqual(merged['frame_cpu']['p99'], benchmark.percentile(frames, 0.99))
            self.assertEqual(merged['calibration_ms'], 6.42)
            self.assertEqual(merged['cycles'], 1000)

    def test_diverged_or_foreign_runs_are_refused(self):
        with tempfile.TemporaryDirectory() as temporary:
            _, results, paths = self.runs(temporary, digests={3: ['cycle=750 digest=cd']})
            with self.assertRaisesRegex(RuntimeError, 'diverged'):
                benchmark.median_of_repeats(results, paths)
            _, results, paths = self.runs(temporary)
            results[1]['cpu']['p99'] += 1.0
            with self.assertRaisesRegex(RuntimeError, 'does not match its run'):
                benchmark.median_of_repeats(results, paths)


if __name__ == '__main__':
    unittest.main()
