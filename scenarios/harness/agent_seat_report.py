"""Decision-to-decision management receipts, independent of army-control authority.

Only native owned-object events and visibility-filtered combat credits are used.
Accepted intent is never evidence of completion. ETAs assume current health/speed
and continuous funding; a cash/hold/cap/placement block has no finite ETA.
"""
from collections import Counter, defaultdict


def number(value):
    return 'n/a' if value is None else f'{value:.0f}'


def duration_text(seconds):
    return 'unknown' if seconds is None else f'{seconds:.0f}s'


def clock(seconds):
    if seconds is None:
        return 'no deadline'  # A game a player started runs until one side wins.
    return f'{int(seconds) // 60}:{int(seconds) % 60:02d}'


def events(state):
    return state['management']['events']


def completion_counts(state):
    # A squad is one order, even when it delivers several individual soldiers.
    return Counter((builder, item) for builder, item, cycle in {
        (e['builder'], e['ordered_item'], e['cycle']) for e in events(state) if e['event'] == 'produced'})


def military_value(state):
    return state['management']['army_value']


def fighting(state, before):
    """Pure combat/accounting section: does not consult a builder/fighter preset."""
    recent = events(state)[len(events(before)):]
    totals, period = defaultdict(Counter), defaultdict(Counter)
    for rows, target in ((events(state), totals), (recent, period)):
        for event in rows:
            kind = event['event']
            if kind not in ('produced', 'lost') or event.get('structure'):
                continue
            # 'added' free refinery harvesters and 'delivery_departed' are not builds/losses.
            target[event['name']]['built' if kind == 'produced' else 'lost'] += 1
    lines = []
    for name in sorted(totals.keys() | period.keys()):
        total, now = totals[name], period[name]
        lines.append(f"{name} built/lost {now['built']}/{now['lost']} (total {total['built']}/{total['lost']})")
    combat = state['management']['combat_types']
    old_combat = before['management']['combat_types']
    for key, row in combat.items():
        old = old_combat.get(key, {})
        delta = lambda field: row.get(field, 0) - old.get(field, 0)
        lines.append(f"{row['name']} kills {number(delta('kills'))} (total {number(row['kills'])}), "
                     f"building kills {number(delta('buildings_killed'))} (total {number(row['buildings_killed'])}), "
                     f"damage {number(delta('damage_hp'))} HP/{number(delta('damage_value'))} credits "
                     f"(total {number(row['damage_hp'])} HP/{number(row['damage_value'])} credits)")
    killed = sum(row['killed_value'] for row in combat.values())
    old_killed = sum(row['killed_value'] for row in old_combat.values())
    lost = sum(e['price'] for e in events(state) if e['event'] == 'lost')
    old_lost = sum(e['price'] for e in events(before) if e['event'] == 'lost')
    ratio = lambda k, l: f'{k / l:.2f}' if l else 'n/a (no losses)'
    losses = Counter(f"{e['name']} at {e['at'][0]},{e['at'][1]}" for e in recent if e['event'] == 'lost')
    buildings = Counter(e['name'] for e in recent if e['event'] == 'lost' and e['structure'])
    building_total = sum(e['event'] == 'lost' and e['structure'] for e in events(state))
    army, old_army = military_value(state), military_value(before)
    lines += [f"Value killed/lost {number(killed - old_killed)}/{number(lost - old_lost)} "
              f"(total {number(killed)}/{number(lost)}); exchange {ratio(killed - old_killed, lost - old_lost)} "
              f"(total {ratio(killed, lost)}).",
              f"Buildings lost {sum(buildings.values())} (total {building_total}); "
              f"loss locations: {', '.join(f'{name} x{count}' for name, count in losses.items()) or 'none'}.",
              f"Army replacement value {number(army)} vs {number(old_army)} ({army - old_army:+.0f})."]
    partner = state['partner']
    readiness = partner.get('readiness', {})
    reason = readiness.get('last_hold_reason', 'not_checked')
    if state['fog'] and reason not in ('repair_prerequisite', 'launched', 'not_checked'):
        reason = 'enemy-derived reason withheld by fog'
    posture = {0: 'offensive', 1: 'withdrawing', 2: 'recovering'}.get(partner.get('posture'), 'unobserved')
    hunting = state['management'].get('hunting_units', 0)
    action = f'attacking ({hunting} units on hunt)' if hunting else 'holding (no units on hunt)'
    lines.append(f"QuantBot {action}, posture {posture}: {reason}; check age "
                 f"{duration_text(readiness.get('last_check_age_seconds'))}, next check "
                 f"{duration_text(readiness.get('next_check_seconds'))}.")
    lines.append('Enemy kills/value/damage cover visible targets at the hit only; unseen losses are unknown.'
                 if state['fog'] else 'Kills/value/damage are native credited hostile hits; damage credits exclude kill bonuses.')
    return '\n'.join(lines), dict(kills=sum(row['kills'] for row in combat.values()),
        buildings_killed=sum(row['buildings_killed'] for row in combat.values()), killed_value=killed,
        lost_value=lost, exchange_ratio=killed / lost if lost else None, army_value=army,
        units_by_type={name: dict(counts) for name, counts in totals.items()}, buildings_lost=building_total)


