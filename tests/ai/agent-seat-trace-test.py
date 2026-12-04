#!/usr/bin/env python3
"""Lossless native recording across pipe backpressure, shutdown and damaged evidence."""
import gzip
import json
import os
from pathlib import Path
import selectors
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import threading
import unittest
from agent_seat import Game, NativeTrace, open_trace


class TraceTests(unittest.TestCase):
    def test_plain_optout_metadata_does_not_read_a_stale_compressed_game(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'turns.jsonl').write_text('{"game_id":"current-plain"}\n')
            (root / 'turns.jsonl.gz').write_bytes(gzip.compress(b'{"game_id":"old-compressed"}\n'))
            (root / 'score.json').write_text(json.dumps(dict(run=dict(native_trace='turns.jsonl'))))
            with open_trace(root) as stream:
                self.assertEqual(json.load(stream)['game_id'], 'current-plain')

    def test_native_child_cannot_hold_recording_after_launcher_exit(self):
        with TemporaryDirectory() as directory:
            trace = NativeTrace(Path(directory) / 'turns.jsonl.gz')
            process = subprocess.Popen([sys.executable, '-c',
                'import os,signal,time\npid=os.fork()\n'
                'if pid:print(pid,flush=True)\n'
                'else:\n signal.signal(signal.SIGTERM,signal.SIG_IGN)\n time.sleep(60)\n'],
                stdout=subprocess.PIPE, pass_fds=(trace.write_fd,), start_new_session=True)
            process.stdout.readline()
            process.wait(timeout=2)
            trace.release_writer()
            game = Game.__new__(Game)
            game.closed = False
            game.process = process
            game.selector = selectors.DefaultSelector()
            game.read_fd, game.write_fd = os.pipe()
            game.log = (Path(directory) / 'launcher.log').open('wb')
            game.trace = trace
            errors = []
            def close():
                try:
                    game.close()
                except Exception as error:
                    errors.append(error)
            closer = threading.Thread(target=close)
            closer.start()
            closer.join(timeout=3)
            try:
                self.assertFalse(closer.is_alive(), 'orphan native child kept recording shutdown blocked')
                self.assertEqual(errors, [])
                self.assertFalse(trace.thread.is_alive())
            finally:
                try:
                    os.killpg(process.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                closer.join(timeout=3)
                process.stdout.close()

    def test_pipe_backpressure_and_final_frame_survive_shutdown(self):
        payload = b''.join((json.dumps(dict(kind='state', data=dict(turn_id=i, notes='spice' * 80))) + '\n').encode()
                           for i in range(5000))
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'turns.jsonl.gz'
            trace = NativeTrace(path)
            try:
                subprocess.run([sys.executable, '-c',
                                'import os,sys\nfd=int(sys.argv[1])\n'
                                'while True:\n data=sys.stdin.buffer.read(8192)\n'
                                ' if not data:break\n os.write(fd,data)\n', str(trace.write_fd)],
                               input=payload, pass_fds=(trace.write_fd,), check=True, timeout=5)
            finally:
                trace.finish()
            with open_trace(directory) as stream:
                rows = [json.loads(line) for line in stream]
            self.assertEqual([row['data']['turn_id'] for row in rows], list(range(5000)))
            self.assertEqual(gzip.decompress(path.read_bytes()), payload)
            self.assertLess(path.stat().st_size, len(payload) // 4)

    def test_corrupt_current_recording_does_not_fall_back_to_stale_plaintext(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'turns.jsonl').write_text('{"old":true}\n')
            (root / 'turns.jsonl.gz').write_bytes(gzip.compress(b'{"current":true}\n')[:-8])
            with open_trace(root) as stream, self.assertRaises(EOFError):
                stream.read()

    def test_recording_failure_is_reported_not_silently_discarded(self):
        with TemporaryDirectory() as directory:
            trace = NativeTrace(Path(directory))
            with self.assertRaisesRegex(OSError, 'Native trace recording failed'):
                trace.finish()


if __name__ == '__main__':
    unittest.main()
