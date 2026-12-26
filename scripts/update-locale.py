#!/usr/bin/env python3
"""Update the translation template and the language files in data/locale. See docs/translating.md.

  scripts/update-locale.py                       refresh dunelegacy.pot and report every language's coverage
  scripts/update-locale.py Russian               also bring Russian.ru.po up to date with it
  scripts/update-locale.py --new Polish pl Polski    start Polish.pl.po

The template holds the texts of the source code (_() and N_()) and those of the game's data files:
the original Dune II texts, the campaigns' region texts and briefings, the achievements and the mod
descriptions. The game looks all of them up by their English text. Needs GNU gettext (xgettext, msgmerge).
"""
import argparse
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCALE = ROOT / 'data/locale'
TEMPLATE = LOCALE / 'dunelegacy.pot'
HOUSES = ('Harkonnen', 'Atreides', 'Ordos', 'Fremen', 'Sardaukar', 'Mercenary', 'Neutral', 'Rebels',
          'Corruptique', 'Wildspade', 'Kleshmersh', 'Tharpique')
PLAYERS = [f'{family} {level}' for family, levels in (
    ('QuantBot', ('Easiest', 'Easy', 'Medium', 'Hard', 'Brutal', 'Defend')),
    ('Razor AI', ('Easy', 'Normal', 'Hard', 'Brutal'))) for level in levels] + [
    f'QuantBot {level} ({role})' for role in ('Builder', 'Fighter')
    for level in ('Easy', 'Medium', 'Hard', 'Brutal', 'Defend')] + [
    'AI Player (easy)', 'AI Player (medium)', 'AI Player (hard)', 'CampaignAIPlayer', 'SmartBot']


# --- the original Dune II files -------------------------------------------------------------------

def read_pak(path):
    data = path.read_bytes()
    entries, at = [], 0
    while (offset := struct.unpack_from('<I', data, at)[0]) != 0:
        end = data.index(0, at + 4)
        entries.append((data[at + 4:end].decode(), offset))
        at = end + 1
        if at >= entries[0][1]:
            break
    ends = [offset for _, offset in entries[1:]] + [len(data)]
    return {name: data[offset:end] for (name, offset), end in zip(entries, ends)}


FIRST = ' etainosrlhcdupm'
SECOND = ('tasio wb', ' rnsdalm', 'h ieoras', 'nrtlc sy', 'nstcloer', ' dtgesio', 'nr ufmsw', ' tep.ica',
          'e oiadur', ' laeiyod', 'eia otru', 'etoakhlr', ' eiu,.oa', 'nsrctlai', 'leoiratp', 'eaoip bm')


def decode(text):
    """decodeString() of misc/string_util.cpp."""
    out, at = bytearray(), 0
    while at < len(text):
        c = text[at]
        if c & 0x80:
            out += (FIRST[(c >> 3) & 15] + SECOND[(c >> 3) & 15][c & 7]).encode()
        elif c == 0x1b:
            at += 1
            out.append((text[at] + 0x7f) & 255)
        elif c in (13, 12):
            out.append(10)
        elif c == 0x1f:
            out.append(46)
        else:
            out.append(c)
        at += 1
    return bytes(out)


def c_string(data, offset):
    return data[offset:data.index(0, offset)]


def indexed_texts(data, encoded=False):
    count = struct.unpack_from('<H', data)[0] // 2 - 1
    data += b'\0'
    texts = [c_string(data, struct.unpack_from('<H', data, 2 * i)[0]) for i in range(count)]
    return [(decode(t) if encoded else t).decode('cp850') for t in texts]


def mentat_texts(data):
    end, at = 20 + struct.unpack_from('>I', data, 16)[0], 20
    while at < end:
        yield c_string(data, at + 7).decode('cp850')
        entry = decode(c_string(data, struct.unpack_from('>I', data, at + 1)[0])).decode('cp850')
        name, _, content = entry.partition('*')[2].partition(' \n')
        yield name
        yield content
        at += data[at]


