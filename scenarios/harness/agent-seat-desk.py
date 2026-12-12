#!/usr/bin/env python3
"""Play one game with a model at the LLM desk: it makes every decision of the builder seat except fighting,
which QuantBot keeps (the fighter partner role). See agent_seat_desk.py and agent-seat-desk.md."""
import argparse
import sys
from pathlib import Path

from agent_seat import arguments
import agent_seat_desk


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    arguments(parser)
    parser.add_argument('--model', default='claude-opus-5-5')
    parser.add_argument('--effort', default='medium', help="Claude Code --effort level, or 'auto' to omit it")
    parser.add_argument('--agent-timeout', type=int, default=900, help='wall seconds one model turn may take')
    parser.add_argument('--max-turns', type=int, default=0, help='stop after this many model turns; 0: play to the end')
    parser.add_argument('--turn-seconds', type=int, choices=range(5, 301), metavar='5..300', default=30,
                        help='game seconds each turn plans')
    parser.add_argument('--benchmark-dir', type=Path, help='a native control game folder with benchmark-series.json')
    parser.set_defaults(observer=True, informed=2, partner_role='fighter')
    args = parser.parse_args()
    if args.preset != 'builder' or not args.observer or args.informed != 2 or args.partner_role != 'fighter':
        parser.error('the desk plays the builder preset with --observer, --informed 2 and --partner-role fighter')
    return agent_seat_desk.run(args)


if __name__ == '__main__':
    sys.exit(main())
