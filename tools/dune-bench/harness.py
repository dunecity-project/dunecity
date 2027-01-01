#!/usr/bin/env python3
"""Dispatch a versioned decision loop, sharing the current native seat helpers."""
from pathlib import Path
import runpy
import signal
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))  # The Python the game ships on Windows does not add it.
from common import HARNESS_DIR


def interrupted(_signal, _frame):
    raise SystemExit(128 + _signal)


def main():
    cadences = ('5311', 'cadence-v2', 'informed-v1', 'informed-v2', 'informed-v3')
    if len(sys.argv) < 2 or sys.argv[1] not in cadences:
        raise SystemExit(f"usage: harness.py {{{','.join(cadences)}}} [agent-seat-loop arguments]")
    signal.signal(signal.SIGTERM, interrupted)
    cadence = sys.argv.pop(1)
    loop = (Path(__file__).parent / 'reference/5311/agent-seat-loop.py' if cadence == '5311'
            else HARNESS_DIR / 'agent-seat-loop.py')
    sys.argv[0] = str(loop)
    runpy.run_path(str(loop), run_name='__main__')


if __name__ == '__main__':
    main()