def dune2_texts(used):
    """The texts of ENGLISH.PAK and INTRO.PAK that the game shows; used holds the @FILE|index references."""
    files = {}
    for name in ('ENGLISH.PAK', 'INTRO.PAK', 'MENTAT.PAK', 'DUNE.PAK'):
        if (path := ROOT / 'data' / name).exists():
            files.update(read_pak(path))
    for name in ('TEXTH.ENG', 'TEXTA.ENG', 'TEXTO.ENG'):
        yield name, indexed_texts(files[name], True)
    for name in ('DUNE.ENG', 'MESSAGE.ENG'):
        texts = indexed_texts(files[name])
        indices = {int(i) for f, i in used if f == name}
        if name == 'DUNE.ENG':
            indices |= set(range(283, min(331, len(texts))))     # CutScenes/Meanwhile.cpp
        yield name, [texts[i] for i in sorted(indices) if i < len(texts)]
    yield 'INTRO.ENG', indexed_texts(files['INTRO.ENG'])
    for name in ('MENTATH.ENG', 'MENTATA.ENG', 'MENTATO.ENG'):
        yield name, list(mentat_texts(files[name]))


# --- the game's own data --------------------------------------------------------------------------

def ini_values(text, wanted):
    """Values as INIFile returns them: without surrounding quotes; section and key are matched as a pair."""
    section = ''
    for line in re.split(r'[\r\n]+', text):
        line = line.strip()
        if line.startswith('['):
            section = line[1:line.index(']')]
        elif '=' in line and not line.startswith(';'):
            key, value = (part.strip() for part in line.split('=', 1))
            if wanted(section, key) and value.strip('"'):
                yield value.strip('"')


def region_texts():
    wanted = lambda section, key: re.fullmatch(r'(ENG)?TXT ?\d+', key.upper())
    for path in sorted((ROOT / 'data').glob('*.PAK')):
        for name, content in read_pak(path).items():
            if name.startswith('REGION'):
                yield from ini_values(content.decode('cp850'), wanted)
    for pattern in ('data/REGION*.INI', 'data/campaign_vanilla/REGION*.INI', 'mods/*/campaign/REGION*.INI'):
        for path in sorted(ROOT.glob(pattern)):
            yield from ini_values(path.read_text('cp850'), wanted)


def data_texts(used):
    yield from dune2_texts(used)
    yield 'REGION?.INI', list(region_texts())
    wanted = lambda section, key: section == 'BRIEFING' and key in ('Name', 'Text', 'Win', 'Lose')
    for path in sorted((ROOT / 'data/maps/singleplayer').glob('*')):
        if path.suffix.lower() == '.ini' and not path.name.startswith('RWRK_'):
            yield path.name, list(ini_values(path.read_text('utf-8', 'replace'), wanted))
    wanted = lambda section, key: key in ('Name', 'Description')
    yield 'config/Achievements.ini', list(ini_values((ROOT / 'config/Achievements.ini').read_text('utf-8'), wanted))
    wanted = lambda section, key: key == 'Description'
    for path in sorted(ROOT.glob('mods/*/mod.ini')):
        if not path.parent.name.startswith('community-'):
            yield f'mods/{path.parent.name}/mod.ini', list(ini_values(path.read_text('utf-8'), wanted))
    yield 'house names', HOUSES
    yield 'computer players', PLAYERS


# --- template and language files ------------------------------------------------------------------

def quote(text):
    return '"' + text.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\r', '\\r').replace('\t', '\\t') + '"'


def source_template(output):
    files = sorted(str(path.relative_to(ROOT)) for folder in ('include', 'src')
                   for path in (ROOT / folder).rglob('*') if path.suffix in ('.cpp', '.h', '.mm'))
    subprocess.run(['xgettext', '--language=C++', '-k_', '-kN_', '--from-code=UTF-8', '--no-wrap', '--sort-by-file',
                    '--package-name=dunecity', '-o', str(output), *files], cwd=ROOT, check=True)
    return output.read_text('utf-8')


