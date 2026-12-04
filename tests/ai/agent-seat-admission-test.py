#!/usr/bin/env python3
"""Owner admission counts old games, excludes CLI arguments, and serializes startup."""
from contextlib import redirect_stderr
import io
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from agent_seat import Game, live_native_probes, native_launch


class AdmissionTests(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / 'runtime/build'
        self.build.mkdir(parents=True)
        self.policy = self.root / 'agent-seat-admission.json'
        self.probes = [str(self.root / p / 'probe.app/Contents/MacOS/balance-probe')
                       for p in ('runtime', 'runtime with spaces')]
        self.settings = dict(limit=2, probes=self.probes)
        self.policy.write_text(json.dumps(self.settings))

    def test_only_owned_executables_count_not_arguments_or_prefixes(self):
        first, second = self.probes
        commands = '\n'.join([first + ' --scenario', second,
                              'python3 loop.py --prebuilt-probe ' + first,
                              first + '.old --scenario', 'echo ' + second])
        self.assertEqual(live_native_probes(commands, self.probes), 2)

    def test_existing_games_must_drop_below_limit_before_startup(self):
        state = dict(commands='\n'.join(self.probes))
        def complete_existing_game(_):
            state['commands'] = self.probes[0]
        with patch('agent_seat.subprocess.check_output', side_effect=lambda *a, **k: state['commands']), \
             patch('agent_seat.time.sleep', side_effect=complete_existing_game), redirect_stderr(io.StringIO()):
            with native_launch(self.build):
                self.assertEqual(live_native_probes(state['commands'], self.probes), 1)

    def test_another_process_cannot_claim_slot_before_first_snapshot(self):
        child = ('import fcntl,sys\n'
                 'with open(sys.argv[1], "a") as lock:\n'
                 ' try: fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)\n'
                 ' except BlockingIOError: sys.exit(23)\n')
        with patch('agent_seat.subprocess.check_output', return_value=''):
            with native_launch(self.build):
                result = subprocess.run([sys.executable, '-c', child, str(self.policy.with_suffix('.lock'))],
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=5)
                self.assertEqual(result.returncode, 23, result.stderr.decode())

    def test_deferred_unstarted_game_allocates_no_transport_descriptors(self):
        self.settings['defer_results'] = [str(self.root / 'paid')]
        self.policy.write_text(json.dumps(self.settings))
        before = set(os.listdir('/dev/fd'))
        with self.assertRaisesRegex(RuntimeError, 'deferred by owner policy'):
            Game(self.build, self.root / 'paid/game')
        self.assertEqual(set(os.listdir('/dev/fd')), before)
        self.assertFalse((self.root / 'paid/game/launcher.log').exists())


if __name__ == '__main__':
    unittest.main()
