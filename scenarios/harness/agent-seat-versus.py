#!/usr/bin/env python3
"""Two isolated builders share one native match and one fair decision clock."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
from contextlib import ExitStack, contextmanager
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import signal
import subprocess
import sys
import uuid

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
# This is a private module instance: the decoder change cannot affect the ordinary loop.
_spec = importlib.util.spec_from_file_location('_agent_seat_versus_loop', HERE / 'agent-seat-loop.py')
loop = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(loop)

HARNESS_DEFAULTS = dict(strategy='standing', wake_policy='all', planning_guidance='tuned',
                        observation_detail=6, management_report=True, effort='low', plan_refresh_turns=5)
TIMING_KEYS = ('seconds', 'min_decision_seconds', 'min_decision_wall_seconds')
TOKEN_KEYS = ('input', 'output', 'cache_read', 'cache_write', 'total')
ERRORS = (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired)


def canonical_hash(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(',', ':'), allow_nan=False).encode()).hexdigest()


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, allow_nan=False) + '\n')


def jsonl(stream, value):
    stream.write(json.dumps(value, separators=(',', ':'), allow_nan=False) + '\n')
    stream.flush()


def _usage(envelope):
    usage = envelope.get('usage')
    if not isinstance(usage, dict):
        usage = None
    cost = envelope.get('total_cost_usd')
    if type(cost) in (int, float) and math.isfinite(cost) and cost >= 0:
        usage = dict(usage or {}, cost_usd=cost)
    return usage


def _decision(value, usage, model):
    if isinstance(value, str):
        value = loop.parse_decision(value, usage, model)
    if not isinstance(value, dict):
        raise loop.DecisionFormatError('Agent decision must be a JSON object', usage, model)
    orders = value.get('orders')
    if not isinstance(orders, list) or len(orders) > 64:
        raise loop.DecisionFormatError('orders must be an array of at most 64 orders', usage, model)
    for order in orders:
        if not isinstance(order, dict) or not isinstance(order.get('op'), str) or not order['op']:
            raise loop.DecisionFormatError('Each order needs a nonempty op', usage, model)
        if type(order.get('builder', order.get('unit'))) is not int:
            raise loop.DecisionFormatError('Each order needs a numeric builder or unit', usage, model)
    return value, usage, model


def provider_failure(message, usage=None, model=None):
    error = RuntimeError(message)
    error.usage, error.model = usage, model
    return error


def decode_reply(raw, engine):
    """Only a successful completion can establish model fault, not a failed provider."""
    if engine == 'command':
        try:
            envelope = json.loads(raw)
        except json.JSONDecodeError:
            # A custom command exited successfully; stdout is its chosen decision.
            return _decision(raw, None, None)
        if isinstance(envelope, dict):
            usage, model = _usage(envelope), envelope.get('model')
            if envelope.get('is_error') or envelope.get('error'):
                raise provider_failure('Command reported a provider error: ' + str(envelope.get('error') or envelope.get('result')), usage, model)
            if 'decision' in envelope:
                return _decision(envelope['decision'], usage, model)
            if 'result' in envelope and 'game_id' not in envelope:
                return _decision(envelope['result'], usage, model)
            return _decision(envelope, usage, model)
        return _decision(envelope, None, None)
    if engine == 'claude':
        try:
            envelope = json.loads(raw)
        except json.JSONDecodeError as error:
            raise RuntimeError('Malformed Claude provider envelope') from error
        if not isinstance(envelope, dict) or 'result' not in envelope:
            raise RuntimeError('Claude omitted its completion envelope')
        if envelope.get('is_error'):
            raise provider_failure('Claude Code reported an error: ' + str(envelope['result']), _usage(envelope), envelope.get('model'))
        used = envelope.get('modelUsage') or {}
        model = envelope.get('model') or max(used, key=lambda name: used[name].get('costUSD') or 0, default=None)
        return _decision(envelope['result'], _usage(envelope), model)
    if engine == 'antigravity':
        try:
            envelope = json.loads(raw)
        except json.JSONDecodeError as error:
            raise RuntimeError('Malformed Antigravity provider envelope') from error
        if not isinstance(envelope, dict) or ('response' not in envelope and 'error' not in envelope):
            raise RuntimeError('Antigravity omitted its completion envelope')
        if envelope.get('status') not in (None, 'SUCCESS') or envelope.get('error'):
            raise provider_failure('Antigravity reported an error: ' + str(envelope.get('error') or envelope.get('status')),
                                   _usage(envelope), envelope.get('model'))
        return _decision(envelope.get('response'), _usage(envelope), envelope.get('model'))
    response, usage, model, provider_error = None, None, None, None
    completed = False
    for line in raw.splitlines():
        if not line.strip():
            continue
        try:
            event = json.loads(line)
        except json.JSONDecodeError as error:
            raise RuntimeError('Malformed provider event stream') from error
        if not isinstance(event, dict):
            raise RuntimeError('Invalid provider event envelope')
        if engine == 'codex':
            if event.get('type') in ('turn.failed', 'error'):
                raise provider_failure('Codex reported an error: ' + json.dumps(event), _usage(event), event.get('model'))
            if event.get('type') == 'item.completed' and event.get('item', {}).get('type') == 'agent_message':
                if 'text' not in event['item']:
                    raise RuntimeError('Codex omitted its assistant text envelope')
                response = event['item']['text']
            if event.get('type') == 'turn.completed':
                completed, usage = True, _usage(event)
                model = event.get('model') or model
        else:
            message = event.get('message', {})
            if not isinstance(message, dict):
                raise RuntimeError('Invalid provider message envelope')
            if event.get('type') != 'message_end' or message.get('role') != 'assistant':
                continue
            if message.get('stopReason') in ('error', 'aborted'):
                provider_error = message.get('errorMessage') or message['stopReason']
                usage, model = _usage(message), message.get('model')
                continue  # The subscription client may recover its own transient error.
            content = message.get('content')
            if not isinstance(content, list) or any(not isinstance(part, dict) for part in content):
                raise RuntimeError('Invalid assistant completion envelope')
            texts = [part.get('text') for part in content if part.get('type') == 'text']
            if any(not isinstance(text, str) for text in texts):
                raise loop.DecisionFormatError('Assistant completion text is not a string', _usage(message), message.get('model'))
            completed, response = True, ''.join(texts)
            usage, model = _usage(message), message.get('model')
    if not completed:
        raise provider_failure('Provider did not complete a decision: ' + str(provider_error or 'missing completion envelope'), usage, model)
    if response is None:
        raise RuntimeError('Provider omitted its assistant completion')
    return _decision(response, usage, model)


loop.decode_reply = decode_reply


def known_token_counts(usage):
    """Use the shared provider accounting, but do not turn absent fields into zero."""
    if not isinstance(usage, dict):
        return {}
    try:
        counts = loop.token_counts(usage)
    except (KeyError, TypeError):
        counts = None
    counts = counts or {}
    if 'totalTokens' in usage:
        fields = dict(input='input', output='output', cache_read='cacheRead', cache_write='cacheWrite', total='totalTokens')
    elif 'total_tokens' in usage:
        fields = dict(input='input_tokens', output='output_tokens', cache_read='cache_read_tokens',
                      cache_write='cache_write_tokens', total='total_tokens')
    else:
        fields = dict(input='input_tokens', output='output_tokens', cache_read='cache_read_input_tokens',
                      cache_write='cache_creation_input_tokens')
        if 'cached_input_tokens' in usage:
            fields['cache_read'] = 'cached_input_tokens'
    result = {key: counts.get(key, usage[field]) for key, field in fields.items()
              if field in usage and type(counts.get(key, usage[field])) is int and counts.get(key, usage[field]) >= 0}
    if 'total_tokens' not in usage and 'totalTokens' not in usage and 'input' in result and 'output' in result:
        result['total'] = counts['total']
    return result


def receipt_cost(usage):
    if not isinstance(usage, dict):
        return None
    cost = usage.get('cost_usd')
    if cost is None and isinstance(usage.get('cost'), dict):
        cost = usage['cost'].get('total')
    return cost if type(cost) in (int, float) and math.isfinite(cost) and cost >= 0 else None


class Accounting:
    def __init__(self):
        self.calls = self.usage_calls = self.cost_calls = 0
        self.tokens, self.seen = Counter(), Counter()
        self.cost = 0.0

    def record(self, attempts):
        for attempt in attempts:
            self.calls += 1
            usage = attempt.get('tokens')
            counts = known_token_counts(usage)
            self.usage_calls += bool(counts)
            self.tokens.update(counts)
            self.seen.update(counts.keys())
            cost = receipt_cost(usage)
            if cost is not None:
                self.cost_calls += 1
                self.cost += cost

    def summary(self, billing, engine=None):
        tokens = {key: self.tokens[key] if self.seen[key] == self.calls else None for key in TOKEN_KEYS}
        known = {key: self.tokens[key] if self.seen[key] else None for key in TOKEN_KEYS}
        reported_cost = self.cost if self.cost_calls == self.calls else None
        cash = 0.0 if not self.calls or billing == 'subscription' else reported_cost
        status = 'no_calls' if not self.calls else 'reported' if reported_cost is not None else 'unknown'
        basis = ('no_calls' if not self.calls else 'unknown' if reported_cost is None else
                 'subscription_api_equivalent_estimate' if billing == 'subscription' else
                 'api_billed_estimate' if engine == 'minimax' else 'usage_receipt')
        return dict(calls=self.calls, token_usage=tokens, known_token_usage=known,
                    usage_reported_calls=self.usage_calls, usage_unknown_calls=self.calls - self.usage_calls,
                    cost_usd=reported_cost, cost_basis=basis, charge_type=billing, cash_cost_usd=cash,
                    cost=dict(usd=reported_cost, cash_usd=cash, currency='USD', status=status, basis=basis,
                        reported_usd=reported_cost, known_reported_usd=self.cost if self.cost_calls else None,
                        reported_calls=self.cost_calls, unknown_calls=self.calls - self.cost_calls))


def parse_harness(value):
    if value is None:
        return {}
    text = value if value.lstrip().startswith('{') else Path(value).read_text()
    result = json.loads(text)
    if not isinstance(result, dict):
        raise ValueError('Harness configuration must be a JSON object')
    return result


def validate_harness(config, args):
    unknown = config.keys() - HARNESS_DEFAULTS.keys() - set(TIMING_KEYS)
    if unknown:
        raise ValueError('Unknown harness settings: ' + ', '.join(sorted(unknown)))
    for key in TIMING_KEYS:
        if key in config and (type(config[key]) is bool or config[key] != getattr(args, key)):
            raise ValueError(key + ' is global and must be identical for both seats')
    harness = {key: config.get(key, getattr(args, key)) for key in HARNESS_DEFAULTS}
    choices = dict(strategy=('direct', 'deep', 'standing', 'deep-standing'), wake_policy=('all', 'idle'),
                   planning_guidance=('baseline', 'tuned'), effort=('auto', 'low', 'medium', 'high'))
    for key, allowed in choices.items():
        if harness[key] not in allowed:
            raise ValueError('Invalid harness ' + key)
    if type(harness['management_report']) is not bool:
        raise ValueError('management_report must be a boolean')
    if type(harness['observation_detail']) is not int or not 0 <= harness['observation_detail'] <= 6:
        raise ValueError('observation_detail must be an integer in 0..6')
    if type(harness['plan_refresh_turns']) is not int or harness['plan_refresh_turns'] <= 0:
        raise ValueError('plan_refresh_turns must be positive')
    return harness


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    loop.arguments(parser)
    # --summary reads existing scores and never needs a native game/output directory.
    next(action for action in parser._actions if action.dest == 'results').required = False
    parser.add_argument('--summary', type=Path, metavar='ROOT', help='Summarize versus score.json files, excluding voids')
    engines = ('omp', 'claude', 'codex', 'antigravity', 'minimax', 'command')
    parser.add_argument('--engine', choices=engines, default='omp')
    parser.add_argument('--model')
    parser.add_argument('--command', help='Deterministic/custom engine; own state JSON on stdin, own decision JSON on stdout')
    parser.add_argument('--opponent-engine', choices=engines, default='omp')
    parser.add_argument('--opponent-model')
    parser.add_argument('--opponent-command')
    parser.add_argument('--opponent-preset', choices=('builder', 'none'), default='builder')
    parser.add_argument('--harness', help='Primary JSON object or JSON file')
    parser.add_argument('--opponent-harness', help='Opponent JSON object or JSON file')
    parser.add_argument('--billing', choices=('subscription', 'usage'), help='Default: CLI subscriptions; usage receipts for MiniMax/custom commands')
    parser.add_argument('--opponent-billing', choices=('subscription', 'usage'))
    parser.add_argument('--minimax-budget', type=Path, help='One shared MiniMax usage ledger; not a spending cap')
    parser.add_argument('--difficulty', choices=('easy', 'medium', 'hard', 'brutal'), help='Set both QuantBot commanders together')
    parser.add_argument('--agent-timeout', type=int, default=120)
    parser.add_argument('--seconds', type=int, default=60)
    parser.add_argument('--min-decision-seconds', type=int, default=60)
    parser.add_argument('--min-decision-wall-seconds', type=float, default=5)
    parser.add_argument('--max-turns', type=int, default=1000)
    parser.add_argument('--build-sha', help='Pinned native build source identity, when known')
    parser.add_argument('--describe-match', action='store_true')
    for key in ('strategy', 'wake_policy', 'planning_guidance', 'effort'):
        options = dict(strategy=('direct', 'deep', 'standing', 'deep-standing'), wake_policy=('all', 'idle'),
                       planning_guidance=('baseline', 'tuned'), effort=('auto', 'low', 'medium', 'high'))
        parser.add_argument('--' + key.replace('_', '-'), choices=options[key], default=HARNESS_DEFAULTS[key])
    parser.add_argument('--observation-detail', type=int, choices=range(7), default=6)
    parser.add_argument('--management-report', action=argparse.BooleanOptionalAction, default=True)
    parser.add_argument('--plan-refresh-turns', type=int, default=5)
    parser.set_defaults(minutes=20, enemy_difficulty='hard')
    args = parser.parse_args(argv)
    if args.summary is not None:
        return args
    if args.results is None or not (args.skirmish or args.custom_map):
        parser.error('--results and either --skirmish or --custom-map are required')
    if args.difficulty:
        args.partner_difficulty = args.enemy_difficulty = args.difficulty
    if args.partner_difficulty != args.enemy_difficulty:
        parser.error('Both QuantBot commanders must have the same difficulty')
    if args.scenario_sides or args.enemy_style:
        parser.error('Versus owns its two-house roster and does not allow asymmetric enemy styles')
    if args.agent_timeout <= 0 or args.timeout <= 0 or args.max_turns <= 0 or args.minutes <= 0:
        parser.error('Timeouts, minutes and max-turns must be positive')
    if not 1 <= args.seconds <= 300 or not 0 <= args.min_decision_seconds <= args.seconds:
        parser.error('seconds must be 1..300 and min-decision-seconds must be 0..seconds')
    if not math.isfinite(args.min_decision_wall_seconds) or args.min_decision_wall_seconds < 0:
        parser.error('min-decision-wall-seconds must be finite and nonnegative')
    try:
        args.harness = validate_harness(parse_harness(args.harness), args)
        args.opponent_harness = validate_harness(parse_harness(args.opponent_harness), args)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    for prefix, preset in (('', args.preset), ('opponent_', args.opponent_preset)):
        engine, model, command = (getattr(args, prefix + key) for key in ('engine', 'model', 'command'))
        if preset != 'none' and engine == 'command' and not command:
            parser.error('--' + prefix.replace('_', '-') + 'engine command requires a command')
        if engine == 'omp' and not model and not command and preset != 'none':
            setattr(args, prefix + 'model', 'openai-codex/gpt-6.1-sol')
        if engine == 'minimax' and not command and preset != 'none':
            from agent_seat_minimax import PRICES
            if model not in PRICES or args.minimax_budget is None:
                parser.error('Active MiniMax seats require an approved model and --minimax-budget')
    return args


class Seat:
    def __init__(self, args, side, house, directory, stack):
        prefix = '' if side == 'primary' else 'opponent_'
        self.side, self.house, self.directory = side, house, directory
        self.start_slot = (0 if side == 'primary' else 1) ^ int(args.swap_starts)
        self.preset = args.preset if not prefix else args.opponent_preset
        self.harness = args.harness if not prefix else args.opponent_harness
        self.args = argparse.Namespace(**vars(args))
        for key in ('engine', 'model', 'command'):
            setattr(self.args, key, getattr(args, prefix + key))
        self.args.house = args.house if not prefix else ('atreides' if args.house == 'harkonnen' else 'harkonnen')
        vars(self.args).update(self.harness)
        self.engine = 'control' if self.preset == 'none' else 'command' if self.args.command else self.args.engine
        self.billing = getattr(args, prefix + 'billing') or ('subscription' if self.engine in ('omp', 'claude', 'codex', 'antigravity') else 'usage')
        self.model = self.args.model if self.preset != 'none' else None
        self.harness_hash = canonical_hash(self.harness)
        self.model_identity = dict(engine=self.engine, model=self.model)
        if self.args.command and self.preset != 'none':
            self.model_identity['command_sha256'] = hashlib.sha256(self.args.command.encode()).hexdigest()
        self.model_key = json.dumps(self.model_identity, sort_keys=True, separators=(',', ':'))
        self.identity = canonical_hash(dict(model=self.model_identity, harness=self.harness))
        self.notes, self.previous, self.goals = '', None, []
        self.standing = loop.StandingPlan() if self.preset != 'none' and 'standing' in self.harness['strategy'] else None
        self.cadence, self.accounting = loop.DecisionCadence(), Accounting()
        self.reporter = None
        self.turns = self.automatic_orders = self.rejected_orders = 0
        self.rejection_reasons, self.reported_models = Counter(), set()
        directory.mkdir(parents=True, exist_ok=True)
        self.log = stack.enter_context((directory / 'model-turns.jsonl').open('w'))
        self.report = stack.enter_context((directory / 'report.md').open('w'))
        self.save_notes(None)

    def initialize(self, state):
        self.reporter = loop.ManagementReport(state)
        self.save_notes(state['game_id'])

    def save_notes(self, game_id):
        write_json(self.directory / 'notes.json', dict(game_id=game_id, notes=self.notes, previous=self.previous))

    def prepare(self, state, round_number):
        self.args.standing_context = self.standing.context() if self.standing is not None else []
        self.args.current_report = self.reporter.render(state, self.notes, self.args.standing_context, self.goals)
        self.report.write(self.args.current_report + '\n')
        self.report.flush()
        self.args.plan_revision_due = round_number % self.harness['plan_refresh_turns'] == 0
        self.args.recent_rejections = self.cadence.context()

    def record_call(self, reply):
        attempts = reply['metadata'].get('attempts', [])
        self.accounting.record(attempts)
        self.reported_models.update(attempt['reported_model'] for attempt in attempts if attempt.get('reported_model'))
        self.turns += self.preset != 'none'

    def ordered(self, state, orders, results, automatic, *, decision):
        self.reporter.ordered(state, orders, results)
        self.cadence.record(orders, results, decision=decision)
        if self.standing is not None:
            self.standing.accept(automatic, results[len(orders) - len(automatic):] if automatic else [])
        self.automatic_orders += len(automatic)
        self.rejected_orders += sum(not result['ok'] for result in results)
        self.rejection_reasons.update(result['reason'] for result in results if not result['ok'])

    def score(self, initial, final):
        result = dict(side=self.side, house=self.house, start_slot=self.start_slot, preset=self.preset, identity=self.identity,
                      model_identity=self.model_identity, model_key=self.model_key, engine=self.engine, model=self.model,
                      reported_model_ids=sorted(self.reported_models), harness=self.harness, harness_sha256=self.harness_hash,
                      billing=self.billing, turns=self.turns, automatic_orders=self.automatic_orders,
                      rejected_orders=self.rejected_orders, rejection_reasons=dict(self.rejection_reasons),
                      repeat_rejected_orders=self.cadence.repeat_rejected_orders,
                      repeat_rejection_decisions=self.cadence.repeat_rejection_decisions,
                      suppressed_rejection_wakes=self.cadence.suppressed_rejection_wakes,
                      deferred_nonurgent_wakes=self.cadence.deferred_nonurgent_wakes,
                      initial_native_state=initial, final_native_state=final,
                      initial_digest=initial.get('digest') if initial else None,
                      final_digest=final.get('digest') if final else None,
                      artifacts=dict(model_turns=f'{self.side}/model-turns.jsonl', notes=f'{self.side}/notes.json', report=f'{self.side}/report.md'))
        result.update(self.accounting.summary(self.billing, self.engine))
        result['tokens'] = result['token_usage']
        return result


def checked_seats(state, seats):
    if not isinstance(state, dict) or state.get('schema') != 1 or state.get('mode') != 'versus' or not isinstance(state.get('game_id'), str):
        raise RuntimeError('Native did not return a schema-1 versus envelope')
    rows = state.get('seats')
    if not isinstance(rows, list) or len(rows) != 2 or any(not isinstance(row, dict) for row in rows):
        raise RuntimeError('Native versus envelope must contain both seats')
    by_house = {row.get('house'): row for row in rows}
    if set(by_house) != {seat.house for seat in seats}:
        raise RuntimeError('Native versus house roster changed')
    for seat in seats:
        row = by_house[seat.house]
        if row.get('game_id') != f'{state["game_id"]}-h{seat.house}' or any(
                row.get(key) != state.get(key) for key in ('turn_id', 'cycle', 'seconds')):
            raise RuntimeError('Native seat snapshots do not share the common cycle/turn')
    return by_house


def snapshot_receipt(state):
    return dict(game_id=state['game_id'], turn_id=state['turn_id'], cycle=state['cycle'], seconds=state['seconds'],
                digest=state.get('digest'), seats=[dict(house=row['house'], digest=row.get('digest')) for row in state['seats']])


def collect_round(seats, states, invoke_fn=None):
    """The barrier owns no transport: neither completion can apply or reveal an order."""
    invoke_fn = invoke_fn or loop.invoke
    replies = {}

    def call(seat):
        try:
            orders, metadata = invoke_fn(seat.args, states[seat.house], seat.directory, '', seat.notes,
                                         seat.previous, standing=seat.standing)
            reply = dict(orders=orders, metadata=metadata, error=None)
        except ERRORS as error:
            attempts = getattr(error, 'attempts', None)
            if not attempts:
                attempts = [dict(tokens=getattr(error, 'usage', None), reported_model=getattr(error, 'model', None), error=str(error))]
            reply = dict(orders=[], metadata=dict(attempts=attempts), error=error)
        # Completion owns its accounting even if SIGTERM interrupts admission of
        # the other seat. The executor still joins every started call.
        seat.record_call(reply)
        return reply

    active = [seat for seat in seats if seat.preset != 'none']
    for seat in seats:
        if seat.preset == 'none':
            replies[seat.house] = dict(orders=[], metadata=dict(attempts=[], notes='', goals=None), error=None)
    if active:
        cancelled = None
        with ThreadPoolExecutor(max_workers=len(active), thread_name_prefix='seat-builder') as pool:
            pending = {pool.submit(call, seat): seat.house for seat in active}
            try:
                for future in as_completed(pending):
                    replies[pending[future]] = future.result()
            except InterruptedError as error:
                cancelled = error
                # Calls already admitted are bounded by their provider timeout. Keep
                # their real receipts, but never apply an interrupted round.
                for future, house in pending.items():
                    replies[house] = future.result()
        if cancelled is not None:
            replies['_cancelled'] = cancelled
    return replies


def round_failure(seats, replies, state):
    failures = [dict(side=seat.side, house=seat.house, type=type(replies[seat.house]['error']).__name__,
                     reason=str(replies[seat.house]['error']),
                     kind='model_format' if isinstance(replies[seat.house]['error'], loop.DecisionFormatError) else 'provider_outage',
                     turn_id=state['turn_id'], seconds=state['seconds'], attempts=replies[seat.house]['metadata']['attempts'])
                for seat in seats if replies[seat.house]['error'] is not None]
    if not failures:
        return None
    outages = [failure for failure in failures if failure['kind'] == 'provider_outage']
    if outages:
        return dict(execution_status='void', outcome='void', winner_house=None, draw=False,
                    forfeit_reasons=[], void_reasons=outages, round_failures=failures)
    winner = next((seat.house for seat in seats if all(failure['house'] != seat.house for failure in failures)), None)
    return dict(execution_status='forfeit', outcome='double_forfeit' if len(failures) == 2 else 'forfeit',
                winner_house=winner, draw=winner is None, forfeit_reasons=failures, void_reasons=[], round_failures=failures)


def apply_paired(game, state, seats, orders, automatic, journal, *, decision):
    batches = [dict(house=seat.house, orders=orders[seat.house]) for seat in seats]
    receipt = game.send_orders(batches)
    rows = receipt.get('seats', [])
    results = {row['house']: row['results'] for row in rows}
    houses = {seat.house for seat in seats}
    if receipt.get('game_id') != state['game_id'] or receipt.get('turn_id') != state['turn_id'] or set(results) != houses:
        raise RuntimeError('Native paired receipt does not match this turn/roster')
    if len(receipt.get('application_order', [])) != 2 or set(receipt['application_order']) != houses:
        raise RuntimeError('Native paired receipt omitted its application order')
    if any(not isinstance(results[seat.house], list) or len(results[seat.house]) != len(orders[seat.house]) for seat in seats):
        raise RuntimeError('Native paired receipt has incomplete order results')
    jsonl(journal, dict(kind='decision_orders' if decision else 'automatic_orders', **snapshot_receipt(state),
                        request=dict(method='send_orders', seats=batches), receipt=receipt))
    states = checked_seats(state, seats)
    for seat in seats:
        seat.ordered(states[seat.house], orders[seat.house], results[seat.house], automatic[seat.house], decision=decision)
    return receipt, results


def with_alerts(state, alerts):
    return dict(state, seats=[dict(row, alerts=alerts[row['house']]) for row in state['seats']])


def advance_joint(game, state, seats, args, journal, *, observed=None):
    """Observe union alerts; execute only each side's explicit standing choices."""
    start = state['seconds']
    states = checked_seats(state, seats)
    known = {seat.house: {builder['id'] for builder in states[seat.house]['builders']} for seat in seats}
    alerts = {seat.house: [] for seat in seats}
    pending_idle = {seat.house: set() for seat in seats}
    active = [seat for seat in seats if seat.preset != 'none']
    segments, wake_pending = 0, False
    while not state['done']:
        elapsed = state['seconds'] - start
        target = args.min_decision_seconds if any(seat.harness['wake_policy'] == 'all' for seat in active) else args.seconds
        duration = 1 if wake_pending else max(1, math.ceil(target - elapsed)) if elapsed < target else args.seconds
        before = state
        state = game.advance(duration)
        states = checked_seats(state, seats)
        segments += 1
        if observed is not None:
            observed(state)
        jsonl(journal, dict(kind='advance', request=dict(method='advance', game_id=before['game_id'],
                            turn_id=before['turn_id'], seconds=duration), state=snapshot_receipt(state)))
        for seat in seats:
            alerts[seat.house].extend(states[seat.house]['alerts'])
        if state['done'] or wake_pending:
            return with_alerts(state, alerts), segments
        if state['seconds'] <= before['seconds']:
            raise RuntimeError('Native advance made no simulation progress')
        elapsed, wake = state['seconds'] - start, False
        for seat in active:
            own, cadence = states[seat.house], seat.cadence
            builders = {builder['id'] for builder in own['builders']}
            fresh = builders - known[seat.house]
            if seat.standing is not None and fresh:
                # A factory whose type already has a plan starts on it and needs no call.
                planned = seat.standing.adopt(own, fresh)
                known[seat.house] |= planned
                fresh -= planned
            urgent = any(alert['event'] in ('harvester_lost', 'refinery_lost') or
                         (alert['event'] == 'object_lost' and alert['id'] in known[seat.house]) for alert in own['alerts'])
            idle = {alert['id'] for alert in own['alerts'] if alert['event'] in ('builder_idle', 'placement_blocked') or
                    (alert['event'] == 'build_finished' and alert['id'] in builders)}
            # An unchanged idle/blocked echo is not evidence that a rejected order became legal.
            changed = {alert['id'] for alert in own['alerts'] if alert['event'] == 'build_finished'}
            cadence.blocked.difference_update(changed)
            suppressed = idle & cadence.blocked
            cadence.suppressed_rejection_wakes += len(suppressed)
            idle.difference_update(suppressed)
            pending_idle[seat.house].update(idle)
            timer = elapsed >= args.seconds
            due = (seat.harness['wake_policy'] == 'all' and elapsed >= args.min_decision_seconds) or (
                timer and bool(pending_idle[seat.house] or cadence.rejections))
            own_wake = urgent or bool(fresh) or due
            cadence.urgent = urgent
            if own_wake:
                cadence.reason = 'economic_or_producer_loss' if urgent else 'new_producer' if fresh else 'timer'
            elif own['alerts']:
                cadence.deferred_nonurgent_wakes += 1
            if timer:
                cadence.blocked.clear()
            wake |= own_wake
        if not active and elapsed >= args.seconds:
            wake = True
        automatic = {seat.house: seat.standing.ready(states[seat.house]) if seat.standing is not None else [] for seat in seats}
        if any(automatic.values()):
            _, results = apply_paired(game, state, seats, automatic, automatic, journal, decision=False)
            for seat in seats:
                batch = dict(turn_id=state['turn_id'], seconds=state['seconds'], orders=automatic[seat.house], results=results[seat.house])
                if seat.previous is not None:
                    seat.previous['automatic_batches'].append(batch)
                pending_idle[seat.house].difference_update(order['builder'] for order in automatic[seat.house])
                seat.save_notes(states[seat.house]['game_id'])
            wake_pending = wake
            # After an accepted batch a new native turn is needed, not a changed replay.
            state = game.get_state()
            checked_seats(state, seats)
            continue
        if wake:
            return with_alerts(state, alerts), segments
    return with_alerts(state, alerts), segments


