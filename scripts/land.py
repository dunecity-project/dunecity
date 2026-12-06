#!/usr/bin/env python3
"""Land one committed change, reverting to the exact prior HEAD on a failed gate."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import time

_spec = importlib.util.spec_from_file_location('pipeline_gate', Path(__file__).with_name('post-land-gate.py'))
pipeline = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(pipeline)


def clean_source(repo, run):
    if pipeline.git('branch', '--show-current', repo=repo, run=run) != pipeline.BRANCH:
        raise ValueError('Landing requires ' + pipeline.BRANCH)
    if pipeline.git('status', '--porcelain', '--untracked-files=normal', repo=repo, run=run):
        raise ValueError('Staging must be clean before landing')
    return pipeline.git('rev-parse', 'HEAD', repo=repo, run=run)


def ancestor(before, after, repo, run):
    result = run(['git', 'merge-base', '--is-ancestor', before, after], cwd=repo,
                 text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode not in (0, 1):
        raise ValueError('Cannot establish commit ancestry: ' + result.stderr)
    return result.returncode == 0


def git_change(owner, args, repo, run):
    return pipeline.command(pipeline.workspace(owner, '--git') + ['git', *args], repo, run)


def affected_regex(repo, before, landed, directory, run):
    inventory = json.loads(pipeline.command(['ctest', '--test-dir', repo / 'build-int', '--show-only=json-v1'],
                           repo, run, stdout=subprocess.PIPE).stdout)
    inventory['sourceCommit'] = landed
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / 'inventory.json'
    pipeline.save(path, inventory)
    proposed = json.loads(pipeline.command([sys.executable, repo / 'scripts/affected-tests.py',
                         'plan', '--base', before, '--head', landed, '--inventory', path],
                         repo, run, stdout=subprocess.PIPE).stdout)
    affected = pipeline.helper('affected-tests', repo)
    # Quick checks always run. Affected native consumers supplement them; AWS
    # games and performance remain the complete post-landing gate's responsibility.
    names = []
    for test in inventory['tests']:
        scope = affected.scope_for(test)
        if scope == 'mini-quick' or (scope == 'platform-native'
                and proposed['cases'][test['name']]['action'] == 'run'):
            names.append(test['name'])
    if not names:
        raise ValueError('Configured landing selection contains no Mini tests')
    return affected.qualification.regex(names)


def land(rev, owner, test_regex=None, dry_run=False, no_gate=False, repo=pipeline.ROOT,
         state_root=pipeline.STATE, run=subprocess.run, render=pipeline.render_status, spawn=subprocess.Popen):
    target = pipeline.git('rev-parse', '--verify', '--end-of-options', rev + '^{commit}', repo=repo, run=run)
    before = clean_source(repo, run)
    if ancestor(target, before, repo, run):
        print('Already landed: ' + target)
        return 0
    if test_regex is not None and not test_regex.strip():
        raise ValueError('--test-regex cannot be empty')
    fast_forward = ancestor(before, target, repo, run)
    if not fast_forward and len(pipeline.git('rev-list', '--parents', '-n1', target, repo=repo, run=run).split()) != 2:
        raise ValueError('A non-fast-forward landing must name one non-merge commit')
    operation = ['merge', '--ff-only', target] if fast_forward else ['cherry-pick', target]
    stage = ['agent-workspace', 'stage', '--project', 'dunecity', '--owner', owner, '--wait']
    if dry_run:
        plan = [pipeline.workspace(owner, '--git') + ['git', *operation], stage + ['build'],
                stage + ([] if test_regex is None else ['--test-regex', test_regex]) + ['test']]
        print(json.dumps(dict(dry_run=True, pre_land_sha=before, revision=target, commands=plan,
                              selection=test_regex or 'quick + affected native tests from the landed registry'), indent=2))
        return 0
    # The workspace CLI is deliberately not reentrant. Serialize the transaction
    # here; each Git/build/test phase still takes its canonical workspace mutex.
    with pipeline.lock(state_root / 'land.lock', blocking=True):
        before = clean_source(repo, run)
        if ancestor(target, before, repo, run):
            print('Already landed: ' + target)
            return 0
        fast_forward = ancestor(before, target, repo, run)
        operation = ['merge', '--ff-only', target] if fast_forward else ['cherry-pick', target]
        landed = None
        started = time.time()
        try:
            git_change(owner, operation, repo, run)
            landed = pipeline.git('rev-parse', 'HEAD', repo=repo, run=run)
            pipeline.command(stage + ['build'], repo, run)
            if pipeline.git('rev-parse', 'HEAD', repo=repo, run=run) != landed:
                raise ValueError('Staging HEAD changed during the landing build')
            selected = test_regex or affected_regex(repo, before, landed, state_root / 'landings' / landed, run)
            selection = json.loads(pipeline.command(['ctest', '--test-dir', repo / 'build-int',
                                   '--show-only=json-v1', '-R', selected], repo, run,
                                   stdout=subprocess.PIPE).stdout)
            if not selection.get('tests'):
                raise ValueError('Landing regex selected no tests')
            pipeline.command(stage + ['--test-regex', selected, 'test'], repo, run)
            if clean_source(repo, run) != landed:
                raise ValueError('Staging HEAD changed during landing tests')
            record = dict(at=time.time(), revision=target, pre_land_sha=before, landed_sha=landed,
                          owner=owner, test_regex=selected, seconds=round(time.time() - started, 3), verdict='PASS')
            with (state_root / 'landings.jsonl').open('a') as stream:
                stream.write(json.dumps(record, sort_keys=True) + '\n')
        except BaseException:
            current = pipeline.git('rev-parse', 'HEAD', repo=repo, run=run)
            if current not in (before, landed):
                raise RuntimeError('External HEAD change: refusing to discard another writer; expected ' + before)
            picking = run(['git', 'rev-parse', '--verify', '-q', 'CHERRY_PICK_HEAD'], cwd=repo,
                          text=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
            if picking:
                git_change(owner, ['cherry-pick', '--abort'], repo, run)
            git_change(owner, ['reset', '--hard', before], repo, run)
            if clean_source(repo, run) != before:
                raise RuntimeError('Rollback did not restore exact pre_land_sha ' + before)
            render(repo, state_root)
            raise
    render(repo, state_root)
    if not no_gate:
        with (state_root / 'trigger.log').open('a') as log:
            spawn([sys.executable, str(repo / 'scripts/post-land-gate.py'), '--once'], cwd=repo,
                  stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    print('Landed ' + target + ' as ' + landed)
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('rev')
    parser.add_argument('--owner', default=os.environ.get('AGENT_WORKSPACE_OWNER') or os.environ.get('AGENT_OWNER')
                        or 'service:dunecity-landing:main')
    parser.add_argument('--test-regex')
    parser.add_argument('--dry-run', action='store_true')
    parser.add_argument('--no-gate', action='store_true')
    args = parser.parse_args(argv)
    try:
        return land(args.rev, args.owner, args.test_regex, args.dry_run, args.no_gate)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print('Landing refused/rolled back: ' + str(error), file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
