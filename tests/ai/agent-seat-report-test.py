#!/usr/bin/env python3
"""Decision-period accounting, logistics exclusions, order outcomes and fog withholding."""
from copy import deepcopy
import unittest
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
from unittest.mock import patch
from agent_seat_report import ManagementReport, compact_state, fighting


def state():
    return dict(turn_id=0, cycle=0, seconds=0, done=False, outcome='running', fog=False,
        match=dict(remaining_seconds=1200), tech_level=4, research=dict(target=0, remaining_cycles=0),
        economy=dict(credits=500, spice_delivered=0, tax_received=0, spent_total=0, military_spent=0,
                     refineries=1, harvesters=1, army_value_built=0, power=[100, 60], capacity=1000),
        management=dict(events=[], building_spent=0, combat_types={}, army_value=200),
        fleet=dict(completed_trips=0, trip_mean_seconds=None),
        production_time={'9': dict(idle_seconds=0, available_seconds=0)},
        partner=dict(posture=0, ownership={'army.control': 'quantbot'}, readiness=dict(
            last_hold_reason='not_checked', last_check_age_seconds=None, next_check_seconds=30)),
        army={'36': dict(name='Quad', count=1, value=200)},
        unit_stats=dict(types={'36': dict(name='Quad', built=0, lost=0)}),
        buildings=[dict(id=9, item=7, name='Light Factory', hp=100, max_hp=100, at=[1, 1], repairing=False)],
        builders=[dict(id=9, name='Light Factory', idle=True, hp=100, max_hp=100, hold=False,
            upgrade=0, upgrade_cost=200, queue=[], options=[dict(item=36, name='Quad', cost=200,
            base_seconds=20, at_unit_cap=False)], build_speed=1)],
        refineries=[], harvesters=[], enemy_army={}, enemy_buildings=[])


def event(kind, name='Quad', item=36, **extra):
    return dict(event=kind, id=100, cycle=100, name=name, item=item, price=200, at=[12, 7],
                structure=False, military=True, harvester=False, **extra)


