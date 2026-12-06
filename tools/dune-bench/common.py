"""Dune Bench's deterministic file, schema and scoring rules (stdlib only)."""
from contextlib import contextmanager
from datetime import datetime, timezone
from decimal import Decimal
import fcntl
import hashlib
import json
import math
import os
from pathlib import Path
import re
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SCHEMAS = Path(__file__).resolve().parent
RESOLVED = frozenset(('won', 'lost', 'time_limit', 'reply_failure'))
# Players see win / loss / draw. A game that reaches its time limit without an
# elimination is a draw; result.json keeps the stored outcome `time_limit`.
SHOWN = {'won': 'win', 'lost': 'loss', 'time_limit': 'draw', 'reply_failure': 'reply failed'}


def fighter_difficulty(cell):
    """QuantBot difficulty commanding the seat's army; enemies use the cell difficulty unless a roster says otherwise."""
    return cell.get('fighter_difficulty', cell['difficulty'])


def scenario_sides(cell):
    """house:team:class entries for a cell with an explicit roster (several enemy houses), else None."""
    if 'roster' not in cell:
        return None
    sides = []
    for side in cell['roster']:
        if side['controller'] == 'seat':
            player = 'qBot' + fighter_difficulty(cell).title()
        elif side['controller'] == 'ai-player':
            player = 'AIPlayer' + side['difficulty'].title()
        else:
            player = 'qBot' + side['difficulty'].title()
        sides.append(f"{side['house']}:{side['team']}:{player}")
    return ','.join(sides)


def suite_versions(directory):
    """Suite manifests present in a directory, oldest first (VERSION.json, not VERSION-controls.json)."""
    found = [path.stem for path in Path(directory).glob('*.json') if re.fullmatch(r'\d+\.\d+\.\d+', path.stem)]
    return sorted(found, key=lambda version: tuple(map(int, version.split('.'))))


def cell_definition(cell):
    """What a game plays: equal definitions in two suite versions are the same test."""
    return {key: value for key, value in cell.items() if key not in ('tiers', 'expected_control')}


def shown(outcome):
    return SHOWN.get(outcome, str(outcome))


def wld(outcomes):
    outcomes = list(outcomes)
    text = f"{outcomes.count('won')} win / {outcomes.count('lost')} loss / {outcomes.count('time_limit')} draw"
    failed = outcomes.count('reply_failure')
    return text + (f" / {failed} reply failed" if failed else '')


def now():
    return datetime.now(timezone.utc).isoformat().replace('+00:00', 'Z')


def sha256(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def object_digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(',', ':'),
                                     allow_nan=False).encode()).hexdigest()


def load(path):
    with Path(path).open() as stream:
        return json.load(stream)


def atomic_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    name = None
    try:
        with tempfile.NamedTemporaryFile('w', dir=path.parent, prefix='.' + path.name,
                                         suffix='.tmp', delete=False) as stream:
            name = stream.name
            json.dump(value, stream, indent=2, allow_nan=False)
            stream.write('\n')
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(name, path)
        name = None
    finally:
        if name is not None:
            os.unlink(name)


