#!/usr/bin/env python3
"""Export self-reported versus records locally; never run games, models or uploads."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import sys
import tempfile
from urllib.parse import quote, unquote, urlsplit

HERE = Path(__file__).resolve().parent


def _module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


runner = _module(HERE / 'run.py', 'versus_export_runner')
common = runner.common
# import_history's absolute import must resolve to the unchanged v1 common, not
# an unrelated application's cached module or the caller's working directory.
_previous_common = sys.modules.get('common')
sys.modules['common'] = common
try:
    history = _module(runner.REFERENCE / 'import_history.py', 'versus_export_history')
finally:
    if _previous_common is None:
        del sys.modules['common']
    else:
        sys.modules['common'] = _previous_common

EvidenceRoots = history.EvidenceRoots
named_root = history.named_root
DIGEST = re.compile(r'[a-f0-9]{64}')


def _digest(data):
    return hashlib.sha256(data).hexdigest()


def _json_bytes(value, *, compact=False):
    options = {'separators': (',', ':')} if compact else {'indent': 2}
    return (json.dumps(value, sort_keys=True, allow_nan=False, **options) + '\n').encode('utf-8')


def _unique_object(pairs):
    value = {}
    for key, item in pairs:
        if key in value:
            raise ValueError('Duplicate JSON object key')
        value[key] = item
    return value


def _invalid_number(value):
    raise ValueError('Non-finite JSON number: ' + value)


def _json(data):
    return json.loads(data, object_pairs_hook=_unique_object, parse_constant=_invalid_number)


def _traversal(value):
    return '..' in unquote(value).replace('\\', '/').split('/')


def _base_url(value):
    if value is None:
        return None
    parsed = urlsplit(value)
    if (parsed.scheme != 'https' or not parsed.hostname or parsed.username is not None or
            parsed.password is not None or parsed.query or parsed.fragment or
            '\\' in value or any(character.isspace() or ord(character) < 32 for character in value) or
            _traversal(parsed.path)):
        raise ValueError('Base URL must be an HTTPS directory without credentials, query or traversal')
    try:
        parsed.port
    except ValueError as error:
        raise ValueError('Invalid HTTPS port') from error
    return value.rstrip('/') + '/'


def inventory_path(output):
    """Private sibling of the public tree; contains original paths and digests."""
    output = Path(output).expanduser().resolve()
    return output.with_name(output.name + '.transfer-inventory.json')


class _Evidence:
    def __init__(self, source, source_sha256, value, kind):
        self.source = source
        self.source_sha256 = source_sha256
        self.value = value
        self.kind = kind
        self.data = None
        self.sha256 = None
        self.name = None
        self.redactions = []


class _Copies:
    def __init__(self, roots):
        self.roots = roots
        self.files = {}
        self.references = {}
        self.locations = {}
        self.loading = set()
        self.rendering = set()

    def locate(self, locator, origin):
        if not isinstance(locator, str) or not locator or '\x00' in locator or _traversal(locator):
            raise ValueError('Evidence traversal or invalid locator')
        uri = self.roots.location(locator)
        if uri is None:
            # Relative evidence is relative to its declaring document, never cwd.
            # Absolute/remote locations must have an explicitly declared mapping.
            if (self.roots._origin(locator) is not None or '://' in locator or
                    '\\' in locator or locator.startswith('~')):
                raise ValueError('Unavailable or undeclared evidence locator')
            uri = self.roots.location(str(origin.parent / locator))
        if uri is None:
            raise ValueError('Evidence is outside the supplied read-only roots')
        source = self.roots.locate(uri)
        if not source.is_file():
            raise ValueError('Evidence must be a regular file')
        return source

    @staticmethod
    def is_reference(value):
        return isinstance(value, dict) and 'path' in value and 'sha256' in value

    def collect(self, value, origin):
        if isinstance(value, dict):
            if self.is_reference(value):
                expected = value['sha256']
                if not isinstance(expected, str) or not DIGEST.fullmatch(expected):
                    raise ValueError('Invalid evidence SHA-256')
                source = self.locate(value['path'], origin)
                record = self.files.get(source)
                if record is None:
                    data = source.read_bytes()
                    if _digest(data) != expected:
                        raise ValueError('Input evidence checksum mismatch')
                    text = data.decode('utf-8')
                    suffix = source.suffix.lower()
                    if suffix == '.json':
                        parsed, kind = _json(text), 'json'
                    elif suffix in ('.jsonl', '.ndjson'):
                        parsed, kind = [_json(line) for line in text.splitlines() if line.strip()], 'jsonl'
                    else:
                        parsed, kind = text, 'txt'
                    record = _Evidence(source, expected, parsed, kind)
                    self.files[source] = record
                    self.locations[self.roots.location(str(source))] = record
                    self.loading.add(source)
                    self.collect(parsed, source)
                    self.loading.remove(source)
                elif record.source_sha256 != expected:
                    raise ValueError('Input evidence checksum mismatch')
                elif source in self.loading:
                    raise ValueError('Cyclic evidence references')
                self.references[(origin.parent, value['path'])] = record
            for item in value.values():
                self.collect(item, origin)
        elif isinstance(value, list):
            for item in value:
                self.collect(item, origin)

    def _known(self, value, origin):
        record = self.references.get((origin.parent, value))
        if record is None:
            uri = self.roots.location(value)
            if uri is None and not _traversal(value) and '://' not in value and '\\' not in value:
                uri = self.roots.location(str(origin.parent / value))
            record = self.locations.get(uri) if uri is not None else None
        # An unpaired self-locator is metadata, not a recursively hashable copy
        # reference. Leave it to named-root cleaning instead of inventing a hash.
        return record if record is not None and record.source not in self.rendering else None

    def _locator(self, record, in_evidence):
        self.render(record)
        return record.name if in_evidence else 'evidence/' + record.name

    def rewrite(self, value, origin, *, in_evidence=False):
        # These are privately parsed inputs, not caller-owned objects. Rewrite
        # them in place; EvidenceRoots.clean supplies the one public JSON copy.
        if isinstance(value, dict):
            record = self.references[(origin.parent, value['path'])] if self.is_reference(value) else None
            for key, item in value.items():
                if record is None or key not in ('path', 'sha256'):
                    value[key] = self.rewrite(item, origin, in_evidence=in_evidence)
            if record is not None:
                value.update(path=self._locator(record, in_evidence), sha256=record.sha256)
            return value
        if isinstance(value, list):
            for index, item in enumerate(value):
                value[index] = self.rewrite(item, origin, in_evidence=in_evidence)
            return value
        if isinstance(value, str):
            record = self._known(value, origin)
            if record is not None:
                return self._locator(record, in_evidence)
        return value

    def render(self, record):
        if record.data is not None:
            return
        if record.source in self.rendering:
            raise ValueError('Cyclic evidence references')
        self.rendering.add(record.source)
        if record.kind == 'txt':
            lines = []
            for index, line in enumerate(record.value.splitlines(keepends=True)):
                ending = '\n' if line.endswith(('\n', '\r')) else ''
                value = self.rewrite(line.rstrip('\r\n'), record.source, in_evidence=True)
                lines.append(self.roots.clean(value, record.redactions, '/lines/' + str(index)) + ending)
            record.data = ''.join(lines).encode('utf-8')
        elif record.kind == 'jsonl':
            rows = []
            for index, row in enumerate(record.value):
                public = self.roots.clean(self.rewrite(row, record.source, in_evidence=True),
                                          record.redactions, '/' + str(index))
                rows.append(_json_bytes(public, compact=True))
            record.data = b''.join(rows)
        else:
            public = self.roots.clean(self.rewrite(record.value, record.source, in_evidence=True), record.redactions)
            record.data = _json_bytes(public)
        record.sha256 = _digest(record.data)
        record.name = record.sha256 + '.' + record.kind
        self.rendering.remove(record.source)


def _entries(values):
    return list(values.items()) if isinstance(values, dict) else list(values)


def export_results(result_paths, manifest_path, output, *, evidence_roots, location_roots=(), base_url=None):
    """Return the local compact index after validating and exporting all inputs.

    Only output is public. inventory_path(output) is a mode-0600 private sibling
    retaining source_sha256 separately from each sanitized copy_sha256.
    """
    base_url = _base_url(base_url)
    evidence_roots, location_roots = _entries(evidence_roots), _entries(location_roots)
    roots = EvidenceRoots(evidence_roots, location_roots=location_roots)
    if not roots.roots or any(not root.is_dir() for root in roots.roots.values()):
        raise ValueError('Supply existing named evidence directories')
    manifest_path = Path(manifest_path).expanduser().resolve()
    paths = [Path(path).expanduser().resolve() for path in result_paths]
    if not paths or len(set(paths)) != len(paths):
        raise ValueError('Supply distinct result files')
    inputs = [*roots.roots.values(), manifest_path, *paths]
    for _, value in location_roots:
        # Recorded Windows/SSH locations are aliases, not local read roots.
        if str(value).startswith('/'):
            inputs.append(Path(value).resolve())
    requested_output = Path(output).expanduser()
    if requested_output.is_symlink():
        raise ValueError('Output cannot be a symlink')
    output = history.export_directory(requested_output, inputs)
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        raise ValueError('Choose an absent or empty output directory')
    private_path = inventory_path(output)
    if private_path.exists() or private_path.is_symlink():
        raise ValueError('Transfer inventory already exists; choose a fresh output')
    manifest_data = manifest_path.read_bytes()
    manifest = _json(manifest_data)
    runner.validate_manifest(manifest)
    manifest_redactions = []
    public_manifest = roots.clean(manifest, manifest_redactions)
    runner.validate_manifest(public_manifest)
    public_manifest_data = _json_bytes(public_manifest)
    manifest_sha256 = _digest(public_manifest_data)
    copies, results = _Copies(roots), []
    run_ids = set()
    for path in paths:
        data = path.read_bytes()
        result = _json(data)
        runner.validate_result(result, manifest, manifest_path)
        for seat in result['seats']:
            harness = seat['harness']
            if harness['configuration_sha256'] != common.object_digest(harness['configuration']):
                raise ValueError('Input harness configuration checksum mismatch')
        if result['run_id'] in run_ids:
            raise ValueError('Duplicate run ID')
        run_ids.add(result['run_id'])
        result['summary'] = {}  # Recomputed from sanitized records, never copied as authority.
        copies.collect(result, path)
        results.append((path, _digest(data), result))
    # Every original digest, including transitive references, has been checked
    # before creating any export files or relabelling any reference.
    for record in sorted(copies.files.values(), key=lambda item: roots.location(str(item.source))):
        copies.render(record)
    public_results, redactions = [], {}
    for path, _, result in results:
        unknown = []
        public = roots.clean(copies.rewrite(result, path), unknown)
        public['suite']['manifest_sha256'] = manifest_sha256
        for seat in public['seats']:
            harness = seat['harness']
            harness['configuration_sha256'] = common.object_digest(harness['configuration'])
        public['summary'] = runner.summarize_results([public], public_manifest)
        public_results.append(public)
        redactions[path] = sorted(set(unknown))
    if len({value['run_id'] for value in public_results}) != len(public_results):
        raise ValueError('Sanitization produced duplicate public run IDs')
    suite = dict(id=public_manifest['suite_id'], version=public_manifest['suite_version'],
                 manifest_sha256=manifest_sha256)
    index = dict(schema_version=1, mode='versus', experimental=True, self_reported=True,
                 publication='not_claimed', suite=suite,
                 manifest=dict(path='suite.json', sha256=manifest_sha256), results=[],
                 summary=runner.summarize_results(public_results, public_manifest))
    if base_url is not None:
        index['base_url'] = base_url
        index['manifest']['url'] = base_url + 'suite.json'
    inventory = dict(schema_version=1, mode='versus-transfer', public_output=str(output),
                     suite=dict(source_path=str(manifest_path), source_sha256=_digest(manifest_data),
                                copy_path='suite.json', copy_sha256=manifest_sha256,
                                redacted_locations=sorted(set(manifest_redactions))),
                     results=[], evidence=[])
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.' + output.name + '-export-', dir=output.parent) as temporary:
        stage = Path(temporary)
        (stage / 'suite.json').write_bytes(public_manifest_data)
        for (source, source_sha256, _), public in sorted(zip(results, public_results), key=lambda pair: pair[1]['run_id']):
            runner.validate_result(public, public_manifest, stage / 'suite.json')
            run_key = _digest(public['run_id'].encode('utf-8'))
            path = 'runs/' + run_key + '.json'
            data = _json_bytes(public)
            digest = _digest(data)
            entry = dict(suite=dict(suite), run_id=public['run_id'], status=public['status'], path=path, sha256=digest)
            if base_url is not None:
                entry['url'] = base_url + quote(path, safe='/')
            index['results'].append(entry)
            destination = stage / path
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_bytes(data)
            inventory['results'].append(dict(source_path=str(source), source_sha256=source_sha256,
                                             copy_path=path, copy_sha256=digest,
                                             redacted_locations=redactions[source]))
        written = set()
        if copies.files:
            (stage / 'runs/evidence').mkdir(parents=True, exist_ok=True)
        for source, record in sorted(copies.files.items()):
            path = 'runs/evidence/' + record.name
            if record.name not in written:
                (stage / path).write_bytes(record.data)
                written.add(record.name)
            inventory['evidence'].append(dict(source_path=str(source), source_sha256=record.source_sha256,
                                              copy_path=path, copy_sha256=record.sha256,
                                              redacted_locations=sorted(set(record.redactions))))
        common.validate(index, runner.schema(HERE / 'index.schema.json'))
        index_data = _json_bytes(index, compact=True)
        (stage / 'index.json').write_bytes(index_data)
        inventory['index'] = dict(copy_path='index.json', copy_sha256=_digest(index_data))
        # Persist originals privately before the public tree becomes visible.
        descriptor = os.open(private_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(descriptor, 'wb') as stream:
            stream.write(_json_bytes(inventory))
        try:
            if output.exists():
                output.rmdir()  # Only an empty, user-selected destination is replaceable.
            os.replace(stage, output)
        except OSError:
            private_path.unlink()
            raise
    return index


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--result', type=Path, action='append', required=True)
    parser.add_argument('--suite', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--evidence-root', type=named_root, action='append', required=True, metavar='LABEL=PATH')
    parser.add_argument('--location-root', type=named_root, action='append', default=[], metavar='LABEL=PATH')
    parser.add_argument('--base-url', help='HTTPS locator prefix only; no upload or publication is performed')
    args = parser.parse_args(argv)
    try:
        index = export_results(args.result, args.suite, args.output, evidence_roots=args.evidence_root,
                               location_roots=args.location_root, base_url=args.base_url)
    except (OSError, ValueError) as error:
        parser.exit(1, f'Versus export rejected: {error}\n')
    print(f'Exported {len(index["results"])} self-reported experimental records locally; publication not claimed.')
    print('Private transfer inventory: ' + str(inventory_path(args.output)))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
