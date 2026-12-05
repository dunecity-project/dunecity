#!/usr/bin/env python3
"""Deterministic, read-only affected-test proposals. This tool has NO skip authority."""
import argparse
import fnmatch
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
RULES = Path(__file__).with_suffix('.rules.json')
_spec = importlib.util.spec_from_file_location('affected_qualification', ROOT / 'scripts/qualification-aws.py')
qualification = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(qualification)


def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args])


def revision(repo, value):
    if not re.fullmatch(r'[0-9a-fA-F]{7,40}', value):
        raise ValueError('Use a base/head commit SHA, not a moving ref')
    return git(repo, 'rev-parse', '--verify', value + '^{commit}').decode().strip()


def parse_diff(raw):
    """Parse Git's NUL format: filenames may contain tabs, newlines and spaces."""
    fields = iter(raw.decode('utf-8', errors='surrogateescape').split('\0')[:-1])
    changes = []
    for status in fields:
        old = next(fields)
        new = next(fields) if status[0] in 'RC' else old
        changes.append(dict(status=status, old=old if status[0] != 'A' else None,
                            new=new if status[0] != 'D' else None))
    return sorted(changes, key=lambda row: (row['old'] or '', row['new'] or '', row['status']))


def changes_between(repo, base, head, rules):
    changes = parse_diff(git(repo, 'diff', '--no-ext-diff', '--find-renames=50%',
                             '--name-status', '-z', base, head, '--'))
    versions = bool(git(repo, 'diff', '--no-ext-diff', '--name-only', '-z',
                        '-G' + rules['version_pattern'], base, head, '--',
                        '*.h', '*.hpp', '*.cpp', '*.in', '*.cmake', 'CMakeLists.txt'))
    return changes, versions


def matches(path, patterns):
    return any(fnmatch.fnmatchcase(path, pattern) for pattern in patterns)


def decision(run, reason, rules=()):
    return dict(action='run' if run else 'skip', reason=reason, rules=sorted(set(rules)))


def scope_for(test):
    props = qualification.properties(test)
    labels = set(props.get('LABELS', []))
    if test['name'] == 'perf_regression':
        return 'mini-perf'
    if {'headless', 'nightly'} <= labels and not labels & {'network', 'gui'}:
        return 'aws-selection' if qualification.plays_a_game(props) else 'mini-quick'
    if 'network' in labels:
        return 'network-wire-browser'
    if 'packaged' in labels:
        return 'mac-package-cold-seat'
    return 'platform-native'


def case_decision(plan, rules, name, test=None, scope=None):
    labels = set(qualification.properties(test or {}).get('LABELS', []))
    if 'research' in labels:
        return decision(False, 'policy-research-separate')
    if plan['full']:
        return decision(True, plan['full_reasons'][0]['reason'],
                        (row['rule'] for row in plan['full_reasons']))
    if test is None:
        return decision(True, 'unknown-case-full')
    if scope and scope in plan['scopes'] and plan['scopes'][scope]['action'] == 'skip':
        return decision(False, 'unaffected-scope')
    if name in plan['explicit_cases']:
        return decision(True, 'explicit-owner', plan['explicit_cases'][name])
    for group, selection in plan['groups'].items():
        if selection['action'] != 'run':
            continue
        owner = rules['groups'][group]
        if ((owner.get('cases') and re.fullmatch(owner['cases'], name))
                or (owner.get('whole_scope') and owner['whole_scope'] == (scope or (scope_for(test) if test else None)))):
            return decision(True, selection['reason'], selection['rules'])
    return decision(False, 'unaffected-owner')


