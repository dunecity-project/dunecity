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

SCHEMAS = Path(__file__).resolve().parent


def _detect_paths():
    """Locate repo root, benchmarks dir, and harness dir across Git checkouts, Docker, and desktop apps."""
    # Source checkout or Docker layout: <root>/tools/dune-bench/common.py
    repo_root = SCHEMAS.parents[1]
    if (repo_root / 'benchmarks/dune-bench').is_dir() and (repo_root / 'scenarios/harness').is_dir():
        return repo_root, repo_root / 'benchmarks/dune-bench', repo_root / 'scenarios/harness'
    # Desktop app layout: <app>/agent/bench/tools/common.py
    bench_dir = SCHEMAS.parent
    agent_dir = bench_dir.parent
    if (bench_dir / 'benchmarks').is_dir() and (agent_dir / 'agent-seat-loop.py').is_file():
        return agent_dir.parent, bench_dir / 'benchmarks', agent_dir
    return repo_root, repo_root / 'benchmarks/dune-bench', repo_root / 'scenarios/harness'


ROOT, BENCHMARKS_DIR, HARNESS_DIR = _detect_paths()
RESOLVED = frozenset(('won', 'lost', 'time_limit', 'reply_failure'))


def resolve_repo_file(relative_path, runtime=None):
    """Resolve a repository-relative suite/map/options path across source, app bundle, and runtime."""
    rel = Path(relative_path)
    candidates = [ROOT / rel]
    rel_posix = rel.as_posix()
    if rel_posix.startswith('benchmarks/dune-bench/'):
        candidates.append(BENCHMARKS_DIR / rel_posix[len('benchmarks/dune-bench/'):])
    if rel_posix.startswith('data/'):
        sub = rel_posix[len('data/'):]
        candidates.extend([ROOT / sub, ROOT / 'data' / sub])
    if runtime is not None:
        bdir = Path(runtime['build_dir'])
        candidates.extend([
            bdir / 'bin/dunecity.app/Contents/Resources' / rel,
            bdir / 'share/DuneCity' / rel,
            bdir / 'bin' / rel,
        ])
        if rel_posix.startswith('data/'):
            sub = rel_posix[len('data/'):]
            candidates.extend([
                bdir / 'bin/dunecity.app/Contents/Resources/data' / sub,
                bdir / 'share/DuneCity/data' / sub,
                bdir / 'bin/data' / sub,
            ])
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    return candidates[0]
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


def survival_rank_key(outcome, round_num, simulated_seconds):
    """Order survival-series rounds: earlier win > faster win > 90m draw > longer loss > reply failure."""
    if outcome == 'won':
        return (3, -round_num, -float(simulated_seconds))
    if outcome == 'time_limit':
        return (2, 0, float(simulated_seconds))
    if outcome == 'lost':
        return (1, 0, float(simulated_seconds))
    return (0, 0, 0.0)


def survival_summary(cells, tier_cells, skipped_after_win=()):
    resolved_map = {cell['cell_id']: cell for cell in cells}
    skipped_set = {row['cell_id'] for row in skipped_after_win}
    rounds = []
    best = None
    best_key = None
    won_round = None
    control_best = None
    control_best_key = None
    for idx, spec in enumerate(tier_cells):
        cid = spec['id']
        rnum = spec.get('round', idx + 1)
        if cid in resolved_map:
            row = resolved_map[cid]
            outcome = row['outcome']
            secs = 0.0 if outcome == 'reply_failure' else row['simulated_seconds']
            rounds.append(dict(round=rnum, cell_id=cid, outcome=outcome, simulated_seconds=row['simulated_seconds']))
            key = survival_rank_key(outcome, rnum, secs)
            if best_key is None or key > best_key:
                best_key = key
                best = (outcome, rnum, secs)
            if outcome == 'won' and (won_round is None or rnum < won_round):
                won_round = rnum
            ctrl = row.get('control', {})
            if ctrl.get('outcome') is not None and ctrl.get('simulated_seconds') is not None:
                ckey = survival_rank_key(ctrl['outcome'], rnum, ctrl['simulated_seconds'])
                if control_best_key is None or ckey > control_best_key:
                    control_best_key = ckey
                    control_best = (ctrl['outcome'], rnum, ctrl['simulated_seconds'])
        elif cid in skipped_set:
            rounds.append(dict(round=rnum, cell_id=cid, outcome='skipped_after_win', simulated_seconds=None))
        else:
            rounds.append(dict(round=rnum, cell_id=cid, outcome='pending', simulated_seconds=None))
    r1 = rounds[0] if rounds and rounds[0]['outcome'] not in ('pending', 'skipped_after_win') else None
    deadline = tier_cells[0]['time_limit_seconds'] if tier_cells else 5400
    total_rounds = tier_cells[0].get('total_rounds', len(tier_cells)) if tier_cells else len(rounds)
    return dict(
        deadline_seconds=deadline,
        total_rounds=total_rounds,
        rounds_played=len(cells),
        best_outcome=best[0] if best else None,
        best_round=best[1] if best else None,
        best_simulated_seconds=best[2] if best else None,
        won_round=won_round,
        r1_outcome=r1['outcome'] if r1 else None,
        r1_simulated_seconds=(0.0 if r1['outcome'] == 'reply_failure' else r1['simulated_seconds']) if r1 else None,
        control_best_outcome=control_best[0] if control_best else None,
        control_best_round=control_best[1] if control_best else None,
        control_best_simulated_seconds=control_best[2] if control_best else None,
        rounds=rounds,
    )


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