def msgids(text):
    ids = re.findall(r'^msgid ((?:"(?:[^"\\]|\\.)*"\n?)+)', text, re.M)
    return {''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', entry)) for entry in ids}


def write_template():
    with tempfile.TemporaryDirectory() as folder:
        text = source_template(Path(folder) / 'source.pot')
    text = re.sub(r'"POT-Creation-Date:.*\n', '', text)     # changes on every run
    known = msgids(text)
    used = re.findall(r'^msgid "@(\w+\.ENG)\|(\d+)', text, re.M)
    added = []
    for origin, texts in data_texts(used):
        for entry in texts:
            quoted = quote(entry)
            if re.search('[A-Za-z]', entry) and quoted[1:-1] not in known:
                known.add(quoted[1:-1])
                added.append(f'#. {origin}\nmsgid {quoted}\nmsgstr ""\n')
    TEMPLATE.write_text(text.rstrip('\n') + '\n\n' + '\n'.join(added), 'utf-8')


def header(path):
    text = path.read_text('utf-8')
    return dict(re.findall(r'^"([\w-]+): (.*?)\\n"$', text[:text.index('\n\n')], re.M))


def without_references(text):
    """Languages that play with the English Dune II files translate the texts, not the references to them."""
    entries = text.split('\n\n')
    return '\n\n'.join(entry for entry in entries if not re.search(r'^msgid "@', entry, re.M))


def template_for(path):
    """The template's entries that this language needs."""
    text = TEMPLATE.read_text('utf-8')
    if header(path).get('X-Dune2-Files', 'ENG') == 'ENG':
        return without_references(text)
    # The PAK files already hold this language's versions of the original texts.
    return '\n\n'.join(entry for entry in text.split('\n\n') if not re.match(r'#\. (\w+\.ENG|REGION\?\.INI)\n', entry))


def merge(path):
    with tempfile.NamedTemporaryFile('w', suffix='.pot', encoding='utf-8') as template:
        template.write(template_for(path))
        template.flush()
        subprocess.run(['msgmerge', '--quiet', '--update', '--backup=none', '--no-fuzzy-matching', '--no-wrap',
                        str(path), template.name], check=True)
    subprocess.run(['msgattrib', '--no-obsolete', '--no-wrap', '-o', str(path), str(path)], check=True)


def entries(path):
    """msgid -> msgstr, both still escaped."""
    found = re.findall(r'^msgid ((?:"(?:[^"\\]|\\.)*"\n)+)msgstr ((?:"(?:[^"\\]|\\.)*"(?:\n|$))+)', path.read_text('utf-8'), re.M)
    join = lambda text: ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', text))
    return {join(msgid): join(msgstr) for msgid, msgstr in found}


def placeholders(text):
    return re.findall(r'%[-+0#]*\d*(?:\.\d+)?(?:ll|l|z)?[diuoxXfFeEgGaAcsp%]', text)


def report(path):
    """Prints the coverage; returns the number of translations whose %-placeholders do not match."""
    own = entries(path)
    template = {msgid for msgid in msgids(template_for(path)) if msgid}
    done = sum(1 for msgid in template if own.get(msgid))
    print(f'{path.name}: {done} of {len(template)} texts translated')
    wrong = [msgid for msgid, msgstr in own.items()
             if msgid and msgstr and msgid in template and placeholders(msgid) != placeholders(msgstr)
             and not msgid.startswith('@')]
    for msgid in wrong:
        print(f'  different placeholders: "{msgid}" -> "{own[msgid]}"')
    return len(wrong)


def create(name, code, native):
    path = LOCALE / f'{name}.{code}.po'
    if path.exists():
        sys.exit(f'{path} already exists')
    path.write_text(f'''# {name} translation for DuneCity.
msgid ""
msgstr ""
"Project-Id-Version: dunecity\\n"
"Language: {code}\\n"
"MIME-Version: 1.0\\n"
"Content-Type: text/plain; charset=UTF-8\\n"
"Content-Transfer-Encoding: 8bit\\n"
"X-Native-Name: {native}\\n"

''', 'utf-8')
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('language', nargs='*', help='language files to bring up to date, e.g. Russian')
    parser.add_argument('--new', nargs=3, metavar=('ENGLISH_NAME', 'CODE', 'NATIVE_NAME'), help='start a new language')
    args = parser.parse_args()
    write_template()
    if args.new:
        merge(create(*args.new))
    for name in args.language:
        found = list(LOCALE.glob(f'{name}.*.po'))
        if not found:
            parser.error(f'no language file for {name}')
        merge(found[0])
    wrong = sum([report(path) for path in sorted(LOCALE.glob('*.po')) if not path.name.startswith('English.')])
    sys.exit(1 if wrong else 0)


if __name__ == '__main__':
    main()