class ReportDeltas(unittest.TestCase):
    def test_period_is_since_decision_not_last_native_advance_and_trend_has_prior_periods(self):
        first = state()
        report = ManagementReport(first)
        report.render(first)
        second = deepcopy(first)
        second.update(turn_id=17, seconds=60, cycle=3750)
        second['economy'].update(spice_delivered=300, spent_total=180, military_spent=70, credits=620)
        second['management']['building_spent'] = 80
        second['production_time']['9'].update(idle_seconds=8, available_seconds=60)
        text = report.render(second, 'Reach two refineries', goals=[dict(metric='refineries', target=2)])
        self.assertIn('period 60.0s', text)
        self.assertIn('income 300 (300/min; previous none; game 300/min; total 300)', text)
        self.assertIn('Spent economy/military/buildings 30/70/80', text)
        self.assertIn('idle 8.0s (total 8.0s)', text)
        self.assertIn('Goal refineries >= 2: 1 (not yet met)', text)
        third = deepcopy(second)
        third.update(turn_id=31, seconds=120, cycle=7500)
        third['economy']['spice_delivered'] = 900
        third['fleet'].update(completed_trips=2, trip_mean_seconds=47)
        text = report.render(third)
        self.assertIn('income 600 (600/min; previous 300; game 450/min; total 900)', text)
        self.assertIn('Harvester trips 2, mean 47s', text)

    def test_delivery_departures_and_free_harvesters_are_not_battle_losses_or_paid_builds(self):
        before = state()
        after = deepcopy(before)
        after['management']['events'] = [
            event('delivery_departed', 'Carryall', 27),
            event('added', 'Harvester', 28, **{}),
            event('produced', builder=9, ordered_item=36),
            event('lost'),
            event('lost', 'Carryall', 27)]  # An actually lost owned carrier must still count.
        after['management']['events'][1]['harvester'] = True
        text, metrics = fighting(after, before)
        self.assertEqual(metrics['units_by_type']['Quad'], dict(built=1, lost=1))
        self.assertEqual(metrics['units_by_type']['Carryall'], dict(lost=1))
        self.assertNotIn('Harvester', metrics['units_by_type'])
        self.assertEqual(metrics['lost_value'], 400)
        self.assertIn('Quad at 12,7', text)
        report = ManagementReport(before).render(after)
        self.assertIn('Harvesters 1: +1/-0 (total +1/-0)', report)

    def test_visible_combat_only_and_fog_never_reveals_commander_enemy_gate(self):
        before = state()
        after = deepcopy(before)
        after['fog'] = True
        after['partner']['readiness'].update(last_hold_reason='outnumbered_hidden_army', required_military_value=99999)
        after['management']['combat_types'] = {'36': dict(name='Quad', damage_value=150, damage_hp=80,
            kills=1, buildings_killed=0, killed_value=300)}
        after['enemy_hidden_total'] = 99999  # Not an input to combat accounting.
        text, metrics = fighting(after, before)
        self.assertIn('visible targets at the hit only', text)
        self.assertIn('enemy-derived reason withheld by fog', text)
        self.assertNotIn('99999', text)
        self.assertNotIn('outnumbered_hidden_army', text)
        self.assertEqual(metrics['kills'], 1)
        self.assertEqual(metrics['killed_value'], 300)
        self.assertEqual(metrics['exchange_ratio'], None)
        projected = compact_state(after)
        self.assertNotIn('readiness', projected['partner'])

    def test_orders_distinguish_actual_completion_progress_and_rejection(self):
        before = state()
        report = ManagementReport(before)
        report.ordered(before, [dict(op='queue', builder=9, item=36), dict(op='queue', builder=9, item=36),
                              dict(op='plan', builder=9, item=10, at=[2, 2])],
                       [dict(ok=True), dict(ok=True), dict(ok=False, reason='reserved overlap')])
        after = deepcopy(before)
        after['builders'][0]['queue'] = [dict(item=36, cost=200, funded_credits=100, sequence=1)]
        after['management']['events'] = [event('produced', builder=9, ordered_item=36)]
        text = report.render(after)
        self.assertIn('queue Quad: completed', text)
        self.assertIn('queue Quad: in progress 50%, ETA 10s', text)
        self.assertIn('rejected: reserved overlap', text)
        blocked = deepcopy(after)
        blocked['economy']['credits'] = 0
        text = report.render(blocked)
        self.assertIn('in progress 50%, ETA n/as, blocked: cash', text)
        self.assertNotIn('rejected: reserved overlap', text)  # A rejection is not retried or repeated forever.

    def test_mcv_deployment_receipts_keep_unit_identity_and_native_rejection(self):
        current = state()
        report = ManagementReport(current)
        report.ordered(current, [dict(op='deploy', unit=1), dict(op='deploy', unit=2)],
                       [dict(ok=True), dict(ok=False, reason='deployment footprint blocked')])
        text = report.render(current)
        self.assertIn('#1 deploy: completed (native command applied)', text)
        self.assertIn('#2 deploy: rejected: deployment footprint blocked', text)

    def test_cancelling_an_initial_producer_queue_does_not_retire_an_mcv_deployment(self):
        current = state()
        current['builders'][0]['queue'] = [dict(item=36, cost=200, funded_credits=20, sequence=1)]
        report = ManagementReport(current)
        report.ordered(current, [dict(op='deploy', unit=1), dict(op='cancel', builder=9, item=36)],
                       [dict(ok=True), dict(ok=True)])
        text = report.render(current)
        self.assertIn('#1 deploy: completed (native command applied)', text)
        self.assertIn('#9 cancel Quad: completed (native command applied)', text)

    def test_squad_completion_counts_one_order_and_starting_queue_is_ahead(self):
        before = state()
        before['builders'][0]['queue'] = [dict(item=36, cost=200, funded_credits=0, sequence=1)]
        report = ManagementReport(before)
        report.ordered(before, [dict(op='queue', builder=9, item=36)], [dict(ok=True)])
        after = deepcopy(before)
        after['management']['events'] = [event('produced', builder=9, ordered_item=36) for _ in range(3)]
        text = report.render(after)
        self.assertNotIn('queue Quad: completed', text)
        for e in after['management']['events']:
            e['cycle'] = 200
        # Two separate delivery cycles establish two completed queue items, not three soldiers.
        after['management']['events'].append(event('produced', builder=9, ordered_item=36))
        text = report.render(after)
        self.assertIn('queue Quad: completed', text)

    def test_lifetime_combat_delta_and_building_loss_reconcile(self):
        before = state()
        before['management']['combat_types'] = {'36': dict(name='Quad', damage_value=50, damage_hp=20,
            kills=1, buildings_killed=0, killed_value=200)}
        after = deepcopy(before)
        after['management']['combat_types']['36'].update(damage_value=150, damage_hp=80, kills=2, killed_value=500)
        lost = event('lost', 'Refinery', 10)
        lost.update(structure=True, military=False, price=400)
        after['management']['events'] = [lost]
        text, metrics = fighting(after, before)
        self.assertIn('kills 1 (total 2)', text)
        self.assertIn('damage 60 HP/100 credits', text)
        self.assertIn('Value killed/lost 300/400 (total 500/400); exchange 0.75 (total 1.25)', text)
        self.assertEqual(metrics['buildings_lost'], 1)

    def test_prepaid_import_does_not_become_cash_blocked_and_waits_for_delivery(self):
        current = state()
        producer = current['builders'][0]
        producer.update(shipment_awaits_dispatch=True, shipment_seconds=30)
        current['economy']['credits'] = 0
        queue = dict(item=36, cost=200, funded_credits=200, sequence=1)
        text = ManagementReport.progress(producer, queue, current)
        self.assertIn('paid 100%', text)
        self.assertIn('blocked: awaiting dispatch', text)
        producer['shipment_awaits_dispatch'] = False
        self.assertIn('delivery ETA at least 32s (plus carrier transit)', ManagementReport.progress(producer, queue, current))

    def test_repair_uses_observed_rate_and_research_uses_native_cycle_progress(self):
        before = state()
        before['buildings'][0]['hp'] = 50
        report = ManagementReport(before)
        report.ordered(before, [dict(op='repair', builder=9), dict(op='research', builder=9)],
                       [dict(ok=True), dict(ok=True)])
        after = deepcopy(before)
        after['seconds'] = 10
        after['buildings'][0]['hp'] = 75
        after['buildings'][0]['repairing'] = True
        after['research'].update(target=5, remaining_cycles=300, total_cycles=600)
        text = report.render(after)
        self.assertIn('repair: in progress 75% HP, ETA 10s', text)
        self.assertIn('research: in progress 50%, ETA 5s', text)

    def test_cancel_and_requeue_does_not_credit_the_cancelled_order_with_the_replacement(self):
        before = state()
        report = ManagementReport(before)
        order = dict(op='queue', builder=9, item=36)
        report.ordered(before, [order], [dict(ok=True)])
        queued = deepcopy(before)
        queued['builders'][0]['queue'] = [dict(item=36, cost=200, funded_credits=20, sequence=1)]
        report.render(queued)
        report.ordered(queued, [dict(op='cancel', builder=9, item=36), order], [dict(ok=True), dict(ok=True)])
        after = deepcopy(before)
        after['management']['events'] = [event('produced', builder=9, ordered_item=36)]
        text = report.render(after)
        self.assertIn('queue Quad: cancelled by agent', text)
        self.assertIn('queue Quad: completed', text)
        self.assertNotIn('completion not observed', text)

    def test_repair_stop_is_not_reported_as_productive_work_even_after_cash_returns(self):
        before = state()
        before['buildings'][0]['hp'] = 50
        report = ManagementReport(before)
        report.ordered(before, [dict(op='repair', builder=9)], [dict(ok=True)])
        after = deepcopy(before)
        receipt = event('repair_stopped', 'Light Factory', 7)
        receipt.update(id=9, reason='credits fell below native repair minimum (5)')
        after['management']['events'] = [receipt]
        text = report.render(after)
        self.assertIn('stopped: credits fell below native repair minimum (5); reissue repair to resume', text)
        self.assertNotIn('repair: in progress', text)

    def test_completed_repair_remains_complete_if_the_building_is_damaged_again(self):
        before = state()
        before['buildings'][0]['hp'] = 50
        report = ManagementReport(before)
        report.ordered(before, [dict(op='repair', builder=9)], [dict(ok=True)])
        after = deepcopy(before)
        receipt = event('repair_completed', 'Light Factory', 7)
        receipt['id'] = 9
        after['management']['events'] = [receipt]
        text = report.render(after)
        self.assertIn('repair: completed', text)

    def test_rounded_full_hp_is_not_a_native_repair_completion(self):
        before = state()
        before['buildings'][0]['hp'] = 50
        report = ManagementReport(before)
        report.ordered(before, [dict(op='repair', builder=9)], [dict(ok=True)])
        after = deepcopy(before)
        after['buildings'][0].update(hp=100, repairing=True)
        self.assertIn('repair: in progress 100%', report.render(after))
        after = deepcopy(after)
        after['buildings'][0]['repairing'] = False
        receipt = event('repair_stopped', 'Light Factory', 7)
        receipt.update(id=9, reason='credits fell below native repair minimum (5)')
        after['management']['events'] = [receipt]
        self.assertIn('repair: stopped:', report.render(after))

    def test_house_carryall_departure_counter_does_not_leak_back_into_model_army_losses(self):
        current = state()
        current['army']['27'] = dict(name='Carryall', count=1, value=800, lost=9)
        projected = compact_state(current)
        self.assertEqual(projected['army']['27']['count'], 1)
        self.assertEqual(projected['army']['27']['value'], 800)
        self.assertNotIn('lost', projected['army']['27'])

    def test_compaction_keeps_nonredundant_funding_and_fleet_observations(self):
        current = state()
        current['economy'].update(harvester_seconds=120, spice_per_harvester_minute=150, storage_lost=30, sale_received=50)
        current['fleet'].update(open_trips=2, trip_min_seconds=40, occupied_bay_seconds=60)
        current['production_lanes'] = {'heavy': dict(policy_factory_target=2, target_basis='advisory policy', busy=1)}
        projected = compact_state(current)
        self.assertEqual(projected['economy']['spice_per_harvester_minute'], 150)
        self.assertEqual(projected['economy']['storage_lost'], 30)
        self.assertEqual(projected['economy']['sale_received'], 50)
        self.assertEqual(projected['fleet']['open_trips'], 2)
        self.assertEqual(projected['fleet']['trip_min_seconds'], 40)
        self.assertEqual(projected['production_lanes']['heavy']['policy_factory_target'], 2)
        self.assertNotIn('completed_trips', projected['fleet'])
        self.assertNotIn('unit_stats', projected)

    def test_army_controller_does_not_change_fighting_accounting(self):
        before, after = state(), state()
        text, metrics = fighting(after, before)
        after['partner']['ownership']['army.control'] = 'agent'
        self.assertEqual(fighting(after, before), (text, metrics))


