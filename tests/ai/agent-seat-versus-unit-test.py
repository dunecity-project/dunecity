#!/usr/bin/env python3
"""Fast, provider-free regressions for the two-builder decision barrier and results."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import redirect_stderr
import copy
import importlib.util
import io
import json
import os
from pathlib import Path
import shlex
import signal
import sys
from tempfile import TemporaryDirectory
import threading
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('seat_versus', Path(__file__).with_name('agent-seat-versus.py'))
versus = importlib.util.module_from_spec(spec)
spec.loader.exec_module(versus)


def native_state(seconds=0, turn=0, deadline=60, *, done=False, outcome='running', alerts=None):
    rows = []
    for house in (0, 1):
        builder = 9 + house * 10
        rows.append(dict(schema=1, game_id=f'match-h{house}', turn_id=turn, cycle=int(seconds * 1000),
            seconds=seconds, house=house, done=done, outcome=outcome, fog=False, digest=str(10000 + turn * 10 + house),
            private_marker=f'private-house-{house}', alerts=(alerts or {}).get(house, []),
            builders=[dict(id=builder, name='Factory', idle=True, queue=[], options=[dict(item=41, name='Unit',
                at_unit_cap=False, base_seconds=1)], hp=100, max_hp=100, upgrade=0, hold=False)],
            buildings=[], refineries=[], army={}, tech_level=1, research=dict(target=0),
            economy=dict(credits=1000, spice_delivered=0, tax_received=0, spent_total=0, military_spent=0,
                         refineries=1, harvesters=1, army_value_built=0),
            management=dict(events=[], army_value=0, building_spent=0, combat_types={}),
            fleet=dict(completed_trips=0, trip_mean_seconds=None), partner=dict(readiness={}),
            production_time={str(builder): dict(idle_seconds=seconds, available_seconds=seconds)},
            match=dict(deadline_seconds=deadline, remaining_seconds=max(0, deadline - seconds))))
    return dict(schema=1, mode='versus', game_id='match', turn_id=turn, cycle=int(seconds * 1000), seconds=seconds,
                done=done, outcome=outcome, winner_house=None, digest=str(1000 + turn), seats=rows)


class NativeFixture:
    """Only transport timing/receipts are simulated; no model or real game is launched."""
    def __init__(self, deadline=60, *, boundaries=(), noisy=False, urgent_house=None, reject_house=None,
                 fail_advance=False, fail_finalize=False):
        self.deadline, self.boundaries = deadline, list(boundaries)
        self.noisy, self.urgent_house, self.reject_house = noisy, urgent_house, reject_house
        self.fail_advance, self.fail_finalize = fail_advance, fail_finalize
        self.state = native_state(deadline=deadline)
        self.sent, self.receipts, self.advances = [], [], []
        self.closed = False

    def send_orders(self, batches):
        self.sent.append(copy.deepcopy(batches))
        houses = [row['house'] for row in batches]
        application_round = len(self.sent) - 1
        order = houses if application_round % 2 == 0 else list(reversed(houses))
        receipt = dict(game_id='match', turn_id=self.state['turn_id'], application_order=order, application_round=application_round,
            seats=[dict(house=row['house'], results=[dict(ok=False, reason='unchanged invalid order')
                   if row['house'] == self.reject_house else dict(ok=True) for _ in row['orders']]) for row in batches])
        self.receipts.append(receipt)
        return receipt

    def advance(self, seconds):
        if self.fail_advance:
            raise RuntimeError('native pipe closed')
        before = self.state['seconds']
        after = min(self.deadline, before + seconds)
        if self.noisy:
            after = min(after, before + 1)
        boundary = next((value for value in self.boundaries if before < value <= after), None)
        if boundary is not None:
            after = boundary
        turn = self.state['turn_id'] + 1
        alerts = {house: [] for house in (0, 1)}
        if self.noisy:
            alerts[0] = [dict(event='builder_idle', id=9), dict(event='placement_blocked', id=9),
                         dict(event='object_lost', id=1000 + turn)]
        if boundary is not None:
            for house in (0, 1):
                alerts[house].append(dict(event='builder_idle', id=9 + house * 10))
            if self.urgent_house is not None:
                alerts[self.urgent_house].append(dict(event='harvester_lost', id=999))
        done = after >= self.deadline
        self.state = native_state(after, turn, self.deadline, done=done,
                                  outcome='time_limit' if done else 'running', alerts=alerts)
        self.advances.append((seconds, after))
        return self.state

    def get_state(self):
        return self.state

    def end_game(self):
        if self.fail_finalize:
            raise RuntimeError('native exit failed')
        if not self.state['done']:
            self.state = native_state(self.state['seconds'], self.state['turn_id'], self.deadline, done=True, outcome='ended')
        return self.state

    def close(self):
        self.closed = True


def args_for(root, *extra):
    return versus.parse_args(['--results', str(root), '--skirmish', 'unit-fixture', '--minutes', '1',
        '--engine', 'command', '--model', 'primary-script', '--command', 'not-executed',
        '--opponent-engine', 'command', '--opponent-model', 'opponent-script', '--opponent-command', 'not-executed',
        '--strategy', 'direct', '--min-decision-wall-seconds', '0', *extra])


def decision(args, state, directory, knowledge, notes='', previous=None, *, standing=None):
    return [], dict(attempts=[dict(tokens=None, reported_model=args.model, latency_seconds=0.0)], notes=f'notes-h{state["house"]}', goals=None)


def entries(root, path='rounds.jsonl'):
    return [json.loads(line) for line in (root / path).read_text().splitlines()]


COMMAND_SCRIPT = '''import json, sys
state = json.load(sys.stdin)
mode = sys.argv[1]
context = state['decision_context']
valid = dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=[], notes='private-' + str(state['house']))
if mode == 'outage':
    print('provider unavailable', file=sys.stderr)
    sys.exit(3)
if mode == 'format':
    print('I cannot return the required JSON')
elif mode in ('empty', 'empty-always'):
    if mode == 'empty' and context.get('format_correction'):
        print(json.dumps(valid))
elif mode == 'correctable':
    print(json.dumps(dict(decision=valid if context.get('format_correction') else 'not JSON',
        usage=dict(input=4, output=2, totalTokens=6, cost_usd=0.125), model='script-receipt')))
else:
    print(json.dumps(valid))
'''


def command_args(root, primary, opponent):
    script = root / 'command.py'
    script.write_text(COMMAND_SCRIPT)
    base = shlex.quote(sys.executable) + ' ' + shlex.quote(str(script)) + ' '
    return args_for(root, '--command', base + primary, '--opponent-command', base + opponent)


class DecisionBarrierTests(unittest.TestCase):
    def test_both_complete_before_any_application_and_same_snapshot_is_private(self):
        with TemporaryDirectory() as directory:
            root, game = Path(directory), NativeFixture()
            release, first_started, other_finished = threading.Event(), threading.Event(), threading.Event()
            seen = {}
            def blocked(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                seen[state['house']] = copy.deepcopy(state)
                self.assertNotIn('seats', state)
                self.assertEqual(state['private_marker'], f'private-house-{state["house"]}')
                if state['house'] == 0:
                    first_started.set()
                    if not release.wait(5):
                        raise RuntimeError('unit barrier release timed out')
                else:
                    other_finished.set()
                return decision(args, state, output, knowledge, notes, previous, standing=standing)
            with ThreadPoolExecutor(max_workers=1) as pool:
                future = pool.submit(versus.run_match, args_for(root), game_factory=lambda _: game, invoke_fn=blocked)
                try:
                    self.assertTrue(first_started.wait(5))
                    self.assertTrue(other_finished.wait(5))
                    self.assertEqual(game.sent, [])
                    self.assertEqual(game.advances, [])
                finally:
                    release.set()
                score = future.result(timeout=5)
            self.assertEqual(seen[0]['cycle'], seen[1]['cycle'])
            self.assertEqual([seen[house]['game_id'] for house in sorted(seen)], ['match-h0', 'match-h1'])
            self.assertEqual(score['execution_status'], 'completed')
            self.assertEqual(len(game.sent), 1)
            self.assertTrue(game.closed)

    def test_native_application_order_is_retained_not_guessed(self):
        with TemporaryDirectory() as directory:
            root, game = Path(directory), NativeFixture(120)
            score = versus.run_match(args_for(root), game_factory=lambda _: game, invoke_fn=decision)
            receipts = [row['receipt'] for row in entries(root) if row['kind'] == 'decision_orders']
            self.assertEqual([row['application_order'] for row in receipts], [[0, 1], [1, 0]])
            self.assertEqual([seat['calls'] for seat in score['seats']], [2, 2])
            self.assertEqual(score['final_digest'], game.state['digest'])

    def test_notes_previous_and_harness_are_separate_on_joint_urgent_wake(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            game = NativeFixture(70, boundaries=[10], urgent_house=1)
            seen = {0: [], 1: []}
            args = args_for(root, '--harness', '{"effort":"low"}', '--opponent-harness', '{"effort":"high"}')
            def isolated(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                own = state['house']
                self.assertEqual(output.name, 'primary' if own == 0 else 'opponent')
                self.assertEqual(args.effort, 'low' if own == 0 else 'high')
                self.assertEqual(notes, '' if not seen[own] else f'notes-h{own}')
                if previous is not None:
                    self.assertEqual(previous['orders'], [])
                    self.assertNotIn('opponent', previous)
                seen[own].append(state['seconds'])
                return decision(args, state, output, knowledge, notes, previous, standing=standing)
            score = versus.run_match(args, game_factory=lambda _: game, invoke_fn=isolated)
            self.assertEqual(seen, {0: [0, 10], 1: [0, 10]})
            self.assertEqual(score['outcome'], 'time_limit')
            for house, side in ((0, 'primary'), (1, 'opponent')):
                notes = json.loads((root / side / 'notes.json').read_text())
                self.assertEqual(notes['game_id'], f'match-h{house}')
                self.assertEqual(notes['notes'], f'notes-h{house}')

    def test_standing_choices_use_one_paired_batch_at_common_idle_boundary(self):
        with TemporaryDirectory() as directory:
            root, game = Path(directory), NativeFixture(60, boundaries=[10])
            def planned(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                builder = state['builders'][0]['id']
                standing.update([dict(builder=builder, orders=[dict(op='queue', item=41, count=2)])], state)
                return decision(args, state, output, knowledge, notes, previous, standing=standing)
            score = versus.run_match(args_for(root, '--strategy', 'standing'), game_factory=lambda _: game, invoke_fn=planned)
            self.assertEqual(len(game.sent), 2)
            for batch in game.sent:
                self.assertEqual([row['house'] for row in batch], [0, 1])
                self.assertEqual([row['orders'][0]['builder'] for row in batch], [9, 19])
                self.assertEqual([row['orders'][0]['item'] for row in batch], [41, 41])
            automatic = [row for row in entries(root) if row['kind'] == 'automatic_orders']
            self.assertEqual(automatic[0]['seconds'], 10)
            self.assertEqual([seat['automatic_orders'] for seat in score['seats']], [2, 2])
            self.assertEqual([seat['calls'] for seat in score['seats']], [1, 1])

    def test_unchanged_rejection_and_combat_noise_cannot_rewake_models_early(self):
        with TemporaryDirectory() as directory:
            root, game = Path(directory), NativeFixture(120, noisy=True, reject_house=0)
            seen = {0: [], 1: []}
            def rejected(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                seen[state['house']].append(state['seconds'])
                orders, metadata = decision(args, state, output, knowledge, notes, previous, standing=standing)
                if state['house'] == 0:
                    orders = [dict(op='queue', builder=9, item=41)]
                    if state['seconds']:
                        self.assertEqual(args.recent_rejections[0]['order'], orders[0])
                return orders, metadata
            score = versus.run_match(args_for(root), game_factory=lambda _: game, invoke_fn=rejected)
            self.assertEqual(seen, {0: [0, 60], 1: [0, 60]})
            self.assertGreater(score['seats'][0]['suppressed_rejection_wakes'], 0)
            self.assertEqual(score['seats'][0]['repeat_rejected_orders'], 1)
            self.assertEqual([row['turn_id'] for row in game.receipts], [0, 60])
            self.assertEqual([row['application_round'] for row in game.receipts], [0, 1])
            self.assertEqual([row['application_order'] for row in game.receipts], [[0, 1], [1, 0]])

    def test_both_none_play_to_native_deadline_without_model_calls(self):
        with TemporaryDirectory() as directory:
            game = NativeFixture()
            def forbidden(*args, **kwargs):
                raise AssertionError('A preset-none side must never invoke a provider')
            score = versus.run_match(args_for(Path(directory), '--preset', 'none', '--opponent-preset', 'none'),
                                      game_factory=lambda _: game, invoke_fn=forbidden)
            self.assertEqual(score['execution_status'], 'completed')
            self.assertEqual(score['outcome'], 'time_limit')
            self.assertEqual([seat['calls'] for seat in score['seats']], [0, 0])
            self.assertEqual([seat['points'] for seat in score['seats']], [.5, .5])
            self.assertEqual([seat['cost_usd'] for seat in score['seats']], [0, 0])

    def test_one_none_is_not_called_when_other_side_wakes(self):
        with TemporaryDirectory() as directory:
            game = NativeFixture(70, boundaries=[10], urgent_house=1)
            houses = []
            def active(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                houses.append(state['house'])
                return decision(args, state, output, knowledge, notes, previous, standing=standing)
            score = versus.run_match(args_for(Path(directory), '--preset', 'none'), game_factory=lambda _: game, invoke_fn=active)
            self.assertEqual(houses, [1, 1])
            self.assertEqual([seat['calls'] for seat in score['seats']], [0, 2])


class FailureAndAccountingTests(unittest.TestCase):
    def run_commands(self, primary, opponent):
        temporary = TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root, game = Path(temporary.name), NativeFixture()
        score = versus.run_match(command_args(root, primary, opponent), game_factory=lambda _: game)
        return root, game, score

    def test_nonempty_format_failure_after_one_correction_is_forfeit(self):
        root, game, score = self.run_commands('format', 'good')
        self.assertEqual(score['execution_status'], 'forfeit')
        self.assertEqual(score['winner_house'], 1)
        self.assertEqual([seat['calls'] for seat in score['seats']], [2, 1])
        self.assertEqual(game.sent, [])
        self.assertEqual(game.advances, [])
        self.assertEqual(entries(root, 'primary/model-turns.jsonl')[0]['application_status'], 'withheld')
        self.assertEqual([seat['cost_usd'] for seat in score['seats']], [None, None])

    def test_interrupted_second_admission_keeps_first_seats_actual_receipt(self):
        class PartialAdmission(ThreadPoolExecutor):
            def submit(self, *args, **kwargs):
                if getattr(self, 'started', False):
                    raise InterruptedError('cancelled during second admission')
                self.started = True
                return super().submit(*args, **kwargs)
        with TemporaryDirectory() as directory:
            game = NativeFixture()
            def charged(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                orders, metadata = decision(args, state, output, knowledge, notes, previous, standing=standing)
                metadata['attempts'][0]['tokens'] = dict(input=3, output=2, totalTokens=5, cost_usd=.01)
                return orders, metadata
            with patch.object(versus, 'ThreadPoolExecutor', PartialAdmission):
                score = versus.run_match(args_for(Path(directory)), game_factory=lambda _: game, invoke_fn=charged)
            self.assertEqual(score['execution_status'], 'void')
            self.assertEqual(score['void_reasons'][0]['kind'], 'cancelled')
            self.assertEqual([seat['calls'] for seat in score['seats']], [1, 0])
            self.assertEqual([seat['cost_usd'] for seat in score['seats']], [.01, 0])
            self.assertEqual(game.sent, [])
            self.assertTrue(game.closed)

    def test_empty_completion_gets_one_correction_and_can_recover(self):
        _, game, score = self.run_commands('empty', 'good')
        self.assertEqual(score['execution_status'], 'completed')
        self.assertEqual(score['outcome'], 'time_limit')
        self.assertEqual([seat['calls'] for seat in score['seats']], [2, 1])
        self.assertEqual(score['forfeit_reasons'], [])
        self.assertEqual(len(game.sent), 1)

    def test_repeated_empty_completion_forfeits_after_one_correction(self):
        _, game, score = self.run_commands('empty-always', 'good')
        self.assertEqual(score['execution_status'], 'forfeit')
        self.assertEqual(score['winner_house'], 1)
        self.assertEqual([seat['calls'] for seat in score['seats']], [2, 1])
        self.assertEqual(score['forfeit_reasons'][0]['type'], 'DecisionFormatError')
        self.assertEqual(game.sent, [])


    def test_two_format_failures_are_double_forfeit_draw_not_provider_void(self):
        _, game, score = self.run_commands('format', 'format')
        self.assertEqual(score['execution_status'], 'forfeit')
        self.assertEqual(score['outcome'], 'double_forfeit')
        self.assertTrue(score['draw'])
        self.assertIsNone(score['winner_house'])
        self.assertEqual([seat['points'] for seat in score['seats']], [.5, .5])
        self.assertEqual([seat['calls'] for seat in score['seats']], [2, 2])
        self.assertEqual(game.sent, [])

    def test_provider_outage_void_overrides_same_round_model_fault_in_either_seat(self):
        for primary, opponent in (('outage', 'format'), ('format', 'outage'), ('outage', 'outage')):
            with self.subTest(primary=primary, opponent=opponent):
                _, game, score = self.run_commands(primary, opponent)
                self.assertEqual(score['execution_status'], 'void')
                self.assertIsNone(score['winner_house'])
                self.assertEqual([seat['points'] for seat in score['seats']], [None, None])
                self.assertEqual(score['void_reasons'][0]['kind'], 'provider_outage')
                self.assertEqual(score['forfeit_reasons'], [])
                self.assertEqual(len(score['round_failures']), 2)
                self.assertEqual(game.sent, [])

    def test_successful_correction_preserves_every_actual_usage_and_cost_receipt(self):
        root, game, score = self.run_commands('correctable', 'good')
        primary, opponent = score['seats']
        self.assertEqual(score['execution_status'], 'completed')
        self.assertEqual(primary['calls'], 2)
        self.assertEqual(primary['tokens']['total'], 12)
        self.assertEqual(primary['tokens']['input'], 8)
        self.assertIsNone(primary['tokens']['cache_read'])
        self.assertEqual(primary['cost_usd'], .25)
        self.assertEqual(primary['cost_basis'], 'usage_receipt')
        self.assertEqual(primary['reported_model_ids'], ['script-receipt'])
        self.assertIsNone(opponent['tokens']['total'])
        self.assertIsNone(opponent['cost_usd'])
        self.assertEqual(len(game.sent), 1)
        self.assertEqual(len(entries(root, 'primary/model-turns.jsonl')[0]['metadata']['attempts']), 2)

    def test_successful_envelope_bad_text_differs_from_missing_or_failed_provider(self):
        usage = dict(input_tokens=4, output_tokens=2)
        with self.assertRaises(versus.loop.DecisionFormatError) as malformed:
            versus.decode_reply(json.dumps(dict(result='not JSON', usage=usage)), 'claude')
        self.assertEqual(malformed.exception.usage, usage)
        with self.assertRaises(versus.loop.DecisionFormatError) as empty:
            versus.decode_reply(json.dumps(dict(result='', usage=usage)), 'claude')
        self.assertEqual(empty.exception.usage, usage)
        for raw, engine in (('not JSON', 'claude'), ('', 'omp'), ('{}', 'claude'),
                            (json.dumps(dict(type='turn.completed', usage=usage)), 'codex'),
                            (json.dumps(dict(is_error=True, result='rate limit')), 'claude')):
            with self.subTest(raw=raw, engine=engine), self.assertRaises(RuntimeError):
                versus.decode_reply(raw, engine)

    def test_unknown_receipts_remain_unknown_and_subscription_estimate_is_not_cash(self):
        accounting = versus.Accounting()
        accounting.record([dict(tokens=dict(totalTokens=18, input=10, output=8, cost_usd=.3)), dict(tokens=None)])
        partial = accounting.summary('usage', 'command')
        self.assertIsNone(partial['token_usage']['total'])
        self.assertEqual(partial['known_token_usage']['total'], 18)
        self.assertIsNone(partial['cost_usd'])
        self.assertEqual(partial['cost']['known_reported_usd'], .3)
        complete = versus.Accounting()
        complete.record([dict(tokens=dict(input_tokens=10, output_tokens=2, cost_usd=.03))])
        subscription = complete.summary('subscription', 'claude')
        self.assertEqual(subscription['token_usage']['total'], 12)
        self.assertEqual(subscription['cost_usd'], .03)
        self.assertEqual(subscription['cash_cost_usd'], 0)
        self.assertEqual(subscription['cost_basis'], 'subscription_api_equivalent_estimate')
        incomplete = versus.Accounting()
        incomplete.record([dict(tokens=dict(total_tokens=23))])
        self.assertEqual(incomplete.summary('usage')['token_usage']['total'], 23)
        self.assertIsNone(incomplete.summary('usage')['token_usage']['input'])

    def test_max_turn_exhaustion_and_native_failure_are_void_not_time_limit(self):
        for game in (NativeFixture(180), NativeFixture(fail_advance=True), NativeFixture(fail_finalize=True)):
            with self.subTest(game=game), TemporaryDirectory() as directory:
                score = versus.run_match(args_for(Path(directory), '--max-turns', '1'), game_factory=lambda _: game, invoke_fn=decision)
                self.assertEqual(score['execution_status'], 'void')
                self.assertEqual([seat['points'] for seat in score['seats']], [None, None])
                self.assertTrue(game.closed)

    def test_mid_window_native_failure_keeps_last_observation_not_an_invented_final(self):
        class BrokenNative(NativeFixture):
            def advance(self, seconds):
                if self.advances:
                    raise RuntimeError('native transport closed mid-window')
                return super().advance(seconds)
        with TemporaryDirectory() as directory:
            game = BrokenNative(noisy=True, fail_finalize=True)
            score = versus.run_match(args_for(Path(directory)), game_factory=lambda _: game, invoke_fn=decision)
            self.assertEqual(score['execution_status'], 'void')
            self.assertEqual(score['native_advances'], 1)
            self.assertEqual(score['last_observed_native_state']['seconds'], 1)
            self.assertIsNone(score['final_native_state'])
            self.assertIsNone(score['final_digest'])

    def test_minimax_initializes_secret_once_and_accounts_both_seat_game_ids(self):
        from agent_seat_minimax import MiniMaxClient
        with TemporaryDirectory() as directory:
            root, game = Path(directory), NativeFixture()
            args = args_for(root, '--engine', 'minimax', '--model', 'MiniMax-M4', '--command', '',
                            '--opponent-engine', 'minimax', '--opponent-model', 'MiniMax-M4', '--opponent-command', '',
                            '--minimax-budget', str(root / 'spend.json'))
            factories = []
            def factory(path):
                factories.append(path)
                return MiniMaxClient.from_environment(path)
            def response(request, timeout):
                payload = json.loads(request.data)
                state = json.loads(payload['messages'][1]['content'].split('\nSTATE:\n', 1)[1])
                value = dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=[])
                return io.BytesIO(json.dumps(dict(model='MiniMax-M4',
                    usage=dict(prompt_tokens=100, completion_tokens=10, total_tokens=110,
                               prompt_tokens_details=dict(cached_tokens=20)),
                    choices=[dict(message=dict(content=json.dumps(value)))])).encode())
            with patch.dict(os.environ, {'MINIMAX_API_KEY': 'unit-secret'}), patch('agent_seat_minimax.urllib.request.urlopen', side_effect=response):
                score = versus.run_match(args, game_factory=lambda _: game, client_factory=factory)
                self.assertNotIn('MINIMAX_API_KEY', os.environ)
            self.assertEqual(len(factories), 1)
            ledger = json.loads((root / 'spend.json').read_text())
            self.assertEqual(set(ledger['games']), {'match-h0', 'match-h1'})
            self.assertEqual([ledger['games'][key]['calls'] for key in sorted(ledger['games'])], [1, 1])
            self.assertEqual([seat['tokens']['total'] for seat in score['seats']], [110, 110])
            self.assertEqual([seat['cost_usd'] for seat in score['seats']], [.000096, .000096])
            self.assertEqual([seat['cost_basis'] for seat in score['seats']], ['api_billed_estimate', 'api_billed_estimate'])

    def test_cancellation_waits_for_both_receipts_then_voids_without_applying(self):
        with TemporaryDirectory() as directory:
            root, game = Path(directory), NativeFixture()
            def charged(args, state, output, knowledge, notes='', previous=None, *, standing=None):
                orders, metadata = decision(args, state, output, knowledge, notes, previous, standing=standing)
                metadata['attempts'][0]['tokens'] = dict(input=3, output=2, totalTokens=5, cost_usd=.01)
                return orders, metadata
            with patch.object(versus, 'as_completed', side_effect=InterruptedError('cancelled by unit fixture')):
                score = versus.run_match(args_for(root), game_factory=lambda _: game, invoke_fn=charged)
            self.assertEqual(score['execution_status'], 'void')
            self.assertEqual(score['void_reasons'][0]['kind'], 'cancelled')
            self.assertEqual([seat['calls'] for seat in score['seats']], [1, 1])
            self.assertEqual([seat['tokens']['total'] for seat in score['seats']], [5, 5])
            self.assertEqual([seat['cost_usd'] for seat in score['seats']], [.01, .01])
            self.assertEqual(game.sent, [])
            self.assertTrue(game.closed)

    def test_termination_handler_raises_and_restores_prior_handler(self):
        previous = signal.getsignal(signal.SIGTERM)
        with versus.termination_as_interrupt():
            with self.assertRaises(InterruptedError):
                signal.getsignal(signal.SIGTERM)(signal.SIGTERM, None)
        self.assertIs(signal.getsignal(signal.SIGTERM), previous)

    def test_harness_cannot_change_the_shared_timing(self):
        with TemporaryDirectory() as directory, redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit):
                args_for(Path(directory), '--opponent-harness', '{"seconds":120}')


def summary_score(index, *, outcome='time_limit', status='completed', winner=None, house=None, slot=None, seed=None,
                  left='A', right='B'):
    house = (index % 4) // 2 if house is None else house
    slot = index % 2 if slot is None else slot
    seed = 100 + index // 4 if seed is None else seed
    seats = [dict(side='primary', house=house, start_slot=slot, identity=left, model_key=left,
                  model_identity=dict(engine='command', model=left), harness={}, tokens=None, cost_usd=None),
             dict(side='opponent', house=1 - house, start_slot=1 - slot, identity=right, model_key=right,
                  model_identity=dict(engine='command', model=right), harness={}, tokens=None, cost_usd=None)]
    return dict(mode='versus', match_id=f'match-{left}-{right}-{index}', game_id=f'game-{left}-{right}-{index}',
                execution_status=status, outcome=outcome, winner_house=winner, seats=seats,
                run=dict(house='harkonnen' if house == 0 else 'atreides', swap_starts=bool(slot), seed=seed,
                         build_sha='a' * 40, map='unit-fixture', minutes=20, enemy_difficulty='hard', partner_difficulty='hard'))


class SummaryTests(unittest.TestCase):
    def test_four_games_are_descriptive_time_limits_not_draws_or_ratings(self):
        summary = versus.summarize_scores([summary_score(index) for index in range(4)])
        pair = summary['pairs'][0]
        self.assertEqual(pair['time_limits'], 4)
        self.assertEqual(pair['draws'], 0)
        self.assertFalse(pair['summary_available'])
        for row in [*pair['seats'].values(), *summary['model_matrix'], *summary['model_summary']]:
            self.assertIsNone(row['pairing_points_rate'])
            self.assertIsNone(row['score_interval_95'])
        for cells in pair['by_house_start_slot'].values():
            self.assertEqual(sum(row['time_limits'] for row in cells.values()), 4)
            self.assertTrue(all(row['pairing_points_rate'] is None for row in cells.values()))

    def test_twenty_independent_balanced_time_limits_score_half_void_excluded(self):
        scores = [summary_score(index) for index in range(20)]
        scores.append(summary_score(20, status='void', outcome='void'))
        summary = versus.summarize_scores(scores, min_games=20)
        pair = summary['pairs'][0]
        self.assertEqual((pair['games'], pair['resolved_games'], pair['voids']), (21, 20, 1))
        self.assertEqual((pair['time_limits'], pair['draws']), (20, 0))
        self.assertTrue(pair['summary_available'])
        self.assertTrue(summary['round_robin_summary_available'])
        for row in [*pair['seats'].values(), *summary['model_matrix'], *summary['model_summary']]:
            self.assertEqual(row['pairing_points_rate'], .5)
            self.assertLess(row['score_interval_95'][0], .5)
            self.assertGreater(row['score_interval_95'][1], .5)
        self.assertEqual(pair['distinct_seeds']['A'], dict.fromkeys(('h0-s0', 'h0-s1', 'h1-s0', 'h1-s1'), 5))
        self.assertEqual(pair['interval_effective_games'], 5)
        self.assertEqual(pair['seats']['A']['score_interval_95'], [0, 1])

    def test_twenty_unbalanced_or_repeated_seed_games_still_have_no_rating(self):
        cases = ([summary_score(index, house=0, slot=0) for index in range(20)],
                 [summary_score(index, seed=42) for index in range(20)])
        for scores in cases:
            with self.subTest(scores=scores):
                summary = versus.summarize_scores(scores)
                self.assertFalse(summary['pairs'][0]['summary_available'])
                self.assertTrue(all(row['pairing_points_rate'] is None for row in summary['model_matrix']))

    def test_marginal_house_slot_balance_cannot_hide_house_seed_confound(self):
        scores = [summary_score(index, seed=100 + index // 4 + (1000 if (index % 4) // 2 else 0))
                  for index in range(20)]
        pair = versus.summarize_scores(scores)['pairs'][0]
        self.assertEqual(pair['observed']['resolved_games'], 20)
        self.assertEqual(pair['pending_resolved_games'], 20)
        self.assertEqual(pair['resolved_games'], 0)
        self.assertFalse(pair['summary_available'])
        self.assertEqual(pair['complete_seed_blocks'], [])
        self.assertTrue(all(row['pairing_points_rate'] is None for row in pair['seats'].values()))

    def test_incomplete_extra_block_is_observed_but_cannot_skew_completed_blocks(self):
        scores = [summary_score(index) for index in range(20)]
        scores.append(summary_score(20, outcome='elimination', winner=0))
        pair = versus.summarize_scores(scores)['pairs'][0]
        self.assertEqual(pair['observed']['resolved_games'], 21)
        self.assertEqual(pair['observed']['seats']['A']['wins'], 1)
        self.assertEqual(pair['pending_resolved_games'], 1)
        self.assertEqual(pair['resolved_games'], 20)
        self.assertTrue(pair['summary_available'])
        self.assertEqual(pair['seats']['A']['wins'], 0)
        self.assertEqual(pair['seats']['A']['pairing_points_rate'], .5)
        self.assertEqual(len(pair['complete_seed_blocks']), 5)

    def test_later_resolved_attempt_cannot_replace_the_first_cell_result(self):
        scores = [summary_score(index) for index in range(20)]
        scores.append(summary_score(20, seed=100, outcome='elimination', winner=0))
        pair = versus.summarize_scores(scores)['pairs'][0]
        self.assertEqual(pair['repeated_resolved_cells_excluded'], 1)
        self.assertEqual(pair['pending_resolved_games'], 1)
        self.assertEqual(pair['seats']['A']['pairing_points_rate'], .5)
        self.assertEqual(pair['observed']['seats']['A']['wins'], 1)

    def test_forfeits_double_forfeits_and_native_draws_have_distinct_counts(self):
        scores = [summary_score(0, outcome='forfeit', status='forfeit', winner=1),
                  summary_score(1, outcome='double_forfeit', status='forfeit'),
                  summary_score(2, outcome='draw'), summary_score(3)]
        pair = versus.summarize_scores(scores)['pairs'][0]
        self.assertEqual((pair['forfeits'], pair['double_forfeits'], pair['draws'], pair['time_limits']), (2, 1, 2, 1))
        self.assertEqual((pair['seats']['A']['losses'], pair['seats']['B']['wins']), (1, 1))
        self.assertEqual(pair['seats']['A']['forfeit_losses'], 2)

    def test_duplicate_native_game_is_not_counted_twice_and_conflicts_fail(self):
        original = summary_score(0)
        duplicate = copy.deepcopy(original)
        duplicate['match_id'] = 'another-export-of-same-game'
        summary = versus.summarize_scores([original, duplicate])
        self.assertEqual(summary['matches'], 1)
        self.assertEqual(summary['duplicate_scores_excluded'], 1)
        duplicate['outcome'] = 'draw'
        with self.assertRaisesRegex(ValueError, 'Conflicting duplicate'):
            versus.summarize_scores([original, duplicate])

    def test_mirror_controls_keep_counts_but_never_enter_model_rates(self):
        controls = [summary_score(index, left='A', right='A') for index in range(20)]
        summary = versus.summarize_scores(controls)
        self.assertTrue(summary['pairs'][0]['mirror_control'])
        self.assertFalse(summary['pairs'][0]['summary_available'])
        self.assertEqual(summary['model_summary'][0]['mirror_controls']['games'], 40)
        self.assertEqual(summary['model_summary'][0]['resolved_games'], 0)
        self.assertIsNone(summary['model_matrix'][0]['pairing_points_rate'])
        mixed = versus.summarize_scores(controls + [summary_score(index) for index in range(20)])
        model = next(row for row in mixed['model_summary'] if row['model'] == 'A')
        self.assertEqual(model['pairing_points_rate'], .5)
        self.assertEqual(model['resolved_games'], 20)
        self.assertEqual(model['mirror_controls']['resolved_games'], 40)

    def test_round_robin_model_summary_waits_for_every_pairing(self):
        scores = [summary_score(index, left=left, right=right) for left, right in (('A', 'B'), ('A', 'C')) for index in range(20)]
        summary = versus.summarize_scores(scores)
        self.assertFalse(summary['round_robin_summary_available'])
        self.assertTrue(all(row['pairing_points_rate'] is None for row in summary['model_summary']))
        scores += [summary_score(index, left='B', right='C') for index in range(20)]
        complete = versus.summarize_scores(scores)
        self.assertTrue(complete['round_robin_summary_available'])
        self.assertEqual([row['pairing_points_rate'] for row in complete['model_summary']], [.5, .5, .5])

    def test_shared_difficulty_map_deadline_and_native_source_do_not_mix_pairings(self):
        for key, value in (('enemy_difficulty', 'medium'), ('map', 'another-map'), ('minutes', 40), ('build_sha', 'b' * 40)):
            with self.subTest(key=key):
                scores = [summary_score(index) for index in range(20)]
                for score in scores[10:]:
                    score['run'][key] = value
                summary = versus.summarize_scores(scores)
                self.assertEqual(len(summary['comparisons']), 2)
                self.assertEqual([row['resolved_games'] for row in summary['pairs']], [8, 8])
                self.assertEqual([row['observed']['resolved_games'] for row in summary['pairs']], [10, 10])
                self.assertTrue(all(not row['summary_available'] for row in summary['pairs']))
                self.assertTrue(all(row['pairing_points_rate'] is None for row in summary['model_summary']))

    def test_unknown_native_source_cannot_support_a_numerical_rating(self):
        scores = [summary_score(index) for index in range(20)]
        for score in scores:
            del score['run']['build_sha']
        summary = versus.summarize_scores(scores)
        self.assertFalse(summary['comparisons'][0]['native_identity_known'])
        self.assertFalse(summary['pairs'][0]['summary_available'])
        self.assertTrue(all(row['pairing_points_rate'] is None for row in summary['model_matrix']))

    def test_control_only_model_does_not_gain_a_round_robin_rate(self):
        scores = [summary_score(index) for index in range(20)]
        scores += [summary_score(index, left='C', right='C') for index in range(20)]
        summary = versus.summarize_scores(scores)
        control = next(row for row in summary['model_summary'] if row['model'] == 'C')
        self.assertEqual(control['resolved_games'], 0)
        self.assertEqual(control['mirror_controls']['resolved_games'], 40)
        self.assertIsNone(control['pairing_points_rate'])


if __name__ == '__main__':
    unittest.main()
