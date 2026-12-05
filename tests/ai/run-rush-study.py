#!/usr/bin/env python3
"""Pinned, admitted native scripted-rusher research; never calls a model."""
import argparse
import gzip
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import time


def digest(path):
    value = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024*1024), b''):
            value.update(block)
    return value.hexdigest()


def save(path, value):
    Path(path).write_text(json.dumps(value, indent=2)+'\n')


def compact_evidence(directory):
    """Keep the actual evidence, compressed atomically; never touch another run."""
    directory = Path(directory)
    paths = sorted((directory/'native/game/profile/ai-decisions').glob('*/events.jsonl'))
    transcript = directory/'script-orders.jsonl'
    if transcript.is_file():
        paths.append(transcript)
    retained = []
    for path in paths:
        # The queue retires profile directories after collection. Keep native
        # decision evidence outside that disposable asset/profile tree.
        if path.name == 'events.jsonl':
            retained_dir = directory / 'retained-ai-events'
            retained_dir.mkdir(exist_ok=True)
            compressed = retained_dir / (path.parent.name + '-events.jsonl.gz')
        else:
            compressed = Path(str(path)+'.gz')
        temporary = Path(str(compressed)+'.tmp')
        if compressed.exists() or temporary.exists():
            raise FileExistsError('No overwrite of retained evidence: '+str(compressed))
        checksum = hashlib.sha256()
        with path.open('rb') as source, temporary.open('xb') as target:
            with gzip.GzipFile(filename='', mode='wb', fileobj=target, mtime=0) as archive:
                for block in iter(lambda: source.read(1024*1024), b''):
                    checksum.update(block)
                    archive.write(block)
            target.flush()
            os.fsync(target.fileno())
        temporary.replace(compressed)
        retained.append(dict(path=str(compressed.relative_to(directory)),
                             original_sha256=checksum.hexdigest(), original_bytes=path.stat().st_size,
                             compressed_bytes=compressed.stat().st_size))
        path.unlink()
    save(directory/'evidence-compression.json', retained)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('runtime', 'controller', 'observer', 'manifest', 'results'):
        parser.add_argument('--'+name, required=True, type=Path)
    parser.add_argument('--style', required=True)
    parser.add_argument('--retained', action='append', type=Path, default=[],
                        help='Explicit completed required canary to verify and reuse, never replay')
    args = parser.parse_args()
    runtime = json.loads(args.runtime.read_text())
    corpus = json.loads(args.manifest.read_text())
    if digest(args.controller) != corpus['controller_sha256']:
        raise RuntimeError('Pinned controller differs from the immutable corpus')
    if runtime['source'] != corpus['native_source'] or runtime['probe_sha256'] != corpus['probe_sha256']:
        raise RuntimeError('Native source/runtime differs from the comparison pin')
    if digest(runtime['probe']) != runtime['probe_sha256'] or corpus['native_audit'] is not True:
        raise RuntimeError('Changed native binary or missing exact native audit')
    cases = [case for case in corpus['cases'] if case['style'] == args.style]
    if not cases or len({case['id'] for case in cases}) != len(cases):
        raise ValueError('Expected a nonempty unique required case set')
    limits = {case['minutes'] * 60 for case in cases}
    if len(limits) != 1:
        raise ValueError('Every cell in one comparison must have the same native deadline')
    deadline_seconds = limits.pop()
    if args.results.exists():
        raise FileExistsError('No implicit replay/overwrite: '+str(args.results))
    args.results.mkdir(parents=True)
    (args.results/'inputs').mkdir()
    spec = importlib.util.spec_from_file_location('pinned_rush_observer', args.observer)
    observer = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = observer
    spec.loader.exec_module(observer)
    identity = dict(native_source=runtime['source'], probe_sha256=runtime['probe_sha256'],
                    runtime_receipt_sha256=digest(args.runtime), controller_sha256=digest(args.controller),
                    observer_sha256=digest(args.observer), driver_sha256=digest(__file__),
                    manifest_sha256=digest(args.manifest), style=args.style, exact_native_audit=True,
                    research_only=True, canonical_benchmark=False, model_calls=0, cost_usd=0,
                    credit_floor=0, deadline_seconds=deadline_seconds,
                    time_limit=f'Ongoing at {deadline_seconds/60:g} minutes, not a strategic draw or win')
    save(args.results/'identity.json', identity)
    explicit = {}
    for path in args.retained:
        summary = json.loads((path/'result.json').read_text())
        case = summary['case']
        if case not in cases or summary['driver_sha256'] != identity['controller_sha256'] \
                or summary['native_source'] != identity['native_source'] \
                or summary['probe_sha256'] != identity['probe_sha256'] \
                or summary['canonical_benchmark'] is not False:
            raise RuntimeError('Retained canary does not belong to this exact comparison: '+str(path))
        if case['id'] in explicit:
            raise ValueError('Duplicate retained required case')
        explicit[case['id']] = path
    rows = []
    for case in cases:
        directory = explicit.get(case['id'])
        if directory is None:
            directory = args.results/case['id']
            case_path = args.results/'inputs'/(case['id']+'.json')
            save(case_path, case)
            command = [sys.executable, str(args.controller), '--runtime', str(args.runtime),
                       '--case', str(case_path), '--results', str(directory)]
            save(args.results/'inputs'/(case['id']+'.command.json'), command)
            started = time.monotonic()
            with (args.results/'inputs'/(case['id']+'.launcher.log')).open('w') as log:
                process = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                                         cwd=runtime['frozen_source'])
            if process.returncode:
                raise RuntimeError('Native research attempt failed; preserved, not a score: '+str(directory))
            wall_seconds = time.monotonic()-started
        else:
            wall_seconds = None
        summary = json.loads((directory/'result.json').read_text())
        if summary['case'] != case or summary['driver_sha256'] != identity['controller_sha256']:
            raise RuntimeError('Actual completed case differs from the declared required cell')
        initial = json.loads((directory/'initial-state.json').read_text())
        metrics = observer.read(directory/'native/game', summary['terminal']['seconds'],
                                mode='scripted-rusher', initial_state=initial)
        outcome = summary['terminal']['rusher_outcome']
        if outcome not in ('won', 'lost', 'time_limit', 'draw'):
            raise RuntimeError('Unexpected actual native terminal result: '+outcome)
        wave = summary['first_scripted_wave']
        waves = summary.get('scripted_waves', [] if wave is None else [wave])
        declared = case.get('activation_spec')
        if declared is None:
            # Preserve every original 4–8-unit / five-minute activation check.
            activation = wave is not None and 4 <= len(wave['units']) <= 8 and wave['seconds'] <= 300
            if activation:
                members = set(wave['units'])
                departed = set(wave.get('native_departed_units', []))
                if len(members) != len(wave['units']) or not departed <= members:
                    raise RuntimeError('A cohort reused a member or fabricated a departure')
                activation = departed == members
            recipe_fulfilled = activation
        else:
            issued = set()
            valid = []
            for number, cohort in enumerate(waves):
                members = set(cohort['units'])
                departed = set(cohort['native_departed_units'])
                if len(members) != len(cohort['units']) or issued & members or not departed <= members:
                    raise RuntimeError('A declared fresh cohort reused a member or fabricated a departure')
                issued.update(members)
                valid.append(len(members) == case['force_units']
                             and declared['minimum_units'] <= len(members) <= declared['maximum_units']
                             and cohort['seconds'] <= declared['wave_deadlines_seconds'][number]
                             and departed == members)
            activation = bool(valid and valid[0])
            recipe_fulfilled = len(valid) == case['wave_count'] and all(valid)
        row = dict(case=case, native_result=outcome,
                   quantbot_win=outcome == 'lost', quantbot_loss=outcome == 'won',
                   ongoing=outcome == 'time_limit', draw=outcome == 'draw',
                   opponent_early_wave_activated=activation,
                   first_scripted_wave=wave, quantbot_house=summary['target_house'],
                   scripted_waves=waves, opponent_wave_recipe_fulfilled=recipe_fulfilled,
                   opponent_requested_waves=case.get('wave_count', 1),
                   quantbot=metrics['houses'][str(summary['target_house'])],
                   all_houses=metrics['houses'], native_evidence=str(directory),
                   native_authority=summary['native_authority'],
                   retained_required_canary=case['id'] in explicit, wall_seconds=wall_seconds)
        save(directory/'measured-result.json', row)
        if not (directory/'evidence-compression.json').exists():
            compact_evidence(directory)
        rows.append(row)
        save(args.results/'rows.json', dict(provenance=identity, rows=rows))
        print('RUSH_RESEARCH_CELL', case['id'], 'quantbot_win='+str(row['quantbot_win']),
              'outcome='+outcome, 'early_wave='+str(activation), flush=True)
    print('RUSH_RESEARCH_COMPLETE', len(rows), 'MODEL_CALLS0', flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
