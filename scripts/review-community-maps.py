#!/usr/bin/env python3
"""Rank map play statistics and download verified catalogue maps for manual review.

This tool never installs or bundles content. Popularity is a name-based count of
reported custom/multiplayer sessions, not downloads. --ssh reads only aggregates
from the production SQLite database; without it the public report is top-15 only.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import time
import urllib.parse
import urllib.request

CONTENT = 'https://dunelegacy.com/p2p/v1/content/'
USAGE = 'https://dunelegacy.com/metaserver/usage.php'
HEX = re.compile(r'[0-9a-f]{64}')
POPULARITY_RULE = {'days': 90, 'minimum_starts': 30, 'minimum_distinct_humans': 10}


def meets_popularity_rule(row):
    """Qualification for manual review only, never permission to bundle."""
    return row['plays'] >= POPULARITY_RULE['minimum_starts'] and row['distinct_humans'] >= POPULARITY_RULE['minimum_distinct_humans']

# Execute on the server: identities never leave it, only aggregate counts do.
AGGREGATE_QUERY = r'''
import datetime, json, sqlite3, sys
sys.path.insert(0, '/var/www/html/metaserver')
import usage_stats
now = int(datetime.datetime.fromisoformat(sys.argv[1]).timestamp()) if sys.argv[1] else int(datetime.datetime.now(datetime.timezone.utc).timestamp())
c = sqlite3.connect('file:/var/www/data/games.sqlite?mode=ro', uri=True)
c.row_factory = sqlite3.Row
c.execute('PRAGMA query_only=ON')
c.execute('PRAGMA busy_timeout=3000')
c.execute('BEGIN')
report = {'generated': datetime.datetime.fromtimestamp(now, datetime.timezone.utc).isoformat(),
          'metric': 'Reported custom/multiplayer sessions by display name; distinct human installation keys with non-generic display-name fallback',
          'windows': {}}
for days in (30, 90):
    groups = {}
    matches = c.execute("""SELECT match_id,map_name,game_type FROM analytics_matches
        WHERE started_at BETWEEN ? AND ? AND game_type IN
        ('single_custom','custom','custom_singleplayer','multiplayer','custom_multiplayer')""",
        (now-days*86400, now))
    for match in matches:
        name = usage_stats.clean_map(match['map_name'])
        g = groups.setdefault(name, {'name': name, 'plays': 0, 'multiplayer': 0,
                                    'people': set(), 'unidentified_sessions': 0})
        g['plays'] += 1
        g['multiplayer'] += int('multiplayer' in (match['game_type'] or ''))
        people = set()
        for player in c.execute("""SELECT install_key,player_name FROM analytics_players
                                  WHERE match_id=? AND controller='human'""", (match['match_id'],)):
            key = player['install_key']
            namekey = ' '.join((player['player_name'] or '').casefold().split())
            if key:
                people.add('i:' + key)
            elif namekey and namekey not in usage_stats.SHARED_NAMES:
                people.add('n:' + namekey)
        g['people'].update(people)
        g['unidentified_sessions'] += int(not people)
    rows = []
    for g in groups.values():
        g['distinct_humans'] = len(g.pop('people'))
        rows.append(g)
    rows.sort(key=lambda g: (-g['plays'], g['name']))
    report['windows'][str(days)] = {
        'since': datetime.datetime.fromtimestamp(now-days*86400, datetime.timezone.utc).isoformat(),
        'total_maps': len(rows), 'ranking': rows[:100]}
print(json.dumps(report, indent=2))
'''


def aggregate(host, at):
    command = 'python3 -c ' + shlex.quote(AGGREGATE_QUERY) + ' ' + shlex.quote(at or '')
    ssh = ['ssh', '-T', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=10']
    if os.environ.get('SSH_AUTH_SOCK'):
        ssh.extend(['-o', 'IdentityAgent=' + os.environ['SSH_AUTH_SOCK']])
    result = subprocess.run(ssh + [host, command], capture_output=True, text=True, timeout=90)
    if result.returncode:
        raise RuntimeError('Read-only statistics query failed: ' + result.stderr.strip())
    return json.loads(result.stdout)


def request(url, fields=None):
    time.sleep(0.3)  # Sequential, polite requests; do not flood the production service.
    data = None if fields is None else urllib.parse.urlencode(fields).encode('ascii')
    req = urllib.request.Request(url, data=data, headers={'User-Agent': 'DuneCity-map-review/1'})
    with urllib.request.urlopen(req, timeout=60) as response:
        raw = response.read(2 * 1024 * 1024 + 1)
    if len(raw) > 2 * 1024 * 1024:
        raise ValueError('Response exceeds review limit')
    return raw


def envelope(route, fields):
    lines = request(CONTENT + route, fields).decode('ascii').splitlines()
    if not lines or lines[0] != 'status=ok':
        raise ValueError(f'{route}: service did not return status=ok')
    return [line.split('=', 1) for line in lines[1:] if '=' in line]


def catalogue():
    latest, cursor, seen = {}, '0', set()
    while True:
        if cursor in seen:
            raise ValueError('Repeated catalogue cursor')
        seen.add(cursor)
        rows = envelope('list', {'kind': 'map', 'cursor': cursor})
        for key, value in rows:
            if key != 'item':
                continue
            kind, item, version, revision, name, base, mod = value.split(',')[:7]
            if kind != 'map' or not HEX.fullmatch(revision) or not re.fullmatch(r'[0-9a-f]{32}', item):
                raise ValueError('Invalid map catalogue identity')
            row = dict(item_id=item, version=int(version), revision=revision,
                       catalogue_name=bytes.fromhex(name).decode('utf-8'),
                       base=bytes.fromhex(base).decode('utf-8'), catalogue_mod_revision=mod)
            if item not in latest or row['version'] > latest[item]['version']:
                latest[item] = row
        cursor = dict(rows).get('next')
        if cursor == '0':
            return list(latest.values())
        if cursor is None or not cursor.isdecimal():
            raise ValueError('Missing catalogue cursor')


def download(row, output):
    revision = row['revision']
    response = dict(envelope('manifest', {'hash': revision}))
    raw = bytes.fromhex(response['manifest'])
    if hashlib.sha256(raw).hexdigest() != revision:
        raise ValueError('Manifest SHA-256 mismatch')
    lines = raw.decode('ascii').splitlines()
    if len(lines) != 7 or lines[0] != 'DUNEWORKSHOP1':
        raise ValueError('Not a single-file map manifest')
    meta = dict(line.split('=', 1) for line in lines[1:])
    if meta.get('kind') != 'map' or meta.get('id') != row['item_id']:
        raise ValueError('Manifest identity mismatch')
    if int(response['version']) != row['version'] or bytes.fromhex(meta['name']).decode('utf-8') != row['catalogue_name']:
        raise ValueError('Manifest version/name mismatch')
    if meta.get('mod') != row['catalogue_mod_revision'] or bytes.fromhex(meta.get('base', '')).decode('utf-8') != row['base']:
        raise ValueError('Manifest dependency/base mismatch')
    digest, size, path = meta['file'].split(',')
    size = int(size)
    if not HEX.fullmatch(digest) or bytes.fromhex(path) != b'map.ini' or not 0 < size <= 1048576:
        raise ValueError('Invalid map file manifest')
    target = output / revision  # Only validated hashes are filesystem components.
    target.mkdir(parents=True, exist_ok=True)
    (target / 'manifest.txt').write_bytes(raw)
    cache = output / 'blobs' / digest
    cache.parent.mkdir(exist_ok=True)
    existing = next((p for p in (target / 'map.ini', cache) if p.is_file()), None)
    data = existing.read_bytes() if existing else bytearray()
    if existing:
        if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError('Cached map SHA-256/length mismatch; remove corrupt review cache explicitly')
    else:
        while len(data) < size:
            chunk = dict(envelope('blob', {'hash': revision, 'file': digest, 'offset': len(data),
                                          'count': min(65536, size - len(data))}))
            block = bytes.fromhex(chunk['data'])
            if not block or len(block) > min(65536, size - len(data)):
                raise ValueError('Invalid map download length')
            data.extend(block)
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError('Map SHA-256 mismatch')
    if not cache.exists():
        cache.write_bytes(data)
    if not (target / 'map.ini').exists():
        os.link(cache, target / 'map.ini')
    return dict(row, sha256=digest, size_bytes=size)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--output', type=Path, required=True, help='Review evidence directory, never the game data directory')
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--usage-snapshot', type=Path, help='Replay a saved public usage report or deep aggregate snapshot')
    source.add_argument('--ssh', help='Existing authorised SSH target for read-only aggregate statistics; no credentials stored')
    parser.add_argument('--at', help='UTC ISO timestamp for repeatable SSH windows (default: server time)')
    parser.add_argument('--period', choices=('day', 'month', 'all', '30', '90'), default='90')
    parser.add_argument('--catalogue-snapshot', type=Path, help='Replay saved latest-item metadata; default fetches the live catalogue')
    parser.add_argument('--download', action='append', default=[], metavar='ITEM_ID', help='Explicit reviewed-candidate IDs only; no automatic bundling')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    output = args.output.resolve()
    if output == root or root in output.parents:
        parser.error('--output must be outside the source checkout')
    output.mkdir(parents=True, exist_ok=True)
    usage = (json.loads(args.usage_snapshot.read_bytes()) if args.usage_snapshot
             else aggregate(args.ssh, args.at) if args.ssh else json.loads(request(USAGE)))
    items = json.loads(args.catalogue_snapshot.read_bytes()) if args.catalogue_snapshot else catalogue()
    shipped = {p.stem.casefold() for d in ('multiplayer', 'singleplayer') for p in (root / 'data/maps' / d).glob('*.ini')}
    if 'windows' in usage:
        period = {'month': '30', 'all': '90'}.get(args.period, args.period)
        if period not in usage['windows']:
            parser.error('Deep statistics provide 30- and 90-day windows only')
        window = usage['windows'][period]
        rows = window['ranking']
    else:
        period = {'30': 'month', '90': 'all'}.get(args.period, args.period)
        window = usage['periods'][period]
        rows = [dict(name=r['label'], plays=r['total']) for r in window['maps']]
    ninety_days = {r['name']: r for r in usage.get('windows', {}).get('90', {}).get('ranking', [])}
    ranking = []
    for row in rows:
        popularity = ninety_days.get(row['name'])
        ranking.append(dict(row, shipped_name=row['name'].casefold() in shipped,
                            meets_popularity_rule=meets_popularity_rule(popularity) if popularity else None,
                            candidates=[r for r in items if r['catalogue_name'].casefold() == row['name'].casefold()]))
    report = dict(generated=usage['generated'], since=window['since'], period=period,
                  metric=usage.get('metric', 'Reported custom/multiplayer sessions by display name; public top 15 only'),
                  popularity_rule=POPULARITY_RULE, review_required=True, ranking=ranking)
    (output / 'statistics.json').write_text(json.dumps(usage, indent=2) + '\n')
    (output / 'popularity.json').write_text(json.dumps(report, indent=2) + '\n')
    (output / 'catalogue.json').write_text(json.dumps(items, indent=2) + '\n')
    verified = []
    by_id = {r['item_id']: r for r in items}
    for item in args.download:
        if item not in by_id:
            parser.error(f'Unknown catalogue map item: {item}')
        verified.append(download(by_id[item], output))
    (output / 'verified.json').write_text(json.dumps(verified, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    if verified:
        print(json.dumps(verified, indent=2))


if __name__ == '__main__':
    main()