@contextmanager
def lock(path):
    """Kernel-owned lock: cancellation/crash cannot leave a stale lock owner."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a') as stream:
        fcntl.flock(stream, fcntl.LOCK_EX)
        try:
            yield
        finally:
            fcntl.flock(stream, fcntl.LOCK_UN)


def validate(value, schema, path='$'):
    """Validate the closed JSON Schema subset used by our two published schemas.

    Unsupported validation keywords fail closed. The schemas also work with any
    independent Draft 2020-12 validator; running the benchmark needs no pip install.
    """
    supported = {'$schema', '$id', 'title', 'description', 'type', 'properties',
                 'required', 'additionalProperties', 'items', 'minItems', 'maxItems',
                 'uniqueItems', 'minimum', 'maximum', 'minLength', 'pattern', 'enum',
                 'const', 'oneOf', 'format', 'propertyNames'}
    unknown = set(schema) - supported
    if unknown:
        raise ValueError(f'{path}: unsupported schema keywords {sorted(unknown)}')
    if 'oneOf' in schema:
        matches = 0
        for option in schema['oneOf']:
            try:
                validate(value, option, path)
                matches += 1
            except ValueError:
                pass
        if matches != 1:
            raise ValueError(f'{path}: must match exactly one schema')
    kinds = schema.get('type', [])
    if isinstance(kinds, str):
        kinds = [kinds]
    types = {'object': lambda x: isinstance(x, dict),
             'array': lambda x: isinstance(x, list),
             'string': lambda x: isinstance(x, str),
             'boolean': lambda x: type(x) is bool,
             'integer': lambda x: type(x) is int,
             'number': lambda x: type(x) in (int, float) and math.isfinite(x),
             'null': lambda x: x is None}
    if kinds and not any(types[kind](value) for kind in kinds):
        raise ValueError(f'{path}: expected {kinds}')
    if 'const' in schema and (type(value) is not type(schema['const']) or value != schema['const']):
        raise ValueError(f'{path}: wrong constant')
    if 'enum' in schema and not any(type(value) is type(item) and value == item for item in schema['enum']):
        raise ValueError(f'{path}: not an allowed value')
    if isinstance(value, dict):
        missing = set(schema.get('required', [])) - value.keys()
        if missing:
            raise ValueError(f'{path}: missing {sorted(missing)}')
        properties = schema.get('properties', {})
        extra = value.keys() - properties.keys()
        if schema.get('additionalProperties') is False and extra:
            raise ValueError(f'{path}: unknown fields {sorted(extra)}')
        for key in value.keys() & properties.keys():
            validate(value[key], properties[key], path + '.' + key)
        if isinstance(schema.get('additionalProperties'), dict):
            for key in extra:
                validate(value[key], schema['additionalProperties'], path + '.' + key)
        if 'propertyNames' in schema:
            for key in value:
                validate(key, schema['propertyNames'], path + ' name ' + repr(key))
    if isinstance(value, list):
        if len(value) < schema.get('minItems', 0) or len(value) > schema.get('maxItems', math.inf):
            raise ValueError(f'{path}: wrong array size')
        if schema.get('uniqueItems') and len({json.dumps(item, sort_keys=True) for item in value}) != len(value):
            raise ValueError(f'{path}: duplicate array item')
        for index, item in enumerate(value):
            if 'items' in schema:
                validate(item, schema['items'], f'{path}[{index}]')
    if isinstance(value, str):
        if len(value) < schema.get('minLength', 0):
            raise ValueError(f'{path}: string too short')
        if 'pattern' in schema and not re.search(schema['pattern'], value):
            raise ValueError(f'{path}: string does not match pattern')
        if schema.get('format') == 'date-time':
            try:
                date = datetime.fromisoformat(value.replace('Z', '+00:00'))
                if date.tzinfo is None:
                    raise ValueError()
            except ValueError as error:
                raise ValueError(f'{path}: expected timestamp with timezone') from error
    if type(value) in (int, float):
        if not math.isfinite(value) or value < schema.get('minimum', -math.inf) or value > schema.get('maximum', math.inf):
            raise ValueError(f'{path}: number outside bounds')


def validate_document(value, name):
    validate(value, load(SCHEMAS / (name + '.schema.json')))


def validate_result_block(value, name):
    """The unchanged identity blocks may be embedded in another suite's envelope."""
    if name not in ('game', 'harness', 'integrity'):
        raise ValueError('Only game, harness and integrity are reusable identity blocks')
    validate(value, load(SCHEMAS / 'result.schema.json')['properties'][name])


def game_block(runtime):
    block = {key: runtime[key] for key in ('version', 'source_sha', 'binary_sha256',
             'data_sha256', 'platform', 'build_description')}
    validate_result_block(block, 'game')
    return block


def harness_block(owned_metadata, *, engine, model_id, thinking_effort, configuration, game_order):
    """Populate and return an owned metadata dict; no scoring/cadence assumptions."""
    owned_metadata.update(engine=engine, model_id=model_id, thinking_effort=thinking_effort,
                          configuration=configuration, configuration_sha256=object_digest(configuration),
                          game_order=game_order)
    validate_result_block(owned_metadata, 'harness')
    return owned_metadata


def validate_control_index(index, manifest):
    validate_document(index, 'control-index')
    if any(index[key] != manifest[key] for key in ('suite_id', 'suite_version', 'seat_route')):
        raise ValueError('Control index identifies another suite or seat route')
    controls = {row['cell_id']: row for row in index['controls']}
    if len(controls) != len(index['controls']) or set(controls) != {cell['id'] for cell in manifest['cells']}:
        raise ValueError('Control index has duplicate, missing or foreign cells')
    for cell in manifest['cells']:
        if controls[cell['id']]['outcome'] != cell['expected_control']['outcome']:
            raise ValueError('Control index outcome disagrees with the suite reference')


