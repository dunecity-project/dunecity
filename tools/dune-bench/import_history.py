#!/usr/bin/env python3
"""Export recorded Dune Bench history without launching a game or a model.

The frozen variety identities are authoritative, not their completion-only win
rates. Published core indexes supplement that cohort; earlier failed attempts
remain decisive. Raw traces and original machine paths are not published.
Public locations refer only to explicitly named evidence, source or runtime roots.
"""
import argparse
from collections import defaultdict
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import posixpath
import re
from urllib.parse import quote, unquote, urlsplit

from common import atomic_json, money, object_digest, sha256, summarize, validate_result


REPOSITORY = 'https://github.com/dunecity-project/dunecity'
HOUSES = {0: 'harkonnen', 1: 'atreides'}
ARMY_BUDGETS = {0: 0, 3: 5000, 4: 10000}
# Original experiment billing, confirmed by the experiment owner. These are
# archival identities, not defaults inferred for future CLI-engine runs.
HISTORICAL_BILLING = {'minimax': 'pay_per_use', 'claude': 'subscription', 'omp': 'subscription'}
SCORE_FIELDS = ('game_id', 'outcome', 'seconds', 'digest', 'done', 'cycle',
                'house', 'tech_level', 'fog', 'match', 'execution_status')
PROVENANCE_FIELDS = ('sourceCommit', 'workingTreeModified', 'probeBinaryHash',
                     'sourceFingerprint', 'sourceFingerprintError')
PUBLIC_LABEL = re.compile(r'[a-z][a-z0-9]*(?:-[a-z0-9]+)*')
PRIVATE_LOCATION = re.compile(
    r'(?:file|ssh)://|'
    r'(?<![A-Za-z0-9_:/\\])(?:[A-Za-z]:[\\/]|~[\\/]|'
    r'\\{1,2}[^\\\s]+\\|//[^/\s]+/)|'
    r'(?<![A-Za-z0-9_.:/\\])/(?!/)[^\s/]|'
    r'(?<![A-Za-z0-9_:/])(?:[^:\s/@]+@)?[A-Za-z0-9_.-]+:/(?!/)')


def load(path):
    return json.loads(Path(path).read_text())


def utc(timestamp):
    return datetime.fromtimestamp(timestamp, timezone.utc).isoformat().replace('+00:00', 'Z')


def consensus(values):
    values = set(values)
    return next(iter(values)) if len(values) == 1 else None


def known_hash(value, width):
    return value if isinstance(value, str) and re.fullmatch(r'[a-f0-9]{' + str(width) + '}', value) else None


def json_bytes(value):
    return (json.dumps(value, indent=2, allow_nan=False) + '\n').encode()


def write_if_changed(path, value):
    if not path.is_file() or path.read_bytes() != json_bytes(value):
        atomic_json(path, value)


def legacy_harness_error(kind, message):
    # This old helper ValueError escaped the correction path: a censored harness defect.
    return kind == 'ValueError' and message == 'standing plan permits at most ten next items per producer'


def reply_error(kind, message):
    return (not legacy_harness_error(kind, message) and (
            kind in ('DecisionFormatError', 'ValueError', 'JSONDecodeError') or
            bool(re.search(r'no completion text|empty (?:reply|response)|invalid (?:json|decision)|'
                           r'orders must|standing plan|game_id or turn_id', message, re.I))))


def classify(score, failure):
    kind = failure.get('type', '') if failure else ''
    message = failure.get('message', '') if failure else ''
    provider_failure = kind in ('HTTPError', 'URLError') or re.search(r'\bHTTP [45]\d\d\b', message)
    # Native terminal results survive reporting/teardown failures, not provider cut-offs.
    outcome = score.get('outcome')
    if outcome in ('won', 'lost', 'time_limit') and not provider_failure:
        return 'resolved', outcome, None
    if failure is None:
        raise ValueError(f"Unclassified nonterminal score: {score['game_id']}")
    reason = f'{kind}: {message}'
    if provider_failure:
        return 'infrastructure_failure', None, reason
    if legacy_harness_error(kind, message):
        return 'infrastructure_failure', None, reason + ' (legacy harness defect; no format correction)'
    if reply_error(kind, message):
        return 'resolved', 'reply_failure', reason
    if (kind in ('BudgetStopped', 'TimeoutError', 'ConnectionError', 'OSError') or
            re.search(r'HTTP (?:429|5\d\d)|overload|rate.?limit|timed? out|timeout|'
                      r'connection|transport|provider|interrupted|cancelled|killed|'
                      r'quota|budget|USD limit', message, re.I)):
        return 'infrastructure_failure', None, reason
    raise ValueError(f"Unknown failure classification for {score['game_id']}: {reason}")


def generated_settings(text):
    if not text or not text.startswith('size='):
        return None
    settings = {}
    for pair in text.split(','):
        key, value = pair.split('=', 1)
        if key in settings:
            raise ValueError(f'Duplicate generated setting: {key}')
        settings[key] = value
    required = {'size', 'base', 'army', 'city', 'seed', 'tech', 'credits', 'symmetric'}
    if settings.keys() != required:
        raise ValueError(f'Unknown or missing generated settings: {text}')
    return {key: value if key == 'base' else int(value) for key, value in settings.items()}


def authored_source(setup):
    if not setup:
        return None
    source = setup.get('source') or ''
    if source.startswith('data/maps/'):
        return source
    _, marker, suffix = source.partition('/data/maps/')
    return 'data/maps/' + suffix if marker else None


def cell_key(cell, cadence=True):
    map_, kit = cell['map'], cell['starting_kit']
    geometry = ((map_['size'], map_['seed'], map_['symmetric']) if map_['source'] == 'generated'
                else (map_['source'], map_['sha256'], None))
    key = (*geometry, kit['base'], kit['army_selector'], kit['army_budget'], kit['city_selector'],
           cell['mode'], cell['credits'], cell['tech'], cell['fog'],
           cell['time_limit_seconds'], cell['difficulty'], cell['house'],
           cell['game_seed'], cell['start_slot'])
    return key + (cell['cadence'],) if cadence else key


