#!/usr/bin/env python3
"""Deterministic test/support growth gate; census definition: docs/test-budget.md."""
import argparse
import datetime as dt
import json
from pathlib import PurePosixPath
import re
import subprocess
import sys


EXTENSIONS = {'.cpp', '.cc', '.cxx', '.h', '.hpp', '.hh', '.hxx', '.inc',
              '.py', '.sh', '.bash', '.js', '.mjs', '.cjs', '.jsx'}
ROOTS = {'src', 'include', 'tests', 'scripts', 'tools', 'web', 'platform', 'benchmarks', 'cmake'}
VENDOR = ('src/enet/', 'include/enet/', 'src/fixmath/', 'include/fixmath/')


def eligible(path):
    p = PurePosixPath(path)
    if p.suffix not in EXTENSIONS or (len(p.parts) > 1 and p.parts[0] not in ROOTS):
        return False
    if path.startswith(VENDOR) or any(
            x in {'node_modules', 'vendor', 'third_party', 'generated', '__generated__'}
            or x.endswith('.generated') for x in p.parts):
        return False
    if re.search(r'(?:\.min\.js|[._-]generated\.(?:cpp|h|hpp|js|mjs|py))$', p.name):
        return False
    return (path.startswith(('tests/', 'scripts/tests/')) or path == 'runUnitTests.sh'
            or any(x in {'tests', 'test', 'fixtures', 'test-support', 'test-utils'} for x in p.parts[:-1])
            or bool(re.search(r'(?:^test[-_]|[._-](?:test|spec)\.(?:[cm]?js|py)$|(?:^|/)test\.[cm]?js$)', p.name)))


class Census:
    def __init__(self, repo):
        self.repo, self.trees, self.counts = repo, {}, {}

    def git(self, *args, data=None):
        return subprocess.check_output(['git', '-C', self.repo, *args], input=data)

    def revision(self, value):
        return self.git('rev-parse', '--verify', '--end-of-options', value + '^{commit}').decode().strip()

    def tree(self, sha):
        if sha not in self.trees:
            files = {}
            for row in self.git('ls-tree', '-r', '-z', sha).split(b'\0'):
                if not row:
                    continue
                header, path = row.split(b'\t', 1)
                mode, kind, oid = header.split()
                path = path.decode('utf-8', 'surrogateescape')
                # Symlinks are blobs too, matching the audit's tracked-blob census.
                if kind == b'blob' and eligible(path):
                    files[path] = oid.decode()
            self.trees[sha] = files
        return self.trees[sha]

    def fill(self, oids):
        missing = sorted(set(oids) - self.counts.keys())
        if not missing:
            return
        data = self.git('cat-file', '--batch', data=('\n'.join(missing) + '\n').encode())
        pos = 0
        for oid in missing:
            end = data.index(b'\n', pos)
            size = int(data[pos:end].split()[-1])
            self.counts[oid] = sum(bool(line.strip()) for line in data[end + 1:end + 1 + size].splitlines())
            pos = end + size + 2

    def growth(self, base, head):
        old, new = self.tree(base), self.tree(head)
        paths = [p for p in old.keys() | new.keys() if old.get(p) != new.get(p)]
        self.fill(oid for p in paths for oid in (old.get(p), new.get(p)) if oid)
        rows = {p: self.counts.get(new.get(p), 0) - self.counts.get(old.get(p), 0) for p in paths}
        return sum(rows.values()), sorted(rows.items(), key=lambda row: (-row[1], row[0]))

    def allocation(self, base, head):
        # Git recognizes trailers only in the message's final trailer block, not body quotations.
        text = self.git('log', '--format=%H%x00%(trailers:key=Test-Budget,valueonly,unfold=true)%x00',
                        base + '..' + head).decode()
        records = []
        parts = text.split('\0')
        for i in range(0, len(parts) - 1, 2):
            sha, values = parts[i].strip(), parts[i + 1]
            for value in values.splitlines():
                match = re.fullmatch(r'([0-9]+)\s+—\s+(\S.*)', value.strip())
                if match:
                    records.append((int(match[1]), sha, match[2]))
        return max(records, default=(0, '', ''), key=lambda row: (row[0], row[1], row[2]))

    def history(self, head, days, handovers, allowance):
        end = dt.datetime.fromtimestamp(int(self.git('show', '-s', '--format=%ct', head)), dt.timezone.utc)
        dates = [end - dt.timedelta(days=i) for i in range(days, -1, -1)]
        pins = [self.git('rev-list', '--first-parent', '-1', '--before=' + date.isoformat(), head).decode().strip()
                for date in dates[:-1]] + [head]
        if not all(pins):
            raise ValueError('History does not reach the requested first day')
        daily = [{'ending_utc': dates[i + 1].isoformat(), 'base': pins[i], 'head': pins[i + 1],
                  'net_lines': self.growth(pins[i], pins[i + 1])[0]} for i in range(days)]
        old, new = self.tree(pins[0]), self.tree(head)
        added = {p: oid for p, oid in new.items() if p not in old}
        self.fill(added.values())
        largest = sorted(((p, self.counts[oid]) for p, oid in added.items()), key=lambda row: (-row[1], row[0]))[:10]
        landings = []
        for sha in self.git('rev-list', '--first-parent', '--merges', '-n', str(handovers), head).decode().splitlines():
            base = self.git('rev-parse', sha + '^1').decode().strip()
            net = self.growth(base, sha)[0]
            allocation = self.allocation(base, sha)
            landings.append({'head': sha, 'base': base, 'net_lines': net,
                             'needs_justification': net > allowance,
                             'covered_by_trailer': allocation[0] >= net and net > allowance})
        return {'head': head, 'start_utc': dates[0].isoformat(), 'daily': daily,
                'total_net_lines': self.growth(pins[0], head)[0], 'largest_surviving_new_files': largest,
                'handover_proxy': 'last first-parent merge landings; not a historical handover ledger',
                'handovers': landings, 'allowance': allowance,
                'needing_justification': sum(r['needs_justification'] for r in landings)}


