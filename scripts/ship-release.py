#!/usr/bin/env python3
"""Ship an already versioned, exact-SHA full PASS through the existing workflows.

The version bump must be committed and qualified first. Stable tag workflows own
manifest/publish, signed packages, browser gameplay and website deployment. This
wrapper never relabels development packages or rebuilds Android.
"""
import argparse
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import urllib.request

_spec = importlib.util.spec_from_file_location('pipeline_gate', Path(__file__).with_name('post-land-gate.py'))
pipeline = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(pipeline)
VERSION = re.compile(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\Z')
OWNER = 'service:dunecity-ship-release:main'


def workflow_query(workflow, sha=None, branch=None, event='push'):
    args = ['gh', 'run', 'list', '--repo', pipeline.REPOSITORY, '--workflow', workflow,
            '--event', event, '--limit', '20', '--json', 'databaseId,headSha,status,conclusion,createdAt']
    if sha:
        args.extend(['--commit', sha])
    return args + (['--branch', branch] if branch else [])


def follow_workflow(workflow, sha, repo, run, branch=None, event='push', since=None, sleep=time.sleep):
    # Only discovery is retried: GitHub delivers a pushed ref asynchronously.
    # An admitted build/test failure is never retried or resubmitted here.
    for _ in range(20):
        rows = json.loads(pipeline.command(workflow_query(workflow, sha, branch, event), repo, run,
                          stdout=subprocess.PIPE).stdout)
        rows = [row for row in rows if row['headSha'] == sha and (since is None or row['createdAt'] >= since)]
        if rows:
            selected = max(rows, key=lambda row: row['databaseId'])
            pipeline.command(['gh', 'run', 'watch', str(selected['databaseId']), '--repo', pipeline.REPOSITORY,
                              '--exit-status', '--interval', '10'], repo, run)
            return selected['databaseId']
        sleep(3)
    raise ValueError('No exact-source ' + workflow + ' run observed; no duplicate dispatch attempted')


def follow_publication(workflow, tag, since, repo, run, sleep=time.sleep):
    # workflow_run executes on main, not the producer SHA. Match the existing
    # select-publication helper's exact immutable tag output instead.
    for _ in range(200):
        rows = json.loads(pipeline.command(workflow_query(workflow, event='workflow_run'), repo, run,
                          stdout=subprocess.PIPE).stdout)
        for row in rows:
            if row['createdAt'] < since:
                continue
            jobs = json.loads(pipeline.command(['gh', 'run', 'view', str(row['databaseId']), '--repo',
                              pipeline.REPOSITORY, '--json', 'jobs'], repo, run, stdout=subprocess.PIPE).stdout)
            selected = [job for job in jobs['jobs'] if job['name'] == 'select' and job['status'] == 'completed']
            if not selected:
                continue
            logs = pipeline.command(['gh', 'api', 'repos/' + pipeline.REPOSITORY + '/actions/jobs/'
                                     + str(selected[0]['databaseId']) + '/logs'], repo, run,
                                     stdout=subprocess.PIPE).stdout
            if not re.search(r'(?:^|\s)tag=' + re.escape(tag) + r'\s*$', logs, re.MULTILINE):
                continue
            pipeline.command(['gh', 'run', 'watch', str(row['databaseId']), '--repo', pipeline.REPOSITORY,
                              '--exit-status', '--interval', '10'], repo, run)
            return row['databaseId']
        sleep(3)
    raise ValueError('No immutable-tag ' + workflow + ' publication observed; no duplicate dispatch attempted')


def release_plan(version, sha, repo, directory, owner):
    automation = [sys.executable, str(repo / 'scripts/release-automation.py')]
    tag = 'v' + version
    git = pipeline.workspace(owner, '--git') + ['git']
    return dict(sha=sha, version=version, commands=[
        ['bash', str(repo / 'scripts/bump-version.sh'), '--check'],
        git + ['push', 'origin', sha + ':refs/heads/' + pipeline.BRANCH],
        workflow_query('build.yml', sha, pipeline.BRANCH),
        automation + ['wait-qualification', '--sha', sha, '--directory', str(directory / 'qualification')],
        automation + ['reuse-qualification', '--sha', sha, '--directory', str(directory / 'qualification')],
        git + ['tag', tag, sha], git + ['push', 'origin', sha + ':refs/tags/' + tag],
        workflow_query('build.yml', sha, tag),
        workflow_query('web.yml', event='workflow_run'),
        workflow_query('sourceforge.yml', event='workflow_run'),
        automation + ['verify', tag, '--live']],
        workflow_owned_commands=[
            automation + ['manifest', '--stable', '--directory', 'dist', '--sha', sha, '--tag', tag],
            automation + ['publish', '--directory', 'dist', '--sha', sha, '--tag', tag]],
        website_copy_helper=str(repo / 'scripts/update-website-release.py'),
        observation='Watch source-pinned CI and tag builds; downstream selection logs must name the exact immutable tag',
        version_policy='Commit the bump before qualification; --check must match the requested version')


def verify_website_copy(version, repo):
    # The existing browser publisher is the sole website writer. Reuse the copy
    # helper as a read-only check, never make a competing local website commit.
    copy = pipeline.helper('update-website-release', repo)
    for page in ('index.html', 'dune-city.html'):
        request = urllib.request.Request('https://dunelegacy.com/' + page, headers={'Cache-Control': 'no-cache'})
        with urllib.request.urlopen(request, timeout=30) as response:
            html = response.read().decode()
        copy.verify_current_copy(html, version)
        if copy.update(html, version) != html:
            raise ValueError('Live website still needs current release copy: ' + page)


def ship(version, sha=None, execute=False, repo=pipeline.ROOT, state_root=pipeline.STATE,
         run=subprocess.run, free_bytes=None, release_lookup=None, follow=follow_workflow):
    if not VERSION.fullmatch(version):
        raise ValueError('--version must be canonical X.Y.Z')
    automation = pipeline.helper('release-automation', repo) if release_lookup is None else None
    release_lookup = release_lookup or automation.optional_release
    tag = 'v' + version
    live = release_lookup(tag)
    if live and not live.get('draft') and not live.get('prerelease'):
        print(tag + ' is already live; nothing rebuilt, retagged or republished')
        return 0
    state = pipeline.load(state_root / 'state.json')
    sha = sha or state.get('last_good_sha')
    pipeline.verified_pass(state_root, sha)
    if pipeline.git('branch', '--show-current', repo=repo, run=run) != pipeline.BRANCH:
        raise ValueError('Shipping requires ' + pipeline.BRANCH)
    if pipeline.git('status', '--porcelain', '--untracked-files=normal', repo=repo, run=run):
        raise ValueError('Refusing a dirty release checkout')
    if pipeline.git('rev-parse', 'HEAD', repo=repo, run=run) != sha:
        raise ValueError('Checkout HEAD must equal the verified exact release SHA')
    free = shutil.disk_usage(repo).free if free_bytes is None else free_bytes
    if free < 25 * 10**9:
        raise ValueError('Release refuses disk below the 25 GB hard reserve')
    checked = pipeline.command(['bash', repo / 'scripts/bump-version.sh', '--check'], repo, run,
                               stdout=subprocess.PIPE).stdout
    if 'OK - all files agree on ' + version not in checked.splitlines():
        raise ValueError('Requested version must already be committed and qualified; bump-version.sh --check differs')
    local = run(['git', 'rev-parse', '--verify', '-q', 'refs/tags/' + tag + '^{commit}'],
                cwd=repo, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if local.returncode == 0 and local.stdout.strip() != sha:
        raise ValueError('Existing immutable local release tag differs from the qualified SHA')
    if local.returncode not in (0, 1):
        raise ValueError('Cannot establish existing release tag identity')
    remote = run(['git', 'ls-remote', '--exit-code', '--tags', 'origin', 'refs/tags/' + tag,
                  'refs/tags/' + tag + '^{}'], cwd=repo, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if remote.returncode not in (0, 2):
        raise ValueError('Cannot establish immutable remote release tag identity')
    refs = dict(line.split()[::-1] for line in remote.stdout.splitlines())
    remote_sha = refs.get('refs/tags/' + tag + '^{}', refs.get('refs/tags/' + tag))
    if remote_sha and remote_sha != sha:
        raise ValueError('Existing immutable remote release tag differs from the qualified SHA')
    owner = pipeline.load(state_root / 'config.json').get('release_owner', OWNER)
    directory = state_root / 'releases' / tag
    plan = release_plan(version, sha, repo, directory, owner)
    plan['existing_tags'] = dict(local=local.returncode == 0, remote=bool(remote_sha))
    if not execute:
        print(json.dumps(dict(dry_run=True, **plan), indent=2))
        return 0
    with pipeline.lock(state_root / 'ship.lock') as acquired:
        if not acquired:
            raise ValueError('Another release owns ship.lock')
        # Recheck the freeze after acquiring the release lane, before any mutation.
        pipeline.verified_pass(state_root, sha)
        if pipeline.git('rev-parse', 'HEAD', repo=repo, run=run) != sha or pipeline.git(
                'status', '--porcelain', '--untracked-files=normal', repo=repo, run=run):
            raise ValueError('Release source changed during admission')
        pipeline.command(plan['commands'][1], repo, run)
        follow('build.yml', sha, repo, run, branch=pipeline.BRANCH)
        directory.mkdir(parents=True, exist_ok=True)
        pipeline.command(plan['commands'][3], repo, run)
        pipeline.command(plan['commands'][4], repo, run)
        if local.returncode:
            pipeline.command(plan['commands'][5], repo, run)
        if not remote_sha:
            pipeline.command(plan['commands'][6], repo, run)
        producer = follow('build.yml', sha, repo, run, branch=tag)
        since = pipeline.command(['gh', 'api', 'repos/' + pipeline.REPOSITORY + '/actions/runs/'
                                  + str(producer), '--jq', '.created_at'], repo, run, stdout=subprocess.PIPE).stdout.strip()
        follow_publication('web.yml', tag, since, repo, run)
        follow_publication('sourceforge.yml', tag, since, repo, run)
        verify_website_copy(version, repo)
        pipeline.command(plan['commands'][-1], repo, run)
        pipeline.render_status(repo, state_root)
    print('Shipped and verified ' + tag + ' from ' + sha)
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--version', required=True)
    parser.add_argument('--sha')
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument('--dry-run', action='store_true')
    modes.add_argument('--execute', action='store_true')
    args = parser.parse_args(argv)
    try:
        return ship(args.version, args.sha, args.execute)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print('Release refused: ' + str(error), file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