def create_game(args):
    from agent_seat import VersusGame
    return VersusGame(args.build_dir, args.results, preset=args.preset, opponent_preset=args.opponent_preset,
                      seed=args.seed, minutes=args.minutes, mod=args.mod, level=args.level, fog=args.fog,
                      credit_floor=args.credit_floor, timeout=args.timeout,
                      extra_args=['--prebuilt-probe', str(args.prebuilt_probe)] if args.prebuilt_probe else (),
                      skirmish=args.skirmish, custom_map=args.custom_map, house=args.house,
                      partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
                      swap_starts=args.swap_starts, scenario_sides=None, enemy_style=None)


def model_turn(seat, state, reply, orders, results, status):
    error = reply['error']
    entry = dict(game_id=state['game_id'], turn_id=state['turn_id'], cycle=state['cycle'], seconds=state['seconds'],
                 digest=state.get('digest'), house=seat.house, side=seat.side, harness_revision=loop.HARNESS_REVISION,
                 orders=orders, results=results, application_status=status, metadata=reply['metadata'],
                 wake_reason=seat.cadence.reason, management_report=seat.args.current_report,
                 error=dict(type=type(error).__name__, message=str(error)) if error else None)
    jsonl(seat.log, entry)


def void_result(kind, error, state=None):
    return dict(execution_status='void', outcome='void', winner_house=None, draw=False, forfeit_reasons=[],
                void_reasons=[dict(kind=kind, type=type(error).__name__, reason=str(error),
                                   turn_id=state.get('turn_id') if state else None)], round_failures=[])