class McvCollectionEdges(unittest.TestCase):
    @staticmethod
    def driver():
        spec = importlib.util.spec_from_file_location('mcv_report_edges', Path(__file__).with_name('mcv-rush-cases.py'))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def test_air_enabled_mcv_switches_keep_explicit_off_and_on_profiles(self):
        driver = self.driver()
        script = (driver.ROOT / 'scripts/air-dev-install.sh').read_text()
        dev = driver.shlex.split(driver.re.search(r'DEV_SWITCHES=\((.*?)\)', script, driver.re.S).group(1))
        self.assertTrue(set(driver.SWITCHES).isdisjoint(dev))
        baseline = set(dev) - set(driver.SWITCHES)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            probe = root / 'probe'
            probe.write_bytes(b'profile-only fixture, never executed')
            runtime = root / 'runtime.json'
            runtime.write_text(json.dumps(dict(probe=str(probe), probe_sha256=driver.sha(probe))))
            args = SimpleNamespace(results=root / 'results', runtime=runtime)
            with patch.object(driver, 'MAPS', ()):
                driver.prepare(args)
            recorded = json.loads((args.results / 'inputs.json').read_text())['air_switches']
            self.assertEqual(set(recorded), baseline)
            self.assertTrue(set(recorded).isdisjoint(driver.SWITCHES))
            for arm in ('off', 'on'):
                profile = driver.configparser.ConfigParser()
                profile.optionxform = str
                profile.read(args.results / 'inputs' / (arm + '.ini'))
                expected = dict.fromkeys(baseline, '1')
                expected.update(dict.fromkeys(driver.SWITCHES, str(int(arm == 'on'))))
                self.assertEqual(dict(profile['Force Concentration']), expected)

    def test_explicit_runtime_selects_every_child_output_directory(self):
        driver = self.driver()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            runtime = root / 'runtime.json'
            runtime.write_text(json.dumps({'source': 'native-pin-not-script-head'}))
            args = SimpleNamespace(root=root, results=root / 'native-pin-not-script-head',
                                   source_pin='native-pin-not-script-head', runtime=runtime, build_dir=root / 'build',
                                   cell=None)
            def child(command, **unused):
                # No game: model only the real CLI's source-pin/output routing.
                pin = json.loads(Path(command[command.index('--runtime') + 1]).read_text())['source'] \
                    if '--runtime' in command else 'script-head'
                index = int(command[command.index('--cell') + 1])
                output = root / pin / 'screen' / driver.cell_spec(index)['id'] / 'rows.json'
                output.parent.mkdir(parents=True, exist_ok=True)
                output.write_text('[]')
                return SimpleNamespace(returncode=0)
            with patch.object(driver, 'prepare'), patch.object(driver.subprocess, 'run', side_effect=child) as run, \
                    contextlib.redirect_stdout(io.StringIO()):
                driver.screen(args)
            self.assertEqual(run.call_count, 12)
            self.assertTrue(all((args.results / 'screen' / driver.cell_spec(i)['id'] / 'rows.json').is_file()
                                for i in range(12)))
            self.assertFalse((root / 'script-head').exists())

    def test_pre12_victory_is_incomparable_not_a_future_cy_loss(self):
        driver = self.driver()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for index in range(12):
                case = driver.cell_spec(index)
                rows = []
                for comparison in ('ordinary', 'pressure6', 'pressure10'):
                    for arm in driver.ARMS:
                        censored = index == 0 and comparison == 'pressure6' and arm == 'on'
                        quantbot = dict(army_value_at_minutes={'3': 1500, '5': 1500, '8': 1500}, first_main_wave={'seconds': 400},
                            income_at_minutes={'10': {'gross_received': 1000}},
                            survival_at_minutes={'8': {'construction_yards': 1},
                                                 '12': None if censored else {'construction_yards': 1}})
                        rows.append(dict(case=case, comparison=comparison, arm=arm, quantbot=quantbot,
                            quantbot_win=censored, opponent_early_wave_activated=True,
                            opponent_wave_recipe_fulfilled=True))
                output = root / 'screen' / case['id'] / 'rows.json'
                output.parent.mkdir(parents=True)
                output.write_text(json.dumps(rows))
            with contextlib.redirect_stdout(io.StringIO()), \
                    self.assertRaisesRegex(AssertionError, 'incomparable censored'):
                driver.report(SimpleNamespace(results=root))
            failures = json.loads((root / 'screen-report.json').read_text())['failures']
            self.assertFalse(any('CY12 regressed' in failure for failure in failures))

    def test_six_unit_still_requires_half_loss_reduction_not_ten_plus_ten(self):
        driver = self.driver()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for index in range(12):
                case = driver.cell_spec(index)
                rows = []
                for units in (6, 10):
                    for arm in driver.ARMS:
                        quantbot = dict(survival_at_minutes={'8': {'construction_yards': 1},
                            '12': {'construction_yards': int(index < 10)}})
                        rows.append(dict(case=case, comparison='pressure' + str(units), arm=arm, quantbot=quantbot,
                            quantbot_win=False, opponent_early_wave_activated=True, opponent_wave_recipe_fulfilled=True))
                output = root / 'defence' / case['id'] / 'rows.json'
                output.parent.mkdir(parents=True)
                output.write_text(json.dumps(rows))
            with contextlib.redirect_stdout(io.StringIO()), \
                    self.assertRaisesRegex(AssertionError, '6-unit:did not prevent half'):
                driver.report(SimpleNamespace(results=root), pressure_only=True)
            failures = json.loads((root / 'defence-report.json').read_text())['failures']
            self.assertEqual(len(failures), 1)
            self.assertTrue(failures[0].startswith('6-unit:did not prevent half'))

    def test_houseless_script_scores_native_actor_team_not_global_observer_loss(self):
        controller = self.driver().load_module('mcv_outcome_edges', Path(__file__).with_name('scripted_rusher.py'))
        terminal = dict(cycle=600, outcome='lost')
        summary = dict(final=[dict(event='game_summary', cycle=600, data=dict(winner_team=7,
            houses={'0': dict(team=3, alive=0), '1': dict(team=7, alive=1)}))])
        self.assertEqual(controller._native_outcome(summary, 1, terminal), 'won')
        self.assertEqual(controller._native_outcome(summary, 0, terminal), 'lost')
        data = summary['final'][0]['data']
        data['winner_team'] = -1  # Native elimination can precede global finalisation.
        self.assertEqual(controller._native_outcome(summary, 1, terminal), 'won')
        data['houses'] = {'0': dict(team=7, alive=1), '1': dict(team=3, alive=0)}
        self.assertEqual(controller._native_outcome(summary, 0, terminal), 'won')
        self.assertEqual(controller._native_outcome(summary, 1, terminal), 'lost')
        data['houses']['1']['alive'] = 1
        self.assertEqual(controller._native_outcome(summary, 0, dict(cycle=600, outcome='time_limit')), 'time_limit')
        with self.assertRaisesRegex(RuntimeError, 'without native team-elimination evidence'):
            controller._native_outcome(summary, 0, terminal)
        with self.assertRaisesRegex(RuntimeError, 'does not match the terminal cycle'):
            controller._native_outcome(summary, 0, dict(cycle=601, outcome='time_limit'))



if __name__ == '__main__':
    unittest.main()
