#!/usr/bin/env python3
"""Bounded real-runtime acceptance of public opponent flags and result exports."""
import argparse
import copy
import importlib.util
import json
from pathlib import Path
import shlex
import sys

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('versus_public_native', HERE / 'run.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', type=Path, required=True, help='Retained immutable runtime.json; original recipe/source validate it')
    parser.add_argument('--results', type=Path, required=True)
    args = parser.parse_args()
    runtime = runner.common.load(args.runtime)
    original_root = Path(runtime['source_root'])
    prepare = runner.module(original_root / 'tools/dune-bench/prepare.py', 'versus_original_native_prepare')
    # Existing-runtime branch only: an absent/moved payload is not permission to
    # prepare or rebuild anything during this borrowed-runtime acceptance.
    if not Path(runtime['runtime_dir']).is_dir():
        raise ValueError('The retained immutable runtime no longer exists')
    runtime = prepare.prepare(original_root, Path(runtime['native_build_dir']), Path(runtime['runtime_dir']))
    args.results = runner.external_path(args.results, 'Native acceptance results')
    args.results.mkdir(parents=True, exist_ok=False)
    manifest = copy.deepcopy(runner.common.load(runner.ROOT / 'benchmarks/dune-bench-versus/0.2.0.json'))
    # One complete physical block exercises both model/native role assignments
    # and both physical slots; it does not replace the canonical two-start suite.
    manifest['cells'] = [cell for cell in manifest['cells']
                         if cell['starting_kit']['base'] == 'medium' and cell['game_seed'] == 42]
    manifest['minimum_games_per_pairing'] = 4
    manifest['description'] = 'Bounded one-minute four-cell native adapter acceptance, not the canonical benchmark workload.'
    manifest['timing'].update(seconds=15, min_decision_seconds=15, min_decision_wall_seconds=0)
    for cell in manifest['cells']:
        cell['time_limit_seconds'] = 60
    runner.validate_manifest(manifest)
    manifest_path = args.results / 'suite.json'
    runner.common.atomic_json(manifest_path, manifest)
    metadata_file = args.results / 'scripted-harness.json'
    runner.common.atomic_json(metadata_file, dict(name='deterministic-native-acceptance', version='1',
        repository='https://github.com/dunecity-project/dunecity',
        description='Fixed Windtrap and combat-unit builder. No model, tools, coaching or persistent memory.',
        learns_across_games=False, human_in_the_loop=False, seat_route='observer'))
    command = shlex.join([sys.executable, str(runner.ROOT / 'tests/ai/agent-seat-versus-test.py'), '--decide'])
    options = argparse.Namespace(results=args.results, agent_timeout=120, infrastructure_retries=0,
        spend_ledger=args.results / 'unused-spend.json', engine='command', model='script-A', command=command,
        harness=None, harness_file=metadata_file, billing='unreported',
        opponent_engine='command', opponent_model='script-B', opponent_command=command,
        opponent_harness=None, opponent_harness_file=metadata_file, opponent_billing='unreported')
    configurations, metadata = {}, {}
    for side in runner.SIDES:
        configurations[side], metadata[side] = runner.harness_metadata(options, manifest, side)
    game = runner.common.game_block(runtime)
    integrity = runner.verify_control(runtime, args.results / 'integrity', native_prepare=prepare)
    integrity['evidence'] = [dict(row, path='integrity/' + row['path']) for row in integrity['evidence']]
    result = dict(schema_version=1, mode='versus', experimental=True, run_id='scripted-native',
        created_at=runner.common.now(), suite=dict(id=manifest['suite_id'], version=manifest['suite_version'],
        manifest_sha256=runner.common.sha256(manifest_path)), status='partial', self_reported=True,
        seats=[dict(side=side, game=game, integrity=integrity, harness=metadata[side]) for side in runner.SIDES],
        matches=[], pending_cells=[cell['id'] for cell in manifest['cells']], pending_attempts=[], summary={},
        notes=['Four deterministic native cells; zero model/provider calls. Native runtime is validated with its original preparer.',
               'Updated adapter tested separately; this is not fresh preparation of the updated checkout.'])
    env = runner.environment(runtime, args.results)
    env.pop('MINIMAX_API_KEY', None)
    activation = []
    for cell in manifest['cells']:
        score, attempts = runner.play(cell, runtime, options, manifest, configurations, env)
        if not score or score['outcome'] != 'time_limit' or score['execution_status'] != 'completed':
            raise AssertionError('Scripted public match did not reach the real native deadline')
        if not all(side['engine'] == 'command' and side['calls'] > 0 and side['points'] == .5 for side in score['seats']):
            raise AssertionError('Public opponent flags changed engine identity, skipped a builder or scored a win')
        effects = [dict(house=side['house'], placed=side['final_native_state']['activation']['placed_buildings'],
                        army_built=side['final_native_state']['economy']['army_value_built']) for side in score['seats']]
        if any(effect['placed'] == 0 and effect['army_built'] == 0 for effect in effects):
            raise AssertionError('A scripted builder never changed its owned native economy/production')
        activation.append(dict(cell_id=cell['id'], effects=effects))
        repeated, repeated_attempts = runner.play(cell, runtime, options, manifest, configurations, env)
        if repeated['game_id'] != score['game_id'] or repeated_attempts != attempts:
            raise AssertionError('Public resume replayed an already resolved native game')
        result['matches'].append(runner.match_row(cell, score, attempts, metadata))
        result['pending_cells'].remove(cell['id'])
    result['status'] = 'completed'
    result['summary'] = runner.summarize_results([result], manifest)
    runner.validate_result(result, manifest, manifest_path)
    runner.common.atomic_json(args.results / 'result.json', result)
    receipt = dict(games=len(result['matches']), outcomes=[row['outcome'] for row in result['matches']],
        native_source_sha=runtime['source_sha'],
        adapter_source_sha=runner.subprocess.check_output(['git', '-C', str(runner.ROOT), 'rev-parse', 'HEAD'], text=True).strip(),
        result='result.json', provider_calls=0, activation=activation, resume_replayed_games=0,
        qualification='Existing original validated native runtime; updated adapter. Not a fresh updated-source preparation.')
    runner.common.atomic_json(args.results / 'acceptance.json', receipt)
    print(json.dumps(receipt), flush=True)


if __name__ == '__main__':
    main()