def validate_manifest(manifest):
    validate_document(manifest, 'suite')
    ids = [cell['id'] for cell in manifest['cells']]
    if len(set(ids)) != len(ids):
        raise ValueError('Duplicate suite cell ID')
    for tier, definition in manifest['tiers'].items():
        cells = [cell for cell in manifest['cells'] if tier in cell['tiers']]
        if len(cells) != definition['cell_count']:
            raise ValueError(f'{tier}: declared count does not match explicit cells')
        if tier == 'smoke' and definition['ranked']:
            raise ValueError('Smoke cannot be ranked')
    for cell in manifest['cells']:
        if cell['mode'] != 'vanilla' or cell['fog']:
            raise ValueError('Suite 1.0 has no audited city/fog authority boundary')
        if cell['time_limit_seconds'] % 60:
            raise ValueError('Native runner requires whole-minute cell deadlines')
        if cell['map']['source'] == 'generated':
            if not {'size', 'seed', 'symmetric'} <= cell['map'].keys():
                raise ValueError('Generated cell lacks exact map recipe')
        else:
            source = Path(cell['map']['source'])
            if source.is_absolute() or '..' in source.parts:
                raise ValueError('Authored map must be a repository-relative path')
            if not (ROOT / source).is_file():
                raise ValueError(f'Authored map not found: {source}')
            if sha256(ROOT / source) != cell['map'].get('sha256'):
                raise ValueError(f'Authored map digest mismatch: {source}')
        if 'roster' in cell:
            roster = cell['roster']
            seats = [side for side in roster if side['controller'] == 'seat']
            if len(seats) != 1 or seats[0]['house'] != cell['house'] or 'difficulty' in seats[0]:
                raise ValueError(f"{cell['id']}: a roster has exactly one seat, the cell house, without its own difficulty")
            if any(side['controller'] != 'seat' and 'difficulty' not in side for side in roster):
                raise ValueError(f"{cell['id']}: every AI side names its difficulty")
            if any(side['controller'] == 'ai-player' and side['difficulty'] == 'brutal' for side in roster):
                raise ValueError(f"{cell['id']}: AI Player has no Brutal difficulty")
            if len({side['house'] for side in roster}) != len(roster) or len({side['team'] for side in roster}) < 2:
                raise ValueError(f"{cell['id']}: roster houses must be distinct on at least two teams")
            if cell['map']['source'] == 'generated' or cell['start_slot']:
                raise ValueError(f"{cell['id']}: a roster plays an authored map in its own slots")
        if 'game_options' in cell:
            options = Path(cell['game_options']['path'])
            if options.is_absolute() or '..' in options.parts or not (ROOT / options).is_file():
                raise ValueError(f"{cell['id']}: game options must be a repository file")
            if sha256(ROOT / options) != cell['game_options']['sha256']:
                raise ValueError(f'Game options digest mismatch: {options}')
    reference = manifest['control_reference']
    control_path = Path(reference['path'])
    if control_path.is_absolute() or '..' in control_path.parts:
        raise ValueError('Control index must be a repository-relative path')
    if sha256(ROOT / control_path) != reference['sha256']:
        raise ValueError('Control index checksum does not match the suite')
    validate_control_index(load(ROOT / control_path), manifest)


def evidence(path, base):
    path, base = Path(path), Path(base)
    try:
        relative = path.resolve().relative_to(base.resolve())
    except ValueError as error:
        raise ValueError('Evidence must stay inside its result directory') from error
    return {'path': relative.as_posix(), 'sha256': sha256(path)}


def money(values):
    """Sum decimal receipt amounts identically across supported Python versions."""
    return float(sum((Decimal(str(value)) for value in values), Decimal(0)))


def first_resolved(attempts):
    for attempt in attempts:
        if attempt['classification'] == 'resolved':
            if attempt['outcome'] not in RESOLVED:
                raise ValueError('Resolved attempt lacks a scored outcome')
            return attempt
        if attempt['classification'] != 'infrastructure_failure' or attempt['outcome'] is not None:
            raise ValueError('Infrastructure cut-off must be censored, not scored')
    return None


