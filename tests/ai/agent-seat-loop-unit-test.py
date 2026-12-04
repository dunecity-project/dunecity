#!/usr/bin/env python3
"""Consumer-visible CLI-envelope, accounting and standing-plan progress regressions."""
import importlib.util
import json
from pathlib import Path
import unittest
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('seat_loop', Path(__file__).with_name('agent-seat-loop.py'))
loop = importlib.util.module_from_spec(spec)
spec.loader.exec_module(loop)


class AnalystBriefTests(unittest.TestCase):
    def test_brief_bound_counts_utf8_bytes_not_characters(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'brief.txt'
            path.write_text('é' * 2001)
            with self.assertRaisesRegex(ValueError, '4000 UTF-8 bytes'):
                loop.read_analyst_brief(path)

    def test_empty_brief_is_not_a_silent_third_arm(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / 'brief.txt'
            path.write_text(' \n\t')
            with self.assertRaisesRegex(ValueError, 'nonempty'):
                loop.read_analyst_brief(path)


class WindowGame:
    """An idle boundary followed by silence, including zero-funded native work."""
    def __init__(self, *, rejected=False, new_producer=False, blocked=False, urgent=False):
        self.rejected = rejected
        self.new_producer = new_producer
        self.blocked = blocked
        self.urgent = urgent
        self.first = True
        self.sent = []
        self.state = dict(game_id='g', turn_id=0, seconds=0, done=False, alerts=[],
                          builders=[dict(id=9, idle=False, options=[dict(item=18, at_unit_cap=False)])])

    def advance(self, seconds):
        self.state = dict(self.state, turn_id=self.state['turn_id'] + 1, alerts=[])
        if self.first:
            self.first = False
            self.state['seconds'] = 10
            self.state['builders'][0]['idle'] = not self.blocked
            self.state['alerts'] = [dict(event='placement_blocked' if self.blocked else 'builder_idle', id=9)]
            if self.urgent:
                self.state['alerts'].append(dict(event='harvester_lost', id=20))
            if self.new_producer:
                self.state['builders'].append(dict(id=10, idle=True, options=[dict(item=41, at_unit_cap=False)]))
                self.state['alerts'].append(dict(event='build_finished', id=10, item=7))
        else:
            self.state['seconds'] = min(1200, self.state['seconds'] + seconds)
        self.state['done'] = self.state['seconds'] == 1200
        return self.state

    def send_orders(self, orders):
        self.sent.append((self.state['turn_id'], orders))
        if self.rejected:
            return dict(results=[dict(ok=False, reason='invalid site')])
        self.state['builders'][0]['idle'] = False
        return dict(results=[dict(ok=True)])

    def get_state(self):
        return self.state


class HarnessReceipts(unittest.TestCase):
    def test_recovered_provider_error_does_not_discard_final_decision(self):
        raw = '\n'.join(json.dumps(row) for row in [
            dict(type='message_end', message=dict(role='assistant', stopReason='error', content=[],
                                                 errorMessage='turn_rate_limit_exceeded')),
            dict(type='message_end', message=dict(role='assistant', stopReason='stop', model='gpt-6-astra',
                 content=[dict(type='text', text='{"game_id":"g","turn_id":7,"orders":[]}')],
                 usage=dict(input=100, output=20, totalTokens=120)))])
        decision, usage, model = loop.decode_reply(raw, 'omp')
        self.assertEqual(decision['turn_id'], 7)
        self.assertEqual(model, 'gpt-6-astra')
        self.assertEqual(usage['totalTokens'], 120)
        with self.assertRaisesRegex(RuntimeError, 'turn_rate_limit_exceeded'):
            loop.decode_reply(raw.splitlines()[0], 'omp')

    def test_fenced_json_is_unwrapped_but_prose_and_nonobjects_are_not_admitted(self):
        raw = dict(result='```json\n{"game_id":"g","turn_id":8,"orders":[]}\n```',
                   modelUsage={'claude-sonnet-5-5': {}}, usage={'output_tokens': 12})
        decision, _, model = loop.decode_reply(json.dumps(raw), 'claude')
        self.assertEqual(decision['game_id'], 'g')
        self.assertEqual(model, 'claude-sonnet-5-5')
        for bad in ('Here is JSON: {}', '[]', raw['result'] + ' extra text'):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                loop.decision_json(bad)

    def test_format_error_keeps_usage_for_retry_accounting(self):
        raw = json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='stop',
                         model='claude-opus-5-5', content=[dict(type='text', text='Explanation\n\n{"orders":[]}')],
                         usage=dict(input=4, output=215, totalTokens=10206))))
        with self.assertRaises(loop.DecisionFormatError) as caught:
            loop.decode_reply(raw, 'omp')
        self.assertEqual(caught.exception.usage['totalTokens'], 10206)
        self.assertEqual(caught.exception.model, 'claude-opus-5-5')

    def test_standing_rejection_waits_for_revision_without_skipping_agent_choice(self):
        state = dict(builders=[dict(id=9, idle=True, options=[dict(item=41, at_unit_cap=False),
                                                            dict(item=36, at_unit_cap=False)])])
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='queue', item=41), dict(op='queue', item=36)])], state)
        orders = plan.ready(state)
        plan.accept(orders, [dict(ok=False, reason='site or production state changed')])
        self.assertEqual(plan.ready(state), [])
        self.assertEqual(plan.context()[0]['orders'][0]['item'], 41)
        plan.update([dict(builder=9, orders=[dict(op='queue', item=36)])], state)
        orders = plan.ready(state)
        self.assertEqual(orders[0]['item'], 36)
        plan.accept(orders, [dict(ok=True)])
        self.assertEqual(plan.ready(state), [])

    def test_standing_unavailable_head_is_not_substituted_and_dead_producer_is_retired(self):
        state = dict(builders=[dict(id=9, idle=True, options=[dict(item=36, at_unit_cap=False)])])
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='queue', item=41), dict(op='queue', item=36)])], state)
        self.assertEqual(plan.ready(state), [])
        with self.assertRaisesRegex(ValueError, 'owned producer'):
            plan.update([dict(builder=10, orders=[dict(op='queue', item=36)])], state)
        self.assertEqual(plan.context()[0]['orders'][0]['item'], 41)
        self.assertEqual(plan.ready(dict(builders=[])), [])
        self.assertEqual(plan.context(), [])

    def test_automatic_rejection_waits_for_timer_without_retrying_the_head(self):
        game = WindowGame(rejected=True)
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='plan', item=18, at=[2, 2])])], game.state)
        automatic = []
        state, _ = loop.advance_window(game, game.state, 30, 30, wake_policy='idle',
                                       standing=plan, automatic=automatic)
        self.assertFalse(state['done'])
        self.assertEqual(state['seconds'], 30)
        self.assertGreater(state['turn_id'], automatic[0]['turn_id'])
        self.assertEqual(plan.context()[0]['blocked_reason'], 'invalid site')
        self.assertEqual(plan.context()[0]['orders'][0]['at'], [2, 2])
        self.assertEqual(len(game.sent), 1)  # Neither a silent retry nor a substituted site.

    def test_automatic_batch_does_not_swallow_an_unplanned_new_producer(self):
        game = WindowGame(new_producer=True)
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='plan', item=18, at=[2, 2])])], game.state)
        automatic = []
        state, _ = loop.advance_window(game, game.state, 30, 30, wake_policy='idle',
                                       standing=plan, automatic=automatic)
        self.assertFalse(state['done'])
        self.assertLessEqual(state['seconds'], 11)
        self.assertGreater(state['turn_id'], automatic[0]['turn_id'])
        self.assertTrue(next(b for b in state['builders'] if b['id'] == 10)['idle'])
        self.assertEqual(len(game.sent), 1)  # The loop did not choose production for builder 10.

    def test_blocked_native_placement_is_an_idle_equivalent_wake(self):
        game = WindowGame(blocked=True)
        state, _ = loop.advance_window(game, game.state, 30, 30, wake_policy='idle')
        self.assertFalse(state['done'])
        self.assertEqual(state['seconds'], 30)
        self.assertEqual(game.sent, [])

    def test_automatic_batch_preserves_an_urgent_all_mode_wake(self):
        game = WindowGame(urgent=True)
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='plan', item=18, at=[2, 2])])], game.state)
        automatic = []
        state, _ = loop.advance_window(game, game.state, 120, 120, standing=plan, automatic=automatic)
        self.assertLessEqual(state['seconds'], 11)
        self.assertGreater(state['turn_id'], automatic[0]['turn_id'])
        self.assertEqual(len(game.sent), 1)

    def test_combat_loss_storm_cannot_rewake_a_rejected_repair(self):
        class BattleNoise(WindowGame):
            def advance(self, seconds):
                self.state = dict(self.state, turn_id=self.state['turn_id'] + 1,
                                  seconds=self.state['seconds'] + 1,
                                  alerts=[dict(event='object_lost', id=1000 + self.state['turn_id'], item=36)])
                return self.state
        game = BattleNoise()
        cadence = loop.DecisionCadence()
        cadence.record([dict(op='repair', builder=9)],
                       [dict(ok=False, reason='repair needs a damaged, non-repairing building and credits')], decision=True)
        state, segments = loop.advance_window(game, game.state, 60, 60, cadence=cadence)
        self.assertEqual(state['seconds'], 60)
        self.assertEqual(segments, 60)
        self.assertEqual(cadence.context()[0]['order'], dict(op='repair', builder=9))
        self.assertIn('non-repairing', cadence.context()[0]['reason'])
        self.assertEqual(game.sent, [])

    def test_real_decision_gap_applies_only_to_nonurgent_wakes(self):
        cadence = loop.DecisionCadence()
        cadence.last_started = 100
        with patch.object(loop.time, 'monotonic', side_effect=[102, 105]), patch.object(loop.time, 'sleep') as sleep:
            self.assertEqual(cadence.pace(5), 3)
            sleep.assert_called_once_with(3)
        cadence.urgent = True
        with patch.object(loop.time, 'monotonic', return_value=106), patch.object(loop.time, 'sleep') as sleep:
            self.assertEqual(cadence.pace(5), 0)
            sleep.assert_not_called()

    def test_compact_counts_execute_the_chosen_sequence_exactly_then_stop(self):
        state = dict(builders=[dict(id=9, idle=True, options=[dict(item=41, at_unit_cap=False),
                                                            dict(item=36, at_unit_cap=False)])])
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='queue', item=41, count=6),
                                           dict(op='queue', item=36, count=4)])], state)
        emitted = []
        for remaining in range(9, -1, -1):
            orders = plan.ready(state)
            self.assertEqual(len(orders), 1)
            self.assertNotIn('count', orders[0])  # Native queue means exactly one unit.
            emitted.append(orders[0]['item'])
            plan.accept(orders, [dict(ok=True)])
            self.assertEqual(sum(o.get('count', 1) for row in plan.context() for o in row['orders']), remaining)
        self.assertEqual(emitted, [41] * 6 + [36] * 4)
        self.assertEqual(plan.ready(state), [])

    def test_invalid_counts_do_not_partially_replace_existing_future_intent(self):
        state = dict(builders=[dict(id=i, idle=True, options=[]) for i in (9, 10)])
        plan = loop.StandingPlan()
        plan.update([dict(builder=9, orders=[dict(op='queue', item=41, count=3)])], state)
        before = plan.context()
        bad_orders = [[dict(op='queue', item=41, count=count)] for count in (True, 0, 11)]
        bad_orders += [[dict(op='queue', item=41, count=6), dict(op='queue', item=36, count=5)],
                       [dict(op='plan', item=18, at=[2, 2], count=2)]]
        for orders in bad_orders:
            with self.subTest(orders=orders), self.assertRaises(ValueError):
                plan.update([dict(builder=9, orders=[dict(op='queue', item=41, count=2)]),
                             dict(builder=10, orders=orders)], state)
            self.assertEqual(plan.context(), before)

    def test_format_correction_uses_same_state_and_keeps_both_receipts(self):
        state = dict(game_id='g', turn_id=47, seconds=754, economy={}, partner={}, builders=[], refineries=[])
        decision = dict(game_id='g', turn_id=47, orders=[dict(op='queue', builder=94, item=41)])
        def raw(text):
            return json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='stop',
                              model='claude-opus-5-5', content=[dict(type='text', text=text)],
                              usage=dict(input=10, output=20, totalTokens=30))))
        args = SimpleNamespace(command=None, engine='omp', model='anthropic/claude-opus-5-5',
                               effort='low', agent_timeout=5, planning_guidance='baseline', observation_detail=6)
        with TemporaryDirectory() as directory, patch.object(loop, 'run_command',
                side_effect=[(raw('Explanation\\n\\n' + json.dumps(decision)), 1.0),
                             (raw(json.dumps(decision)), 2.0)]) as run:
            orders, metadata = loop.invoke(args, state, Path(directory), '')
        self.assertEqual(orders, decision['orders'])
        self.assertEqual(run.call_count, 2)
        self.assertEqual(metadata['latency_seconds'], 3)
        self.assertEqual(sum(a['tokens']['totalTokens'] for a in metadata['attempts']), 60)
        self.assertEqual(state['turn_id'], 47)

    def test_wrong_game_identity_gets_one_correction_without_rewriting_or_accepting_it(self):
        state = dict(game_id='b729bca622b847a2a76d426faebed6d7', turn_id=43, seconds=539,
                     economy={}, partner={}, builders=[], refineries=[])
        valid = dict(game_id=state['game_id'], turn_id=43, orders=[])
        wrong = dict(valid, game_id='b729bca622847a2a76d426faebed6d7')
        def raw(decision):
            return json.dumps(dict(type='message_end', message=dict(role='assistant', stopReason='stop',
                model='gpt-6.1-sol', content=[dict(type='text', text=json.dumps(decision))],
                usage=dict(input=10, output=20, totalTokens=30))))
        args = SimpleNamespace(command=None, engine='omp', model='openai-codex/gpt-6.1-sol',
                               effort='low', agent_timeout=5, planning_guidance='baseline', observation_detail=6)
        with TemporaryDirectory() as directory, patch.object(loop, 'run_command',
                side_effect=[(raw(wrong), 1.0), (raw(valid), 2.0)]) as run:
            orders, metadata = loop.invoke(args, state, Path(directory), '')
        self.assertEqual(orders, [])
        self.assertEqual(len(metadata['attempts']), 2)
        self.assertEqual(sum(a['tokens']['totalTokens'] for a in metadata['attempts']), 60)
        self.assertIn(state['game_id'], run.call_args.args[0][-1])
        self.assertEqual(state['turn_id'], 43)
        with TemporaryDirectory() as directory, patch.object(loop, 'run_command',
                side_effect=[(raw(wrong), 1.0), (raw(wrong), 2.0)]):
            with self.assertRaises(loop.DecisionFormatError) as caught:
                loop.invoke(args, state, Path(directory), '')
        self.assertEqual(len(caught.exception.attempts), 2)

    def test_oversized_standing_queue_gets_one_format_correction_before_commit(self):
        state = dict(game_id='g', turn_id=4, seconds=0, economy={}, partner={}, refineries=[],
                     builders=[dict(id=9, idle=True, options=[dict(item=41, at_unit_cap=False)])])
        invalid = dict(game_id='g', turn_id=4, orders=[], standing_plan=[
            dict(builder=9, orders=[dict(op='queue', item=41, count=11)])])
        valid = dict(invalid, standing_plan=[dict(builder=9, orders=[dict(op='queue', item=41, count=2)])])
        def raw(decision):
            return json.dumps(dict(result=json.dumps(decision), usage=dict(input_tokens=10, output_tokens=20),
                                   modelUsage={'claude-haiku-5-5': {}}))
        args = SimpleNamespace(command=None, engine='claude', model='claude-haiku-5-5', effort='low',
                               agent_timeout=5, planning_guidance='baseline', observation_detail=6)
        plan = loop.StandingPlan()
        with TemporaryDirectory() as directory, patch.object(loop, 'run_command',
                side_effect=[(raw(invalid), 1.0), (raw(valid), 2.0)]):
            _, metadata = loop.invoke(args, state, Path(directory), '', standing=plan)
        self.assertEqual(plan.ready(state), [dict(op='queue', item=41, builder=9)])
        self.assertEqual(len(metadata['attempts']), 2)
        self.assertIn('at most ten', metadata['attempts'][0]['error'])
        self.assertEqual(sum(a['tokens']['input_tokens'] for a in metadata['attempts']), 20)

    def test_direct_api_format_correction_preserves_both_paid_receipts(self):
        state = dict(game_id='g', turn_id=7, seconds=0, economy={}, partner={}, builders=[], refineries=[])
        decision = dict(game_id='g', turn_id=7, orders=[dict(op='queue', builder=9, item=41)])
        usage = dict(input_tokens=20, output_tokens=30, total_tokens=50, cost_usd=.000042)
        client = SimpleNamespace()
        args = SimpleNamespace(command=None, engine='minimax', model='MiniMax-M4', effort='low',
                               agent_timeout=5, planning_guidance='baseline', observation_detail=6,
                               minimax_client=client)
        with TemporaryDirectory() as directory, patch.object(client, 'complete', create=True,
                side_effect=[('Here is the decision: ' + json.dumps(decision), usage, 'MiniMax-M4', 1.0),
                             (json.dumps(decision), usage, 'MiniMax-M4', 2.0)]) as call:
            orders, metadata = loop.invoke(args, state, Path(directory), '')
        self.assertEqual(orders, decision['orders'])
        self.assertEqual(call.call_count, 2)
        self.assertEqual(sum(a['tokens']['cost_usd'] for a in metadata['attempts']), .000084)
        self.assertEqual(state['turn_id'], 7)

    def test_direct_api_transport_failure_is_recorded_without_replaying_the_request(self):
        state = dict(game_id='g', turn_id=7, seconds=0, economy={}, partner={}, builders=[], refineries=[])
        client = SimpleNamespace()
        args = SimpleNamespace(command=None, engine='minimax', model='MiniMax-M4', effort='low',
                               agent_timeout=5, planning_guidance='baseline', observation_detail=6,
                               minimax_client=client)
        with TemporaryDirectory() as directory, patch.object(client, 'complete', create=True,
                side_effect=TimeoutError('socket deadline')) as call:
            with self.assertRaises(TimeoutError) as caught:
                loop.invoke(args, state, Path(directory), '')
        self.assertEqual(call.call_count, 1)
        self.assertEqual(len(caught.exception.attempts), 1)
        self.assertEqual(state['turn_id'], 7)

    def test_reasoning_only_api_reply_uses_format_correction_and_keeps_both_charges(self):
        import io
        from agent_seat_minimax import MiniMaxClient
        state = dict(game_id='g', turn_id=7, seconds=0, economy={}, partner={}, builders=[], refineries=[])
        decision = dict(game_id='g', turn_id=7, orders=[dict(op='queue', builder=9, item=41)])
        usage = dict(prompt_tokens=100, completion_tokens=10, total_tokens=110,
                     prompt_tokens_details=dict(cached_tokens=20))
        first = dict(model='MiniMax-M4', usage=usage, choices=[dict(message=dict(reasoning_content='planning'))])
        second = dict(model='MiniMax-M4', usage=usage, choices=[dict(message=dict(content=json.dumps(decision)))])
        with TemporaryDirectory() as directory:
            root = Path(directory)
            args = SimpleNamespace(command=None, engine='minimax', model='MiniMax-M4', effort='low',
                                   agent_timeout=5, planning_guidance='baseline', observation_detail=6,
                                   minimax_client=MiniMaxClient('unit-secret', root / 'spend.json'))
            with patch('agent_seat_minimax.urllib.request.urlopen',
                       side_effect=[io.BytesIO(json.dumps(first).encode()), io.BytesIO(json.dumps(second).encode())]):
                orders, metadata = loop.invoke(args, state, root, '')
            ledger = json.loads((root / 'spend.json').read_text())
        self.assertEqual(orders, decision['orders'])
        self.assertEqual(len(metadata['attempts']), 2)
        self.assertEqual(ledger['spent_nusd'], 192000)
        self.assertEqual(ledger['games']['g']['calls'], 2)

    def test_cache_tokens_are_not_omitted_or_double_counted(self):
        claude = loop.token_counts(dict(input_tokens=2, output_tokens=30, cache_creation_input_tokens=3362,
                                        cache_read_input_tokens=649))
        codex = loop.token_counts(dict(input_tokens=23972, output_tokens=20, cached_input_tokens=12288))
        self.assertEqual(claude['total'], 4043)
        self.assertEqual(codex['total'], 23992)
        self.assertIsNone(loop.token_counts(None))

    def test_games_share_a_subscription_start_clock_without_spending_simulation_time(self):
        now = [100.]
        def sleep(seconds):
            now[0] += seconds
        with TemporaryDirectory() as directory, patch.object(loop.time, 'time', side_effect=lambda: now[0]), patch.object(loop.time, 'sleep', side_effect=sleep):
            clock = Path(directory) / 'clock'
            loop.pace_model_start(clock, 10)
            self.assertEqual(now[0], 100.)
            now[0] = 103.
            loop.pace_model_start(clock, 10)
            self.assertEqual(now[0], 110.)
            now[0] = 112.
            loop.pace_model_start(clock, 10)
            self.assertEqual(now[0], 120.)
            self.assertEqual(float(clock.read_text()), 120.)


if __name__ == '__main__':
    unittest.main()
