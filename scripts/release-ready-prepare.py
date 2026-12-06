#!/usr/bin/env python3
"""Deterministic configure and offline credential prerequisites for one committed HEAD.

Explicit invocation only: no timer, model/provider calls, publishing or AWS actions.
The credential prefix is reusable only through an explicitly SHA-256-pinned CLEAR
receipt. New history and complete changed blobs on every parent edge are scanned.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('release_prepare_gate', ROOT / 'scripts/release-ready.py')
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)
PIN = 'ba52fb1bfabbcde42f032afad3d6e0b19dff8ed105229a16e7caa338bbc0e84f'
ARCHIVE_PIN = 'b40ab0ae55c505963e365f271a8d3846efbc170aa17f2607f13df610a9aeb6a5'
CONFIG = 'title = "Pinned built-in default rules, no repository suppressions"\n[extend]\nuseDefault = true\n'
TEMPLATE = '[{{range $i, $f := .}}{{if $i}},{{end}}{"RuleID":{{quote $f.RuleID}},"Commit":{{quote $f.Commit}},"File":{{quote $f.File}},"StartLine":{{$f.StartLine}},"EndLine":{{$f.EndLine}},"Entropy":{{$f.Entropy}},"Tags":{{toJson $f.Tags}}}{{end}}]\n'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    value = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(block)
    return value.hexdigest()


def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args])


def ancestor(repo, before, after):
    return subprocess.run(['git', '-C', str(repo), 'merge-base', '--is-ancestor', before, after],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE).returncode == 0


def blob_plan(repo, start, sha):
    commits = git(repo, 'rev-list', '--reverse', '--topo-order', '--parents', start + '..' + sha).decode().splitlines()
    blobs, edges, merges, changes, gitlinks = {}, 0, 0, 0, 0
    for line in commits:
        commit, *parents = line.split()
        merges += len(parents) > 1
        for parent in parents or [None]:
            edges += 1
            command = ['diff-tree', '--no-commit-id', '--raw', '--no-abbrev', '--no-renames', '-r', '-z']
            raw = git(repo, *command, *([parent, commit] if parent else ['--root', commit])).split(b'\0')
            for index in range(0, len(raw) - 1, 2):
                fields = raw[index].split()
                mode, blob = fields[1], fields[3].decode()
                changes += 1
                if mode == b'160000':
                    gitlinks += 1
                elif mode != b'000000':
                    item = blobs.setdefault(blob, dict(blob=blob, occurrences=[]))
                    item['occurrences'].append(dict(commit=commit, parent=parent,
                                                    path=raw[index + 1].decode('utf-8', 'surrogateescape')))
    return dict(commits=[line.split()[0] for line in commits], parent_edge_count=edges,
                merge_commit_count=merges, change_records=changes, submodule_changes=gitlinks,
                blobs=list(blobs.values()))


def pump_blobs(repo, blobs, destination):
    """Stream raw complete objects; only object IDs, never source bytes, use a temporary file."""
    line, stream_bytes = 1, 0
    try:
        with tempfile.TemporaryFile() as identifiers:
            for item in blobs:
                identifiers.write((item['blob'] + '\n').encode())
            identifiers.seek(0)
            with subprocess.Popen(['git', '-C', str(repo), 'cat-file', '--batch'], stdin=identifiers,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE) as source:
                for item in blobs:
                    header = source.stdout.readline().split()
                    require(len(header) == 3 and header[0].decode() == item['blob'] and header[1] == b'blob',
                            'Complete source blob is unavailable')
                    size = remaining = int(header[2])
                    prefix = ('DUNECITY_FULL_BLOB ' + item['blob'] + '\n').encode()
                    destination.write(prefix)
                    stream_bytes += len(prefix)
                    line += 1
                    item.update(bytes=size, stream_start_line=line)
                    last = b''
                    while remaining:
                        block = source.stdout.read(min(65536, remaining))
                        require(block, 'Complete source blob was truncated')
                        destination.write(block)
                        line += block.count(b'\n')
                        stream_bytes += len(block)
                        remaining -= len(block)
                        last = block[-1:]
                    item['stream_end_line'] = line - int(last == b'\n')
                    require(source.stdout.read(1) == b'\n', 'Invalid complete source blob boundary')
                    destination.write(b'\n')
                    line += 1
                    stream_bytes += 1
                detail = source.stderr.read()
                require(source.wait() == 0, 'Git full-blob export failed (stderr SHA-256 ' + hashlib.sha256(detail).hexdigest() + ')')
        return dict(stream_bytes=stream_bytes, stream_lines=line - 1)
    finally:
        destination.close()


PIN_FIELDS = ('rule_id', 'path', 'blob', 'line', 'line_sha256')
HISTORY = ('--full-history -m --diff-merges=separate --no-renames --no-ext-diff --no-textconv '
           '--no-color --format=medium ')


def scan_policy(directory, flags):
    controls = {name: digest(directory / name) for name in
                ('default-only.toml', 'empty.gitleaksignore', 'metadata-only.tmpl')}
    normalized = [Path(arg).name if arg in {str(directory / name) for name in controls} else arg
                  for arg in flags]
    return hashlib.sha256(json.dumps(dict(controls=controls, flags=normalized, history=HISTORY),
                                    sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def load_adjudication(repo, path, expected, base, sha, binary, policy):
    require(path is not None and re.fullmatch('[0-9a-f]{64}', expected or ''),
            'Adjudication requires both an external file and its SHA-256')
    path = path.resolve()
    require(not any(path.is_relative_to(root.resolve()) for root in (repo, ROOT)),
            'Adjudication must be outside source trees')
    raw = path.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == expected, 'Adjudication file digest differs')
    document = json.loads(raw)
    require(document.get('schema') == 1 and document.get('base_exclusive') == base
            and document.get('scanner_sha256') == binary and document.get('scan_policy_sha256') == policy,
            'Adjudication range, scanner or scan controls differ')
    tip = document.get('tip_inclusive', '')
    require(gate.SHA.fullmatch(tip) and ancestor(repo, base, tip) and ancestor(repo, tip, sha),
            'Adjudication reviewed range is not an ancestor of the candidate')
    entries = document.get('findings')
    require(isinstance(entries, list), 'Adjudication findings must be a list')
    approved = set()
    for entry in entries:
        require(isinstance(entry, dict) and set(entry) == set(PIN_FIELDS) | {'owner', 'date', 'reason'},
                'Adjudication entry has missing or unsupported fields')
        require(all(isinstance(entry[key], str) and entry[key].strip() for key in
                    ('rule_id', 'path', 'blob', 'line_sha256', 'owner', 'date', 'reason'))
                and gate.SHA.fullmatch(entry['blob']) and re.fullmatch('[0-9a-f]{64}', entry['line_sha256'])
                and type(entry['line']) is int and entry['line'] > 0
                and not Path(entry['path']).is_absolute() and '..' not in Path(entry['path']).parts
                and re.fullmatch(r'\d{4}-\d{2}-\d{2}', entry['date']),
                'Adjudication entry has invalid pinned fields or authority metadata')
        key = tuple(entry[name] for name in PIN_FIELDS)
        require(key not in approved, 'Duplicate adjudication entry')
        approved.add(key)
    return approved, tip


def blob_line_digest(repo, blob, number):
    # Hash repository bytes without the LF terminator; CR and whitespace remain significant.
    with subprocess.Popen(['git', '-C', str(repo), 'cat-file', 'blob', blob],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE) as source:
        line = b''
        for _ in range(number):
            line = source.stdout.readline()
            if not line:
                break
        value = hashlib.sha256(line.removesuffix(b'\n')).hexdigest() if line else None
        while source.stdout.read(65536):
            pass
        source.stderr.read()
        require(source.wait() == 0, 'Adjudicated source blob is unavailable')
    return value


def adjudicated_findings(repo, delta, directory, approved, tip):
    used, complete = set(), True
    reviewed = set(git(repo, 'rev-list', tip).decode().splitlines())
    hashes = {}
    for kind, filename in (('history', 'history.metadata.json'), ('blobs', 'full-blobs.metadata.json')):
        for finding in json.loads((directory / filename).read_text()) if delta['commits'] else []:
            line = finding.get('StartLine')
            rule = finding.get('RuleID')
            pins = []
            if type(line) is int and line > 0 and finding.get('EndLine') == line and isinstance(rule, str):
                if kind == 'history':
                    occurrences = [(item, occurrence) for item in delta['blobs'] for occurrence in item['occurrences']
                                   if occurrence['commit'] == finding.get('Commit')
                                   and occurrence['path'] == finding.get('File')]
                    local = line
                else:
                    occurrences = [(item, occurrence) for item in delta['blobs'] for occurrence in item['occurrences']
                                   if item['stream_start_line'] <= line <= item['stream_end_line']]
                    local = line - occurrences[0][0]['stream_start_line'] + 1 if occurrences else 0
                for item, occurrence in occurrences:
                    if occurrence['commit'] not in reviewed:
                        pins = []
                        break
                    key = (item['blob'], local)
                    if key not in hashes:
                        hashes[key] = blob_line_digest(repo, *key)
                    pins.append((rule, occurrence['path'], item['blob'], local, hashes[key]))
            if pins and all(pin in approved for pin in pins):
                used.update(pins)
            else:
                complete = False
    return complete, [dict(zip(PIN_FIELDS, pin)) for pin in sorted(used)]


def scan_command(command, report, feed=None, adjudicating=False):
    started = time.time()
    stream = {}
    if feed is None:
        completed = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        code, stdout, stderr = completed.returncode, completed.stdout, completed.stderr
    else:
        with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
            with ThreadPoolExecutor(max_workers=2) as pool:
                writing = pool.submit(feed, process.stdin)
                reading = pool.submit(process.stdout.read)
                stderr = process.stderr.read()
                stream = writing.result()
                stdout = reading.result()
            code = process.wait()
    require(report.is_file(), 'Scanner produced no metadata report (exit {})'.format(code))
    candidates = json.loads(report.read_text())
    require(isinstance(candidates, list), 'Scanner metadata report is not a finding list')
    logs = stdout + stderr
    if adjudicating:
        count = str(len(candidates)).encode()
        stream['findings_warnings'] = sum(bool(re.fullmatch(
            rb'(?:\d{1,2}:\d{2}(?:AM|PM)\s+)?WRN\s+leaks found: ' + count, line.strip()))
            for line in logs.splitlines()) if candidates else 0
    return dict(command=command, started=started, ended=time.time(), exit_code=code,
                candidate_count=len(candidates), warnings=len(re.findall(rb'(?:^|\s)WRN\s', logs)),
                errors=len(re.findall(rb'(?:^|\s)ERR\s', logs)), stdout_bytes=len(stdout),
                stderr_bytes=len(stderr), stderr_sha256=hashlib.sha256(stderr).hexdigest(),
                raw_scanner_logs_persisted=False, source_written_to_disk=False, **stream)


def credential_scan(repo, sha, directory, binary, baseline, baseline_sha256, expected_binary=PIN,
                    adjudication=None, adjudication_sha256=None):
    started = time.time()
    require(re.fullmatch('[0-9a-f]{64}', baseline_sha256) and digest(baseline) == baseline_sha256,
            'Credential CLEAR prefix receipt digest differs')
    prior = json.loads(baseline.read_text())
    require(prior.get('verdict') == 'CLEAR' and prior.get('provider_validation_calls') is False
            and prior.get('repository_suppressions_used') is False and prior.get('binary_sha256') == expected_binary,
            'Credential prefix is not an approved matching offline scanner CLEAR')
    base, start = prior['base_exclusive'], prior['tip_inclusive']
    require(gate.SHA.fullmatch(base) and gate.SHA.fullmatch(start) and gate.SHA.fullmatch(sha)
            and ancestor(repo, base, start) and ancestor(repo, start, sha),
            'Credential prefix is not an ancestor of this exact candidate')
    enabled = adjudication is not None or adjudication_sha256 is not None
    require(not prior.get('adjudications_used') or enabled
            and prior.get('adjudication_sha256') == adjudication_sha256,
            'Adjudicated prefix requires the same explicit adjudication digest')
    require(digest(binary) == expected_binary, 'Pinned Gitleaks binary SHA-256 differs')
    for name, content in (('default-only.toml', CONFIG), ('empty.gitleaksignore', ''), ('metadata-only.tmpl', TEMPLATE)):
        (directory / name).write_text(content)
    flags = ['--config', str(directory / 'default-only.toml'), '--gitleaks-ignore-path', str(directory / 'empty.gitleaksignore'),
             '--ignore-gitleaks-allow', '--redact=100', '--max-archive-depth=100', '--max-decode-depth=100',
             '--max-target-megabytes=0', '--no-banner', '--no-color', '--log-level=info', '--exit-code=23',
             '--report-format=template', '--report-template', str(directory / 'metadata-only.tmpl')]
    if enabled:
        approved, reviewed_tip = load_adjudication(repo, adjudication, adjudication_sha256, base, sha,
                                                   expected_binary, scan_policy(directory, flags))
    delta = blob_plan(repo, start, sha)
    scans = []
    if delta['commits']:
        options = HISTORY + start + '..' + sha + ' --'
        report = directory / 'history.metadata.json'
        gitdir = git(repo, 'rev-parse', '--absolute-git-dir').decode().strip()
        scans.append(scan_command([str(binary), 'git', *flags, '--log-opts', options, '--report-path', str(report), gitdir],
                                  report, adjudicating=enabled))
        report = directory / 'full-blobs.metadata.json'
        scans.append(scan_command([str(binary), 'stdin', *flags, '--report-path', str(report)], report,
                                  feed=lambda destination: pump_blobs(repo, delta['blobs'], destination),
                                  adjudicating=enabled))
    green = all(scan['exit_code'] == 0 and not (scan['candidate_count'] or scan['warnings'] or scan['errors']) for scan in scans)
    if enabled:
        complete, used = adjudicated_findings(repo, delta, directory, approved, reviewed_tip)
        green = complete and all(scan['exit_code'] == (23 if scan['candidate_count'] else 0)
                                 and scan['warnings'] == scan['findings_warnings'] <= 1
                                 and not scan['errors'] for scan in scans)
    segment = dict(range=start + '..' + sha, verdict='CLEAR' if green else 'BLOCKED',
                   commit_count=len(delta['commits']), **delta)
    gate.save(directory / 'blob-manifest.json', delta)
    gate.save(directory / 'scanner-execution.json', scans)
    result = dict(verdict=segment['verdict'], base_exclusive=base, tip_inclusive=sha,
                  commit_count=int(prior['commit_count']) + len(delta['commits']),
                  merge_commit_count=int(prior.get('merge_commit_count', 0)) + delta['merge_commit_count'],
                  parent_edge_count=int(prior.get('parent_edge_count', 0)) + delta['parent_edge_count'],
                  linked_segments=list(prior.get('linked_segments', [])) + ([segment] if delta['commits'] else []),
                  prior_linked_gate=dict(path=str(baseline), sha256=baseline_sha256, tip_inclusive=start),
                  scanner='Gitleaks 8.30.1 darwin_arm64', binary_sha256=expected_binary,
                  reference_official_archive_sha256=ARCHIVE_PIN, repository_suppressions_used=False,
                  baseline_used=False, provider_validation_calls=False, repository_mutations=False,
                  source_blob_exports=False, raw_scanner_logs_persisted=False, started=started, ended=time.time(),
                  controlsSha256={name: digest(directory / name) for name in ('default-only.toml', 'empty.gitleaksignore', 'metadata-only.tmpl')},
                  coverage_limits=['Committed repository history and complete added/modified blobs on every parent edge; gitlinks/LFS targets are external objects.',
                                   'Default detector rules with archive/decode depth 100; no provider validation or model calls.'])
    if enabled:
        result.update(adjudications_used=True, adjudication_sha256=adjudication_sha256,
                      scan_policy_sha256=scan_policy(directory, flags), adjudicated_findings=used)
        if prior.get('adjudications_used'):
            result['prior_linked_gate']['adjudication_sha256'] = adjudication_sha256
            result['adjudicated_findings'] = prior['adjudicated_findings'] + used
    gate.save(directory / 'credential-clear.json', result)
    return result


def configure(repo, sha, owner, build, directory, run=subprocess.run):
    gate.exact_source(repo, sha)
    require('CMAKE_HOME_DIRECTORY:INTERNAL=' + str(repo) in (build / 'CMakeCache.txt').read_text().splitlines(),
            'Real configure must reuse this checkout\'s existing native CMake tree, never a copied cache')
    command = ['cmake', '-S', str(repo), '-B', str(build)]
    started = time.time()
    with (directory / 'configure.log').open('w') as log:
        code = run(command, cwd=repo, stdout=log, stderr=subprocess.STDOUT).returncode
    if code == 0:
        gate.exact_source(repo, sha)
    receipt = dict(project='dunecity', owner=owner, head=sha, command=command,
                   exit_code=code,
                   source_changed_during_run=False if code == 0 else None,
                   source_checkout=str(repo), started=started, ended=time.time(), artifact_records=[])
    gate.save(directory / 'configure.json', receipt)
    return receipt


def prepare(repo, sha, owner, build, directory, binary, baseline, baseline_sha256,
            adjudication=None, adjudication_sha256=None):
    gate.exact_source(repo, sha)
    require(not directory.is_relative_to(repo), 'Prerequisite evidence belongs outside candidate source')
    directory.mkdir(parents=True, exist_ok=False)
    calls = [('configure', lambda: configure(repo, sha, owner, build, directory)),
             ('credential-scan', lambda: credential_scan(repo, sha, directory, binary, baseline, baseline_sha256,
                                                        adjudication=adjudication,
                                                        adjudication_sha256=adjudication_sha256))]
    rows = []
    with ThreadPoolExecutor(max_workers=2) as pool:
        futures = [(name, pool.submit(call)) for name, call in calls]
        for name, future in futures:
            started = time.time()
            try:
                result = future.result()
                green = result.get('exit_code') == 0 if name == 'configure' else result.get('verdict') == 'CLEAR'
                row = dict(check=name, sourceCommit=sha, status='PASS' if green else 'FAIL', jobs=[],
                           seconds=round(result['ended'] - result['started'], 3))
            except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
                row = dict(check=name, sourceCommit=sha, status='FAIL', jobs=[], seconds=round(time.time() - started, 3), error=str(error))
                failed = (dict(head=sha, command=[], exit_code=1, source_checkout=str(repo), source_changed_during_run=None)
                          if name == 'configure' else dict(tip_inclusive=sha, verdict='BLOCKED', provider_validation_calls=False))
                failed['error'] = str(error)
                gate.save(directory / ('configure.json' if name == 'configure' else 'credential-clear.json'), failed)
            rows.append(row)
    gate.save(directory / 'prerequisites.json', dict(schema=1, sourceCommit=sha,
              green=all(row['status'] == 'PASS' for row in rows), checks=rows))
    print(gate.table(rows), flush=True)
    return all(row['status'] == 'PASS' for row in rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cwd', type=Path, default=ROOT)
    parser.add_argument('--sha', required=True)
    parser.add_argument('--owner', required=True)
    parser.add_argument('--directory', type=Path, required=True)
    parser.add_argument('--build-dir', type=Path)
    parser.add_argument('--gitleaks', type=Path, required=True)
    parser.add_argument('--baseline-receipt', type=Path, required=True)
    parser.add_argument('--baseline-sha256', required=True)
    parser.add_argument('--adjudication', type=Path, help='External metadata-only exact-finding approval')
    parser.add_argument('--adjudication-sha256', help='Explicit approval-file SHA-256; must carry through linked prefixes')
    parser.add_argument('--budget-gb', type=float, default=2)
    args = parser.parse_args()
    repo = args.cwd.resolve()
    require(os.environ.get('AGENT_WORKSPACE_PROJECT') == 'dunecity'
            and os.environ.get('AGENT_WORKSPACE_OWNER') == args.owner,
            'Queue the whole preparer under agent-workspace run --tests --wait')
    require(args.budget_gb >= 0 and shutil.disk_usage(repo).free >= (60 + args.budget_gb) * 10**9,
            'Mini needs 60 GB free plus the declared prerequisite growth budget')
    return 0 if prepare(repo, args.sha, args.owner, (args.build_dir or repo / 'build-int').resolve(),
                        args.directory.resolve(), args.gitleaks.resolve(), args.baseline_receipt.resolve(),
                        args.baseline_sha256, args.adjudication, args.adjudication_sha256) else 1


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        print('Release-ready prerequisite rejected: ' + str(error), file=sys.stderr)
        sys.exit(1)