def summarize(cells, total, tier, pending_attempts=(), gap_fill=False):
    outcomes = [cell['outcome'] for cell in cells]
    attempts = [attempt for cell in cells for attempt in cell['attempts']]
    attempts.extend(attempt for cell in pending_attempts for attempt in cell['attempts'])
    costs = [attempt['cost_usd'] for attempt in attempts]
    controls = [cell['control']['outcome'] for cell in cells if cell['control']['outcome'] is not None]
    count = len(cells)
    # A gap-fill run is ranked only together with the runs it completes (the board's per-model ledger).
    ranked = tier != 'smoke' and count == total and not gap_fill
    return dict(resolved=count, total=total, wins=outcomes.count('won'), losses=outcomes.count('lost'),
                time_limits=outcomes.count('time_limit'), reply_failures=outcomes.count('reply_failure'),
                infrastructure_attempts=sum(attempt['classification'] == 'infrastructure_failure' for attempt in attempts),
                model_calls=sum(attempt['model_calls'] for attempt in attempts),
                cost_usd=money(costs) if costs and all(cost is not None for cost in costs) else None,
                win_rate=outcomes.count('won') / count if count and ranked else None,
                control_wins=controls.count('won'), control_total=len(controls),
                control_win_rate=controls.count('won') / len(controls) if controls and ranked else None,
                ranked=ranked)


def validate_result(result, manifest):
    validate_document(result, 'result')
    route = result['harness']['seat_route']
    if route != result['integrity']['seat_route']:
        raise ValueError('Harness and integrity seat routes differ')
    if not result['run_before_release']:
        if route != manifest['seat_route']:
            raise ValueError('Canonical results must use the declared suite seat route')
        if not result['integrity']['verified'] or not result['integrity']['match']:
            raise ValueError('Canonical results require a verified ordinary-native control match')
        if any(result['game'][key] is None for key in (
                'version', 'source_sha', 'binary_sha256', 'data_sha256')):
            raise ValueError('Canonical results require the actual game build identity')
    filled = [row['cell_id'] for row in result.get('filled_elsewhere', [])]
    selected = [cell['id'] for cell in manifest['cells'] if result['tier'] in cell['tiers']]
    if len(filled) != len(set(filled)) or set(filled) - set(selected):
        raise ValueError('Gap-filled cells must be distinct cells of this tier')
    selected = [cell for cell in selected if cell not in filled]
    ids = [cell['cell_id'] for cell in result['cells']]
    if len(ids) != len(set(ids)) or set(ids) - set(selected):
        raise ValueError('Result has duplicate or foreign cells')
    if result['suite']['id'] != manifest['suite_id'] or result['suite']['version'] != manifest['suite_version']:
        raise ValueError('Result identifies another suite')
    if result['pending_cells'] != [cell for cell in selected if cell not in ids]:
        raise ValueError('Pending cells are inconsistent with the manifest')
    for cell in result['cells']:
        resolved = first_resolved(cell['attempts'])
        if resolved is None or resolved['outcome'] != cell['outcome']:
            raise ValueError('Cell does not score its first resolved attempt')
        if cell['attempts'][-1] is not resolved:
            raise ValueError('A resolved cell was replayed')
        if [attempt['index'] for attempt in cell['attempts']] != list(range(1, len(cell['attempts']) + 1)):
            raise ValueError('Attempt indices are not contiguous')
    pending_ids = [cell['cell_id'] for cell in result['pending_attempts']]
    if len(pending_ids) != len(set(pending_ids)) or set(pending_ids) - set(result['pending_cells']):
        raise ValueError('Censored attempts must identify unfinished cells')
    for cell in result['pending_attempts']:
        if first_resolved(cell['attempts']) is not None:
            raise ValueError('Pending cell already has a resolved attempt')
    if result['harness']['configuration'].get('billing', 'unreported') != 'pay_per_use':
        if any(attempt['cost_usd'] is not None
               for group in (result['cells'], result['pending_attempts'])
               for cell in group for attempt in cell['attempts']):
            raise ValueError('Subscription or unreported billing cannot claim a cash cost')
    if result['summary'] != summarize(result['cells'], len(selected), result['tier'], result['pending_attempts'],
                                      gap_fill=bool(filled)):
        raise ValueError('Summary is inconsistent with attempts')
    if result['status'] == 'completed' and result['pending_cells']:
        raise ValueError('Completed result has unfinished cells')
