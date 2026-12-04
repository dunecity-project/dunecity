#!/usr/bin/env python3
"""Queue adapter for the free, unchanged Dune Bench native-control collector.

Default: all 146 manifest cells, each using seat-none, plus the existing
ordinary/observer integrity fixture. --tier selects unchanged manifest cells.
--prepare-only schedules one runtime-validation/export unit: zero collector or
integrity launches and no observer-probe game. The queue may independently run
its free ordinary parity, which is not native-control evidence.
The exported exact probe can then be authorized before submitting the controls.
Preparation alone builds; listing and reporting never launch native work.
Collected evidence is flat, with an explicit original-path/checksum index.
"""
import argparse
import csv
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import time
import traceback
import uuid

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import finish_game, require_free_space, scratch_dir  # noqa: E402

MANIFEST = root / 'benchmarks/dune-bench/1.0.0.json'
COLLECTOR = root / 'benchmarks/dune-bench/native-controls.py'
PREPARER = root / 'tools/dune-bench/prepare.py'
INTEGRITY_ID = 'dune-bench-observer-integrity-v1'
PREPARATION_ID = 'dune-bench-native-preparation-v1'
FIELDS = ('id', 'attempt', 'host', 'platform', 'wall_s', 'error', 'evidence', 'evidence_sha256')
CELL_FILES = ('cell.json', 'native-control.json', 'native-outcome.json',
              'initial-state.json', 'final-state.json', 'capabilities.json',
              'game/summary.json', 'game/run.log')
DIAGNOSTIC_NAMES = {Path(name).name for name in CELL_FILES} | {
    'control.json', 'collector.log', 'launcher.log', 'ordinary-launcher.log', 'command.json'}


def encoded(value):
    return json.dumps(value, sort_keys=True, separators=(',', ':'), allow_nan=False)


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(chunk)
    return value.hexdigest()


def save(path, value):
    with Path(path).open('x', encoding='utf-8') as stream:
        stream.write(encoded(value) + '\n')