def compact_state(state):
    """Keep actionable queues/options, sites, own positions/HP and visible enemies."""
    view = {key: value for key, value in state.items() if key not in (
        'management', 'unit_stats', 'production_time', 'production_lanes', 'fleet', 'losses', 'partner')}
    economy_keys = ('starting', 'stored', 'capacity', 'storage_full', 'overflow_headroom', 'power', 'city',
                    'sale_received', 'storage_lost', 'harvester_seconds', 'spice_per_harvester_minute')
    view['economy'] = {key: value for key, value in state['economy'].items() if key in economy_keys}
    view['partner'] = {key: value for key, value in state['partner'].items() if key in ('ownership', 'rally')}
    view['army'] = {key: {field: value for field, value in row.items() if field != 'lost'}
                    for key, row in state['army'].items()}
    view['builders'] = [{key: value for key, value in builder.items() if key not in (
        'idle', 'current_item', 'progress_credits', 'hold', 'upgrade_progress_credits', 'build_speed')}
        for builder in state['builders']]
    view['fleet'] = {key: value for key, value in state.get('fleet', {}).items() if key not in (
        'completed_trips', 'trip_mean_seconds', 'recent_trips', 'recent_trip_mean_seconds')}
    view['production_lanes'] = {lane: {key: value for key, value in row.items()
                                      if key in ('policy_factory_target', 'target_basis')}
                                for lane, row in state.get('production_lanes', {}).items()
                                if 'policy_factory_target' in row}
    return view


