#!/usr/bin/env python3
"""Refresh data/maps/popularity.txt, the play statistics that ship with the game.

The website's report counts every reported custom game, offline and online (metaserver/popular_maps.py in
dunelegacy.com). The game fetches the same report itself about once a day; this file is what a new or offline
player, and the browser version, sees. Lines are "<games>\\t<players>\\t<map file name without .ini>".
"""
import json
import urllib.request
from pathlib import Path

URL = 'https://dunelegacy.com/metaserver/popular-maps.php'
MAPS = Path(__file__).resolve().parents[1] / 'data/maps'


def main():
    request = urllib.request.Request(URL, headers={'User-Agent': 'DuneCity-map-popularity/1'})
    with urllib.request.urlopen(request, timeout=60) as response:
        report = json.load(response)
    if report.get('schema') != 1 or len(report['entries']) < 20:
        raise SystemExit('The website returned no usable map statistics; popularity.txt is unchanged')
    bundled = {path.stem.lower(): path.stem for path in MAPS.glob('skirmish/*/*.ini') if not path.name.endswith('.workshop.ini')}
    rows = [(row['plays'], row['players'], bundled[row['map'].lower()])
            for row in report['entries'] if row['map'].lower() in bundled]
    (MAPS / 'popularity.txt').write_text(''.join(f'{plays}\t{people}\t{name}\n' for plays, people, name in rows), 'utf-8')
    print(f'{len(rows)} of {len(bundled)} bundled skirmish maps have statistics ({report["generated"]})')


if __name__ == '__main__':
    main()