def module(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


def require(condition, message):
    if not condition:
        raise ValueError(message)


def positive(value):
    value = int(value)
    if value < 1:
        raise argparse.ArgumentTypeError('must be positive')
    return value


def source_sha(value):
    if len(value) != 40 or any(char not in '0123456789abcdef' for char in value):
        raise argparse.ArgumentTypeError('must be a full lowercase Git SHA')
    return value


def schedule(args):
    if args.prepare_only:
        return [dict(id=PREPARATION_ID, kind='preparation')]
    manifest = json.loads(MANIFEST.read_text())
    cells = manifest['cells']
    ids = [cell['id'] for cell in cells]
    require(len(ids) == len(set(ids)) == 146, 'Expected 146 distinct manifest cells')
    require(sum('full' in cell['tiers'] for cell in cells) == 144
            and sum('smoke' in cell['tiers'] for cell in cells) == 2,
            'Expected the unchanged 144 full and two smoke cells')
    games = [dict(id=cell['id'], kind='cell', cell=cell) for cell in cells
             if args.tier == 'all' or args.tier in cell['tiers']]
    return games + [dict(id=INTEGRITY_ID, kind='integrity')]


def read(path):
    path = Path(path)
    if not path.is_file():
        return []
    with path.open(newline='', encoding='utf-8') as stream:
        rows = list(csv.DictReader(stream, strict=True))
    require(not any(None in row or any(value is None for value in row.values()) for row in rows),
            'Truncated or malformed games.csv')
    return rows


def git_source():
    checkout = subprocess.check_output(['git', '-C', str(root), 'rev-parse', '--show-toplevel'], text=True).strip()
    require(Path(checkout).resolve() == root, 'Preparation requires the real Git source root')
    return source_sha(subprocess.check_output(
        ['git', '-C', str(root), 'rev-parse', '--verify', 'HEAD^{commit}'], text=True).strip())


def preparation_paths(args, sha):
    # Never reconfigure the queue's ordinary tests-ON build, nor put payloads in
    # the disposable probe-* directory which node.py removes before preparation.
    base = Path(args.build_dir).resolve().parent / 'dune-bench-controls' / sha
    return base / 'native-build', base / 'runtime'


def build_probe(args, scratch):
    sha = git_source()
    build, runtime_dir = preparation_paths(args, sha)
    command = [sys.executable, '-B', str(PREPARER), '--root', str(root),
               '--build-dir', str(build), '--runtime-dir', str(runtime_dir), '--jobs', '4']
    with (Path(scratch) / 'dune-bench-prepare.log').open('w') as log:
        done = subprocess.run(command, cwd=root, stdout=subprocess.PIPE, stderr=log, text=True, check=True)
    runtime = json.loads(done.stdout)
    require(runtime == json.loads((runtime_dir / 'runtime.json').read_text()), 'Preparation receipt differs')
    require(runtime['source_sha'] == sha, 'Preparation used a different source')
    return Path(runtime['probe'])


def runtime_for(args, binary):
    sha = git_source()
    require(args.source_sha is None or args.source_sha == sha, '--source-sha differs from native source')
    build, directory = preparation_paths(args, sha)
    receipt = directory / 'runtime.json'
    runtime = json.loads(receipt.read_text())
    require(runtime['source_sha'] == sha and runtime['source_root'] == str(root)
            and runtime['native_build_dir'] == str(build) and runtime['runtime_dir'] == str(directory)
            and runtime['build_dir'] == str(directory / 'build')
            and Path(runtime['probe']) == Path(binary).resolve(), 'Probe is not this queue tree\'s prepared runtime')
    require(not receipt.stat().st_mode & 0o222 and not directory.stat().st_mode & 0o222,
            'Runtime must remain sealed')
    require(digest(binary) == runtime['binary_sha256'], 'Prepared probe bytes changed')
    return runtime, receipt


def require_admission(runtime, work):
    # A queue slot is NOT an inherited collector admission FD. The runtime owner
    # installs this shared policy; this adapter never manufactures admission.
    policy = Path(runtime['build_dir']).parent.parent / 'agent-seat-admission.json'
    settings = json.loads(policy.read_text())
    bounds = [settings] + [bound for bound in settings.get('owner_limits', [])
                          if any(work.is_relative_to(Path(prefix).resolve()) for prefix in bound['results'])]
    for bound in bounds:
        require(runtime['probe'] in bound['probes'] and bound['limit'] > 0,
                'Shared admission policy must cover the exact prepared probe: ' + str(policy))


def retain(source, results, prefix, files, original):
    if original in files:
        return files[original]
    source = Path(source)
    require(source.is_file() and not source.is_symlink(), 'Missing regular evidence for ' + prefix + ': ' + str(source))
    source_digest = digest(source)
    target = results / (source_digest + '.' + source.name)
    if target.exists():
        require(target.is_file() and not target.is_symlink() and digest(target) == source_digest,
                'Changed shared evidence: ' + target.name)
    else:
        with source.open('rb') as incoming, target.open('xb') as outgoing:
            shutil.copyfileobj(incoming, outgoing, 1024 * 1024)
    record = dict(name=target.name, bytes=target.stat().st_size, sha256=source_digest)
    files[original] = record
    return record


def telemetry_evidence(directory, results, prefix, files):
    """Retain every snapshot's consumed fields, not huge raw AI/transport traces.

    This projection is sufficient for the UNCHANGED collector.telemetry(). Its
    index retains the full original stream hash/size and explicitly says that
    stream is not transported; a projection is never advertised as original bytes.
    """
    projections = []
    for index, source in enumerate(sorted((directory / 'game/profile').glob('ai-decisions/*/events.jsonl'))):
        target = results / (prefix + '.snapshots-' + str(index) + '.jsonl')
        original_hash, size, lines, snapshots = hashlib.sha256(), 0, 0, 0
        with source.open('rb') as incoming, target.open('x', encoding='utf-8') as outgoing:
            for raw in incoming:
                original_hash.update(raw)
                size += len(raw)
                lines += 1
                event = json.loads(raw)
                if event['event'] != 'state_snapshot':
                    continue
                data = event['data']
                projected = dict(event='state_snapshot', house=event['house'], cycle=event['cycle'], data=dict(
                    actual={key: data['actual'][key] for key in ('10', '31') if key in data['actual']},
                    state=dict(credits=data['state']['credits']),
                    economy=dict(harvested_spice_total=data['economy']['harvested_spice_total'])))
                outgoing.write(encoded(projected) + '\n')
                snapshots += 1
        key = source.relative_to(directory).as_posix()
        files[key + '#snapshots-v1'] = dict(name=target.name, bytes=target.stat().st_size, sha256=digest(target))
        projections.append(dict(original=key, original_sha256=original_hash.hexdigest(), original_bytes=size,
                                original_lines=lines, snapshots=snapshots, projection=key + '#snapshots-v1',
                                original_exported=False))
    return projections


class FlatProfile:
    """Read-only view for the original collector, without reconstructing directories."""
    def __init__(self, paths):
        self.paths = paths

    def glob(self, pattern):
        require(pattern == 'ai-decisions/*/events.jsonl', 'Unexpected collector telemetry pattern')
        return self.paths


def artifact(results, record):
    name = record['name']
    require(isinstance(name, str) and Path(name).name == name, 'Evidence must be a top-level file')
    path = results / name
    require(path.is_file() and not path.is_symlink() and path.stat().st_size == record['bytes']
            and digest(path) == record['sha256'], 'Missing or changed evidence: ' + name)
    return path


def validate_unit(args, game, envelope, results):
    require(envelope['schema_version'] == 1 and envelope['id'] == game['id']
            and envelope['kind'] == game['kind'] and envelope['model_calls'] == 0
            and envelope['cost_usd'] == 0, 'Wrong unit identity or non-native work')
    paths = {key: artifact(results, value) for key, value in envelope['files'].items()}
    loaded = lambda key: json.loads(paths[key].read_text())
    runtime = loaded('runtime.json')
    prepare = module(PREPARER, 'queue_dune_bench_prepare')
    collector = module(COLLECTOR, 'queue_dune_bench_collector')
    require(runtime['format'] == prepare.FORMAT and runtime['recipe'] == prepare.RECIPE
            and runtime['build_recipe'] == prepare.BUILD_RECIPE and runtime['seat_route'] == 'observer',
            'Not the prepared observer runtime')
    sha = source_sha(runtime['source_sha'])
    require(args.source_sha is None or sha == args.source_sha, 'Wrong requested source SHA')
    require(envelope['source_sha'] == sha and envelope['driver_sha256'] == digest(__file__)
            and envelope['collector_sha256'] == digest(COLLECTOR)
            and envelope['manifest_sha256'] == digest(MANIFEST), 'Driver, collector, manifest or source changed')
    for name, expected in runtime['preparation_sources'].items():
        path = (root / name).resolve()
        require(path.is_relative_to(root) and digest(path) == expected, 'Preparation source changed: ' + name)
    require(prepare._digest(prepare._data_files(runtime['files'])) == runtime['data_sha256'],
            'Runtime data inventory identity differs')

    def summary(key):
        value = loaded(key)
        require(value['probeBinaryHash'] == runtime['binary_sha256'] and value['sourceCommit'] == sha
                and not value['workingTreeModified'] and not value.get('sourceFingerprintError'),
                'Executed native summary has wrong binary/source or dirty inputs')
        return value

    if game['kind'] == 'preparation':
        prepared = loaded('preparation.json')
        require(prepared['schema_version'] == 1 and prepared['kind'] == 'native-runtime-preparation'
                and prepared['scope'] == 'adapter-preparation-unit'
                and prepared['collector_launches'] == prepared['integrity_launches'] == prepared['observer_probe_games'] == 0
                and prepared['admission_granted'] is False
                and prepared['validated_by'] == 'tools/dune-bench/prepare.py:prepare'
                and prepared['runtime_receipt'] == str(Path(runtime['runtime_dir']) / 'runtime.json')
                and prepared['runtime_receipt_sha256'] == envelope['files']['runtime.json']['sha256']
                and prepared['admission_policy'] == str(Path(runtime['runtime_dir']).parent / 'agent-seat-admission.json')
                and all(prepared[field] == runtime[field] for field in (
                    'source_sha', 'source_root', 'native_build_dir', 'runtime_dir', 'probe', 'binary_sha256', 'data_sha256')),
                'Preparation must export the validated real runtime, without claiming games or admission')
        built = loaded('native-build/dune-bench-build.json')
        require(built['recipe'] == runtime['build_recipe']
                and all(built[field] == runtime[field] for field in (
                    'source_sha', 'source_root', 'build_inputs_sha256', 'compiler', 'dependency_sha256'))
                and runtime['binary_sha256'] in built['binaries'].values()
                and runtime['game_binary_sha256'] in built['binaries'].values(),
                'Native compilation receipt differs from the sealed runtime')
        require('native-build/dune-bench-prepare.log' in paths, 'Missing original preparation diagnostics')
    elif game['kind'] == 'cell':
        control = loaded('native-control.json')
        cell = game['cell']
        require(control['schema_version'] == 1 and control['cell_id'] == game['id']
                and control['cell'] == cell == loaded('cell.json') and control['mode'] == 'seat-none'
                and control['seat_route'] == 'observer' and control['model_calls'] == 0
                and control['cost_usd'] == 0, 'Native control is not the scheduled seat-none cell')
        provenance = control['provenance']
        require(all(provenance[key] == runtime[key] for key in ('source_sha', 'binary_sha256', 'data_sha256'))
                and provenance['collector_source_sha'] == sha and provenance['source_root'] == runtime['source_root']
                and provenance['runtime_receipt'] == str(Path(runtime['runtime_dir']) / 'runtime.json')
                and provenance['runtime_receipt_sha256'] == envelope['files']['runtime.json']['sha256']
                and provenance['driver_sha256'] == envelope['collector_sha256']
                and provenance['manifest_sha256'] == envelope['manifest_sha256']
                and provenance['seat_route'] == 'observer', 'Native control provenance differs')
        native_summary = summary('game/summary.json')
        require(control['native_summary_sha256'] == envelope['files']['game/summary.json']['sha256']
                and control['native_log_sha256'] == envelope['files']['game/run.log']['sha256']
                and control['native_summary_source_sha'] == sha
                and control['native_source_fingerprint_sha256'] == native_summary['sourceFingerprint'],
                'Original native summary/log hashes differ')
        _, houses, _, _, proof = collector.native_log(paths['game/run.log'])
        require(proof == control['native_evidence'] and houses == control['final_houses'], 'Native proof differs')
        collector.require_observer(control, cell, 'seat-none')
        final = loaded('final-state.json')
        initial = loaded('initial-state.json')
        require(final['done'] is True and all(final[key] == control[key] for key in ('cycle', 'digest', 'game_id', 'outcome'))
                and final['seconds'] == control['simulated_seconds'] and initial['game_id'] == final['game_id']
                and control['outcome'] in ('won', 'lost', 'time_limit'), 'Missing completed native final-state proof')
        require(all(control[key] == value for key, value in loaded('native-outcome.json').items()),
                'Original native outcome differs')
        require(loaded('capabilities.json') == control['capabilities']
                == dict(plan_building_sites=True, quantbot_ai_plan_building=False), 'Wrong native planning capabilities')
        projections = envelope['telemetry']
        for projection in projections:
            require(projection['original_exported'] is False and len(projection['original_sha256']) == 64,
                    'Telemetry projection must retain explicit original provenance')
            with paths[projection['projection']].open() as stream:
                require(sum(1 for _ in stream) == projection['snapshots'], 'Truncated snapshot projection')
        projected = [paths[item['projection']] for item in projections]
        require(collector.telemetry(FlatProfile(projected)) == control['houses'], 'Telemetry cannot reconstruct native control')
    else:
        receipt = loaded('integrity/control.json')
        require(receipt['runtime'] == {key: runtime[key] for key in prepare.RUNTIME_ID_FIELDS}, 'Integrity runtime differs')
        verified = receipt['integrity']
        require(verified['verified'] is True and verified['match'] is True and verified['seat_route'] == 'observer'
                and verified['fixture'] == prepare.CONTROL_FIXTURE_ID
                and verified['ordinary_native_digest'] == verified['seat_none_digest'], 'Integrity fixture did not pass')
        evidence = verified['evidence']
        require(len(evidence) == 3, 'Incomplete integrity evidence')
        for item in evidence:
            require(envelope['files'][item['path']]['sha256'] == item['sha256'], 'Original integrity evidence hash differs')
        control_key = next(item['path'] for item in evidence if Path(item['path']).name == 'control.json')
        directory = Path(control_key).parent
        key = lambda name: (directory / name).as_posix()
        control = loaded(control_key)
        require(control['fixture'] == dict(skirmish=prepare.FIXTURE, game_seed=43, house='atreides', difficulty='hard', minutes=1)
                and control['cycle'] == 3750 and control['match'] is True
                and control['seat_route'] == 'observer'
                and all(control[field] == runtime[field] for field in prepare.RUNTIME_ID_FIELDS)
                and control['ordinary_native_digest'] == verified['ordinary_native_digest']
                and control['seat_none_digest'] == verified['seat_none_digest'], 'Wrong integrity fixture identity')
        ordinary, _, _, _, ordinary_proof = collector.native_log(paths[key('ordinary/run.log')])
        _, _, _, _, observer_proof = collector.native_log(paths[key('none/game/run.log')])
        states, ends = {}, []
        with paths[key('none/turns.jsonl')].open() as stream:
            for line in stream:
                event = json.loads(line)
                if event['kind'] == 'state':
                    state = event['data']
                    require(event['game_id'] == state['game_id'], 'Integrity trace game identity differs')
                    if state['cycle'] in states:
                        require(states[state['cycle']]['digest'] == state['digest'], 'Conflicting observer checkpoints')
                    states[state['cycle']] = state
                elif event['kind'] == 'end':
                    ends.append(event['data'])
        require(len(ends) == 1 and ends[0]['done'] is True and ends[0]['cycle'] == 3750,
                'Missing native integrity end acknowledgement')
        final = ends[0]
        checkpoints = control['checkpoints']
        require([row['cycle'] for row in checkpoints] == [0, 1875, 3750], 'Wrong integrity checkpoint cycles')
        for checkpoint in checkpoints:
            cycle = checkpoint['cycle']
            observed = states[cycle]
            require(observed['game_id'] == final['game_id'] and checkpoint['match'] is True
                    and checkpoint['ordinary_native_digest'] == format(int(ordinary[str(cycle)]), '016x')
                    == checkpoint['seat_none_digest'] == format(int(observed['digest']), '016x'),
                    'Ordinary/observer native checkpoint mismatch')
        require(format(int(final['digest']), '016x') == verified['seat_none_digest'], 'Integrity final digest differs')
        for mode, proof in (('all-ai', ordinary_proof), ('seat-none', observer_proof)):
            collector.require_observer(dict(native_evidence=proof, cycle=3750, digest=final['digest'], game_id=final['game_id']),
                                       dict(house='atreides', difficulty='hard'), mode)
        require(control['native_observer'] in observer_proof['observer_roster']
                and control['ordinary_roster'] == ordinary_proof['roster'], 'Integrity roster proof differs')
        capabilities = loaded(key('none/capabilities.json'))
        require(control['capabilities'] == {name: capabilities[name] for name in control['capabilities']}
                == dict(plan_building_sites=True, quantbot_ai_plan_building=False), 'Wrong integrity planning capabilities')
        summary(key('ordinary/summary.json'))
        summary(key('none/game/summary.json'))
    return encoded({key: runtime[key] for key in (
        'recipe', 'build_recipe', 'seat_route', 'source_sha', 'build_inputs_sha256', 'binary_sha256',
        'data_sha256', 'compiler', 'dependency_sha256', 'preparation_sources')})


def play(args, scratch, binary, game):
    results = Path(args.results)
    results.mkdir(parents=True, exist_ok=True)
    attempt = uuid.uuid4().hex
    prefix = game['id'] + '.' + attempt
    work = Path(scratch).resolve() / prefix
    work.mkdir()
    files = {}
    started, failed = time.monotonic(), True
    try:
        runtime, receipt = runtime_for(args, binary)
        if game['kind'] != 'preparation':
            require_admission(runtime, work)
        retain(receipt, results, prefix, files, 'runtime.json')
        envelope = dict(schema_version=1, id=game['id'], kind=game['kind'], attempt=attempt,
                        source_sha=runtime['source_sha'], driver_sha256=digest(__file__),
                        collector_sha256=digest(COLLECTOR), manifest_sha256=digest(MANIFEST),
                        original_root=str(work), files=files, model_calls=0, cost_usd=0,
                        raw_trace_policy='Full cell transport/decision traces remain node-local; snapshots are explicitly projected.')
        prepare = module(PREPARER, 'queue_dune_bench_prepare_play')
        if game['kind'] == 'preparation':
            # prepare() reuses an existing seal only after validating real source,
            # preparer, compiler, every payload/data hash and probe identity.
            # No verify_control(), collector, Game or native admission is invoked.
            validated = prepare.prepare(root, Path(runtime['native_build_dir']), Path(runtime['runtime_dir']), jobs=4)
            require(validated == runtime and digest(receipt) == files['runtime.json']['sha256'],
                    'Prepared runtime changed during full validation')
            prepared = dict(schema_version=1, kind='native-runtime-preparation', scope='adapter-preparation-unit',
                            collector_launches=0, integrity_launches=0, observer_probe_games=0,
                            queue_owned_parity='Independent queue preparation; not observed here or counted as controls.',
                            admission_granted=False, validated_by='tools/dune-bench/prepare.py:prepare',
                            validated_at_unix=time.time(), runtime_receipt=str(receipt),
                            runtime_receipt_sha256=files['runtime.json']['sha256'],
                            admission_policy=str(Path(runtime['runtime_dir']).parent / 'agent-seat-admission.json'),
                            **{field: runtime[field] for field in (
                                'source_sha', 'source_root', 'native_build_dir', 'runtime_dir', 'probe',
                                'binary_sha256', 'data_sha256')})
            save(work / 'preparation.json', prepared)
            retain(work / 'preparation.json', results, prefix, files, 'preparation.json')
            for name in ('dune-bench-build.json', 'dune-bench-prepare.log'):
                retain(Path(runtime['native_build_dir']) / name, results, prefix, files, 'native-build/' + name)
        elif game['kind'] == 'cell':
            command = [sys.executable, '-B', str(COLLECTOR), '--manifest', str(MANIFEST), '--cell', game['id'],
                       '--modes', 'seat-none', '--source-root', str(root), '--build-dir', runtime['build_dir'],
                       '--prebuilt-probe', str(binary), '--runtime-receipt', str(receipt),
                       '--source-sha', runtime['source_sha'], '--collector-source-sha', runtime['source_sha'],
                       '--data-sha256', runtime['data_sha256'], '--results', str(work / 'controls'),
                       '--timeout', str(args.wall_timeout)]
            save(work / 'command.json', command)
            with (work / 'collector.log').open('w') as log:
                subprocess.run(command, cwd=root, env=prepare._environment(root), stdout=log, stderr=subprocess.STDOUT, check=True)
            directory = work / 'controls' / game['id'] / 'seat-none'
            for name in CELL_FILES:
                retain(directory / name, results, prefix, files, name)
            retain(work / 'collector.log', results, prefix, files, 'collector.log')
            retain(work / 'command.json', results, prefix, files, 'command.json')
            envelope['telemetry'] = telemetry_evidence(directory, results, prefix, files)
        else:
            prepare.verify_control(runtime, root, work / 'integrity')
            retain(work / 'integrity/control.json', results, prefix, files, 'integrity/control.json')
            verified = json.loads((work / 'integrity/control.json').read_text())['integrity']
            for item in verified['evidence']:
                retain(work / item['path'], results, prefix, files, item['path'])
            control_path = next(item['path'] for item in verified['evidence'] if Path(item['path']).name == 'control.json')
            directory = Path(control_path).parent
            for name in ('none/capabilities.json', 'none/turns.jsonl', 'none/game/summary.json', 'ordinary/summary.json'):
                original = (directory / name).as_posix()
                retain(work / original, results, prefix, files, original)
        validate_unit(args, game, envelope, results)
        evidence = results / (prefix + '.unit.json')
        save(evidence, envelope)
        row = dict(id=game['id'], attempt=attempt, host=platform.node(), platform=sys.platform,
                   wall_s=round(time.monotonic() - started, 3), error='', evidence=evidence.name,
                   evidence_sha256=digest(evidence))
        table = results / 'games.csv'
        new = not table.exists() or table.stat().st_size == 0
        if not new:
            with table.open(newline='') as stream:
                require(next(csv.reader(stream)) == list(FIELDS), 'Incompatible games.csv schema')
        with table.open('a', newline='', encoding='utf-8') as stream:
            writer = csv.DictWriter(stream, FIELDS)
            if new:
                writer.writeheader()
            writer.writerow(row)  # LAST: only successfully validated scheduled units are complete.
        failed = False
        return row
    except BaseException:
        # The queue retains failed scratch; also transport bounded partial proof
        # and an explicit failure record. Never turn an unsuccessful launch into
        # a games.csv completion, and never silently retry or swallow its error.
        failure = dict(id=game['id'], attempt=attempt, original_root=str(work), error=traceback.format_exc(), files=files)
        for path in sorted(work.rglob('*')):
            if path.name in DIAGNOSTIC_NAMES and 'profile' not in path.relative_to(work).parts and path.is_file():
                retain(path, results, prefix, files, 'failed/' + path.relative_to(work).as_posix())
        save(results / (prefix + '.failed.json'), failure)
        raise
    finally:
        finish_game(scratch, work, failed)


def report(args):
    """Collected top-level bytes only: no subprocess, builds, games, or writes."""
    results = Path(args.results)
    expected = {game['id']: game for game in schedule(args)}
    rows, errors, cohorts = {}, [], set()
    for row in read(results / 'games.csv'):
        if row['id'] not in expected or row.get('error'):
            errors.append('unexpected or unsuccessful completion: ' + row['id'])
        elif row['id'] in rows:
            errors.append('duplicate successful completion: ' + row['id'])
        else:
            rows[row['id']] = row
    for unit_id, game in expected.items():
        try:
            require(unit_id in rows, 'missing successful completion')
            row = rows[unit_id]
            path = results / row['evidence']
            require(path.name == row['evidence'] and path.is_file() and not path.is_symlink()
                    and digest(path) == row['evidence_sha256'], 'missing or changed unit index')
            envelope = json.loads(path.read_text())
            require(envelope['attempt'] == row['attempt'], 'completion refers to a different attempt')
            cohorts.add(validate_unit(args, game, envelope, results))
        except (OSError, ValueError, KeyError, TypeError, StopIteration) as error:
            errors.append(unit_id + ': ' + str(error))
    if len(cohorts) > 1:
        errors.append('controls do not share one real source/preparer/compiler/probe/data identity')
    for error in errors:
        print('FAIL ' + error, file=sys.stderr)
    marker = 'DUNE_BENCH_PREPARATION_RESULT' if args.prepare_only else 'DUNE_BENCH_CONTROLS_RESULT'
    print(f'{marker}: pass={int(not errors)} scheduled={len(expected)} '
          f'collected={len(rows)} failures={len(errors)} model_calls=0 cost_usd=0')
    return bool(errors)


def run(args):
    done = {row['id'] for row in read(Path(args.results) / 'games.csv') if not row.get('error')}
    todo = [game for game in schedule(args) if game['id'] not in done]
    if todo:
        require_free_space()
        with scratch_dir('dune-bench-controls', args.scratch) as scratch:
            binary = build_probe(args, scratch)
            for game in todo:
                play(args, scratch, binary, game)
    return report(args)


# Keep every definition and parser declaration above this queue AST-loader boundary.
parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
parser.add_argument('--results', required=True, help='Permanent flat control records and hashed supporting evidence')
parser.add_argument('--build-dir', default=str(root / 'build'), help='Queue build identity; never reconfigured by this driver')
parser.add_argument('--tier', choices=('smoke', 'core', 'full', 'all'), default='all')
parser.add_argument('--prepare-only', action='store_true',
                    help='Only validate/export runtime: no collector/integrity/observer game; queue ordinary parity is separate')
parser.add_argument('--source-sha', type=source_sha, help='Optional exact expected native source, also checked by read-only reporting')
parser.add_argument('--wall-timeout', type=positive, default=1800, help='Existing collector\'s per-native-operation wall bound')
parser.add_argument('--scratch', help='Existing managed scratch root; otherwise lease scratch for standalone execution')
parser.add_argument('--report', action='store_true', help='Validate collected evidence only; never prepare or launch')
args = parser.parse_args()
sys.exit(1 if (report(args) if args.report else run(args)) else 0)