class ManagementReport:
    def __init__(self, initial):
        self.initial = self.before = initial
        self.pending = []
        self.rates = []
        self.metrics = {}

    def ordered(self, state, orders, results):
        counts = completion_counts(state)
        producers = {b['id']: b for b in state['builders']}
        queued = Counter((b['id'], q['item']) for b in state['builders'] for q in b['queue'])
        for order, result in zip(orders, results):
            row = dict(order=order, result=result, cycle=state['cycle'])
            producer = producers.get(order.get('builder'), {})
            op = order['op']
            if result['ok'] and op == 'queue':
                key = order['builder'], order['item']
                row['target'] = counts[key] + queued[key] + 1
                queued[key] += 1
            if result['ok'] and op == 'cancel':
                for pending in reversed(self.pending):
                    old = pending['order']
                    if not pending['result']['ok'] or pending.get('retired') or old.get('builder') != order['builder']:
                        continue
                    if 'plan_id' in order:
                        matches = pending['result'].get('plan_id') == order['plan_id']
                    else:
                        matches = old.get('item') == order.get('item') and old['op'] in ('queue', 'plan', 'build', 'place')
                        if old['op'] == 'queue':
                            matches = matches and pending['target'] > counts[old['builder'], old['item']]
                    if matches:
                        pending['retired'] = 'cancelled by agent'
                        break
                if 'item' in order:
                    queued[order['builder'], order['item']] -= 1
            if result['ok'] and op == 'upgrade':
                row['upgrade_target'] = producer['upgrade'] + 1
            if result['ok'] and op == 'research':
                row['tech_target'] = state['tech_level'] + 1
            if result['ok'] and op == 'repair':
                row['repair_start'] = next(b['hp'] for b in state['buildings'] if b['id'] == order['builder'])
                row['repair_seconds'] = state['seconds']
            self.pending.append(row)

    @staticmethod
    def progress(producer, queue, state):
        cost = queue['cost']
        fraction = min(1, queue.get('funded_credits', 0) / cost) if cost else 1
        option = next((o for o in producer['options'] if o['item'] == queue['item']), {})
        reason = queue.get('blocked_reason')
        if 'shipment_awaits_dispatch' in producer:
            reason = ('awaiting dispatch' if producer['shipment_awaits_dispatch'] else
                      'unit cap' if option.get('at_unit_cap') else None)
            eta = None if reason else producer['shipment_seconds'] + 2 * queue.get('sequence', 1)
            return (f"paid {fraction * 100:.0f}%, delivery ETA unknown, blocked: {reason}" if reason else
                    f"paid {fraction * 100:.0f}%, delivery ETA at least {number(eta)}s (plus carrier transit)")
        if not reason:
            reason = ('on hold' if producer['hold'] else 'unit cap' if option.get('at_unit_cap') else
                      'cash' if state['economy']['credits'] <= 0 and fraction < 1 else
                      'waiting behind native queue' if queue.get('sequence', 1) > 1 else
                      'upgrade in progress' if producer.get('upgrading') else None)
        speed = producer.get('build_speed', producer['hp'] / producer['max_hp'])
        if speed <= 0:
            reason = reason or 'zero producer speed'
        eta = option.get('base_seconds')
        eta = eta * (1 - fraction) / speed if eta is not None and speed > 0 and not reason else None
        if reason:
            duration = queue.get('blocked_seconds')
            elapsed = f" for {duration:.1f}s" if duration is not None and queue.get('blocked') else ''
            detail = 'your unit is on the site' if reason == 'own_unit_on_site' else reason
            return f"{fraction * 100:.0f}%, ETA unknown, blocked{elapsed}: {detail}"
        estimate = f"{number(eta)}s (if continuously funded)" if eta is not None else 'unknown'
        return f"{fraction * 100:.0f}%, ETA {estimate}"

    def order_lines(self, state):
        producers = {b['id']: b for b in state['builders']}
        counts = completion_counts(state)
        lines, keep = [], []
        for row in self.pending:
            order, result = row['order'], row['result']
            op, builder = order['op'], order.get('builder', order.get('unit'))
            producer = producers.get(builder)
            item = order.get('item')
            name = next((o['name'] for o in (producer or {}).get('options', []) if o['item'] == item), str(item))
            label = (f"army {order.get('command')}" if op == 'army' else
                     f"#{builder} {op}" + (f" {name}" if item is not None else ''))
            done = True
            if not result['ok']:
                status = 'rejected: ' + result['reason']
            elif row.get('retired'):
                status = row['retired']
            elif op in ('queue', 'plan', 'build', 'place'):
                completed = counts[builder, item] >= row.get('target', float('inf')) if op == 'queue' else any(
                    e['event'] == 'added' and e['item'] == item and e['at'] == order['at'] and e['cycle'] >= row['cycle']
                    for e in events(state))
                if completed:
                    status = 'completed'
                elif producer is None:
                    status = 'interrupted: producer lost or no longer owned'
                else:
                    matches = [q for q in producer['queue'] if q['item'] == item and
                               (op == 'queue' or q.get('plan_id') == result.get('plan_id'))]
                    if matches:
                        # Later identical orders must not inherit the head's paid progress.
                        offset = max(0, row.get('target', 0) - counts[builder, item] - 1)
                        queue = matches[min(offset, len(matches) - 1)] if op == 'queue' else matches[0]
                        status = 'in progress ' + self.progress(producer, queue, state)
                        done = False
                    else:
                        status = 'removed, cancelled or transferred; completion not observed'
            elif op == 'upgrade':
                done = producer is None or producer['upgrade'] >= row['upgrade_target']
                if producer is None:
                    status = 'interrupted: producer lost'
                elif done:
                    status = 'completed'
                else:
                    fraction = producer.get('upgrade_progress_credits', 0) / producer['upgrade_cost']
                    status = f"in progress {fraction * 100:.0f}%, ETA " + (
                        'n/a, blocked: cash' if state['economy']['credits'] <= 0 else f'{9.6 * (1 - fraction):.0f}s')
            elif op == 'research':
                done = state['tech_level'] >= row['tech_target'] or not state['research']['target']
                research = state['research']
                progress = 100 * (1 - research['remaining_cycles'] / research['total_cycles']) if research.get('total_cycles') else 0
                status = 'completed' if state['tech_level'] >= row['tech_target'] else (
                    'interrupted' if done else f"in progress {progress:.0f}%, ETA {research['remaining_cycles'] * .016:.0f}s (if funded)")
            elif op == 'repair':
                building = next((b for b in state['buildings'] if b['id'] == builder), None)
                receipts = [e for e in events(state) if e['id'] == builder and e['cycle'] >= row['cycle']
                            and e['event'] in ('repair_completed', 'repair_stopped')]
                completed = any(e['event'] == 'repair_completed' for e in receipts)
                stopped = building is not None and not building['repairing']
                done = completed or building is None or stopped
                gain = building['hp'] - row['repair_start'] if building else 0
                dt = state['seconds'] - row['repair_seconds']
                eta = (building['max_hp'] - building['hp']) * dt / gain if building and gain > 0 and dt > 0 else None
                if completed:
                    status = 'completed'
                elif building is None:
                    status = 'interrupted: building lost'
                elif stopped:
                    reason = receipts[-1].get('reason') if receipts else 'native repair no longer active'
                    status = 'stopped: ' + reason + '; reissue repair to resume'
                else:
                    estimate = f"{number(eta)}s (observed net repair rate)" if eta is not None else 'unknown'
                    status = f"in progress {100 * building['hp'] / building['max_hp']:.0f}% HP, ETA {estimate}"
            elif op == 'army':
                status = 'queued for QuantBot; the outcome shows in partner.army_directive'
            else:
                status = 'completed (native command applied)'
            lines.append(label + ': ' + status)
            if not done:
                keep.append(row)
        self.pending = keep
        # Repeated compact-count queues should not expand into repetitive report prose.
        grouped = Counter(lines)
        return '; '.join(line + (f' x{n}' if n > 1 else '') for line, n in grouped.items()) or 'No outstanding or new orders.'

    def render(self, state, notes='', standing=(), goals=(), *, final=False):
        before = self.before
        elapsed = state['seconds'] - before['seconds']
        old, economy = before['economy'], state['economy']
        delta = lambda key: economy.get(key, 0) - old.get(key, 0)
        income = delta('spice_delivered') + delta('tax_received')
        rate = income * 60 / elapsed if elapsed else None
        cumulative_income = economy['spice_delivered'] + economy['tax_received']
        total_rate = cumulative_income * 60 / state['seconds'] if state['seconds'] else None
        trend = ', '.join(number(r) for r in self.rates[-3:]) or 'none'
        spent, military = delta('spent_total'), delta('military_spent')
        building_spent = state['management']['building_spent'] - before['management']['building_spent']
        total_building = state['management']['building_spent']
        recent = events(state)[len(events(before)):]
        fleet = state['fleet']
        previous_fleet = before['fleet']
        trips = fleet['completed_trips'] - previous_fleet['completed_trips']
        trip_sum = (fleet['trip_mean_seconds'] or 0) * fleet['completed_trips']
        old_trip_sum = (previous_fleet['trip_mean_seconds'] or 0) * previous_fleet['completed_trips']
        trip = (trip_sum - old_trip_sum) / trips if trips else None
        changes = []
        for name, predicate in (('Refineries', lambda e: e.get('structure') and 'finery' in e['name'].lower()),
                                ('Harvesters', lambda e: e.get('harvester'))):
            added = sum(e['event'] == 'added' and predicate(e) for e in recent)
            lost = sum(e['event'] == 'lost' and predicate(e) for e in recent)
            total_added = sum(e['event'] == 'added' and predicate(e) for e in events(state))
            total_lost = sum(e['event'] == 'lost' and predicate(e) for e in events(state))
            changes.append(f"{name} {economy[name.lower()]}: +{added}/-{lost} (total +{total_added}/-{total_lost})")
        heading = 'End-of-game summary' if final else f"Turn {state['turn_id']}"
        remaining = state['match']['remaining_seconds']
        lines = [f"## {heading} — {clock(state['seconds'])}; period {elapsed:.1f}s; "
                 f"{clock(remaining)}{'' if remaining is None else ' to deadline'}; {state['outcome']}",
                 f"Economy: income {income:.0f} ({number(rate)}/min; previous {trend}; game {number(total_rate)}/min; "
                 f"total {cumulative_income:.0f}). Spent economy/military/buildings "
                 f"{spent - military - building_spent:.0f}/{military:.0f}/{building_spent:.0f} "
                 f"(total {economy['spent_total'] - economy['military_spent'] - total_building:.0f}/"
                 f"{economy['military_spent']:.0f}/{total_building:.0f}); credits {economy['credits']:.0f}.",
                 '; '.join(changes) + f". Harvester trips {trips:.0f}, mean {duration_text(trip)} "
                 f"(total {fleet['completed_trips']:.0f}, mean {duration_text(fleet['trip_mean_seconds'])}).",
                 'Orders: ' + self.order_lines(state)]
        plans = {p['builder']: p for p in standing or []}
        for producer in state['builders']:
            key = str(producer['id'])
            timing = state['production_time'].get(key, {})
            old_timing = before['production_time'].get(key, {})
            idle = timing.get('idle_seconds', 0) - old_timing.get('idle_seconds', 0)
            plan = plans.get(producer['id'], {})
            remaining = f"{sum(o.get('count', 1) for o in plan.get('orders', []))} " + ('repeating' if plan.get('repeat') else 'remaining')
            plan_reason = plan.get('blocked_reason')
            if not plan_reason and plan.get('orders') and plan['orders'][0]['op'] != 'upgrade':
                option = next((o for o in producer['options'] if o['item'] == plan['orders'][0]['item']), None)
                plan_reason = 'item unavailable (prerequisite, tech or upgrade level)' if option is None else 'unit cap' if option['at_unit_cap'] else None
            native = producer['queue']
            head = self.progress(producer, native[0], state) if native else 'upgrading' if producer.get('upgrading') else 'idle'
            lines.append(f"{producer['name']} #{producer['id']}: native {len(native)}, plan {remaining}; "
                         f"idle {idle:.1f}s (total {timing.get('idle_seconds', 0):.1f}s); {head}" +
                         (f"; plan blocked: {plan_reason}" if plan_reason else '') + '.')
        retired_idle = sum(row.get('idle_seconds', 0) - before['production_time'].get(key, {}).get('idle_seconds', 0)
                           for key, row in state['production_time'].items() if key not in {str(b['id']) for b in state['builders']})
        if retired_idle:
            lines.append(f'Lost/retired producers idle this period: {retired_idle:.1f}s.')
        lines.append('Goals from last notes: ' + (notes or 'No previous agent goals.'))
        goal_values = dict(refineries=economy['refineries'], harvesters=economy['harvesters'],
                           income_per_minute=total_rate, army_value=military_value(state),
                           army_value_built=economy['army_value_built'])
        for goal in goals or []:
            value = goal_values[goal['metric']]
            lines.append(f"Goal {goal['metric']} >= {goal['target']}: {number(value)} "
                         f"({'met' if value is not None and value >= goal['target'] else 'not yet met'}).")
        lines.append(f"Measured progress: refineries {old['refineries']}→{economy['refineries']}, "
                     f"harvesters {old['harvesters']}→{economy['harvesters']}, army built +{delta('army_value_built'):.0f}; "
                     'qualitative notes are not assumed completed.')
        fight, self.metrics = fighting(state, before)
        lines.append('Fighting: ' + fight)
        if rate is not None:
            self.rates.append(rate)
        self.before = state
        return '\n'.join(lines) + '\n'


