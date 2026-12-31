#!/usr/bin/env python3
"""Publish the native reference games of a suite.

Reads RECORDS/controls/CELL.json and RECORDS/runtime.json as written by

    python3 tools/dune-bench/run.py --references-only --game GAME --results RECORDS

writes one public record per game into the website under --site, writes the compact index next to the
manifest, and fills the manifest's expected controls and control reference. Versions, paths and URLs all
come from the manifest; nothing here names a suite version."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / 'tools/dune-bench'))
from common import cell_definition, object_digest, suite_versions, validate_control_index, validate_manifest  # noqa: E402

PRIVATE = re.compile(r'/Users/|/home/|/private/|/tmp/|\b[A-Za-z]:[\\/]')


def digest(content):
    return hashlib.sha256(content).hexdigest()


def dump(value):
    return (json.dumps(value, indent=2) + '\n').encode()


def record(cell, score, manifest, runtime, source_sha):
    definition = cell_definition(cell)
    document = dict(
        schema_version=1, suite_id=manifest['suite_id'], suite_version=manifest['suite_version'],
        seat_route=manifest['seat_route'], status='recorded', record_kind='native_control_record',
        id='native-' + score['game_id'], cell_id=cell['id'], game_id=score['game_id'], outcome=score['outcome'],
        cycle=score['cycle'], digest=str(score['digest']), simulated_seconds=score['scorecard']['game_seconds'],
        model_calls=0, model_cost_usd=0, cell=definition, cell_sha256=object_digest(definition),
        recording=dict(repository='https://github.com/dunecity-project/dunecity', **{**runtime, 'source_sha': source_sha}),
        final={key: score[key] for key in ('economy', 'army', 'enemy_army')})
    content = dump(document)
    if PRIVATE.search(content.decode()):
        raise ValueError(f"{cell['id']}: private location left in the public record")
    return document, content


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--manifest', type=Path, default=HERE / (suite_versions(HERE)[-1] + '.json'))
    parser.add_argument('--records', type=Path, required=True, help='run.py --references-only --results directory')
    parser.add_argument('--source-sha', help='Commit the recording game was built from, when the game does not say')
    parser.add_argument('--site', type=Path, required=True, help='Website checkout receiving website/bench-results/controls/...')
    args = parser.parse_args()
    manifest = json.loads(args.manifest.read_text())
    version = manifest['suite_version']
    runtime = json.loads((args.records / 'runtime.json').read_text())
    source_sha = runtime['source_sha'] or args.source_sha
    if not re.fullmatch('[a-f0-9]{40}', source_sha or ''):
        parser.error('This game was built without its commit: name it with --source-sha')
    index_url = manifest['control_reference']['url']
    prefix = index_url.rsplit('/', 1)[0]
    folder = args.site / 'website' / prefix.split('/', 3)[3]
    controls = []
    for cell in manifest['cells']:
        document, content = record(cell, json.loads((args.records / 'controls' / f"{cell['id']}.json").read_text()),
                                   manifest, runtime, source_sha)
        target = folder / 'records' / f"{cell['id']}.json"
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
        controls.append(dict(cell_id=cell['id'], outcome=document['outcome'], digest=document['digest'],
                             cycle=document['cycle'], sha256=digest(content), url=f"{prefix}/records/{cell['id']}.json"))
        cell['expected_control'] = dict(reference=document['id'], outcome=document['outcome'], digest=document['digest'],
                                        simulated_seconds=document['simulated_seconds'])
        print(f"{cell['id']}: {document['outcome']} at {document['simulated_seconds'] / 60:.1f} min", flush=True)
    index = dict(schema_version=1, suite_id=manifest['suite_id'], suite_version=version, seat_route=manifest['seat_route'],
                 status='recorded', controls=controls,
                 description=f'QuantBot Brutal alone in the seat of every game of suite {version}, recorded from source {source_sha}.')
    content = dump(index)
    index_path = HERE / f'{version}-controls.json'
    index_path.write_bytes(content)
    (folder / 'index.json').write_bytes(content)
    manifest['control_reference'] = dict(path=index_path.relative_to(ROOT).as_posix(), sha256=digest(content),
                                         url=index_url, description=index['description'])
    validate_manifest(manifest)
    validate_control_index(index, manifest)
    args.manifest.write_bytes(dump(manifest))
    print(f'Index {index_path.relative_to(ROOT)}: {len(controls)} controls')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