def validate_manifest(manifest, *, runtime=None):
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
        if definition.get('adaptive_rounds'):
            by_series = {}
            for cell in cells:
                if not all(k in cell for k in ('series_id', 'round', 'total_rounds')):
                    raise ValueError(f"{tier}: adaptive_rounds cell {cell['id']} requires series_id, round and total_rounds")
                by_series.setdefault(cell['series_id'], []).append(cell)
            for series_id, group in by_series.items():
                expected_total = group[0]['total_rounds']
                expected_deadline = group[0]['time_limit_seconds']
                if ([c['round'] for c in group] != list(range(1, expected_total + 1)) or
                        any(c['total_rounds'] != expected_total for c in group) or
                        any(c['time_limit_seconds'] != expected_deadline for c in group)):
                    raise ValueError(f"{tier}: series {series_id} must declare sequential rounds 1..{expected_total} with matching deadlines")
        if definition.get('scoring') == 'survival_series':
            if not cells or len({c['time_limit_seconds'] for c in cells}) != 1:
                raise ValueError(f'{tier}: survival_series tier requires cells with a single shared deadline')
    for cell in manifest['cells']:
        series_fields = [k in cell for k in ('series_id', 'round', 'total_rounds')]
        if any(series_fields):
            if not all(series_fields) or not (1 <= cell['round'] <= cell['total_rounds']):
                raise ValueError(f"{cell['id']}: series_id, round and total_rounds must be consistent")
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
            resolved_source = resolve_repo_file(source, runtime=runtime)
            if not resolved_source.is_file():
                raise ValueError(f'Authored map not found: {source}')
            if sha256(resolved_source) != cell['map'].get('sha256'):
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
            resolved_options = resolve_repo_file(options, runtime=runtime)
            if options.is_absolute() or '..' in options.parts or not resolved_options.is_file():
                raise ValueError(f"{cell['id']}: game options must be a repository file")
            if sha256(resolved_options) != cell['game_options']['sha256']:
                raise ValueError(f'Game options digest mismatch: {options}')
    reference = manifest['control_reference']
    control_path = Path(reference['path'])
    if control_path.is_absolute() or '..' in control_path.parts:
        raise ValueError('Control index must be a repository-relative path')
    resolved_control = resolve_repo_file(control_path, runtime=runtime)
    if sha256(resolved_control) != reference['sha256']:
        raise ValueError('Control index checksum does not match the suite')
    validate_control_index(load(resolved_control), manifest)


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


def summarize(cells, total, tier, pending_attempts=(), gap_fill=False, *,
              tier_definition=None, tier_cells=None, skipped_after_win=()):
    outcomes = [cell['outcome'] for cell in cells]
    attempts = [attempt for cell in cells for attempt in cell['attempts']]
    attempts.extend(attempt for cell in pending_attempts for attempt in cell['attempts'])
    reflections = [cell['reflection'] for cell in cells if 'reflection' in cell]
    costs = [attempt['cost_usd'] for attempt in attempts] + [ref['cost_usd'] for ref in reflections]
    controls = [cell['control']['outcome'] for cell in cells if cell['control']['outcome'] is not None]
    count = len(cells)
    completed_count = count + len(skipped_after_win)
    # A gap-fill run is ranked only together with the runs it completes (the board's per-model ledger).
    ranked = tier != 'smoke' and completed_count == total and not gap_fill
    result = dict(resolved=count, total=total, wins=outcomes.count('won'), losses=outcomes.count('lost'),
                  time_limits=outcomes.count('time_limit'), reply_failures=outcomes.count('reply_failure'),
                  infrastructure_attempts=sum(attempt['classification'] == 'infrastructure_failure' for attempt in attempts),
                  model_calls=sum(attempt['model_calls'] for attempt in attempts) + sum(ref['model_calls'] for ref in reflections),
                  cost_usd=money(costs) if costs and all(cost is not None for cost in costs) else None,
                  win_rate=outcomes.count('won') / count if count and ranked else None,
                  control_wins=controls.count('won'), control_total=len(controls),
                  control_win_rate=controls.count('won') / len(controls) if controls and ranked else None,
                  ranked=ranked)
    if tier_definition and tier_definition.get('scoring') == 'survival_series':
        result['survival'] = survival_summary(cells, tier_cells or [], skipped_after_win)
    return result