def make_plan(changes, rules, base='', head='', inventory=None, version_changed=False,
              release=False, force_full=False, rules_digest=''):
    selected = {'policy-smoke': {'policy-always'}}
    scopes = {'mini-quick': {'policy-always'}, 'aws-selection': {'policy-always'}}
    full = []
    path_rules = []
    explicit = {}
    for change in changes:
        for path in sorted({p for p in (change['old'], change['new']) if p}):
            owners = [rule for rule in rules['rules'] if matches(path, rule['patterns'])]
            path_rules.append(dict(path=path, rules=[rule['id'] for rule in owners]))
            if not owners:
                full.append(dict(reason='unknown-path-full', rule=path))
            if change['status'][0] in 'DTUXB':
                if change['status'][0] != 'D' or not owners or not all(rule.get('allow_delete') for rule in owners):
                    full.append(dict(reason='deleted-unknown-consumers-full' if change['status'][0] == 'D'
                                     else 'unsupported-change-full', rule=path))
            if change['status'][0] == 'R' and path == change['old'] and not all(rule.get('allow_delete') for rule in owners):
                full.append(dict(reason='renamed-unknown-consumers-full', rule=path))
            for rule in owners:
                if rule.get('full'):
                    full.append(dict(reason='path-rule-full', rule=rule['id']))
                for group in rule.get('groups', []):
                    selected.setdefault(group, set()).add(rule['id'])
                for scope in rule.get('scopes', []):
                    scopes.setdefault(scope, set()).add(rule['id'])
            if inventory:
                for test in inventory['tests']:
                    if any(str(arg).replace('\\', '/').endswith('/' + path) or arg == path
                           for arg in test.get('command', [])):
                        explicit.setdefault(test['name'], []).append(path)
                        scopes.setdefault(scope_for(test), set()).add('explicit-owner')
    if version_changed:
        full.append(dict(reason='protocol-save-version-full', rule='version-constant'))
    if release or force_full:
        full.append(dict(reason='policy-release-full' if release else 'policy-forced-full', rule='policy'))
    tests = {test['name']: test for test in (inventory or {}).get('tests', [])}
    fixture_owners = {}
    fixture_setups = set()
    for name, test in tests.items():
        props = qualification.properties(test)
        fixture_setups.update(props.get('FIXTURES_SETUP', []))
        for fixture in props.get('FIXTURES_SETUP', []) + props.get('FIXTURES_CLEANUP', []):
            fixture_owners.setdefault(fixture, set()).add(name)
    if inventory and len(tests) != len(inventory['tests']):
        full.append(dict(reason='incomplete-inventory-full', rule='duplicate-case'))
    for name, test in tests.items():
        props = qualification.properties(test)
        if (set(props.get('FIXTURES_REQUIRED', [])) - fixture_setups
                or set(props.get('DEPENDS', [])) - tests.keys()):
            full.append(dict(reason='incomplete-inventory-full', rule=name))
        if 'research' not in props.get('LABELS', []):
            required = set(props.get('DEPENDS', []))
            for fixture in props.get('FIXTURES_REQUIRED', []):
                required.update(fixture_owners.get(fixture, ()))
            if any('research' in qualification.properties(tests[other]).get('LABELS', [])
                   for other in required if other in tests):
                full.append(dict(reason='incomplete-inventory-full', rule='research-dependency:' + name))
    if inventory and inventory.get('sourceCommit', head) != head:
        full.append(dict(reason='inventory-source-mismatch-full', rule='configured-inventory'))
    full = [dict(reason=reason, rule=rule) for reason, rule in sorted({(x['reason'], x['rule']) for x in full})]
    plan = dict(schema=1, mode='shadow', skip_authority=False, actual_gate='unchanged-full',
                base=base, head=head, rules_sha256=rules_digest, changes=changes,
                path_rules=path_rules, full=bool(full), full_reasons=full, explicit_cases=explicit,
                scopes={}, groups={}, labels={})
    for group, owner in rules['groups'].items():
        why = selected.get(group, set())
        run = group != 'research' and (bool(full) or bool(why))
        reason = ('policy-research-separate' if group == 'research' else full[0]['reason'] if full
                  else 'policy-always' if 'policy-always' in why else 'explicit-owner' if any(
                      rule.get('reason') == 'explicit-owner' and rule['id'] in why for rule in rules['rules'])
                  else 'path-rule' if why else 'unaffected-owner')
        plan['groups'][group] = decision(run, reason, why)
        if run:
            for scope in owner.get('scopes', []):
                scopes.setdefault(scope, set()).update(why)
            if owner.get('whole_scope'):
                scopes.setdefault(owner['whole_scope'], set()).update(why)
    for scope in rules['scopes']:
        why = scopes.get(scope, set())
        plan['scopes'][scope] = decision(bool(full) or bool(why), full[0]['reason'] if full else
                                       'policy-always' if 'policy-always' in why else
                                       'path-rule' if why else 'unaffected-scope', why)
    cases = {name: case_decision(plan, rules, name, test) for name, test in tests.items()}
    # Match CTest's setup/cleanup and declared dependency closure, never just a regex list.
    pending = [] if full else [name for name in tests if cases[name]['action'] == 'run']
    while pending:
        name = pending.pop()
        props = qualification.properties(tests[name])
        consumers = set(props.get('DEPENDS', []))
        for fixture in props.get('FIXTURES_REQUIRED', []):
            consumers.update(fixture_owners[fixture])
        for other in sorted(consumers):
            if cases[other]['action'] == 'skip':
                cases[other] = decision(True, 'fixture-consumer', [name])
                explicit.setdefault(other, []).append('fixture-consumer:' + name)
                lane = scope_for(tests[other])
                plan['scopes'][lane] = decision(True, 'fixture-consumer', [name])
                pending.append(other)
    if inventory:
        plan['cases'] = dict(sorted(cases.items()))
    labels = set(rules['labels']) | {label for test in tests.values()
                                   for label in qualification.properties(test).get('LABELS', [])}
    for label in sorted(labels):
        if inventory:
            run = any(cases[name]['action'] == 'run' and label in qualification.properties(test).get('LABELS', [])
                      for name, test in tests.items())
        else:
            run = any(plan['groups'][name]['action'] == 'run' and label in owner.get('labels', [])
                      for name, owner in rules['groups'].items())
        plan['labels'][label] = decision(label != 'research' and (bool(full) or run),
                                        'policy-research-separate' if label == 'research' else
                                        'selected-owner' if full or run else 'unaffected-owner')
    return plan


