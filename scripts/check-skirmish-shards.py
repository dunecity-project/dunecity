#!/usr/bin/env python3
"""Verify configured compact skirmish shards cover the original Catch cases exactly."""
import argparse
import json
from pathlib import Path
import re
import subprocess

SELECTOR = '[skirmish]~[rockfairness-sweep]~[generator-matrix]'


def require_complete_partition(expected, partitions):
    seen = set()
    for names in partitions:
        current = set(names)
        if not names or len(current) != len(names) or seen.intersection(current):
            raise ValueError('Skirmish shards must be nonempty and disjoint')
        seen.update(current)
    if seen != set(expected):
        raise ValueError('Skirmish shards must cover every original case and no other case')


def case_names(command):
    names = subprocess.check_output(
        [*command, '--list-tests', '--verbosity', 'quiet'], text=True).splitlines()
    if not names or len(set(names)) != len(names):
        raise ValueError('Catch enumeration must contain unique nonempty case names')
    return names


def check(build, binary, shard_count):
    plan = json.loads(subprocess.check_output(
        ['ctest', '--test-dir', str(build), '--show-only=json-v1'], text=True))
    commands = {}
    binary = str(binary.resolve())
    for test in plan['tests']:
        if test['name'] == 'skirmish_generator_tests':
            raise ValueError('The obsolete serial skirmish test must not remain registered')
        match = re.fullmatch(r'skirmish_generator_tests_([0-9]+)', test['name'])
        if not match:
            continue
        index = int(match[1])
        expected = [binary, SELECTOR, '--order', 'decl', '--shard-count',
                    str(shard_count), '--shard-index', str(index)]
        labels = next(p['value'] for p in test['properties'] if p['name'] == 'LABELS')
        command = test.get('command') or []
        if (not command or Path(command[0]).resolve() != Path(binary)
                or command[1:] != expected[1:] or index in commands
                or not {'headless', 'integration', 'nightly'}.issubset(labels)):
            raise ValueError('Skirmish shard command, selector or required tiers changed')
        commands[index] = expected
    if sorted(commands) != list(range(shard_count)):
        raise ValueError('Every configured skirmish shard index must exist exactly once')
    original = case_names([binary, SELECTOR, '--order', 'decl'])
    partitions = [case_names(commands[index]) for index in range(shard_count)]
    require_complete_partition(original, partitions)
    print(json.dumps(dict(cases=len(original), shards=[len(names) for names in partitions],
                          exact_coverage=True)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--binary', type=Path, required=True)
    parser.add_argument('--shards', type=int, required=True)
    args = parser.parse_args()
    if args.shards < 1:
        parser.error('--shards must be positive')
    check(args.build, args.binary, args.shards)


if __name__ == '__main__':
    main()