def recorded_key(score, cadence=True, *, metadata=None, authored_setup=None):
    run = score['run']
    settings = generated_settings(run.get('map'))
    if settings is None:
        source = authored_source(authored_setup)
        digest = known_hash(authored_setup.get('sha256'), 64) if authored_setup else None
        credits = score.get('scorecard', {}).get('credits_start')
        if source is None or digest is None or metadata is None or credits is None:
            return None
        tech = metadata.get('tech')
        if tech is None or metadata.get('city_sim') != 0:
            return None
        name = Path(source).name
        if Path(run.get('map', '')).name != name or Path(metadata.get('source', '')).name != name:
            raise ValueError(f"Recorded authored-map identity mismatch: {score['game_id']}")
        if metadata.get('mod') != run['mod']:
            raise ValueError(f"Native/run authored mode mismatch: {score['game_id']}")
        geometry = (source, digest, None)
        kit = ('authored', 0, 0, 0)  # The hashed authored kit, without generated overrides.
    else:
        army = settings['army']
        if army not in ARMY_BUDGETS:
            return None
        geometry = (settings['size'], settings['seed'], bool(settings['symmetric']))
        kit = (settings['base'], army, ARMY_BUDGETS[army], settings['city'])
        credits, tech = settings['credits'], settings['tech']
    revision = run.get('harness_revision')
    if revision in (None, 'old5311', '5311'):
        revision = '5311'
    elif revision != 'cadence-v2':
        raise ValueError(f'Unknown historical cadence: {revision}')
    difficulty = run['enemy_difficulty']
    if run.get('partner_difficulty') != difficulty:
        raise ValueError(f"Unequal partner/enemy difficulty: {score['game_id']}")
    seconds = run['minutes'] * 60
    if score.get('match', {}).get('deadline_seconds', seconds) != seconds:
        raise ValueError(f"Conflicting deadline: {score['game_id']}")
    house = HOUSES.get(run['house'])
    if house is None or score['house'] != run['house']:
        raise ValueError(f"Conflicting controlled house: {score['game_id']}")
    key = (*geometry, *kit, run['mod'], credits, tech, run['fog'],
           seconds, difficulty, house, run['seed'], int(run['swap_starts']))
    return key + (revision,) if cadence else key


def export_directory(output, inputs):
    output = Path(output).resolve()
    if any(output == root or root in output.parents or output in root.parents for root in inputs):
        raise ValueError('Output and read-only inputs must be disjoint')
    checkout = Path(__file__).resolve().parents[2]
    if output == checkout or checkout in output.parents:
        raise ValueError('Historical results must be exported outside the game checkout')
    return output


def named_root(value):
    label, separator, path = value.partition('=')
    if not separator or not PUBLIC_LABEL.fullmatch(label) or not path:
        raise argparse.ArgumentTypeError('Use a semantic public label and path: LABEL=PATH')
    return label, path


class EvidenceRoots:
    """Map declared locations without reading logs or inferring private prefixes."""

    def __init__(self, roots, *, location_roots=()):
        entries = roots.items() if isinstance(roots, dict) else roots
        self.roots = {}
        self._prefixes = {}
        for label, value in entries:
            if label in self.roots:
                raise ValueError(f'Duplicate evidence label: {label}')
            path = Path(value).expanduser()
            root = path.resolve()
            if root in self.roots.values():
                raise ValueError('Each evidence directory must have one public label')
            self.roots[label] = root
            self._register(label, str(path.absolute()))
            self._register(label, str(root))
        entries = location_roots.items() if isinstance(location_roots, dict) else location_roots
        for label, value in entries:
            self._register(label, str(value))
        self._locations = sorted(self._prefixes.values(), key=lambda item: len(item[0]), reverse=True)

    @staticmethod
    def _origin(value):
        if value.startswith(('file://', 'ssh://')):
            parsed = urlsplit(value)
            value = unquote(parsed.path)
            if parsed.scheme == 'file' and parsed.netloc not in ('', 'localhost'):
                value = '//' + parsed.netloc + value
        value = value.replace('\\', '/')
        if not value.startswith('/') and not re.match(r'[A-Za-z]:/', value):
            return None
        # file:///C:/... is a Windows drive, not a POSIX directory named C:.
        if re.match(r'/[A-Za-z]:/', value):
            value = value[1:]
        return posixpath.normpath(value)

    def _register(self, label, value):
        if not isinstance(label, str) or not PUBLIC_LABEL.fullmatch(label):
            raise ValueError('Evidence labels must be semantic lowercase public identifiers')
        prefix = self._origin(value)
        if prefix is None:
            raise ValueError('Recorded location roots must be absolute')
        prefix = prefix.rstrip('/')
        if not prefix or re.fullmatch(r'[A-Za-z]:', prefix):
            raise ValueError('A whole filesystem cannot be a public evidence root')
        windows = bool(re.match(r'[A-Za-z]:', prefix) or prefix.startswith('//'))
        key = prefix.casefold() if windows else prefix
        previous = self._prefixes.get(key)
        if previous is not None and previous[1] != label:
            raise ValueError('A recorded location cannot have multiple public labels')
        self._prefixes[key] = prefix, label, windows

    @staticmethod
    def _uri(label, relative):
        return 'evidence://' + label + '/' + quote(relative, safe='/')

    def location(self, value):
        """Return a declared public URI, or None for an unmapped/non-location string."""
        if value.startswith('evidence://'):
            parsed = urlsplit(value)
            relative = unquote(parsed.path).lstrip('/')
            if (not PUBLIC_LABEL.fullmatch(parsed.netloc) or parsed.query or parsed.fragment or
                    '..' in relative.split('/') or self._origin(relative) is not None or
                    PRIVATE_LOCATION.search(relative)):
                return None
            return self._uri(parsed.netloc, relative)
        origin = self._origin(value)
        if origin is None:
            return None
        for prefix, label, windows in self._locations:
            candidate = origin.casefold() if windows else origin
            base = prefix.casefold() if windows else prefix
            if candidate == base or candidate.startswith(base + '/'):
                relative = origin[len(prefix):].lstrip('/')
                return None if PRIVATE_LOCATION.search(relative) else self._uri(label, relative)
        return None

    def source(self, path):
        path = Path(path).resolve()
        for label, root in self.roots.items():
            if path == root or root in path.parents:
                return self._uri(label, path.relative_to(root).as_posix() if path != root else '')
        raise ValueError('Evidence is outside the supplied read-only roots')

    def locate(self, text):
        uri = self.location(str(text))
        if uri is not None:
            parsed = urlsplit(uri)
            root = self.roots.get(parsed.netloc)
            if root is not None:
                path = (root / unquote(parsed.path).lstrip('/')).resolve()
                if (path == root or root in path.parents) and path.exists():
                    return path
        raise ValueError('Unavailable or undeclared evidence locator')

    def _string(self, value):
        location = self.location(value)
        if location is not None:
            return location, False
        if (value == '<unknown-location>' or value.startswith('evidence://') or
                PRIVATE_LOCATION.search(value)):
            return '<unknown-location>', True
        return value, False

    def clean(self, value, unknown_locations, pointer=''):
        """Copy JSON, recording only safe pointers for omitted private locations."""
        if isinstance(value, dict):
            public = {}
            for key, item in value.items():
                if key == 'historical_path_provenance':
                    continue
                if key == 'unknown_locations':
                    # Do not trust imported pointer strings as copies of private paths.
                    if item:
                        unknown_locations.append(pointer)
                    continue
                public_key, unknown = self._string(key)
                if unknown:
                    unknown_locations.append(pointer + '/*')
                    continue
                if public_key in public:
                    raise ValueError('Public location normalization produced duplicate object keys')
                child = pointer + '/' + public_key.replace('~', '~0').replace('/', '~1')
                public[public_key] = self.clean(item, unknown_locations, child)
            return public
        if isinstance(value, list):
            return [self.clean(item, unknown_locations, pointer + '/' + str(index))
                    for index, item in enumerate(value)]
        if isinstance(value, str):
            public, unknown = self._string(value)
            if unknown:
                unknown_locations.append(pointer)
            return public
        return value

    def public_document(self, value):
        if not isinstance(value, dict):
            raise ValueError('An exported evidence document must be a JSON object')
        unknown = []
        public = self.clean(value, unknown)
        if unknown:
            public['unknown_locations'] = sorted(set(unknown))
        return public