def nonnegative(value):
    number = int(value)
    if number < 0:
        raise argparse.ArgumentTypeError('must be nonnegative')
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', default='.', help='Git checkout (default: current directory)')
    commands = parser.add_subparsers(dest='command', required=True)
    check = commands.add_parser('check', help='fail above the net allowance without a covering range trailer')
    check.add_argument('base')
    check.add_argument('head')
    check.add_argument('--allowance', type=nonnegative, default=400)
    history = commands.add_parser('history', help='JSON census of rolling 24-hour bins and merge landings')
    history.add_argument('head')
    history.add_argument('--days', type=nonnegative, default=30)
    history.add_argument('--handovers', type=nonnegative, default=50)
    history.add_argument('--allowance', type=nonnegative, default=400)
    args = parser.parse_args()
    census = Census(args.repo)
    head = census.revision(args.head)
    if args.command == 'history':
        print(json.dumps(census.history(head, args.days, args.handovers, args.allowance), indent=2))
        return 0
    base = census.revision(args.base)
    census.git('merge-base', '--is-ancestor', base, head)
    net, rows = census.growth(base, head)
    allocation, source, reason = census.allocation(base, head)
    limit = max(args.allowance, allocation)
    print(net)
    print(f'Net nonblank test/support lines; {base}..{head}; allowance={args.allowance}; effective={limit}')
    if source:
        print(f'Test-Budget: {allocation} — {reason} ({source})')
    print('Largest contributing files (net nonblank lines):')
    for path, lines in [row for row in rows if row[1] > 0][:10]:
        print(f'{lines:+d}\t{json.dumps(path, ensure_ascii=True)}')
    print('PASS' if net <= limit else 'FAIL: add a covering Test-Budget trailer or consolidate without losing a safety contract')
    return int(net > limit)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (subprocess.CalledProcessError, ValueError) as error:
        print(f'test-budget: {error}', file=sys.stderr)
        sys.exit(2)