def shadow_report(repo, base, receipt_path, rules, rules_digest, release=False):
    directory = receipt_path if receipt_path.is_dir() else receipt_path.parent
    if receipt_path.is_dir():
        receipt_path = directory / ('receipt.json' if (directory / 'receipt.json').exists()
                                    else 'macos-headless-qualification.json')
    receipt = json.loads(receipt_path.read_text())
    head = revision(repo, receipt['sourceCommit'])
    base = revision(repo, base)
    changes, versions = changes_between(repo, base, head, rules)
    inventory_path = directory / ('plan.json' if (directory / 'plan.json').exists() else 'macos-headless-plan.json')
    inventory = json.loads(inventory_path.read_text()) if inventory_path.exists() else None
    plan = make_plan(changes, rules, base, head, inventory, versions, release, rules_digest=rules_digest)
    tests = {test['name']: test for test in (inventory or {}).get('tests', [])}
    job_scopes = {job: row['check'] for row in receipt.get('checks', []) for job in row.get('jobs', [])}
    rows = []
    for path in sorted(directory.glob('*.xml')):
        scope = next((scope for job, scope in job_scopes.items() if path.stem == job), None)
        if path.name in ('cold.xml', 'cold-agent-seat.xml'):
            scope = 'mac-package-cold-seat'
        for case in ET.parse(path).getroot().iter('testcase'):
            name = case.attrib['name']
            test = tests.get(name)
            lane = scope or (scope_for(test) if test else None)
            choice = case_decision(plan, rules, name, test, lane)
            status = ('FAIL' if case.find('failure') is not None or case.find('error') is not None
                      else 'SKIP' if case.find('skipped') is not None else 'PASS')
            seconds = float(case.attrib['time']) if 'time' in case.attrib else None
            if seconds is not None and (not math.isfinite(seconds) or seconds < 0):
                raise ValueError('Invalid JUnit duration: ' + str(path))
            rows.append(dict(name=name, scope=lane, junit=path.name, status=status, seconds=seconds, **choice))
    if not rows:
        raise ValueError('No parseable top-level JUnit cases in ' + str(directory))
    misses = [dict(name=row['name'], scope=row['scope'], junit=row['junit'])
              for row in rows if row['status'] == 'FAIL' and row['action'] == 'skip']
    # A producer can fail before exporting JUnit. Do not hide that failure either.
    scope_misses = [row['check'] for row in receipt.get('checks', [])
                    if row.get('status') in ('FAIL', 'ERROR')
                    and plan['scopes'].get(row['check'], decision(True, 'unknown-scope-full'))['action'] == 'skip']
    skipped = [row for row in rows if row['action'] == 'skip' and row['status'] != 'SKIP']
    return dict(schema=1, mode='shadow', receipt=str(receipt_path), base=base, head=head,
                full=plan['full'], full_reasons=plan['full_reasons'], rules_sha256=rules_digest,
                inventory_sha256=hashlib.sha256(inventory_path.read_bytes()).hexdigest() if inventory else None,
                reported_cases=len(rows), actually_ran=sum(row['status'] != 'SKIP' for row in rows),
                would_run=sum(row['action'] == 'run' for row in rows),
                would_skip=sum(row['action'] == 'skip' for row in rows),
                saved_case_minutes=round(sum(row['seconds'] or 0 for row in skipped) / 60, 6),
                unmeasured_skipped_durations=sum(row['seconds'] is None for row in skipped),
                failed_cases=sum(row['status'] == 'FAIL' for row in rows), misses=misses,
                scope_misses=scope_misses, scopes=plan['scopes'], cases=rows,
                timing_basis='Sum of available skipped JUnit execution durations; NOT wall time, CPU time or billed minutes')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, default=ROOT)
    parser.add_argument('--rules', type=Path, default=RULES)
    commands = parser.add_subparsers(dest='command', required=True)
    plan_parser = commands.add_parser('plan', help='Print a proposal only; run nothing')
    plan_parser.add_argument('--base', required=True)
    plan_parser.add_argument('--head', required=True)
    plan_parser.add_argument('--inventory', type=Path, help='Exact-head CTest JSON listing, including commands/properties')
    plan_parser.add_argument('--release', action='store_true', help='Release SHAs always select FULL')
    plan_parser.add_argument('--force-full', action='store_true')
    report_parser = commands.add_parser('shadow', help='Compare with retained results; never rerun tests')
    report_parser.add_argument('receipt', type=Path, help='Receipt directory or a particular receipt JSON')
    report_parser.add_argument('--base', required=True)
    report_parser.add_argument('--release', action='store_true')
    report_parser.add_argument('--format', choices=('json', 'table'), default='table')
    args = parser.parse_args(argv)
    raw = args.rules.read_bytes()
    rules = json.loads(raw)
    digest = hashlib.sha256(raw).hexdigest()
    if args.command == 'plan':
        base, head = revision(args.repo, args.base), revision(args.repo, args.head)
        changes, versions = changes_between(args.repo, base, head, rules)
        inventory = json.loads(args.inventory.read_text()) if args.inventory else None
        result = make_plan(changes, rules, base, head, inventory, versions,
                           args.release, args.force_full, digest)
    else:
        result = shadow_report(args.repo, args.base, args.receipt, rules, digest, args.release)
        if args.format == 'table':
            print('| Receipt | Actually ran | Would run | Would skip | JUnit case-min saved | Misses |')
            print('| --- | ---: | ---: | ---: | ---: | ---: |')
            print('| {} | {} | {} | {} | {:.2f} | {} |'.format(
                result['receipt'], result['actually_ran'], result['would_run'], result['would_skip'],
                result['saved_case_minutes'], len(result['misses']) + len(result['scope_misses'])))
            print(result['timing_basis'])
            if result['misses'] or result['scope_misses']:
                print(json.dumps(dict(misses=result['misses'], scope_misses=result['scope_misses']), sort_keys=True))
            return int(bool(result['misses'] or result['scope_misses']))
    print(json.dumps(result, indent=2, sort_keys=True, ensure_ascii=True))
    return int(bool(result.get('misses') or result.get('scope_misses')))


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError, ET.ParseError) as error:
        print('No usable shadow proposal; keep the full gate: ' + str(error), file=sys.stderr)
        raise SystemExit(2)
