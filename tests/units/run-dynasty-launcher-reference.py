#!/usr/bin/env python3
"""Original Dynasty Launcher rockets against the launcher-accuracy probe's targets and ranges.

Compiles the pinned clean Dynasty checkout's simulation sources (the list compare-dynasty-routes.py
uses) with tests/units/dynasty-launcher-reference.c, takes UNIT.EMC from the build's own DUNE.PAK and
writes dynasty-rockets.csv plus a per target/range summary to --output-dir. No game data is copied
anywhere else; nothing is installed.
"""
import argparse
import ast
import collections
import csv
import math
from pathlib import Path
import re
import statistics
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--dynasty-dir', type=Path, required=True)
p.add_argument('--build-dir', type=Path, required=True)
p.add_argument('--output-dir', type=Path, required=True)
p.add_argument('--shots', type=int, default=50, help='rockets per target, range and direction')
a = p.parse_args()
dd, build, out = a.dynasty_dir.resolve(), a.build_dir.resolve(), a.output_dir.resolve()
out.mkdir(parents=True, exist_ok=True)
assert subprocess.check_output(['git', '-C', str(dd), 'rev-parse', 'HEAD'], text=True).strip() == '4469449c75f51388ad2725297a95f09a6c601905'
assert not subprocess.check_output(['git', '-C', str(dd), 'status', '--porcelain', '--', 'src', 'include'], text=True).strip()
routes = (ROOT / 'tests/units/compare-dynasty-routes.py').read_text()
SOURCES = ast.literal_eval(re.search(r'^SOURCES = (\[.*?\])$', routes, re.M).group(1))
shim = out / 'include/allegro5'
shim.mkdir(parents=True, exist_ok=True)
(shim / 'allegro.h').write_text('#include <stdbool.h>\nbool al_make_directory(const char *path);\n')
(out / 'include/buildcfg.h').write_text('#define DUNE_DYNASTY_STR "Dune Dynasty"\n#define DUNE_DYNASTY_VERSION "launcher-test"\n')
flags = ['-std=gnu11', '-O1', '-g', '-D__DARWIN_LDBL_COMPAT(x)=', '-I' + str(dd / 'include'), '-I' + str(out / 'include')]
objdir = out / 'objects'
objdir.mkdir(exist_ok=True)
objects = []
with (out / 'build.log').open('w') as log:
    for source in SOURCES:
        obj = objdir / (source.replace('/', '_') + '.o')
        extra = ['-DMap_MakeExplosion=probe_Map_MakeExplosion'] if source == 'src/unit.c' else []
        subprocess.run(['cc', *flags, *extra, '-c', str(dd / source), '-o', str(obj)], stdout=log, stderr=subprocess.STDOUT, check=True)
        objects.append(str(obj))
    for source in ['dynasty-launcher-reference.c', 'dynasty-route-stubs.c']:
        obj = objdir / (source + '.o')
        subprocess.run(['cc', *flags, '-iquote', str(dd / 'src'), '-c', str(ROOT / 'tests/units' / source), '-o', str(obj)],
                       stdout=log, stderr=subprocess.STDOUT, check=True)
        objects.append(str(obj))
    binary = out / 'dynasty-launcher'
    subprocess.run(['cc', '-Wl,-dead_strip', '-o', str(binary), *objects, '-lm'], stdout=log, stderr=subprocess.STDOUT, check=True)
archive = (build / 'bin/dunecity.app/Contents/Resources/DUNE.PAK').read_bytes()
pos, entries = 0, []
while True:
    offset = struct.unpack_from('<I', archive, pos)[0]
    pos += 4
    if offset == 0:
        break
    end = archive.index(b'\0', pos)
    entries.append((archive[pos:end].decode('ascii'), offset))
    pos = end + 1
for i, (name, offset) in enumerate(entries):
    if name.upper() == 'UNIT.EMC':
        (out / 'UNIT.EMC').write_bytes(archive[offset:entries[i + 1][1] if i + 1 < len(entries) else len(archive)])
        break
else:
    raise RuntimeError('UNIT.EMC missing from DUNE.PAK')
with (out / 'dynasty-rockets.csv').open('w') as f, (out / 'dynasty-run.log').open('w') as log:
    subprocess.run([str(binary), str(out / 'UNIT.EMC'), str(a.shots)], stdout=f, stderr=log, check=True, timeout=1200)
groups = collections.defaultdict(list)
with (out / 'dynasty-rockets.csv').open() as f:
    for row in csv.DictReader(f):
        groups[(row['target'], int(row['range']))].append(row)
lines = ['| target | range | hit % | dmg/rocket | dmg/volley | miss (tiles) | flight (s) |', '|---|---:|---:|---:|---:|---:|---:|']
for (target, distance), rows in groups.items():
    damage = [int(r['damage']) for r in rows]
    miss = [math.hypot(int(r['impact_x']) - int(r['aim_x']), int(r['impact_y']) - int(r['aim_y'])) / 256 for r in rows]
    lines.append('| %s | %d | %.0f | %.1f | %.1f | %.2f | %.2f |' % (
        target, distance, 100 * sum(d > 0 for d in damage) / len(rows), statistics.mean(damage),
        2 * statistics.mean(damage), statistics.median(miss), statistics.mean(int(r['flight_ticks']) for r in rows) / 60))
(out / 'dynasty-summary.md').write_text('\n'.join(lines) + '\n')
print('\n'.join(lines))