class History:
    def __init__(self, roots, manifest_path, output, controls_path, *, location_roots=()):
        self.locations = EvidenceRoots(roots, location_roots=location_roots)
        self.roots = sorted(self.locations.roots.values())
        if not self.roots:
            raise ValueError('Supply at least one labeled evidence root')
        self.manifest_path = Path(manifest_path).resolve()
        self.manifest = load(self.manifest_path)
        self.manifest_hash = sha256(self.manifest_path)
        self.control_path = Path(controls_path).resolve()
        self.original_control_hash = sha256(self.control_path)
        self.output = export_directory(output, [*self.roots, self.control_path])
        self.cells = {}
        for cell in self.manifest['cells']:
            if cell['tiers'] == ['smoke']:
                continue
            key = cell_key(cell)
            if key is not None:
                if key in self.cells:
                    raise ValueError(f'Ambiguous manifest settings: {cell["id"]}')
                self.cells[key] = cell
        self.records = {}
        self.paths = {}
        self.starts = {}
        self.ends = {}
        self.job_starts = []
        self.rows = {}
        self.files = {'evidence/controls.json': self.locations.public_document(load(self.control_path))}
        self.source_files = {}
        self.excluded = []
        self.runtime = {}
        self.authored_setups = {}
        self.ledgers = defaultdict(list)
        self.ledger_sources = defaultdict(list)
        self.frozen_identities = []
        self.original_comparisons = {}
        self.created = None


    def source_file(self, path):
        path = Path(path)
        label = self.locations.source(path)
        if label not in self.source_files:
            self.source_files[label] = {'path': label, 'sha256': sha256(path)}
        return self.source_files[label]


    def events(self):
        for root in self.roots:
            # Dispatcher journals live at the root or one family directory below
            # it. Deeper events.jsonl files are native telemetry, not run clocks.
            paths = set(root.glob('*events.jsonl')) | set(root.glob('*/*events.jsonl'))
            for path in sorted(paths):
                with path.open() as stream:
                    for line_number, line in enumerate(stream, 1):
                        try:
                            event = json.loads(line)
                        except json.JSONDecodeError as error:
                            raise ValueError(f'Invalid dispatcher journal {self.locations.source(path)}:{line_number}: {error}') from error
                        timestamp = event.get('time')
                        if not isinstance(timestamp, (int, float)):
                            continue
                        row = event.get('row', {})
                        if row.get('game_id'):
                            self.ends[row['game_id']] = min(self.ends.get(row['game_id'], timestamp), timestamp)
                        if 'STARTED' in event.get('kind', '') and event.get('job'):
                            self.job_starts.append((path.parent, event['host'], event['job'], timestamp))
                        if 'STARTED' not in event.get('kind', ''):
                            continue
                        command = event.get('command', [])
                        locator = event.get('directory')
                        if isinstance(command, list) and '--results' in command:
                            locator = command[command.index('--results') + 1]
                        if locator:
                            try:
                                directory = self.locations.locate(locator)
                            except ValueError:
                                continue  # No retained game at a queued/deferred launch path.
                            self.starts[directory] = min(self.starts.get(directory, timestamp), timestamp)
                        elif event.get('name'):
                            for evidence_root in self.roots:
                                directory = evidence_root / event['name']
                                if directory.is_dir():
                                    self.starts[directory] = min(self.starts.get(directory, timestamp), timestamp)

    def add_row(self, row):
        if not row.get('game_id'):
            return
        previous = self.rows.get(row['game_id'])
        if previous:
            for key in ('model', 'seed', 'house', 'outcome', 'difficulty', 'map'):
                if key in previous and key in row and previous[key] != row[key]:
                    raise ValueError(f'Conflicting index {key} for {row["game_id"]}')
        self.rows.setdefault(row['game_id'], {}).update(row)

    def indexes(self):
        frozen_roots = [root for root in self.roots if (root / 'variety-inputs.json').is_file()]
        if len(frozen_roots) != 1:
            raise ValueError('Supply exactly one frozen variety-inputs evidence root')
        root = frozen_roots[0]
        inputs = load(root / 'variety-inputs.json')
        metrics = load(root / 'variety-metrics.json')
        self.original_comparisons = load(root / 'variety-comparisons.json')
        self.created = datetime.strptime(inputs['created_at'], '%Y-%m-%dT%H:%M:%S%z').timestamp()
        identities = {row['game_id']: row for row in inputs['per_game_identities']}
        if len(identities) != len(inputs['per_game_identities']):
            raise ValueError('Duplicate frozen game identities')
        if {row['game_id'] for row in metrics} != identities.keys() or len(metrics) != len(identities):
            raise ValueError('Frozen metrics and identities do not describe the same games')
        for name in ('variety-inputs.json', 'variety-metrics.json', 'variety-comparisons.json'):
            self.source_file(root / name)
        for evidence_root in self.roots:
            catalog = evidence_root / 'map-sweep/manifest.json'
            if not catalog.is_file():
                continue
            self.source_file(catalog)
            for setup in load(catalog):
                source = authored_source(setup)
                if source is None:
                    continue
                name = Path(source).name
                previous = self.authored_setups.get(name)
                if previous and (authored_source(previous), previous.get('sha256')) != (source, setup.get('sha256')):
                    raise ValueError(f'Ambiguous recorded authored-map catalog: {name}')
                self.authored_setups[name] = setup
        for row in metrics:
            identity = identities[row['game_id']]
            for key in ('model', 'path', 'score_sha256', 'source_commit', 'probe_sha256'):
                if identity.get(key) != row.get(key):
                    raise ValueError(f'Frozen identity mismatch: {row["game_id"]}/{key}')
            self.add_row(row)
            record = self.record(self.locations.locate(row['path']), identity)
            self.frozen_identities.append({'game_id': record['id'],
                                           'source': self.locations.source(record['path']),
                                           'score_sha256': record['score_hash'],
                                           'model': row['model'], 'cohort': row['cohort']})
        for row in inputs['excluded_attempts']:
            self.add_row(row)
            self.record(self.locations.locate(row['path']))
        for evidence_root in self.roots:
            for name in ('primary-ladder-current.json', 'canonical-standard-rows.json',
                         'report-data-current.json', 'uncapped/rows.json',
                         'throughput-v2/aws-rows.json', 'throughput-v2/mini-rows.json'):
                path = evidence_root / name
                if not path.is_file():
                    continue
                data = load(path)
                self.source_file(path)
                rows = data.get('primary', []) + data.get('censored', []) if isinstance(data, dict) else data
                for row in rows:
                    self.add_row(row)
            runtime = evidence_root / 'runtime-manifest.json'
            if runtime.is_file():
                data = load(runtime)
                self.runtime = {key: value for key, value in data.items() if key != 'files'}
                self.source_file(runtime)
            for name in ('minimax/spend.json', 'spend-latest.json'):
                path = evidence_root / name
                if path.is_file():
                    self.source_file(path)
                    for game_id, entry in load(path).get('games', {}).items():
                        self.ledgers[game_id].append(entry)
                        self.ledger_sources[game_id].append({'path': self.locations.source(path), 'game_id': game_id,
                                                             'entry_sha256': object_digest(entry)})
        # Indexes supplement only the original core. New breadth games are frozen
        # by the variety identities, never swept from a still-running dispatcher.
        for game_id, row in list(self.rows.items()):
            if game_id in self.records or row.get('model') == 'plain-QuantBot':
                continue
            if row.get('difficulty') not in ('hard', 'brutal'):
                continue
            settings = generated_settings(row.get('map'))
            if settings != dict(size=64, base='medium', army=0, city=0, seed=7301,
                                tech=9, credits=3000, symmetric=1):
                continue
            if row.get('directory') or row.get('path'):
                directory = self.locations.locate(row.get('directory') or row['path'])
            else:
                candidates = [root / 'minimax' / row['model'] / row['game'] for root in self.roots]
                candidates = [path for path in candidates if (path / 'score.json').is_file()]
                if len(candidates) != 1:
                    raise ValueError(f'Cannot resolve published core game: {game_id}')
                directory = candidates[0]
            record = self.record(directory)
            if record['id'] != game_id:
                raise ValueError(f'Published index points at another game: {game_id}')
        # Completion-only indexes omit both billable reply failures and censored
        # budget/provider cutoffs. Recover those original core attempts for the
        # already-published engine/model/effort identities, not new live cohorts.
        identities = {(record['score']['run']['engine'], record['score']['run']['model'],
                       record['score']['run']['effort']) for record in self.records.values()
                      if record['score']['run'].get('preset') == 'builder'}
        patterns = (('minimax/*/ladder-*/failure.json', 'mini'),
                    ('uncapped/mini/*/failure.json', 'mini'),
                    ('uncapped-*/failure.json', 'aws'),
                    ('throughput-v2-*/failure.json', 'aws'))
        for root in self.roots:
            for pattern, host in patterns:
                for path in sorted(root.glob(pattern)):
                    score_path = path.with_name('score.json')
                    if not score_path.is_file():
                        continue
                    score = load(score_path)
                    run = score['run']
                    if (run['engine'], run['model'], run['effort']) not in identities:
                        continue
                    cell = self.cells.get(recorded_key(score))
                    if cell is None or 'core' not in cell['tiers']:
                        continue
                    self.add_row({'game_id': score['game_id'], 'host': host})
                    self.record(path.parent)
        # Infrastructure retries must retain their censored predecessors, including
        # attempts absent from a completion-only research cohort.
        for record in list(self.records.values()):
            match = re.fullmatch(r'(.+)-infra(\d+)', record['path'].name)
            if match:
                for index in range(int(match[2])):
                    name = match[1] + (f'-infra{index}' if index else '')
                    directory = record['path'].with_name(name)
                    if not (directory / 'score.json').is_file():
                        raise ValueError(f'Missing infrastructure predecessor: {name}')
                    previous = self.record(directory)
                    if previous['key'] != record['key']:
                        raise ValueError(f'Infrastructure replay changed cell: {name}')

    def record(self, directory, identity=None):
        directory = Path(directory).resolve()
        if directory in self.paths:
            record = self.records[self.paths[directory]]
            if identity and identity['score_sha256'] != record['score_hash']:
                raise ValueError(f'Frozen score changed: {record["id"]}')
            return record
        path = directory / 'score.json'
        digest = sha256(path)
        score = load(path)
        game_id = score['game_id']
        if score['run'].get('game_id') != game_id:
            raise ValueError(f'Native/run game ID mismatch: {game_id}')
        if identity and (identity['game_id'] != game_id or identity['score_sha256'] != digest):
            raise ValueError(f'Frozen score identity or bytes changed: {identity["game_id"]}')
        if game_id in self.records:
            if digest != self.records[game_id]['score_hash']:
                raise ValueError(f'Ambiguous score bytes for game ID: {game_id}')
            self.paths[directory] = game_id
            return self.records[game_id]
        summary_path = directory / 'game' / 'summary.json'
        summary = load(summary_path) if summary_path.is_file() else {}
        metadata = summary.get('metadata', {})
        native_runtime = dict(version=None, banner=None, platform=None)
        runtime_path = directory / 'game' / 'run.log'
        if runtime_path.is_file():
            with runtime_path.open() as stream:
                for _ in range(16):
                    line = stream.readline()
                    if not line:
                        break
                    match = re.fullmatch(r'Starting DuneCity (\S+) on (.+)', line.strip())
                    if match:
                        native_runtime = dict(version=match[1], banner=line.rstrip('\r\n'), platform=match[2])
                        break
        if identity:
            for frozen, native in (('source_commit', 'sourceCommit'), ('probe_sha256', 'probeBinaryHash')):
                if summary.get(native) is not None and identity.get(frozen) != summary[native]:
                    raise ValueError(f'Frozen/native provenance mismatch: {game_id}/{native}')
        if 'fog_of_war' in metadata.get('options', {}):
            if bool(metadata['options']['fog_of_war']) != score['run']['fog']:
                raise ValueError(f'Native/run fog mismatch: {game_id}')
        failure_path = directory / 'failure.json'
        failure = load(failure_path) if failure_path.is_file() else None
        classification, outcome, reason = classify(score, failure)
        run = score['run']
        if run.get('seat_route', 'human') != 'human':
            raise ValueError(f'Historical human-seat import cannot relabel another route: {game_id}')
        authored_setup = None
        if not run.get('map', '').startswith('size='):
            revision_path = directory / 'harness-revision.json'
            authored_setup = (load(revision_path).get('case', {}).get('setup') if revision_path.is_file()
                              else self.authored_setups.get(Path(run.get('map', '')).name))
        row = self.rows.get(game_id, {})
        for scope, host, job, timestamp in self.job_starts:
            if scope not in directory.parents and not directory.name.startswith(scope.name + '-'):
                continue
            if row.get('host') != host:
                continue
            if (job['model'], job['setup'].get('skirmish'), job['difficulty'], job['house'], job['seed'], job['swap']) == (
                    run['model'], run['map'], run['enemy_difficulty'], HOUSES[run['house']], run['seed'], run['swap_starts']):
                self.starts[directory] = min(self.starts.get(directory, timestamp), timestamp)
        record = dict(id=game_id, path=directory, score=score, score_hash=digest,
                      summary=summary, metadata=metadata, native_runtime=native_runtime, failure=failure,
                      classification=classification, outcome=outcome, reason=reason, authored_setup=authored_setup,
                      key=recorded_key(score, metadata=metadata, authored_setup=authored_setup))
        self.records[game_id] = record
        self.paths[directory] = game_id
        return record

    def receipt(self, record):
        run, card = record['score']['run'], record['score'].get('scorecard', {})
        if not isinstance(card.get('agent_calls'), int):
            raise ValueError(f'No recorded model-call count: {record["id"]}')
        costs, reported, failures = [], set(), 0
        counted = 0
        trace_path = record['path'] / 'model-turns.jsonl'
        trace_hash = hashlib.sha256()
        if trace_path.is_file():
            with trace_path.open('rb') as stream:
                for line in stream:
                    trace_hash.update(line)
                    turn = json.loads(line)
                    if turn['game_id'] != record['id']:
                        raise ValueError(f'Mixed model receipt game IDs: {record["id"]}')
                    attempts = turn.get('attempts')
                    if not attempts:
                        attempts = [dict(tokens=turn.get('tokens'), reported_model=turn.get('reported_model'))]
                    for attempt in attempts:
                        counted += 1
                        tokens = attempt.get('tokens') or {}
                        costs.append(tokens.get('cost_usd', tokens.get('cost', {}).get('total')))
                        if attempt.get('reported_model'):
                            reported.add(attempt['reported_model'])
                        if attempt.get('error') and reply_error('', attempt['error']):
                            failures += 1
        failure = record['failure'] or {}
        for attempt in failure.get('attempts', []):
            counted += 1
            tokens = attempt.get('tokens') or {}
            costs.append(tokens.get('cost_usd', tokens.get('cost', {}).get('total')))
            if attempt.get('reported_model'):
                reported.add(attempt['reported_model'])
        if record['outcome'] == 'reply_failure':
            failures += max(1, len(failure.get('attempts', [])))
        if run.get('reported_model'):
            reported.add(run['reported_model'])
        recorded_cost = money(costs) if counted == card['agent_calls'] and costs and all(
            cost is not None for cost in costs) else None
        ledgers = self.ledgers.get(record['id'], [])
        if ledgers:
            entries = {object_digest(entry): entry for entry in ledgers}
            last_calls = max(entry['calls'] for entry in entries.values())
            latest = [(digest, entry) for digest, entry in entries.items() if entry['calls'] == last_calls]
            if len(latest) != 1:
                raise ValueError(f'Conflicting equal-count spend receipts: {record["id"]}')
            ledger_digest, ledger_entry = latest[0]
            calls, nanos = ledger_entry['calls'], ledger_entry['spent_nusd']
            if len(entries) > 1:
                # Copied shared ledgers can lag behind a closed game's receipt.
                # Accept only genuine cumulative prefixes corroborated by its
                # per-call cost receipts, never an arbitrary larger dollar value.
                for entry in entries.values():
                    if any(entry.get(key, 0) > ledger_entry.get(key, 0) for key in
                           ('spent_nusd', 'input_tokens', 'output_tokens', 'cache_read_tokens')):
                        raise ValueError(f'Non-monotonic spend snapshots: {record["id"]}')
                    if any(count > ledger_entry.get('models', {}).get(model, 0)
                           for model, count in entry.get('models', {}).items()):
                        raise ValueError(f'Conflicting spend model receipts: {record["id"]}')
                known_costs = [cost for cost in costs if cost is not None]
                if len(known_costs) != calls or abs(money(known_costs) - nanos / 1_000_000_000) > 0.0000001:
                    raise ValueError(f'Stale spend snapshots lack a complete corroborating receipt: {record["id"]}')
            # The spend ledger counts billed receipts, not failed HTTP attempts.
            if calls > card['agent_calls']:
                raise ValueError(f'Billed calls exceed attempted calls: {record["id"]}')
            ledger_cost = nanos / 1_000_000_000
            if recorded_cost is not None and abs(ledger_cost - recorded_cost) > 0.0000001:
                raise ValueError(f'Conflicting recorded costs: {record["id"]}')
            recorded_cost = ledger_cost
        billing = HISTORICAL_BILLING.get(run['engine'], 'unreported')
        token_price_estimate = recorded_cost if billing == 'subscription' else None
        cash_cost = recorded_cost if billing == 'pay_per_use' else None
        wall = None
        launch_path = record['path'].with_name(record['path'].name + '-launcher-result.json')
        if launch_path.is_file():
            wall = load(launch_path).get('launcher_wall_seconds')
        record.update(model_calls=card['agent_calls'], reply_failures=failures,
                      cost_usd=cash_cost, token_price_estimate_usd=token_price_estimate, wall_seconds=wall,
                      reported_model_ids=sorted(reported))
        aggregate = dict(receipted_calls=counted, scorecard_calls=card['agent_calls'],
                         cost_usd=cash_cost, reported_model_ids=sorted(reported),
                         reply_failures=failures,
                         spend_sources=[source for source in self.ledger_sources.get(record['id'], [])
                                        if ledgers and source['entry_sha256'] == ledger_digest])
        if token_price_estimate is not None:
            aggregate['token_price_estimate_usd'] = token_price_estimate
        if ledgers:
            aggregate['billed_receipt_calls'] = calls
            aggregate['spend_entry'] = json.loads(json.dumps(ledger_entry, sort_keys=True, allow_nan=False))
        if trace_path.is_file():
            aggregate['model_turns_source'] = {'path': self.locations.source(trace_path), 'sha256': trace_hash.hexdigest()}
        return aggregate

    def bundle(self, record):
        relative = Path('evidence/games') / (record['id'] + '.json')
        if relative.as_posix() in self.files:
            return relative
        receipt = self.receipt(record)
        score = record['score']
        summary = record['summary']
        runtime_path = record['path'] / 'game' / 'run.log'
        extract = {'game_id': record['id'], 'source': self.locations.source(record['path']),
                   'original_score_sha256': record['score_hash'],
                   'score': {key: score[key] for key in SCORE_FIELDS if key in score},
                   'run': score['run'], 'scorecard': score.get('scorecard', {}),
                   'native_provenance': {key: summary.get(key) for key in PROVENANCE_FIELDS},
                   'native_metadata': record['metadata'], 'receipts': receipt,
                   'native_runtime': dict(record['native_runtime'],
                                          source=self.source_file(runtime_path) if runtime_path.is_file() else None),
                   'classification': record['classification'], 'scored_outcome': record['outcome'],
                   'failure': record['failure']}
        if record['authored_setup'] is not None and record['key'] is not None:
            extract['authored_map'] = {'source': record['key'][0], 'sha256': record['key'][1]}
            revision_path = record['path'] / 'harness-revision.json'
            if revision_path.is_file():
                extract.setdefault('original_files', []).append(self.source_file(revision_path))
        for name in ('failure.json', 'game/summary.json'):
            path = record['path'] / name
            if path.is_file():
                extract.setdefault('original_files', []).append(self.source_file(path))
        self.files[relative.as_posix()] = self.locations.public_document(extract)
        return relative

    def evidence(self, relative, result_directory):
        # All generated evidence files are referenced relative to result.json.
        import os
        value = self.files[relative.as_posix()]
        data = json_bytes(value)
        return {'path': Path(os.path.relpath(self.output / relative, result_directory)).as_posix(),
                'sha256': hashlib.sha256(data).hexdigest()}

    def order(self, record):
        timestamp = self.starts.get(record['path'], self.ends.get(record['id']))
        if timestamp is None:
            timestamp = 0 if record['classification'] == 'infrastructure_failure' else float('inf')
        return timestamp, record['id']

    def run(self):
        self.events()
        self.indexes()
        grouped = defaultdict(lambda: defaultdict(list))
        controls = defaultdict(list)
        for record in self.records.values():
            score, run = record['score'], record['score']['run']
            if run['engine'] == 'control' or run.get('preset') == 'none':
                if record['classification'] == 'resolved' and record['key'] is not None:
                    controls[record['key'][:-1]].append(record)
                continue
            if run.get('preset') != 'builder' or run.get('learning') != 'off':
                self.excluded.append({'game_id': record['id'], 'reason': 'Not the recorded non-learning builder harness'})
                continue
            key = record['key']
            cell = self.cells.get(key)
            if cell is None:
                self.excluded.append({'game_id': record['id'], 'reason': 'No exact admitted map/kit/settings/house/seed/slot/cadence cell'})
                continue
            row = self.rows.get(record['id'], {})
            for name, actual in (('seed', run['seed']), ('house', run['house']),
                                 ('model', run['model']), ('difficulty', run['enemy_difficulty'])):
                if name in row and row[name] != actual:
                    raise ValueError(f'Index/run {name} mismatch: {record["id"]}')
            identity = (run['engine'], run['model'], run['effort'])
            grouped[identity][cell['id']].append(record)
        selected, audit = {}, []
        for identity, cell_records in sorted(grouped.items()):
            selected[identity] = {}
            for cell_id, records in cell_records.items():
                resolved = [record for record in records if record['classification'] == 'resolved']
                if len(resolved) > 1 and any(record['path'] not in self.starts and
                                             record['id'] not in self.ends for record in resolved):
                    raise ValueError(f'Ambiguous resolved-attempt chronology: {identity}/{cell_id}')
                records.sort(key=self.order)
                chosen = []
                for record in records:
                    self.bundle(record)
                    if chosen and chosen[-1]['classification'] == 'resolved':
                        audit.append({'cell_id': cell_id, 'game_id': record['id'],
                                      'reason': 'Later attempt after first resolved; not scored',
                                      'evidence': self.bundle(record).as_posix()})
                    else:
                        chosen.append(record)
                selected[identity][cell_id] = chosen
        self.files['evidence/cohort.json'] = {
            'created_at': utc(self.created), 'sources': sorted(self.source_files.values(), key=lambda item: item['path']),
            'frozen_game_identities': self.frozen_identities,
            'original_completion_only_comparisons': self.original_comparisons,
            'original_controls_sha256': self.original_control_hash,
            'runtime_identity': self.runtime,
            'limitations': 'Completion-only research comparisons are retained, not adopted as reliability scores. '
                           'Source/build identities are historical self-reports, not verified clean-build attestations. '
                           'Source locators are evidence-root-relative; original raw traces are not bundled.'}
        self.files['evidence/cohort.json'] = self.locations.public_document(self.files['evidence/cohort.json'])
        self.files['evidence/audit.json'] = self.locations.public_document({
            'not_scored_later_attempts': audit,
            'not_admitted': sorted(self.excluded, key=lambda item: item['game_id'])})
        results = []
        for identity, cell_records in sorted(selected.items()):
            engine, model, effort = identity
            has_breadth = any('core' not in self.cells[records[0]['key']]['tiers']
                              for records in cell_records.values())
            tiers = ['core', 'standard', 'full'] if has_breadth else ['core']
            for tier in tiers:
                eligible = [cell for cell in self.manifest['cells'] if tier in cell['tiers']]
                relevant = {cell['id']: cell_records[cell['id']] for cell in eligible if cell['id'] in cell_records}
                if not relevant:
                    continue
                slug = re.sub(r'[^a-z0-9]+', '-', f'{engine}-{model}-{effort}-{tier}'.lower()).strip('-')
                directory = self.output / slug
                cells, pending_attempts = [], []
                for cell in eligible:
                    records = relevant.get(cell['id'], [])
                    if not records:
                        continue
                    attempts = [dict(index=index, classification=record['classification'], outcome=record['outcome'],
                                     started_at=utc(self.starts[record['path']]) if record['path'] in self.starts else None,
                                     wall_seconds=record['wall_seconds'], model_calls=record['model_calls'],
                                     reply_failures=record['reply_failures'], cost_usd=record['cost_usd'],
                                     reason=record['reason'], evidence=[self.evidence(self.bundle(record), directory)])
                                for index, record in enumerate(records, 1)]
                    if records[-1]['classification'] != 'resolved':
                        pending_attempts.append({'cell_id': cell['id'], 'attempts': attempts})
                        continue
                    record = records[-1]
                    historical_controls = controls.get(cell_key(cell, False), [])
                    candidates = [native for native in historical_controls
                                  if native['summary'].get('probeBinaryHash') is not None and
                                  native['summary'].get('probeBinaryHash') == record['summary'].get('probeBinaryHash')]
                    if len({(native['outcome'], native['score'].get('digest')) for native in candidates}) > 1:
                        raise ValueError(f'Ambiguous same-probe native control: {cell["id"]}')
                    native = candidates[0] if candidates else None
                    reference = native or (historical_controls[0] if len(historical_controls) == 1 else None)
                    control = dict(outcome=native['outcome'] if native else None,
                                   simulated_seconds=native['score']['seconds'] if native else None,
                                   digest=str(native['score']['digest']) if native else None,
                                   reference='native-' + reference['id'] if reference else None,
                                   evidence=[self.evidence(Path('evidence/controls.json'), directory)])
                    cells.append(dict(cell_id=cell['id'], outcome=record['outcome'],
                                      simulated_seconds=record['score']['seconds'], wall_seconds=record['wall_seconds'],
                                      model_calls=record['model_calls'], reply_failures=record['reply_failures'],
                                      cost_usd=record['cost_usd'], control=control, attempts=attempts,
                                      evidence=[self.evidence(self.bundle(record), directory)],
                                      reported_model_ids=record['reported_model_ids'], harness_revision=cell['cadence']))
                pending = [cell['id'] for cell in eligible if cell['id'] not in {item['cell_id'] for item in cells}]
                records = [record for values in relevant.values() for record in values]
                versions = [record['native_runtime']['version'] for record in records]
                binaries = [known_hash(record['summary'].get('probeBinaryHash'), 64) for record in records]
                sources = [known_hash(record['summary'].get('sourceCommit'), 40) for record in records]
                data_hash = (known_hash(self.runtime.get('data_manifest_sha256'), 64)
                             if consensus(binaries) == self.runtime.get('probe_sha256') else None)
                config = {'seat_route': 'human',
                          'billing': HISTORICAL_BILLING.get(engine, 'unreported'),
                          'billing_provenance': 'Original experiment owner: OpenAI/Claude Code subscriptions; direct MiniMax API usage. Recorded token-price estimates are not cash invoices.',
                          'token_price_estimates_usd': {record['id']: record['token_price_estimate_usd'] for record in records
                                                       if record['token_price_estimate_usd'] is not None},
                          'cadences': sorted({self.cells[record['key']]['cadence'] for record in records}),
                          'per_game_configuration_sha256': {record['id']: object_digest(
                              self.files[self.bundle(record).as_posix()]['run']) for record in records},
                          'game_order_basis': 'Recorded launch timestamp, then completion timestamp. Censored prefixes without clocks precede timed attempts in stable game-ID order; their actual relative order is unknown.',
                          'prompt': 'Recorded tuned builder guidance, management report and standing plans; no cross-game learning or human decisions.',
                          'recorded_runtime_identity': self.runtime}
                row_created = max([self.created] + [self.ends.get(record['id'], 0) for record in records])
                result = dict(schema_version=1, run_id='historical-20261204-' + slug, created_at=utc(row_created),
                              suite={'id': self.manifest['suite_id'], 'version': self.manifest['suite_version'], 'manifest_sha256': self.manifest_hash},
                              tier=tier, status='partial' if pending else 'completed', run_before_release=True, self_reported=True,
                              game=dict(version=consensus(versions), source_sha=consensus(sources), binary_sha256=consensus(binaries), data_sha256=data_hash,
                                        platform=consensus(record['native_runtime']['platform'] for record in records) or
                                                 'Mixed/unknown historical platforms; see recorded per-game native banners',
                                        build_description='Historical instrumented balance probes, including modified working trees and mixed source/observer revisions. '
                                                          'Nominal requested build SHAs are retained per game and are not clean-build proof.'),
                              integrity=dict(verified=False, seat_route='human', fixture='Historical generated64 builder/native yardsticks',
                                             ordinary_native_digest=None, seat_none_digest=None, expected_digest=None, match=None,
                                             evidence=[self.evidence(Path('evidence/cohort.json'), directory), self.evidence(Path('evidence/audit.json'), directory)],
                                             limitations='No independent rerun or clean public-build attestation. Mixed/unknown identities are null; per-game actual native source, '
                                                         'probe hashes and requested build labels remain in bundled evidence. Controls count only where the observed probe hash matches; '
                                                         'asset equality and ordinary-native/seat-none equivalence were not established for every historical build.'),
                              harness=dict(name='agent-seat-reference', version='5311' if config['cadences'] == ['5311'] else 'cadence-v2', repository=REPOSITORY,
                                           engine=engine, model_id=model, thinking_effort=effort, seat_route='human',
                                           description='Historical reference builder seat: recorded engine/model/effort, tuned visible-state prompting, management reports and standing plans; '
                                                       'QuantBot retains army/harvester control. Per-game loop hashes/configurations are bundled. Core retains schedule5311.',
                                           learns_across_games=False, human_in_the_loop=False, configuration_sha256=object_digest(config), configuration=config,
                                           game_order=[record['id'] for record in sorted(records, key=self.order)]),
                              cells=cells, pending_cells=pending, pending_attempts=pending_attempts,
                              summary=summarize(cells, len(eligible), tier, pending_attempts),
                              notes=['First resolved attempt counts, including reply-format and empty-reply failures. Later replay results are retained only in the audit, never selected as best-of.',
                                     'Only exact admitted settings/cadence were imported. Native controls are not model rows. Older5311 harder-start runs and excluded authored maps are not substituted for cadence-v2 cells.',
                                     'Historical human-seat route: never pool these rows with observer-seat runs, even where suite cell IDs and decision cadence coincide.',
                                     'Calls and costs are recorded receipts, not estimates for missing games. Unknown cost is null; wall time is null without a recorded launcher duration. Subscription token cost metadata is not an invoice.',
                                     'Game version comes from actual native startup banners, preserving dev suffixes. Base metadata versions are retained separately; missing or mixed runtime versions are null, never guessed from current source.',
                                     'Original censored budget prefixes without stored clocks remain explicit attempts with null timestamps. Their relative ordering is not attested and cannot select a better resolved result.',
                                     'Partial tiers have explicit pending cells and no ranked full-tier win rate. The completion-only frozen research tables are not the scored leaderboard.'])
                unknown = []
                result = self.locations.clean(result, unknown)
                configuration = result['harness']['configuration']
                if unknown:
                    configuration['unknown_locations'] = sorted(set(unknown))
                result['harness']['configuration_sha256'] = object_digest(configuration)
                validate_result(result, self.manifest)
                results.append((slug + '/result.json', result))
        if not results:
            raise ValueError('No historical model results match this manifest')
        # No output is touched until every identity, attempt and envelope validates.
        for name, value in self.files.items():
            write_if_changed(self.output / name, value)
        for name, result in results:
            write_if_changed(self.output / name, result)
        for name, result in results:
            summary = result['summary']
            print(f'{name}: {result["status"]} {summary["resolved"]}/{summary["total"]}, '
                  f'{summary["wins"]}W/{summary["losses"]}L/{summary["reply_failures"]}reply, '
                  f'{summary["model_calls"]} calls, cost={summary["cost_usd"]}')


