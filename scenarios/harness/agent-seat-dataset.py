#!/usr/bin/env python3
"""Incrementally curate agent-seat results into dependency-free JSONL/CSV tables."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import csv
from datetime import datetime, timezone
import fcntl
import gzip
import hashlib
import json
from pathlib import Path
import re
import sqlite3
import sys
from agent_seat import trace_path

DEFAULT_OUTPUT = Path('/Users/stefan/Documents/projects/outputs/agent-seat-dataset')
VERSION = 1
CYCLE_SECONDS = .016  # Native cycleTime in src/players/AgentSeat.cpp.
TABLES = ('games', 'decisions', 'orders', 'build_order', 'unparsed')
IMPORTER_SHA = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
# These descriptions are also the exported schema; unknown values stay null.
COLUMNS = {
    'games': {
        'game_id': 'Native unique game identity; proven replay aliases use the original identity.',
        'date': 'UTC date of selected native recording mtime (.jsonl or .jsonl.gz; not a recorded start date).',
        'map': 'Recorded run map specification; null when unavailable, never inferred from dimensions.',
        'mode': 'campaign or skirmish from explicit mode/map specification; otherwise null.',
        'seed': 'Recorded simulation seed; distinct from the seed embedded in random map specifications.',
        'house': 'Our native numeric house ID.',
        'enemy_difficulty': 'Explicit enemy difficulty; null for authored campaign opponents without one.',
        'partner_difficulty': 'Explicit QuantBot partner difficulty.',
        'model': 'Requested model, or QuantBot for preset none; null if not recorded.',
        'reported_model': 'Provider-reported model identity, when recorded.',
        'harness': 'Recorded engine (omp/claude/codex/command/control).',
        'effort': 'Recorded reasoning effort.',
        'strategy': 'Recorded planning strategy, not an inferred historical default.',
        'management_report': 'Whether reports were sent to the model; null if not recorded.',
        'learning': 'Explicit learning mode or whether recall/lesson hooks were enabled; null if unknown.',
        'source_sha': 'Probe source SHA when provenance records it; otherwise recorded build SHA.',
        'build_sha': 'Native base build SHA; may differ from probe/planner source.',
        'planner_source_sha': 'Planner source commit when separately recorded.',
        'loop_sha256': 'Exact planner script hash when recorded.',
        'fog': 'Recorded fog boolean.',
        'outcome': 'Native final outcome, explicit aborted outcome, or null for unfinished sources.',
        'game_seconds': 'Last observed native simulation time in seconds.',
        'win_seconds': 'Final native simulation time only when outcome is won.',
        'final_income_per_minute': 'Last observed spice + city-tax income rate, credits/game minute.',
        'refineries': 'Final owned refinery count.',
        'harvesters': 'Final owned harvester count.',
        'army_built': 'Produced non-structure military object count from native events, null on old schemas.',
        'army_lost': 'Lost non-structure military object count from native events, null on old schemas.',
        'army_value_built': 'Native cumulative army replacement value built, credits.',
        'army_value_lost': 'Native cumulative army replacement value lost, credits.',
        'value_killed': 'Cumulative native credited hostile kill value, including buildings, null on old schemas.',
        'value_lost': 'Cumulative native lost-object value, excluding delivery departures, null on old schemas.',
        'calls': 'Actual recorded CLI attempts including failed/retried attempts, null when unavailable.',
        'tokens': 'Provider usage totals by category, never estimated; null if unreported.',
        'valid': 'False for invalid reasons; true means eligible research data, not expert-quality play.',
        'invalid_reasons': 'List: aborted, incomplete_or_aborted, rate_limited, pilot, smoke, test_fixture, missing_run_metadata, unverified_replay, unparsed_rows.',
        'capabilities': 'Native schema number and observed management/unit_stats availability.',
        'source_paths': 'Original/verified replay folders and pilot classification proof files, referenced rather than copied.',
        'run_settings': 'Recorded run metadata, with only explicitly supplied command-line flags filled in.',
    },
    'decisions': {
        'decision_id': 'Stable game_id:turn_id identifier.', 'game_id': 'Foreign key to games.',
        'turn_id': 'Native turn ID at decision time.', 'seconds': 'Native game time when the model decided.',
        'situation': 'Pre-order credits, income_per_minute, income_total, refineries, harvesters, army_value, value_killed, value_lost, and producer states.',
        'management_report': 'Exact model-turn report text, null if not captured (not reconstructed from report.md).',
        'orders': 'Normalized orders plus receipts, including standing-plan automatic orders attributed to this decision; see orders table.',
        'notes': 'Model notes after this decision.', 'goals': 'Model goals, null if absent.',
        'model': 'Model requested for this decision.', 'reported_model': 'Provider-reported model.',
        'tokens': 'Unmodified provider token receipt, null if unavailable.',
        'final_outcome': 'Final game outcome, repeated as a label only; never an input feature.',
        'labels': 'Keys 1m/3m/5m: target_seconds, observed_seconds, coverage, income_delta (cumulative delivered spice+tax), income_rate_delta, army_value_delta, value_killed_delta, value_lost_delta.',
        'source_path': 'Original model-turns.jsonl filename.', 'source_line': '1-based line in the model-turns source.',
    },
    'orders': {
        'order_id': 'Stable game_id:native batch ordinal:order index.', 'game_id': 'Foreign key to games.',
        'decision_id': 'Owning model decision, null for unlinked/native test orders.',
        'seconds': 'Native time orders were submitted.', 'turn_id': 'Native submission turn ID.',
        'origin': 'decision_batch (recorded decision orders, possibly including immediate standing actions), standing_batch (later automatic orders), or native.',
        'operation': 'Recorded op (plan, queue, upgrade, research, cancel, repair, etc.).',
        'producer': 'Recorded builder object ID, null for global operations.',
        'item': 'Recorded item ID; null for operations without an item.',
        'count': 'Explicit count or one for a single native order; repeat orders have unbounded intended production.',
        'site': 'Recorded placement [x,y], null otherwise.', 'repeat': 'Recorded repeat flag, false when absent.',
        'accepted': 'Native ok receipt, null when receipt is missing.', 'reason': 'Native rejection reason, null otherwise.',
        'receipt': 'Full native per-order result.',
        'completed': 'True only with linked observed completion, false if rejected, null if completion is unproven/partial.',
        'completion_ids': 'Linked build_order IDs, not an inference from acceptance.',
        'completed_seconds': 'Last linked completion time when the requested finite count is fully observed; null otherwise.',
        'completion_reason': 'Matching evidence or reason completion remains unknown.',
        'source_path': 'Selected native recording filename (.jsonl or .jsonl.gz).', 'source_line': '1-based native orders line.',
    },
    'build_order': {
        'completion_id': 'Stable game_id:completion sequence identifier.', 'game_id': 'Foreign key to games.',
        'sequence': 'Completion order within this game, starting at zero.',
        'seconds': 'Exact native event time, or upper observation bound for legacy counters/upgrades.',
        'not_before_seconds': 'Lower exclusive observation bound for interval events; null for exact events.',
        'timing': 'exact_event or observation_interval (never presented as an exact completion time).',
        'kind': 'building, unit, or upgrade.', 'item': 'Native item ID; upgrade rows use producer building item.',
        'name': 'Native item name when recorded.', 'count': 'Objects completed; legacy counter deltas can exceed one.',
        'producer': 'Native producing builder ID when recorded.', 'object_id': 'Completed native object ID, null for counter intervals.',
        'site': 'Native completion location, null for counter intervals.',
        'ordered_item': 'Original queue item (squad orders can yield several unit objects).',
        'upgrade_level': 'New producer upgrade level; null for non-upgrades.',
        'evidence': 'management.produced, management.added, alert.build_finished, unit_stats.built, or builder.upgrade.',
        'source_path': 'Native evidence source filename.', 'source_line': '1-based native evidence line.',
    },
    'unparsed': {
        'source_path': 'File or folder with a parse/coverage problem.', 'source_line': '1-based line, or null for file-level problems.',
        'reason': 'Explicit failure or unsupported/missing field; no guessed replacement.',
        'game_id': 'Game identity if known.',
    },
}


def dumps(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':'), allow_nan=False)


def issue(issues, path, reason, line=None, game_id=None):
    issues.append(dict(source_path=str(path), source_line=line, reason=reason, game_id=game_id))


def read_json(path, issues):
    if not path.exists():
        return None
    try:
        return json.loads(path.read_text())
    except (ValueError, OSError) as error:
        issue(issues, path, f'invalid JSON: {error}')
        return None


def jsonl(path, issues):
    if not path.exists():
        return
    with (gzip.open(path, 'rt') if path.suffix == '.gz' else path.open()) as stream:
        for line, text in enumerate(stream, 1):
            try:
                row = json.loads(text)
                if not isinstance(row, dict):
                    raise ValueError('expected an object')
                yield line, row
            except ValueError as error:
                issue(issues, path, f'invalid JSONL row: {error}', line)


def failure_files(folder):
    path = folder / 'failure.json'
    if not path.exists():
        return []
    try:
        turn = json.loads(path.read_text()).get('turn_id')
    except ValueError:
        return []
    if not isinstance(turn, int):
        return []
    return sorted(folder.glob(f'turn-{turn}*.agent.json')) + sorted(folder.glob(f'turn-{turn}*.agent.stderr'))


def provider_errors(folder, issues):
    errors = []
    def visit(value):
        if isinstance(value, dict):
            for key, child in value.items():
                if key in ('errorMessage', 'finalError', 'error') and isinstance(child, str):
                    errors.append(child)
                elif isinstance(child, (dict, list)):
                    visit(child)
        elif isinstance(value, list):
            for child in value:
                visit(child)
    for path in failure_files(folder):
        if path.suffix == '.stderr':
            errors.append(path.read_text())
        else:
            for _, row in jsonl(path, issues):
                visit(row)
    return errors


def flags(command):
    """Only explicit flags; historical argparse defaults are deliberately unknown."""
    if not isinstance(command, list):
        return {}
    result = {}
    for i, arg in enumerate(command):
        if not isinstance(arg, str) or not arg.startswith('--'):
            continue
        key, sep, value = arg[2:].partition('=')
        if not sep:
            value = command[i + 1] if i + 1 < len(command) and not str(command[i + 1]).startswith('--') else True
        if key.startswith('no-'):
            key, value = key[3:], False
        if key in ('seed', 'level', 'house') and value is not True:
            try:
                value = int(value)
            except ValueError:
                continue
        result[key.replace('-', '_')] = value
    return result


def income_rate(economy):
    rates = economy.get('per_minute')
    if not isinstance(rates, dict) or not all(k in rates for k in ('spice', 'city_tax')):
        return None
    return rates['spice'] + rates['city_tax']


def situation(state):
    economy = state.get('economy', {})
    management = state.get('management', {})
    events = management.get('events')
    combat = management.get('combat_types')
    lost_value = management.get('lost_value')
    if lost_value is None and events is not None:
        lost_value = sum(e['price'] for e in events if e['event'] == 'lost')
    return dict(credits=economy.get('credits'), income_per_minute=income_rate(economy),
                income_total=(economy['spice_delivered'] + economy['tax_received'])
                if all(k in economy for k in ('spice_delivered', 'tax_received')) else None,
                refineries=economy.get('refineries'), harvesters=economy.get('harvesters'),
                army_value=management.get('army_value', state.get('partner', {}).get('military_value')),
                value_killed=sum(e['killed_value'] for e in combat.values()) if combat is not None else None,
                value_lost=lost_value,
                producers=[{k: v for k, v in b.items() if k != 'options'} for b in state.get('builders', [])])


def window_labels(states, seconds, before):
    """Causal left-endpoint sampling; no future leakage and no terminal extrapolation."""
    times = [s['seconds'] for s in states]
    output = {}
    for minutes in (1, 3, 5):
        target = seconds + minutes * 60
        row = dict(target_seconds=target, observed_seconds=None, coverage='right_censored')
        after = None
        if times and target <= times[-1]:
            state = states[bisect_right(times, target) - 1]
            after = situation(state)
            row.update(observed_seconds=state['seconds'], coverage='observed' if state['seconds'] == target else 'left_endpoint')
        for key, field in (('income_delta', 'income_total'), ('income_rate_delta', 'income_per_minute'),
                           ('army_value_delta', 'army_value'), ('value_killed_delta', 'value_killed'),
                           ('value_lost_delta', 'value_lost')):
            a, b = before.get(field), after.get(field) if after is not None else None
            row[key] = b - a if a is not None and b is not None else None
        output[f'{minutes}m'] = row
    return output


def validity(folder, final, run, failure, issues):
    reasons = []
    text = str(folder).lower()
    for name in ('pilot', 'smoke'):
        if re.search(rf'(^|[/_-]){name}([/_-]|$)', text):
            reasons.append(name)
    if re.search(r'/native(?:[-/]|$)|acceptance|owned-commands|/asymmetry/', text):
        reasons.append('test_fixture')
    if final.get('execution_status') == 'failed' or failure or str(final.get('outcome', '')).startswith('aborted'):
        reasons.append('aborted')
    elif not final.get('done') and final.get('outcome') not in ('won', 'lost', 'time_limit', 'draw'):
        reasons.append('incomplete_or_aborted')
    if (folder / 'replay-proof.json').exists() or (folder / 'reference-proof.json').exists():
        reasons.append('unverified_replay')
    if re.search(r'rate.?limit|429|quota|usage limit|limit.*reached|exhausted', dumps(failure or {}).lower()):
        reasons.append('rate_limited')
    if not run:
        reasons.append('missing_run_metadata')
    if issues:
        reasons.append('unparsed_rows')
    return sorted(set(reasons))


def completions(states_with_source, game_id, issues):
    rows, seen, names = [], set(), {}
    have_events = any('management' in s for s, _, _ in states_with_source)
    previous = None
    for state, path, line in states_with_source:
        for collection in ('builders', 'buildings'):
            names.update({b['item']: b.get('name') for b in state.get(collection, [])})
        names.update({int(k): v.get('name') for k, v in state.get('unit_stats', {}).get('types', {}).items()})
        # Event logs are cumulative, unlike alerts. Object identity prevents duplicate observations.
        for event in state.get('management', {}).get('events', []):
            if event['event'] == 'produced' or (event['event'] == 'added' and event.get('structure')):
                key = ('object', event['id'])
                if key in seen:
                    continue
                seen.add(key)
                rows.append(dict(game_id=game_id, seconds=event['cycle'] * CYCLE_SECONDS,
                                 not_before_seconds=None, timing='exact_event', kind='building' if event['structure'] else 'unit',
                                 item=event['item'], name=event['name'], count=1, producer=event.get('builder'),
                                 object_id=event['id'], site=event.get('at'), ordered_item=event.get('ordered_item'),
                                 upgrade_level=None, evidence='management.' + event['event'], source_path=str(path), source_line=line))
        for alert in state.get('alerts', []):
            if alert['event'] != 'build_finished':
                continue
            key = ('object', alert['id'])
            if key in seen:
                continue
            seen.add(key)
            building = next((b for b in state.get('buildings', []) if b['id'] == alert['id']), {})
            rows.append(dict(game_id=game_id, seconds=alert['cycle'] * CYCLE_SECONDS,
                             not_before_seconds=None, timing='exact_event', kind='building', item=alert['item'],
                             name=building.get('name', names.get(alert['item'])), count=1, producer=None,
                             object_id=alert['id'], site=building.get('at'), ordered_item=None, upgrade_level=None,
                             evidence='alert.build_finished', source_path=str(path), source_line=line))
        if previous is not None:
            if 'tech_level' in previous and state.get('tech_level', previous['tech_level']) > previous['tech_level']:
                for level in range(previous['tech_level'] + 1, state['tech_level'] + 1):
                    rows.append(dict(game_id=game_id, seconds=state['seconds'], not_before_seconds=previous['seconds'],
                                     timing='observation_interval', kind='upgrade', item=None, name='Global tech',
                                     count=1, producer=None, object_id=None, site=None, ordered_item=None,
                                     upgrade_level=level, evidence='tech_level', source_path=str(path), source_line=line))
            old_builders = {b['id']: b for b in previous.get('builders', [])}
            for builder in state.get('builders', []):
                old = old_builders.get(builder['id'], {})
                if 'upgrade' in old and builder.get('upgrade', old['upgrade']) > old['upgrade']:
                    for level in range(old['upgrade'] + 1, builder['upgrade'] + 1):
                        key = ('upgrade', builder['id'], level)
                        if key in seen:
                            continue
                        seen.add(key)
                        rows.append(dict(game_id=game_id, seconds=state['seconds'], not_before_seconds=previous['seconds'],
                                         timing='observation_interval', kind='upgrade', item=builder['item'], name=builder.get('name'),
                                         count=1, producer=builder['id'], object_id=builder['id'], site=builder.get('at'),
                                         ordered_item=None, upgrade_level=level, evidence='builder.upgrade', source_path=str(path), source_line=line))
            if not have_events:
                old_types = previous.get('unit_stats', {}).get('types', {})
                for item, row in state.get('unit_stats', {}).get('types', {}).items():
                    delta = row['built'] - old_types.get(item, {}).get('built', 0)
                    if delta > 0:
                        rows.append(dict(game_id=game_id, seconds=state['seconds'], not_before_seconds=previous['seconds'],
                                         timing='observation_interval', kind='unit', item=int(item), name=row.get('name'), count=delta,
                                         producer=None, object_id=None, site=None, ordered_item=None, upgrade_level=None,
                                         evidence='unit_stats.built', source_path=str(path), source_line=line))
        previous = state
    rows.sort(key=lambda r: (r['seconds'], r['kind'], r['object_id'] or -1, r['item'] or -1))
    for sequence, row in enumerate(rows):
        row.update(sequence=sequence, completion_id=f'{game_id}:{sequence}')
    return rows


def link_completions(orders, builds, blocked_producers=()):
    """Conservative FIFO linking only when native producer/item or placement proves it."""
    pending, group_owners = [], {}
    blocked = set(blocked_producers)
    actions = [(o['seconds'], 1, i, o) for i, o in enumerate(orders) if o['seconds'] is not None]
    # A completion at t caused the wake at t: it precedes orders submitted at that time.
    actions += [(b['seconds'], 0, i, b) for i, b in enumerate(builds)]
    for _, kind, _, row in sorted(actions, key=lambda a: a[:3]):
        if kind == 1:
            if not row['accepted']:
                continue
            if row['operation'] in ('cancel', 'repeat', 'move_plan', 'reorder_plans'):
                # Queue edits/repeat can invalidate FIFO attribution. Do not guess survivors.
                blocked.add(row['producer'])
                pending = [o for o in pending if o['producer'] != row['producer']]
            elif row['operation'] in ('plan', 'build', 'place', 'queue', 'upgrade', 'research') and row['producer'] not in blocked:
                pending.append(row)
            continue
        if row['timing'] != 'exact_event' and row['kind'] != 'upgrade':
            continue
        group = (row['seconds'], row['producer'], row['ordered_item'])
        if row['kind'] == 'unit' and group in group_owners:
            group_owners[group]['completion_ids'].append(row['completion_id'])
            continue
        candidates = []
        for order in pending:
            if row['kind'] == 'building':
                matches = order['operation'] in ('plan', 'build', 'place') and order['item'] == row['item'] and order['site'] is not None and order['site'] == row['site']
            elif row['kind'] == 'upgrade':
                matches = (order['operation'] == 'research' if row['evidence'] == 'tech_level'
                           else order['operation'] == 'upgrade' and order['producer'] == row['producer'])
            else:
                matches = order['operation'] == 'queue' and order['producer'] == row['producer'] and order['item'] == row['ordered_item']
            if matches:
                candidates.append(order)
        if not candidates or (row['kind'] != 'unit' and len(candidates) != 1):
            continue
        order = candidates[0]
        order['completion_ids'].append(row['completion_id'])
        if row['kind'] == 'unit':
            group_owners[group] = order
        groups = order.setdefault('_groups', set())
        groups.add(group)
        if not order['repeat'] and len(groups) >= order['count']:
            order.update(completed=True, completed_seconds=row['seconds'])
            pending.remove(order)
        order['completion_reason'] = ('native producer/item FIFO or unique placement match' if row['timing'] == 'exact_event'
                                      else 'upgrade observed within interval; see build_order timing bounds')
    for order in orders:
        order.pop('_groups', None)


def parse_game(folder, aliases=(), pilot_proofs=()):
    issues = []
    score = read_json(folder / 'score.json', issues) or {}
    abort = read_json(folder / 'abort-summary.json', issues) or {}
    command = flags(read_json(folder / 'trial-command.json', issues))
    provenance = read_json(folder / 'trial-provenance.json', issues) or {}
    run = dict(command)
    run.update(score.get('run', {}))
    failure = score.get('failure') or read_json(folder / 'failure.json', issues) or (abort if abort else None)
    if failure:
        failure = dict(recorded=failure, provider_errors=provider_errors(folder, issues))
    native_path = trace_path(folder)
    native = list(jsonl(native_path, issues))
    observations, batches = [], []
    latest, pending = None, None
    for line, row in native:
        kind, data = row.get('kind'), row.get('data')
        if kind in ('state', 'observed', 'end'):
            if not isinstance(data, dict) or data.get('schema') != 1 or not all(k in data for k in ('seconds', 'turn_id', 'game_id', 'economy')):
                issue(issues, native_path, 'unsupported native state: require schema=1 and seconds/turn_id/game_id/economy', line)
                continue
            latest = data
            observations.append((data, native_path, line))
        elif kind == 'orders':
            if not isinstance(data, dict) or not isinstance(data.get('orders'), list):
                issue(issues, native_path, 'unsupported native orders envelope', line)
                continue
            pending = dict(turn_id=row.get('turn_id'), seconds=latest['seconds'] if latest else None,
                           orders=data['orders'], results=[], source_line=line)
            batches.append(pending)
        elif kind == 'results':
            if pending is None or not isinstance(data, dict) or not isinstance(data.get('results'), list):
                issue(issues, native_path, 'orphan or unsupported native results envelope', line)
            else:
                pending['results'] = data['results']
                pending = None
        elif kind not in ('disconnect', 'rejected_request'):
            issue(issues, native_path, f'unknown native envelope kind: {kind}', line)
    if not observations:
        issue(issues, folder, 'no parseable native states')
        return None, [], [], [], issues
    initial = observations[0][0]
    game_id = score.get('game_id', initial['game_id'])
    final = dict(observations[-1][0])
    final.update(score)
    if abort:
        final.update(outcome=abort.get('outcome'), execution_status='failed')
    # Verified replays enrich native receipts only; they are not extra training games/decisions.
    source_paths = [str(folder)]
    for alias in aliases:
        source_paths.append(str(alias))
        replay_states = []
        alias_native = trace_path(alias)
        for line, row in jsonl(alias_native, issues):
            data = row.get('data', {})
            if row.get('kind') in ('state', 'observed', 'end') and data.get('schema') == 1 and 'seconds' in data:
                replay_states.append((data, alias_native, line))
        if replay_states and any('management' in s for s, _, _ in replay_states) and not any('management' in s for s, _, _ in observations):
            observations = replay_states
    # At a given turn/time the first state is the pre-order observation, not the post-order observed receipt.
    by_turn = {}
    timeline = {}
    for state, path, line in observations:
        by_turn.setdefault(state['turn_id'], state)
        # send_orders resets the native rate baseline before a same-time observed receipt.
        # Preserve the advance's first state, not that post-order zero-duration rate.
        timeline.setdefault(state['seconds'], state)
    states = [timeline[t] for t in sorted(timeline)]
    if states[-1]['seconds'] < final['seconds']:
        states.append(final)
    builds = completions(observations, game_id, issues)
    decisions, by_decision_turn = [], {}
    recorded_calls = 0
    control = (run.get('preset') == 'none' or run.get('engine') == 'control'
               or initial.get('partner', {}).get('preset') == 'none')
    for line, raw in jsonl(folder / 'model-turns.jsonl', issues):
        if raw.get('engine') == 'control' or control:
            continue
        if not all(k in raw for k in ('turn_id', 'orders', 'results')) or not isinstance(raw['orders'], list):
            issue(issues, folder / 'model-turns.jsonl', 'unsupported decision: require turn_id/orders/results and native time or cycle', line, game_id)
            continue
        if raw['turn_id'] in by_decision_turn:
            issue(issues, folder / 'model-turns.jsonl', 'duplicate decision turn_id', line, game_id)
            continue
        state = by_turn.get(raw['turn_id'])
        if 'seconds' not in raw and 'cycle' in raw and state is not None and raw['cycle'] == state.get('cycle'):
            # Original model-turn schema recorded cycles only. Join to the exact native state.
            raw = dict(raw, seconds=state['seconds'])
        if 'seconds' not in raw:
            issue(issues, folder / 'model-turns.jsonl', 'decision has no native-matched seconds/cycle', line, game_id)
            continue
        if state is None or state['seconds'] != raw['seconds']:
            issue(issues, folder / 'model-turns.jsonl', 'no exact pre-decision native state', line, game_id)
            summary = None
        else:
            summary = situation(state)
        decision = dict(decision_id=f"{game_id}:{raw['turn_id']}", game_id=game_id,
                        turn_id=raw['turn_id'], seconds=raw['seconds'], situation=summary,
                        management_report=raw.get('management_report'), orders=[], notes=raw.get('notes'), goals=raw.get('goals'),
                        model=raw.get('model', run.get('model')), reported_model=raw.get('reported_model'), tokens=raw.get('tokens'),
                        final_outcome=final.get('outcome'), labels=window_labels(states, raw['seconds'], summary or {}),
                        source_path=str(folder / 'model-turns.jsonl'), source_line=line)
        decisions.append(decision)
        recorded_calls += len(raw['attempts']) if 'attempts' in raw else 1
        by_decision_turn[raw['turn_id']] = decision
    orders = []
    current_decision = None
    for batch_index, batch in enumerate(batches):
        if batch['turn_id'] in by_decision_turn:
            current_decision = by_decision_turn[batch['turn_id']]['decision_id']
        if len(batch['orders']) != len(batch['results']):
            issue(issues, native_path, 'native order/result count mismatch', batch['source_line'], game_id)
        for index, raw in enumerate(batch['orders']):
            if not isinstance(raw, dict) or 'op' not in raw:
                issue(issues, native_path, 'unsupported order: require object with op', batch['source_line'], game_id)
                continue
            result = batch['results'][index] if index < len(batch['results']) else {}
            accepted = result.get('ok')
            orders.append(dict(order_id=f'{game_id}:{batch_index}:{index}', game_id=game_id, decision_id=current_decision,
                               seconds=batch['seconds'], turn_id=batch['turn_id'], operation=raw['op'], producer=raw.get('builder'),
                               origin='decision_batch' if batch['turn_id'] in by_decision_turn else 'standing_batch' if current_decision else 'native',
                               item=raw.get('item'), count=raw.get('count', 1), site=raw.get('at'), repeat=raw.get('repeat', False),
                               accepted=accepted, reason=result.get('reason'), receipt=result, completed=False if accepted is False else None,
                               completion_ids=[], completed_seconds=None,
                               completion_reason='rejected' if accepted is False else 'no attributable completion evidence',
                               source_path=str(native_path), source_line=batch['source_line']))
    link_completions(orders, builds, [b['id'] for b in initial.get('builders', []) if b.get('queue')])
    linked = defaultdict(list)
    for order in orders:
        if order['decision_id']:
            linked[order['decision_id']].append(order)
    for decision in decisions:
        decision['orders'] = linked[decision['decision_id']]
    economy, card = final.get('economy', {}), final.get('scorecard', {})
    metrics = situation(final)
    events = final.get('management', {}).get('events')
    if events is None and 'management' in states[-1]:
        events = states[-1]['management']['events']
        metrics = situation(states[-1])
    map_name = run.get('map', run.get('skirmish_map'))
    mode = run.get('mode')
    if not mode and isinstance(map_name, str):
        mode = 'campaign' if map_name.startswith('campaign-balance/') else 'skirmish'
    learning = run.get('learning')
    if learning is None and any(k in run for k in ('recall_enabled', 'recall_command', 'lesson_command')):
        learning = bool(run.get('recall_enabled') or run.get('recall_command') or run.get('lesson_command'))
    reasons = validity(folder, final, run, failure, issues)
    matching_proofs = [path for identity, path in pilot_proofs if identity == game_id]
    if matching_proofs:
        reasons = sorted(set(reasons + ['pilot']))
        source_paths.extend(str(p) for p in matching_proofs)
    calls = card.get('agent_calls')
    if calls is None and (folder / 'model-turns.jsonl').exists():
        if control:
            calls = 0
        elif not failure:
            calls = recorded_calls
        else:
            failed_calls = max(len(failure['recorded'].get('attempts', [])),
                               sum(p.suffix == '.json' for p in failure_files(folder)))
            if failed_calls:
                calls = recorded_calls + failed_calls
    game = dict(game_id=game_id, date=datetime.fromtimestamp(native_path.stat().st_mtime, timezone.utc).date().isoformat(),
                map=map_name, mode=mode, seed=run.get('seed'), house=final.get('house'),
                enemy_difficulty=run.get('enemy_difficulty'), partner_difficulty=run.get('partner_difficulty'),
                model='QuantBot' if control else run.get('model'), reported_model=run.get('reported_model'),
                harness='control' if control else run.get('engine'), effort=run.get('effort'), strategy=run.get('strategy'),
                management_report=run.get('management_report'), learning=learning,
                source_sha=provenance.get('probe_source_sha', abort.get('probe_source_sha', run.get('build_sha'))),
                build_sha=run.get('build_sha'), planner_source_sha=provenance.get('planner_source_sha'),
                loop_sha256=run.get('loop_sha256', provenance.get('files_sha256', {}).get('scenarios/harness/agent-seat-loop.py')),
                fog=run.get('fog', final.get('fog')), outcome=final.get('outcome'), game_seconds=final.get('seconds'),
                win_seconds=final['seconds'] if final.get('outcome') == 'won' else None,
                final_income_per_minute=income_rate(economy), refineries=economy.get('refineries'), harvesters=economy.get('harvesters'),
                army_built=sum(e['event'] == 'produced' and not e['structure'] and e['military'] for e in events) if events is not None else None,
                army_lost=sum(e['event'] == 'lost' and not e['structure'] and e['military'] for e in events) if events is not None else None,
                army_value_built=economy.get('army_value_built'), army_value_lost=economy.get('army_value_lost'),
                value_killed=metrics['value_killed'], value_lost=metrics['value_lost'], calls=calls, tokens=card.get('tokens'),
                valid=not reasons, invalid_reasons=reasons, capabilities=dict(native_schema=initial.get('schema'),
                    management=events is not None, unit_stats='unit_stats' in final), source_paths=source_paths, run_settings=run)
    for row in issues:
        row['game_id'] = game_id
    return game, decisions, orders, builds, issues


SOURCE_NAMES = ('model-turns.jsonl', 'score.json', 'abort-summary.json', 'failure.json',
                'trial-command.json', 'trial-provenance.json', 'replay-proof.json', 'reference-proof.json')


def fingerprint(folder):
    files = [trace_path(folder)] + [folder / name for name in SOURCE_NAMES] + failure_files(folder)
    rows = []
    for path in files:
        try:
            info = path.stat()
        except FileNotFoundError:
            continue
        rows.append((path.name, info.st_size, info.st_mtime_ns))
    return rows


def export(db, output):
    summary = dict(games=0, decisions=0, orders=0, build_order=0, unparsed=0, flagged=0,
                   invalid_reasons={}, by_mode={}, by_difficulty={}, by_model={}, by_outcome={})
    counters = {key: Counter() for key in ('invalid_reasons', 'by_mode', 'by_difficulty', 'by_model', 'by_outcome')}
    for table in TABLES:
        json_path, csv_path = output / f'{table}.jsonl.tmp', output / f'{table}.csv.tmp'
        with json_path.open('w') as jf, csv_path.open('w', newline='') as cf:
            writer = csv.DictWriter(cf, fieldnames=list(COLUMNS[table]))
            writer.writeheader()
            for (payload,) in db.execute(f'SELECT payload FROM {table} ORDER BY rowid'):
                row = json.loads(payload)
                jf.write(dumps(row) + '\n')
                writer.writerow({k: dumps(v) if isinstance(v, (dict, list, bool)) else v for k, v in row.items()})
                summary[table] += 1
                if table == 'games':
                    summary['flagged'] += not row['valid']
                    counters['invalid_reasons'].update(row['invalid_reasons'])
                    for key, field in (('by_mode', 'mode'), ('by_difficulty', 'enemy_difficulty'), ('by_model', 'model'), ('by_outcome', 'outcome')):
                        counters[key][str(row[field]) if row[field] is not None else 'unknown'] += 1
        json_path.replace(output / f'{table}.jsonl')
        csv_path.replace(output / f'{table}.csv')
    summary.update({key: dict(value) for key, value in counters.items()})
    summary['unparsed_reasons'] = dict(Counter(json.loads(row[0])['reason'] for row in db.execute('SELECT payload FROM unparsed')))
    summary['generated_at'] = datetime.now(timezone.utc).isoformat()
    (output / 'summary.json.tmp').write_text(json.dumps(summary, indent=2) + '\n')
    (output / 'summary.json.tmp').replace(output / 'summary.json')
    text = '''# Agent-seat training/research dataset

Run `python3 scenarios/harness/agent-seat-dataset.py ROOT [ROOT ...] --output DATASET`.
No model calls, game changes or third-party dependencies. SQLite is the authoritative,
transactional incremental index; JSONL and CSV are regenerated snapshots, never raw turn logs.
All writers take the same advisory lock. Games upsert by native game_id; unchanged sources
are not reparsed, changed games replace their dependent rows atomically. Missing/deleted
sources do not delete history. Overlapping roots are deduplicated. Verified digest-equal
replays enrich their originals and never create extra training examples. Unverified replays
remain separate flagged sources. Exports are atomically replaced per file; after interruption
rerun before consuming the tables together. Source file changes during parsing are deferred
and reported, never committed as a torn game. Do not run during deletion of source folders.

CSV nested values are JSON strings. Blank scalar cells can mean null or an empty string;
use JSONL when that distinction matters. JSONL preserves types.
Join decisions/orders/build_order to games on game_id. `orders` includes automatic standing
orders; the model proposed those through its standing plan, not necessarily this decision's
explicit JSON. Failed model invocations without a valid decision stay in game/failure receipts,
not fabricated decision rows. Counts in summary.orders include all native submitted orders.

## Schema differences and training caveats

Native schema 1 has multiple capability generations: older logs have cumulative unit_stats
but no management.events/combat_types; newer logs have exact owned-object production events.
Legacy unit completions and producer upgrades are observation intervals, not invented exact
timestamps. Building placement events are exact. Free refinery harvesters and delivery
Carryalls are not production. Initial armies/buildings are not completions. Squad objects
can be several units per one queue order. Producer upgrade-level and global tech-level
increases are recorded as upgrades with observation bounds; initial tech is not a completion.
Accepted != completed: only native producer/item FIFO or unique placement links a completion.
Legacy aggregate completions, pre-existing queues, cancelled and unfinished orders often
remain unknown. Completion timing bounds must be respected, particularly for upgrades.
Missing combat accounting/report text/config fields stay null. Unsupported/malformed rows
are retained in unparsed; affected games are flagged. Older runs did not record defaults,
so absent settings are not silently filled from today's harness. Date is a file-mtime proxy.
The original model-turn schema recorded only cycle, not seconds: time is joined only when
that cycle exactly matches its native turn. Provider error receipts identify rate-limit
aborts; explicitly identified pilot proof game IDs are flagged even without pilot in the path.

Labels use the last native observation at or BEFORE t+60/180/300, recording its actual time;
there is no interpolation or future look-ahead. Windows extending beyond the final observation
are right-censored, with null deltas even after a win; do not treat them as zero. Income delta
is delivered spice plus city tax, not credits (which also reflect spending). Income-rate delta
uses the native trailing rate. Missing old combat values yield null deltas. Final outcomes and
labels are targets: exclude them and post-decision notes/goals from input-only feature sets.
Report/notes/goals may contain model mistakes or sensitive prompt content; curate before use.
These are on-policy observational outcomes, not causal rewards, expert demonstrations, or
counterfactual evaluations. QuantBot controls the fighting, not the LLM.

Most evidence uses fog OFF (privileged information), one campaign map family and a narrow
random-skirmish map family; additional map fixtures are smoke-only. Models are stochastic;
seed does not fix model output. Repetitions and matched controls share maps/seeds: split by
map/seed/config/run family, never random decisions, to avoid train/test leakage. Outcomes
include time limits (not wins), aborted/rate-limited/pilot/smoke games retained but flagged.
Valid does not mean successful, optimal or representative. Provider token receipts can be
missing and source/probe/planner SHAs can differ. Source paths are required for full prompts,
legal action choices, precise cancellation/queue context and audits; logs are not copied here.
Needed before training: explicit task/reward definition, human quality filtering, permission
and provenance review, balanced independent map/seed/model coverage, complete prompt/action
schema snapshots, and native exact global-research/legacy production receipts if required.

## Columns
'''
    for table, columns in COLUMNS.items():
        text += f'\n### {table}\n\n'
        text += '\n'.join(f'- `{key}`: {description}' for key, description in columns.items()) + '\n'
    (output / 'README.md.tmp').write_text(text)
    (output / 'README.md.tmp').replace(output / 'README.md')
    return summary


def build_dataset(roots, output=DEFAULT_OUTPUT):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    with (output / '.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        with sqlite3.connect(output / 'dataset.sqlite3') as db:
            db.execute('CREATE TABLE IF NOT EXISTS metadata (key TEXT PRIMARY KEY, value TEXT)')
            version = db.execute("SELECT value FROM metadata WHERE key='version'").fetchone()
            if version and int(version[0]) != VERSION:
                raise ValueError('unsupported dataset version; choose a new output directory')
            db.execute('INSERT OR REPLACE INTO metadata VALUES (?,?)', ('version', str(VERSION)))
            for table in TABLES:
                db.execute(f'CREATE TABLE IF NOT EXISTS {table} (id TEXT PRIMARY KEY, game_id TEXT, payload TEXT NOT NULL)')
            db.execute('CREATE TABLE IF NOT EXISTS sources (path TEXT PRIMARY KEY, fingerprint TEXT, game_id TEXT)')
            folders = set()
            for root in roots:
                root = Path(root).resolve()
                if not root.exists():
                    raise ValueError(f'results root does not exist: {root}')
                for name in ('turns.jsonl', 'turns.jsonl.gz', 'score.json', 'model-turns.jsonl'):
                    folders.update(p.parent for p in root.rglob(name))
            aliases, alias_folders = defaultdict(list), set()
            discovery_issues = []
            pilot_proofs = []
            for root in roots:
                for path in Path(root).resolve().rglob('*pilot*.json'):
                    proof = read_json(path, discovery_issues)
                    if isinstance(proof, dict):
                        identity = proof.get('requested_game_id', proof.get('game_id'))
                        if identity:
                            pilot_proofs.append((identity, path))
            for folder in sorted(folders):
                proof = read_json(folder / 'replay-proof.json', discovery_issues)
                if proof and proof.get('all_native_digests_equal') is True and proof.get('original'):
                    original = Path(proof['original']).resolve()
                    if original in folders:
                        aliases[original].append(folder)
                        alias_folders.add(folder)
                reference = read_json(folder / 'reference-proof.json', discovery_issues)
                if reference and reference.get('digest_equal') is True and reference.get('original_game_id'):
                    # This old control observer has no original path; resolve identity explicitly.
                    for candidate in sorted(folders - {folder}):
                        score_path = candidate / 'score.json'
                        if score_path.exists():
                            score = read_json(score_path, discovery_issues)
                            if score and score.get('game_id') == reference['original_game_id']:
                                aliases[candidate].append(folder)
                                alias_folders.add(folder)
                                break
            for folder in sorted(folders - alias_folders):
                sources = [folder] + aliases[folder]
                before = [(str(p), fingerprint(p)) for p in sources]
                signature = hashlib.sha256(dumps([IMPORTER_SHA, before, [(identity, str(path), path.stat().st_mtime_ns)
                                                                       for identity, path in pilot_proofs]]).encode()).hexdigest()
                old = db.execute('SELECT fingerprint,game_id FROM sources WHERE path=?', (str(folder),)).fetchone()
                if old and old[0] == signature:
                    continue
                try:
                    game, decisions, orders, builds, issues = parse_game(folder, aliases[folder], pilot_proofs)
                except (KeyError, TypeError, ValueError, IndexError) as error:
                    game, decisions, orders, builds = None, [], [], []
                    issues = [dict(source_path=str(folder), source_line=None, reason=f'unsupported game schema: {type(error).__name__}: {error}', game_id=None)]
                after = [(str(p), fingerprint(p)) for p in sources]
                if before != after:
                    discovery_issues.append(dict(source_path=str(folder), source_line=None, reason='source changed during import; deferred until next run', game_id=None))
                    continue
                game_id = game['game_id'] if game else None
                with db:
                    old_id = old[1] if old else None
                    replaced_ids = {old_id, game_id}
                    for alias in aliases[folder]:
                        previous_alias = db.execute('SELECT game_id FROM sources WHERE path=?', (str(alias),)).fetchone()
                        if previous_alias:
                            replaced_ids.add(previous_alias[0])
                            db.execute('DELETE FROM sources WHERE path=?', (str(alias),))
                    for identity in filter(None, replaced_ids):
                        for table in TABLES:
                            db.execute(f'DELETE FROM {table} WHERE game_id=?', (identity,))
                    # File-level failures have stable source-prefixed IDs and are replaced on retry.
                    prefix = str(folder) + ':'
                    db.execute('DELETE FROM unparsed WHERE substr(id,1,?)=?', (len(prefix), prefix))
                    for table, rows, key in (('games', [game] if game else [], 'game_id'), ('decisions', decisions, 'decision_id'),
                                             ('orders', orders, 'order_id'), ('build_order', builds, 'completion_id')):
                        db.executemany(f'INSERT INTO {table} VALUES (?,?,?)', [(r[key], game_id, dumps(r)) for r in rows])
                    db.executemany('INSERT OR REPLACE INTO unparsed VALUES (?,?,?)',
                                   [(f'{folder}:{i}', game_id, dumps(r)) for i, r in enumerate(issues)])
                    db.execute('INSERT OR REPLACE INTO sources VALUES (?,?,?)', (str(folder), signature, game_id))
            with db:
                db.execute("DELETE FROM unparsed WHERE id LIKE 'discovery:%'")
                db.executemany('INSERT INTO unparsed VALUES (?,?,?)', [(f'discovery:{i}', None, dumps(r)) for i, r in enumerate(discovery_issues)])
            return export(db, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('roots', nargs='+', type=Path)
    parser.add_argument('--output', type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()
    try:
        print(json.dumps(build_dataset(args.roots, args.output), indent=2))
    except (OSError, ValueError, sqlite3.Error) as error:
        print(f'dataset: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