def completed_result(state, seats):
    if state['outcome'] in ('time_limit', 'draw') and state.get('winner_house') is None:
        return dict(execution_status='completed', outcome=state['outcome'], winner_house=None, draw=True,
                    forfeit_reasons=[], void_reasons=[], round_failures=[])
    if state['outcome'] == 'elimination' and state.get('winner_house') in {seat.house for seat in seats}:
        return dict(execution_status='completed', outcome='elimination', winner_house=state['winner_house'], draw=False,
                    forfeit_reasons=[], void_reasons=[], round_failures=[])
    return void_result('native_ended_unresolved', RuntimeError('Native ended without elimination, draw or time_limit'), state)


def file_sha256(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for chunk in iter(lambda: stream.read(65536), b''):
            digest.update(chunk)
    return digest.hexdigest()


def run_match(args, *, game_factory=None, invoke_fn=None, client_factory=None):
    """Run a match; injected factories are for deterministic, provider-free unit fixtures."""
    args.results.mkdir(parents=True, exist_ok=True)
    initial = state = final = game = result = None
    run_id = uuid.uuid4().hex
    rounds = native_advances = 0
    wall_throttle = 0.0
    def native_observed(snapshot):
        nonlocal state, native_advances
        state = snapshot
        native_advances += 1
    with ExitStack() as stack:
        primary_house = 0 if args.house == 'harkonnen' else 1
        seats = [Seat(args, 'primary', primary_house, args.results / 'primary', stack),
                 Seat(args, 'opponent', 1 - primary_house, args.results / 'opponent', stack)]
        journal = stack.enter_context((args.results / 'rounds.jsonl').open('w'))
        setup = dict(mode='versus', seed=args.seed, minutes=args.minutes, mod=args.mod, fog=args.fog,
                     map=args.skirmish or str(args.custom_map), house=args.house, swap_starts=args.swap_starts,
                     partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
                     credit_floor=args.credit_floor, seconds=args.seconds, min_decision_seconds=args.min_decision_seconds,
                     min_decision_wall_seconds=args.min_decision_wall_seconds, max_turns=args.max_turns,
                     agent_timeout=args.agent_timeout, native_timeout=args.timeout, build_sha=args.build_sha,
                     native_probe_sha256=None, custom_map_sha256=None, level=args.level, describe_match=args.describe_match,
                     build_dir=str(args.build_dir.resolve()), harness_revision=loop.HARNESS_REVISION,
                     runner_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                     loop_sha256=hashlib.sha256((HERE / 'agent-seat-loop.py').read_bytes()).hexdigest(),
                     seats=[dict(side=seat.side, house=seat.house, start_slot=seat.start_slot, preset=seat.preset,
                                 model_identity=seat.model_identity, command=seat.args.command if seat.preset != 'none' else None,
                                 harness=seat.harness, harness_sha256=seat.harness_hash, billing=seat.billing) for seat in seats])
        phase = 'provider_setup_failure'
        try:
            minimax = [seat for seat in seats if seat.engine == 'minimax']
            if minimax:
                from agent_seat_minimax import MiniMaxClient
                client = (client_factory or MiniMaxClient.from_environment)(args.minimax_budget)
                for seat in minimax:
                    seat.args.api_client = client
            phase = 'native_failure'
            if args.prebuilt_probe:
                setup['native_probe_sha256'] = file_sha256(args.prebuilt_probe)
            if args.custom_map:
                setup['custom_map_sha256'] = file_sha256(args.custom_map)
            game = (game_factory or create_game)(args)
            candidate = game.state
            states = checked_seats(candidate, seats)
            initial = state = candidate
            for seat in seats:
                seat.initialize(states[seat.house])
            jsonl(journal, dict(kind='initial', state=snapshot_receipt(state)))
            clock = loop.DecisionCadence()
            for round_number in range(args.max_turns):
                if state['done']:
                    break
                states = checked_seats(state, seats)
                for seat in seats:
                    seat.prepare(states[seat.house], round_number)
                if any(seat.preset != 'none' for seat in seats):
                    clock.urgent = any(seat.cadence.urgent for seat in seats if seat.preset != 'none')
                    wall_throttle += clock.pace(args.min_decision_wall_seconds)
                rounds += 1
                replies = collect_round(seats, states, invoke_fn)
                result = round_failure(seats, replies, state)
                cancelled = replies.pop('_cancelled', None)
                if cancelled is not None:
                    failures = result['round_failures'] if result is not None else []
                    result = void_result('cancelled', cancelled, state)
                    result['round_failures'] = failures
                if result is not None:
                    jsonl(journal, dict(kind='round_failure', **snapshot_receipt(state), failures=result['round_failures'], applied=False))
                    for seat in seats:
                        model_turn(seat, states[seat.house], replies[seat.house], replies[seat.house]['orders'], None, 'withheld')
                    break
                orders, automatic = {}, {}
                for seat in seats:
                    direct = replies[seat.house]['orders']
                    automatic[seat.house] = seat.standing.ready(states[seat.house], {order.get('builder') for order in direct},
                                                              64 - len(direct)) if seat.standing is not None and len(direct) < 64 else []
                    orders[seat.house] = direct + automatic[seat.house]
                try:
                    receipt, results = apply_paired(game, state, seats, orders, automatic, journal, decision=True)
                except ERRORS:
                    for seat in seats:
                        model_turn(seat, states[seat.house], replies[seat.house], orders[seat.house], None, 'native_error')
                    raise
                for seat in seats:
                    reply = replies[seat.house]
                    model_turn(seat, states[seat.house], reply, orders[seat.house], results[seat.house], 'applied')
                    seat.notes = reply['metadata'].get('notes', seat.notes)
                    if reply['metadata'].get('goals') is not None:
                        seat.goals = reply['metadata']['goals']
                    seat.previous = dict(turn_id=state['turn_id'], orders=orders[seat.house], results=results[seat.house], automatic_batches=[])
                    seat.save_notes(states[seat.house]['game_id'])
                state, _ = advance_joint(game, state, seats, args, journal, observed=native_observed)
            if result is None:
                result = completed_result(state, seats) if state['done'] else void_result(
                    'max_turns_exhausted', RuntimeError('Decision round bound exhausted before native termination'), state)
        except InterruptedError as error:
            result = void_result('cancelled', error, state)
        except ERRORS as error:
            result = void_result(phase, error, state)
        finally:
            if game is not None:
                try:
                    candidate = game.end_game()
                    checked_seats(candidate, seats)
                    final = candidate
                except ERRORS as error:
                    result = void_result('cancelled' if isinstance(error, InterruptedError) else 'native_finalization_failure', error, state)
                    final = None
                finally:
                    game.close()
        final_states = checked_seats(final, seats) if final is not None else {}
        initial_states = checked_seats(initial, seats) if initial is not None else {}
        for seat in seats:
            own = final_states.get(seat.house)
            if own is not None and seat.reporter is not None:
                seat.report.write(seat.reporter.render(own, seat.notes, seat.standing.context() if seat.standing is not None else [],
                                                       seat.goals, final=True))
                seat.save_notes(own['game_id'])
        setup_hash = canonical_hash(setup)
        known_match = initial if initial is not None else final
        match_id = known_match['game_id'] if known_match is not None else run_id
        score = dict(schema=1, mode='versus', match_id=match_id, game_id=known_match['game_id'] if known_match else None,
                     run_id=run_id, run=setup, setup_sha256=setup_hash, **result,
                     native_outcome=final.get('outcome') if final else None,
                     native_winner_house=final.get('winner_house') if final else None,
                     initial_native_state=initial, final_native_state=final,
                     initial_digest=initial.get('digest') if initial else None, final_digest=final.get('digest') if final else None,
                     last_observed_native_state=state, last_observed_digest=state.get('digest') if state else None,
                     rounds=rounds, native_advances=native_advances, wall_throttle_seconds=wall_throttle,
                     seats=[seat.score(initial_states.get(seat.house), final_states.get(seat.house)) for seat in seats],
                     artifacts=dict(rounds='rounds.jsonl', native_turns='turns.jsonl'))
        score['winner'] = next((seat.side for seat in seats if seat.house == score['winner_house']), None)
        for seat in score['seats']:
            seat['points'] = None if score['execution_status'] == 'void' else .5 if score['draw'] else float(seat['house'] == score['winner_house'])
        jsonl(journal, dict(kind='final', execution_status=score['execution_status'], outcome=score['outcome'],
                            winner_house=score['winner_house'], state=snapshot_receipt(final) if final else None))
        write_json(args.results / 'score.json', score)
    return score


def _new_stats():
    return dict(games=0, resolved_games=0, voids=0, wins=0, losses=0, draws=0, time_limits=0,
                forfeits=0, forfeit_wins=0, forfeit_losses=0, double_forfeits=0)


def _add_result(stats, score, house):
    stats['games'] += 1
    if score['execution_status'] == 'void':
        stats['voids'] += 1
        return
    stats['resolved_games'] += 1
    winner = score['winner_house']
    time_limit = score['outcome'] == 'time_limit'
    if winner is None:
        stats['time_limits' if time_limit else 'draws'] += 1
    else:
        stats['wins' if winner == house else 'losses'] += 1
    if score['execution_status'] == 'forfeit':
        stats['forfeits'] += 1
        stats['double_forfeits'] += winner is None
        stats['forfeit_wins'] += winner == house
        stats['forfeit_losses'] += winner is None or winner != house


def _finish_stats(stats, eligible, sample_size):
    n = stats['resolved_games']
    rate = (stats['wins'] + .5 * (stats['draws'] + stats['time_limits'])) / n if eligible else None
    radius = math.sqrt(math.log(40) / (2 * sample_size)) if eligible else None
    return dict(stats, pairing_points_rate=rate,
                score_interval_95=[max(0.0, rate - radius), min(1.0, rate + radius)] if eligible else None,
                evidence='exploratory_not_a_ranking' if eligible else 'descriptive_only_not_a_ranking')


def effective_seed_samples(counts):
    total = sum(counts.values())
    return total * total / sum(count * count for count in counts.values()) if total else 0


def _new_pair_stats(pair, cells):
    return dict(games=0, resolved_games=0, voids=0, time_limits=0, draws=0, forfeits=0, double_forfeits=0,
                seats={identity: _new_stats() for identity in pair},
                by_house_start_slot={identity: {cell: _new_stats() for cell in cells} for identity in pair})


def _add_pair_result(stats, score):
    stats['games'] += 1
    void = score['execution_status'] == 'void'
    stats['voids'] += void
    stats['resolved_games'] += not void
    if not void:
        stats['time_limits'] += score['outcome'] == 'time_limit'
        stats['draws'] += score['winner_house'] is None and score['outcome'] != 'time_limit'
        stats['forfeits'] += score['execution_status'] == 'forfeit'
        stats['double_forfeits'] += score['outcome'] == 'double_forfeit'
    for seat in score['seats']:
        identity = seat['identity']
        _add_result(stats['seats'][identity], score, seat['house'])
        cell = f'h{seat["house"]}-s{seat["start_slot"]}'
        _add_result(stats['by_house_start_slot'][identity][cell], score, seat['house'])


def _complete_seed_blocks(scores, pair, cells):
    """The first resolved attempt per assignment counts; cross houses on one seed."""
    by_seed, repeats = {}, 0
    for score in scores:
        seed = score.get('run', {}).get('seed')
        if score['execution_status'] == 'void' or seed is None:
            continue
        seat = (score['seats'][0] if pair[0] == pair[1]
                else next(seat for seat in score['seats'] if seat['identity'] == pair[0]))
        cell = f'h{seat["house"]}-s{seat["start_slot"]}'
        assignments = by_seed.setdefault(seed, {})
        if cell in assignments:
            repeats += 1
        else:
            assignments[cell] = score.get('game_id') or score['match_id']
    blocks = [dict(seed=seed, cells=assignments) for seed, assignments in sorted(by_seed.items())
              if all(cell in assignments for cell in cells)]
    selected = {game_id for block in blocks for game_id in block['cells'].values()}
    return selected, blocks, repeats


def _summarize_one_setup(scores, min_games, *, native_identity_known):
    pairs, identities, seed_sets, seen, records = {}, {}, {}, set(), {}
    seed_blocks = {}
    cells = ('h0-s0', 'h0-s1', 'h1-s0', 'h1-s1')
    for score in scores:
        if score.get('mode') != 'versus':
            continue
        match_id = score.get('game_id') or score['match_id']
        seats = score['seats']
        seen.add(match_id)
        pair = tuple(sorted(seat['identity'] for seat in seats))
        if pair not in pairs:
            pairs[pair] = dict(_new_pair_stats(pair, cells), competitors=list(pair), mirror_control=pair[0] == pair[1],
                               balance={identity: dict.fromkeys(cells, 0) for identity in pair},
                               observed=_new_pair_stats(pair, cells))
            seed_sets[pair] = {identity: {cell: Counter() for cell in cells} for identity in pair}
            seed_blocks[pair] = Counter()
            records[pair] = []
        records[pair].append(score)
        for seat in seats:
            identities[seat['identity']] = dict(model_identity=seat['model_identity'], model_key=seat['model_key'], harness=seat['harness'])
    for pair, group in pairs.items():
        selected, blocks, repeats = _complete_seed_blocks(records[pair], pair, cells)
        group['complete_seed_blocks'] = blocks
        group['repeated_resolved_cells_excluded'] = repeats
        for score in records[pair]:
            _add_pair_result(group['observed'], score)
            game_id = score.get('game_id') or score['match_id']
            void = score['execution_status'] == 'void'
            if game_id not in selected and not void:
                continue
            _add_pair_result(group, score)
            if void:
                continue
            seed = score['run']['seed']
            seed_blocks[pair][seed] += 1
            for seat in score['seats']:
                identity = seat['identity']
                cell = f'h{seat["house"]}-s{seat["start_slot"]}'
                group['balance'][identity][cell] += 1
                seed_sets[pair][identity][cell][seed] += 1
        group['pending_resolved_games'] = group['observed']['resolved_games'] - group['resolved_games'] - repeats
        group['distinct_seeds'] = {identity: {cell: len(values) for cell, values in counts.items()}
                                   for identity, counts in seed_sets[pair].items()}
        group['balanced'] = bool(blocks)
        group['independent_seed_coverage'] = len(blocks) >= 5
        group['independent_seed_blocks'] = len(blocks)
        group['interval_effective_games'] = effective_seed_samples(seed_blocks[pair])
        group['summary_available'] = (native_identity_known and not group['mirror_control'] and group['resolved_games'] >= min_games
                                      and group['independent_seed_coverage'])

    matrix, controls, matrix_pairs = {}, {}, {}
    models, model_controls = {}, {}
    rr_pairs = {pair: group for pair, group in pairs.items() if not group['mirror_control']}
    for pair, group in pairs.items():
        for identity, stats in group['seats'].items():
            other_identity = next((other for other in pair if other != identity), identity)
            model, opponent = identities[identity]['model_key'], identities[other_identity]['model_key']
            key = model, opponent
            target_matrix, target_models = (controls, model_controls) if group['mirror_control'] else (matrix, models)
            for target, key_for_target in ((target_matrix, key), (target_models, model)):
                total = target.setdefault(key_for_target, _new_stats())
                for field in total:
                    total[field] += stats[field]
            if not group['mirror_control']:
                matrix_pairs.setdefault(key, set()).add(pair)
    active_models = set(models)
    covered_pairs = {frozenset(key) for key in matrix if key[0] != key[1]}
    expected_pairs = {frozenset((left, right)) for left in active_models for right in active_models if left != right}
    rr_complete = (len(active_models) >= 2 and covered_pairs == expected_pairs
                   and all(group['summary_available'] for group in rr_pairs.values()))
    matrix_rows = []
    for model, opponent in sorted(matrix.keys() | controls.keys()):
        contributing = [pairs[pair] for pair in matrix_pairs.get((model, opponent), ())]
        eligible = bool(contributing) and all(group['summary_available'] for group in contributing)
        sample_size = min((group['interval_effective_games'] for group in contributing), default=0)
        stats = matrix.get((model, opponent), _new_stats())
        matrix_rows.append(dict(model=model, opponent=opponent, **_finish_stats(stats, eligible, sample_size),
                                mirror_controls=_finish_stats(controls.get((model, opponent), _new_stats()), False, 0)))
    model_rows = []
    for model in sorted(models.keys() | model_controls.keys()):
        sample_size = min((group['interval_effective_games'] for group in rr_pairs.values()
                           if any(identities[identity]['model_key'] == model for identity in group['seats'])), default=0)
        model_rows.append(dict(model=model, **_finish_stats(models.get(model, _new_stats()), rr_complete and model in models, sample_size),
                               mirror_controls=_finish_stats(model_controls.get(model, _new_stats()), False, 0)))
    pair_rows = []
    for pair, group in sorted(pairs.items()):
        available, sample_size = group['summary_available'], group['interval_effective_games']
        pair_rows.append(dict(group,
            seats={identity: _finish_stats(stats, available, sample_size) for identity, stats in group['seats'].items()},
            by_house_start_slot={identity: {cell: _finish_stats(stats, available, effective_seed_samples(seed_sets[pair][identity][cell]))
                                            for cell, stats in rows.items()} for identity, rows in group['by_house_start_slot'].items()}))
    return dict(schema=1, mode='versus_summary', matches=len(seen), duplicate_scores_excluded=0,
                minimum_balanced_games=min_games, minimum_distinct_seeds_per_house_slot=5,
                scoring='(wins + 0.5 * (draws + time_limits)) / resolved_games in complete same-seed four-cell blocks; voids excluded',
                balance='Each block crosses both houses and both slots on one shared game seed; first resolved attempt per assignment; incomplete outcomes remain observed, not scored',
                interval='Conservative 95% seed-cluster Hoeffding bound for [0,1] points; independence assumed between distinct seeds; model aggregates use the weakest pairing effective count',
                interpretation='Four games are descriptive sanity only; at least 20 games in five complete independent seed blocks per pairing/setup is exploratory, never a ranking claim',
                round_robin_summary_available=rr_complete, identities=identities, pairs=pair_rows,
                model_matrix=matrix_rows, model_summary=model_rows)



def comparison_setup(run):
    """Keep shared rules/source/timing, not model identities, seed or mirrored seat."""
    keys = ('map', 'custom_map_sha256', 'mod', 'minutes', 'level', 'fog', 'credit_floor',
            'partner_difficulty', 'enemy_difficulty', 'build_sha', 'native_probe_sha256',
            'harness_revision', 'runner_sha256', 'loop_sha256', 'seconds', 'min_decision_seconds',
            'min_decision_wall_seconds', 'max_turns', 'agent_timeout', 'native_timeout', 'describe_match')
    return {key: run.get(key) for key in keys}


def summarize_scores(scores, min_games=20):
    """Never mix difficulty, map, native source or shared clocks into one rating."""
    if type(min_games) is not int or min_games < 20:
        raise ValueError('A pairing needs at least 20 balanced resolved games before a numerical summary')
    groups, setups, seen = {}, {}, {}
    duplicates = 0
    seat_fields = ('side', 'house', 'start_slot', 'identity', 'model_key', 'model_identity', 'harness', 'tokens', 'cost_usd')
    for score in scores:
        if score.get('mode') != 'versus':
            continue
        setup = comparison_setup(score.get('run', {}))
        setup_key = canonical_hash(setup)
        game_id = score.get('game_id') or score['match_id']
        run = score.get('run', {})
        signature = (score['execution_status'], score['outcome'], score['winner_house'], setup_key,
                     run.get('seed'), run.get('house'), run.get('swap_starts'),
                     tuple((seat['house'], seat['start_slot'], seat['identity'], seat.get('cost_usd'), canonical_hash(seat.get('tokens')))
                           for seat in score['seats']))
        if game_id in seen:
            if seen[game_id] != signature:
                raise ValueError('Conflicting duplicate versus game_id: ' + game_id)
            duplicates += 1
            continue
        seen[game_id] = signature
        # Do not retain the large initial/final native snapshots during a recursive scan.
        compact = {key: score.get(key) for key in ('mode', 'match_id', 'game_id', 'execution_status', 'outcome', 'winner_house', 'run')}
        compact['seats'] = [{key: seat.get(key) for key in seat_fields} for seat in score['seats']]
        groups.setdefault(setup_key, []).append(compact)
        setups[setup_key] = setup
    summaries, comparisons = [], []
    identities, pair_rows, matrix_rows, model_rows = {}, [], [], []
    for key, records in sorted(groups.items()):
        native_known = bool(setups[key]['build_sha'] or setups[key]['native_probe_sha256'])
        summary = _summarize_one_setup(records, min_games, native_identity_known=native_known)
        summaries.append(summary)
        comparisons.append(dict(comparison_setup_sha256=key, setup=setups[key], matches=summary['matches'],
                                native_identity_known=native_known,
                                round_robin_summary_available=summary['round_robin_summary_available']))
        identities.update(summary['identities'])
        for source, target in (('pairs', pair_rows), ('model_matrix', matrix_rows), ('model_summary', model_rows)):
            target.extend(dict(row, comparison_setup_sha256=key) for row in summary[source])
    template = summaries[0] if summaries else _summarize_one_setup([], min_games, native_identity_known=False)
    return dict(template, matches=len(seen), duplicate_scores_excluded=duplicates, comparisons=comparisons,
                round_robin_summary_available=bool(summaries) and all(row['round_robin_summary_available'] for row in summaries),
                identities=identities, pairs=pair_rows, model_matrix=matrix_rows, model_summary=model_rows)


def summarize_root(root):
    paths = sorted(root.rglob('score.json')) if root.is_dir() else [root]
    return summarize_scores(json.loads(path.read_text()) for path in paths)


@contextmanager
def termination_as_interrupt():
    """Unwind native ownership and wait for admitted model receipts on SIGTERM."""
    previous = signal.getsignal(signal.SIGTERM)
    def interrupted(signum, frame):
        raise InterruptedError('SIGTERM cancelled the versus match')
    signal.signal(signal.SIGTERM, interrupted)
    try:
        yield
    finally:
        signal.signal(signal.SIGTERM, previous)


def main(argv=None):
    args = parse_args(argv)
    if args.summary is not None:
        print(json.dumps(summarize_root(args.summary), indent=2, allow_nan=False))
        return 0
    with termination_as_interrupt():
        score = run_match(args)
    print(json.dumps(dict(match_id=score['match_id'], execution_status=score['execution_status'], outcome=score['outcome'],
                          winner_house=score['winner_house'], score=str(args.results / 'score.json')), separators=(',', ':')))
    return 2 if score['execution_status'] == 'void' else 0


if __name__ == '__main__':
    raise SystemExit(main())