def _result_evidence(result):
    for reference in result['integrity']['evidence']:
        yield reference, False
    for cell in result['cells']:
        for reference in cell['evidence']:
            yield reference, False
        for reference in cell['control']['evidence']:
            yield reference, True
        for attempt in cell['attempts']:
            for reference in attempt['evidence']:
                yield reference, False
    for cell in result['pending_attempts']:
        for attempt in cell['attempts']:
            for reference in attempt['evidence']:
                yield reference, False


def regenerate_frozen(frozen_root, manifest_path, output, controls_path, *, location_roots=()):
    """Re-emit a closed frozen history package; never discover attempts or read live logs."""
    frozen_root = Path(frozen_root).resolve()
    controls_path = Path(controls_path).resolve()
    output = export_directory(output, [frozen_root, controls_path])
    locations = EvidenceRoots({'frozen-history': frozen_root,
                               'historical-controls': controls_path.parent},
                              location_roots=location_roots)
    manifest_bytes = Path(manifest_path).read_bytes()
    manifest = json.loads(manifest_bytes)
    manifest_hash = hashlib.sha256(manifest_bytes).hexdigest()
    control_bytes = controls_path.read_bytes()
    control_hash = hashlib.sha256(control_bytes).hexdigest()
    control = json.loads(control_bytes)
    documents, envelopes, inputs = {}, {}, {}
    for path in sorted(frozen_root.rglob('*.json')):
        relative = path.relative_to(frozen_root)
        name = relative.as_posix()
        data = path.read_bytes()
        value = json.loads(data)
        inputs[name] = {'path': locations.source(path), 'sha256': hashlib.sha256(data).hexdigest()}
        if len(relative.parts) == 2 and relative.name == 'result.json':
            validate_result(value, manifest)
            if value['harness']['configuration_sha256'] != object_digest(value['harness']['configuration']):
                raise ValueError(f'Frozen configuration checksum mismatch: {name}')
            if not value['run_before_release']:
                raise ValueError('Frozen history regeneration cannot attest a canonical run')
            envelopes[name] = value
        elif relative.parts[0] == 'evidence':
            documents[name] = value
        else:
            raise ValueError(f'Not a frozen history envelope or evidence document: {name}')
    if not envelopes or 'evidence/cohort.json' not in documents:
        raise ValueError('Supply a complete frozen history package with envelopes and cohort evidence')
    references = {}
    for name, result in envelopes.items():
        references[name] = []
        for reference, is_control in _result_evidence(result):
            if is_control:
                target, digest = 'evidence/controls.json', control_hash
            else:
                path = (frozen_root / Path(name).parent / reference['path']).resolve()
                if frozen_root not in path.parents:
                    raise ValueError(f'Frozen envelope evidence escapes the supplied package: {name}')
                target = path.relative_to(frozen_root).as_posix()
                if target not in documents:
                    raise ValueError(f'Missing frozen envelope evidence: {target}')
                digest = inputs[target]['sha256']
            if reference['sha256'] != digest:
                raise ValueError(f'Frozen evidence checksum mismatch: {name}/{target}')
            references[name].append((reference, target))
    files = {name: locations.public_document(value) for name, value in documents.items()}
    files['evidence/controls.json'] = locations.public_document(control)
    cohort = files['evidence/cohort.json']
    cohort['frozen_export_inputs'] = {
        'manifest_sha256': sorted({result['suite']['manifest_sha256'] for result in envelopes.values()}),
        'files': [inputs[name] for name in sorted(inputs)],
        'controls': {'path': locations.source(controls_path), 'sha256': control_hash}}
    public_runs = {}
    for name, value in files.items():
        if name.startswith('evidence/games/') and isinstance(value, dict) and 'run' in value:
            game_id = value['game_id']
            if game_id in public_runs:
                raise ValueError(f'Duplicate frozen game evidence: {game_id}')
            public_runs[game_id] = value['run']
    file_hashes = {name: hashlib.sha256(json_bytes(value)).hexdigest() for name, value in files.items()}
    for name, result in envelopes.items():
        result['suite']['manifest_sha256'] = manifest_hash
        for reference, target in references[name]:
            reference['path'] = posixpath.relpath(target, posixpath.dirname(name))
            reference['sha256'] = file_hashes[target]
        configuration = result['harness']['configuration']
        if 'per_game_configuration_sha256' in configuration:
            configuration['per_game_configuration_sha256'] = {
                game_id: object_digest(public_runs[game_id])
                for game_id in configuration['per_game_configuration_sha256']}
        unknown = []
        public = locations.clean(result, unknown)
        configuration = public['harness']['configuration']
        if unknown:
            configuration['unknown_locations'] = sorted(set(unknown))
        public['harness']['configuration_sha256'] = object_digest(configuration)
        validate_result(public, manifest)
        files[name] = public
    # Every source checksum and resulting envelope validates before any output write.
    for name, value in files.items():
        write_if_changed(output / name, value)
    for name in envelopes:
        result = files[name]
        summary = result['summary']
        print(f'{name}: {result["status"]} {summary["resolved"]}/{summary["total"]}, '
              f'{summary["wins"]}W/{summary["losses"]}L/{summary["reply_failures"]}reply, '
              f'{summary["model_calls"]} calls, cost={summary["cost_usd"]}')
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--evidence-root', action='append', type=named_root,
                        metavar='LABEL=LOCALPATH',
                        help='Read-only retained evidence tree with a stable public label; repeat as needed')
    source.add_argument('--frozen-export-root', type=Path,
                        help='Closed historical export to regenerate without reading live logs or selecting attempts')
    parser.add_argument('--location-root', action='append', default=[], type=named_root,
                        metavar='LABEL=RECORDEDPATH',
                        help='Explicit recorded source/runtime/evidence prefix; repeat for relocated or remote roots')
    parser.add_argument('--manifest', required=True, type=Path)
    parser.add_argument('--controls', required=True, type=Path,
                        help='Historical human-seat control archive; a privacy-cleaned copy is bundled')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    try:
        if args.frozen_export_root is not None:
            regenerate_frozen(args.frozen_export_root, args.manifest, args.output, args.controls,
                              location_roots=args.location_root)
        else:
            History(args.evidence_root, args.manifest, args.output, args.controls,
                    location_roots=args.location_root).run()
    except (ValueError, KeyError, OSError) as error:
        parser.exit(1, f'History import rejected: {error}\n')


if __name__ == '__main__':
    main()
