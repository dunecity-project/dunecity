#!/usr/bin/env python3
"""Publish recorded native controls for a suite version's new cells.

Reads native-controls.py results (RECORDS/CELL_ID/seat-none/native-control.json), writes one
sanitized public record per new cell into the website layout under --site, carries unchanged
cells over from the previous version's index, writes the new compact index next to the
manifest, and fills the manifest's expected controls and control reference. Versions, paths
and URLs all come from the manifests; nothing here names a suite version.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / 'tools/dune-bench'))
from common import cell_definition, suite_versions, validate_control_index  # noqa: E402

PRIVATE = re.compile(r'/Users/|/home/|/private/|/tmp/|\b[A-Za-z]:[\\/]')


def digest(content):
    return hashlib.sha256(content).hexdigest()


def file_digest(path):
    value = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(chunk)
    return value.hexdigest()


def dump(value):
    return (json.dumps(value, indent=2) + '\n').encode()


def public(value, label):
    """Replace local absolute paths by named-root evidence locators; refuse anything left over."""
    if isinstance(value, dict):
        return {key: public(item, label) for key, item in value.items()}
    if isinstance(value, list):
        return [public(item, label) for item in value]
    if isinstance(value, str) and PRIVATE.search(value):
        return f'evidence://{label}/{Path(value).name}'
    return value


def record(cell_dir, manifest, receipt):
    control = json.loads((cell_dir / 'native-control.json').read_text())
    cell = control['cell']
    if control['mode'] != 'seat-none' or control['provenance']['binary_sha256'] != receipt['binary_sha256']:
        raise ValueError(f'{cell_dir}: not a seat-none control of the given runtime')
    evidence = {}
    # The control's own files and the native log/summary; not the probe bundle link or AI profile.
    files = [*cell_dir.glob('*'), *(cell_dir / 'game').glob('*.json'), *(cell_dir / 'game').glob('*.log')]
    for path in sorted(item for item in files if item.is_file() and not item.is_symlink()):
        relative = path.relative_to(cell_dir).as_posix()
        evidence[relative] = dict(sha256=file_digest(path), bytes=path.stat().st_size, exported=False)
    document = dict(
        schema_version=1, suite_id=manifest['suite_id'], suite_version=manifest['suite_version'],
        seat_route=manifest['seat_route'], status='recorded', record_kind='native_control_record',
        id='native-' + control['game_id'], cell_id=cell['id'], game_id=control['game_id'],
        outcome=control['outcome'], cycle=control['cycle'], digest=str(control['digest']),
        simulated_seconds=control['simulated_seconds'], wall_seconds=control.get('wall_seconds'),
        model_calls=0, model_cost_usd=0, house=cell['house'], difficulty=cell['difficulty'],
        game_seed=cell['game_seed'], start_slot=cell['start_slot'], cell=cell,
        recording=dict(repository='https://github.com/dunecity-project/dunecity',
                       source_sha=receipt['source_sha'],
                       collector_source_sha=control['provenance'].get('collector_source_sha'),
                       **{key: receipt[key] for key in ('recipe', 'build_recipe', 'build_inputs_sha256',
                                                        'binary_sha256', 'data_sha256', 'platform',
                                                        'build_description')}),
        native_control=public({key: value for key, value in control.items() if key != 'cell'}, 'native-control'),
        original_evidence=evidence)
    content = dump(document)
    if PRIVATE.search(content.decode()):
        raise ValueError(f'{cell_dir}: private location left in the public record')
    return document, content


def main():
    versions = suite_versions(HERE)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest', type=Path, default=HERE / (versions[-1] + '.json'))
    parser.add_argument('--records', type=Path, required=True, help='native-controls.py --results directory')
    parser.add_argument('--runtime-receipt', type=Path, required=True)
    parser.add_argument('--site', type=Path, required=True, help='Website root receiving bench-results/controls/...')
    args = parser.parse_args()
    manifest = json.loads(args.manifest.read_text())
    version = manifest['suite_version']
    older = [item for item in versions if tuple(map(int, item.split('.'))) < tuple(map(int, version.split('.')))]
    previous = json.loads((HERE / (older[-1] + '.json')).read_text()) if older else None
    previous_index = json.loads((ROOT / previous['control_reference']['path']).read_text()) if previous else dict(controls=[])
    reference_url = (previous or manifest)['control_reference']['url']
    prefix = reference_url.rsplit('/', 2)[0]  # .../controls/<suite>/<version>/index.json -> .../controls/<suite>
    receipt = json.loads(args.runtime_receipt.read_text())
    carried = {row['cell_id']: row for row in previous_index['controls']}
    old_cells = {cell['id']: cell_definition(cell) for cell in previous['cells']} if previous else {}
    controls, references = [], {}
    for cell in manifest['cells']:
        if cell['id'] in carried and old_cells.get(cell['id']) == cell_definition(cell):
            controls.append(carried[cell['id']])
            references[cell['id']] = next(old['expected_control'] for old in previous['cells'] if old['id'] == cell['id'])
            continue
        cell_dir = args.records / cell['id'] / 'seat-none'
        if not (cell_dir / 'native-control.json').is_file():
            raise FileNotFoundError(f'No recorded native control for new cell {cell["id"]}: {cell_dir}')
        document, content = record(cell_dir, manifest, receipt)
        if cell_definition(document['cell']) != cell_definition(cell):
            raise ValueError(f'{cell["id"]}: recorded control played another cell definition')
        relative = f'bench-results/controls/{manifest["suite_id"]}/{version}/records/{cell["id"]}.json'
        target = args.site / 'website' / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
        controls.append(dict(cell_id=cell['id'], outcome=document['outcome'], digest=document['digest'],
                             cycle=document['cycle'], sha256=digest(content), url=f'{prefix}/{version}/records/{cell["id"]}.json'))
        references[cell['id']] = dict(reference=document['id'], outcome=document['outcome'], digest=document['digest'],
                                      simulated_seconds=document['simulated_seconds'])
        print(f"{cell['id']}: {document['outcome']} at {document['simulated_seconds'] / 60:.1f} min", flush=True)
    new_cells = len(controls) - sum(cell_id in carried for cell_id in references)
    index = dict(schema_version=1, suite_id=manifest['suite_id'], suite_version=version, seat_route=manifest['seat_route'],
                 status='recorded',
                 description=(f'Compact references to native QuantBot observer controls for suite {version}: '
                              f'{len(controls) - new_cells} unchanged cells carry their {older[-1] if older else ""} records; '
                              f'{new_cells} new cells were recorded from source {receipt["source_sha"]} '
                              f'(seat-none observer, 0 model calls).'),
                 controls=controls)
    for cell in manifest['cells']:
        cell['expected_control'] = references[cell['id']]
    validate_control_index(index, manifest)
    content = dump(index)
    index_path = HERE / f'{version}-controls.json'
    index_path.write_bytes(content)
    site_index = args.site / 'website' / f'bench-results/controls/{manifest["suite_id"]}/{version}/index.json'
    site_index.parent.mkdir(parents=True, exist_ok=True)
    site_index.write_bytes(content)
    manifest['control_reference'] = dict(path=index_path.relative_to(ROOT).as_posix(), sha256=digest(content),
                                         url=f'{prefix}/{version}/index.json', description=index['description'])
    args.manifest.write_bytes(dump(manifest))
    print(f'Index {index_path.relative_to(ROOT)}: {len(controls)} controls, {new_cells} new')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