LOCAL_PATH = re.compile(r'''/(?:Users|home|private|tmp)/[^\s'"]*|\b[A-Za-z]:[\\/][^\s'"]*''')


def public_reason(reason, results):
    """An attempt's reason without this computer's paths: run-relative inside the results folder, else the file name."""
    if reason is None:
        return None
    return LOCAL_PATH.sub(lambda path: re.split(r'[\\/]', path[0].rstrip('\\/'))[-1],
                          reason.replace(f'{results}/', ''))


def reject_local_paths(value, where='result'):
    """A published result must not reveal the submitter's folders; the website refuses it as well."""
    if isinstance(value, dict):
        for key, item in value.items():
            reject_local_paths(item, f'{where}.{key}')
    elif isinstance(value, list):
        for index, item in enumerate(value):
            reject_local_paths(item, f'{where}[{index}]')
    elif isinstance(value, str) and (path := LOCAL_PATH.search(value)):
        raise ValueError(f'{where} contains a local path: {path[0]}')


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
    tier_definition = manifest['tiers'].get(result['tier'])
    if tier_definition is None:
        raise ValueError(f"Unknown tier {result['tier']} for suite {manifest['suite_version']}")
    tier_cells = [cell for cell in manifest['cells'] if result['tier'] in cell['tiers']]
    selected = [cell['id'] for cell in tier_cells]
    if len(filled) != len(set(filled)) or set(filled) - set(selected):
        raise ValueError('Gap-filled cells must be distinct cells of this tier')
    selected = [cell for cell in selected if cell not in filled]
    ids = [cell['cell_id'] for cell in result['cells']]
    if len(ids) != len(set(ids)) or set(ids) - set(selected):
        raise ValueError('Result has duplicate or foreign cells')
    skipped = result.get('skipped_after_win', [])
    skipped_ids = [row['cell_id'] for row in skipped]
    if skipped:
        if not tier_definition.get('stop_on_win'):
            raise ValueError('skipped_after_win is only valid for tiers with stop_on_win')
        if len(skipped_ids) != len(set(skipped_ids)) or set(skipped_ids) - set(selected) or set(skipped_ids) & set(ids):
            raise ValueError('skipped_after_win has duplicate, foreign or resolved cells')
        spec_by_id = {cell['id']: cell for cell in tier_cells}
        resolved_by_id = {cell['cell_id']: cell for cell in result['cells']}
        for row in skipped:
            spec = spec_by_id[row['cell_id']]
            won_spec = spec_by_id.get(row['won_cell_id'])
            won_row = resolved_by_id.get(row['won_cell_id'])
            if (spec.get('series_id') != row['series_id'] or spec.get('round') != row['round']
                    or won_spec is None or won_row is None or won_row['outcome'] != 'won'
                    or won_spec.get('series_id') != row['series_id'] or won_spec.get('round') != row['won_round']
                    or row['round'] <= row['won_round']):
                raise ValueError(f"Invalid skipped_after_win entry for {row['cell_id']}")
    if tier_definition.get('adaptive_rounds') and not result['harness']['learns_across_games']:
        raise ValueError('Adaptive multi-round tiers require learns_across_games=true')
    if result['suite']['id'] != manifest['suite_id'] or result['suite']['version'] != manifest['suite_version']:
        raise ValueError('Result identifies another suite')
    if result['pending_cells'] != [cell for cell in selected if cell not in ids and cell not in skipped_ids]:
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
        if (any(attempt['cost_usd'] is not None
                for group in (result['cells'], result['pending_attempts'])
                for cell in group for attempt in cell['attempts']) or
                any(cell['reflection']['cost_usd'] is not None for cell in result['cells'] if 'reflection' in cell)):
            raise ValueError('Subscription or unreported billing cannot claim a cash cost')
    if result['summary'] != summarize(result['cells'], len(selected), result['tier'], result['pending_attempts'],
                                      gap_fill=bool(filled), tier_definition=tier_definition,
                                      tier_cells=[c for c in tier_cells if c['id'] in selected],
                                      skipped_after_win=skipped):
        raise ValueError('Summary is inconsistent with attempts')
    if result['status'] == 'completed' and result['pending_cells']:
        raise ValueError('Completed result has unfinished cells')
