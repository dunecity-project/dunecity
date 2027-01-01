#!/usr/bin/env python3
"""Keep data/maps/tags.ini, the tags of every bundled map, in step with the map files.

  scripts/map-tags.py            add new maps, drop removed ones and refresh the measured tags
  scripts/map-tags.py --check    change nothing; fail if the file is out of date

A map's folder is its collection: data/maps/skirmish/<collection>/ or data/maps/campaigns/<campaign>/.
Tags live in one file because the map files themselves must keep their bytes: Dune Bench and the
community catalogue pin their SHA-256. A section is named after the map's file name without ".ini".

Measured on every run:   Kind, Collection, Players, Width, Height, Start
Set once, then yours:    Title, Author, Mod, Format, House, Mission, Tags (comma-separated search words)
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAPS = ROOT / 'data/maps'
TAGS = MAPS / 'tags.ini'
MEASURED = ('Kind', 'Collection', 'Players', 'Width', 'Height', 'Start')
OWNED = ('Title', 'Author', 'Mod', 'Format', 'House', 'Mission', 'Tags')
HOUSES = ('harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar', 'mercenary', 'neutral', 'rebels',
          'custom', 'wildspade', 'kleshmersh', 'tharpique')
LETTERS = dict(H='Harkonnen', A='Atreides', O='Ordos', F='Fremen', S='Sardaukar', M='Mercenary', G='Atreides')
CAMPAIGN_MODS = {'DuneCity': 'dunecity', 'Full Version': 'FullVersion', 'Remastered': 'vanilla', 'Sega 1993': 'SegaOriginal'}
ZONES = ('residential zone', 'zone residential', 'commercial zone', 'zone commercial', 'industrial zone', 'zone industrial')
PAVING = ('wall', 'concrete', 'slab1', 'slab4', 'road')
TEAM = 'Dune Legacy Team'
AUTHORS = {'rippsblack': 'Rippsblack', 'cyn': 'Cyn', 'richard schaller': TEAM, 'r. schaller': TEAM,
           'stefan': TEAM, 'stefan van der wel': TEAM}


def read_map(path):
    raw = path.read_bytes()
    try:
        text = raw.decode('utf-8')
    except UnicodeDecodeError:
        text = raw.decode('cp1252', 'replace')
    sections, current = {}, None
    for line in text.splitlines():
        line = line.strip()
        if match := re.match(r'\[([^\]]+)\]', line):
            current = sections.setdefault(match[1].lower(), {})
        elif current is not None and '=' in line and line[0] not in ';#':
            key, value = line.split('=', 1)
            current[key.strip().lower()] = value.strip().strip('"')
    return sections


def mission_label(number):
    """CampaignMapLibrary::missionLabel: missions 1-22 are levels 1-9, one letter per region."""
    level = lambda m: (m + 1) // 3 + 1 if m != 22 else 9
    same = [m for m in range(1, 23) if level(m) == level(number)]
    return str(level(number)) + (chr(ord('A') + same.index(number)) if len(same) > 1 else '')


def author(name):
    name = re.sub(r'(™|â„¢|\(TM\)|\d{4} \(C\))', '', name).strip()
    return 'JonhSoft' if name.lower().startswith('jonhsoft') else AUTHORS.get(name.lower(), name)


def start(sections, players):
    buildings = [value.split(',')[1].strip().lower() for key, value in sections.get('structures', {}).items()
                 if re.fullmatch(r'(id|gen)\d+', key) and ',' in value]
    buildings = [name for name in buildings if name not in PAVING]
    if any(name in ZONES for name in buildings):
        return 'city'
    if not buildings:
        return 'mcv'
    return 'base' if len(buildings) > 3 * players else 'yard'


def tags(path):
    sections = read_map(path)
    basic, size, stem = sections.get('basic', {}), sections.get('map', {}), path.stem
    players = sum(house in sections for house in HOUSES) + sum(f'player{n}' in sections for n in range(1, 13))
    if 'custom' not in sections and 'corruptique' in sections:
        players += 1
    scale = {'0': 62, '1': 32, '2': 21}.get(basic.get('mapscale'), 64)
    width, height = (scale, scale) if 'seed' in size else (int(size.get('sizex', 0)), int(size.get('sizey', 0)))
    if not (players and width and height):
        raise SystemExit(f'Not a playable map: {path}')
    result = dict(Kind='mission' if path.parent.parent.name == 'campaigns' else 'skirmish', Collection=path.parent.name,
                  Players=players, Width=width, Height=height, Start=start(sections, players),
                  Author=author(basic.get('author', '')))
    if result['Kind'] == 'mission':
        result['Mod'] = CAMPAIGN_MODS.get(path.parent.name, 'Razor')
        if match := re.fullmatch(r'RWRK_SCEN(.)0(\d\d)', stem):
            result.update(House=LETTERS[match[1]], Mission=mission_label(int(match[2])))
            if match[1] == 'G':
                result['Tags'] = 'template bases'
        elif match := re.fullmatch(r'DCITY_M(\d\d)', stem):
            result.update(House='Atreides', Mission=int(match[1]), Title=sections.get('briefing', {}).get('name', ''))
        elif match := re.fullmatch(r'[A-Z0-9]+_(.)0(\d)', stem):
            result.update(House=LETTERS[match[1]], Mission=int(match[2]))
        return result
    title = re.sub(r'^\d+p\s*-\s*', '', stem, flags=re.I)
    title = re.sub(r'^\d+x\d+\s*-?\s*', '', title)
    if match := re.match(r'(1v1|2v2|3v3|FFA)\s*-?\s*', title):
        result['Format'], title = match[1], title[match.end():]
    result['Title'] = re.sub(r'^TE - ', '', title).strip()
    sidecar = path.with_name(path.name + '.workshop.ini')
    made_for = read_map(sidecar).get('workshop', {}).get('mod', '') if sidecar.is_file() else ''
    result['Mod'] = ('TournamentEdition' if basic.get('mod') == 'TournamentEdition'
                     else 'dunecity' if path.parent.name == 'City maps' else made_for or 'vanilla')
    return result


def render(rows):
    lines = ['; Tags of the bundled maps: what the map chooser lists, filters and searches.',
             '; Title, Author, Mod, Format, House, Mission and Tags may be edited by hand. scripts/map-tags.py keeps the rest.']
    for stem, row in rows:
        lines += ['', f'[{stem}]']
        for key in MEASURED[:2] + OWNED[:1] + OWNED[2:6] + OWNED[1:2] + MEASURED[2:] + OWNED[6:]:
            value = str(row.get(key, ''))
            if value:
                lines.append(f'{key}="{value}"' if key in ('Title', 'Author', 'Tags') else f'{key}={value}')
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    old = {match[1]: dict(re.findall(r'^(\w+)="?(.*?)"?$', match[2], re.M))
           for match in re.finditer(r'^\[([^\]]+)\]\n((?:\w+=.*\n)*)', TAGS.read_text('utf-8') if TAGS.is_file() else '', re.M)}
    rows, seen = [], {}
    for path in sorted(MAPS.glob('*/*/*'), key=lambda p: (p.parent.parent.name, p.parent.name, p.name.lower())):
        if path.suffix.lower() != '.ini' or path.name.endswith('.workshop.ini'):
            continue
        if path.stem.lower() in seen:
            raise SystemExit(f'Two maps share a file name, which also identifies them in the play statistics:\n  {seen[path.stem.lower()]}\n  {path}')
        seen[path.stem.lower()] = path
        row = tags(path)
        if path.stem in old:
            row = {key: old[path.stem].get(key, '') for key in OWNED} | {key: row[key] for key in MEASURED}
        rows.append((path.stem, row))
    text = render(rows)
    if args.check:
        if not TAGS.is_file() or TAGS.read_text('utf-8') != text:
            sys.exit('data/maps/tags.ini is out of date: run python3 scripts/map-tags.py and commit it')
    else:
        TAGS.write_text(text, 'utf-8')
    print(f'{len(rows)} maps tagged')


if __name__ == '__main__':
    main()