def summary(orders, results, state):
    """Accepted orders in a few words, named as the snapshot named them; rejections by the head of their reason."""
    buildings = {row['id']: row['name'] for row in state['buildings']}
    items = {option['item']: option['name'] for row in state['builders'] for option in row['options']}
    queued, parts = Counter(), []
    for order, result in zip(orders, results):
        if not result['ok']:
            continue
        op = order.get('op')
        item = items.get(order.get('item'), f"item {order.get('item')}")
        if op == 'queue':
            queued[item] += 1
        elif op in ('plan', 'build', 'place'):
            parts.append(f"build {item} at {order['at'][0]},{order['at'][1]}")
        elif op == 'repeat':
            parts.append(f"repeat {item} {'on' if order.get('enabled') else 'off'}")
        elif op == 'cancel':
            parts.append(f"cancel plan #{order['plan_id']}" if 'plan_id' in order else f'cancel {item}')
        elif op in ('upgrade', 'repair', 'sell', 'demolish'):
            parts.append(f"{op} {buildings.get(order.get('builder'), 'a building')}")
        elif op == 'deploy':
            parts.append('deploy the MCV')
        elif op == 'attack_move':
            parts.append(f"attack {order['at'][0]},{order['at'][1]} with {result['units']} units")
        else:
            parts.append(str(op).replace('_', ' '))
    parts[:0] = [f'{count}x {item}' for item, count in queued.items()]
    rejected = [result['reason'].split(':', 1)[0] for result in results if not result['ok']]
    if rejected:
        parts.append(f"{len(rejected)} rejected ({', '.join(sorted(set(rejected)))})")
    return '; '.join(parts)


def picture(orders, results):
    """The first accepted order's item, pictured beside the chat line."""
    return next((order['item'] for order, result in zip(orders, results)
                 if result['ok'] and type(order.get('item')) is int), None)
