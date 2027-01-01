"""Agent-authored standing orders; execution chooses no items or placement sites."""
from collections import Counter, deque

STARPORT = 16
# Reusable factory templates. An MCV plan instead follows one successful deployment.
PLANNABLE = {1: 'Barracks', 4: 'Heavy Factory', 5: 'Hi-Tech', 7: 'Light Factory', STARPORT: 'Starport', 19: 'WOR'}
UPGRADE_LEVELS = range(1, 4)
MOST_ITEMS, MOST_STEPS = 40, 20  # In one producer's plan: units and buildings; orders.


def editable_plan_ids(yard, state):
    """The IDs accepted by the yard's move/reorder commands, in native queue order."""
    linked = state.get('match', {}).get('concrete_first')
    return [q['plan_id'] for q in yard['queue'] if q.get('plan_id') and not (linked and q.get('concrete_for'))]


def reconcile_yard_edits(orders, snapshot, current):
    """Remove only edits proven obsolete by the two queues or by a parent cancellation.

    Native plan IDs belong to a yard. Concrete links instead use house-wide shared_sequence.
    Unknown IDs and incomplete permutations still go through normal engine validation.
    """
    if not any(o.get('op') in ('cancel', 'move_plan', 'reorder_plans') for o in orders):
        return []

    def plans(state):
        return {(b['id'], q['plan_id']): q for b in state['builders'] if b['item'] == 2
                for q in b['queue'] if q.get('plan_id')}

    seen, pending = plans(snapshot), plans(current)
    cancelled = {q['shared_sequence'] for o in orders if o.get('op') == 'cancel'
                 and type(o.get('plan_id')) is int and type(o.get('builder')) is int
                 and (q := pending.get((o['builder'], o['plan_id']))) and q.get('shared_sequence')
                 and q['item'] not in (14, 15)}
    skipped, keep = [], []
    for order in orders:
        op, yard = order.get('op'), order.get('builder')
        reorder = op == 'reorder_plans'
        ids = order.get('plan_ids') if reorder else [order.get('plan_id')]
        if (op not in ('cancel', 'move_plan', 'reorder_plans') or type(yard) is not int
                or not isinstance(ids, list) or not ids or any(type(i) is not int for i in ids)):
            keep.append(order)
            continue
        remaining, expired = [], False
        for ident in ids:
            key = yard, ident
            old, now = seen.get(key), pending.get(key)
            if old and not now:
                expired = True
                built = any(b['item'] == old['item'] and b['at'] == old.get('at') for b in current['buildings'])
                reason = 'already built' if built else 'no longer queued'
            elif now and now.get('concrete_for') and (
                    (op == 'cancel' and now['concrete_for'] in cancelled)
                    or (reorder and current.get('match', {}).get('concrete_first'))):
                reason = 'concrete follows building'
            else:
                remaining.append(ident)
                continue
            skipped.append(dict(op=op, builder=yard, plan_id=ident, reason=reason))
        # Reordering cancels and rebuilds the entire queue. A late order that
        # already matches the surviving plans would throw away funded progress.
        if reorder and expired and remaining:
            builder = next((b for b in current['builders'] if b['id'] == yard), None)
            if builder and remaining == editable_plan_ids(builder, current):
                continue
        if remaining:
            keep.append(dict(order, plan_ids=remaining) if reorder else order)
    orders[:] = keep
    return skipped


class StandingPlan:
    def __init__(self):
        self.pending = {}
        self.blocked = {}
        self.executed = 0
        self.repeating = set()
        self.new = {}  # producer type -> (orders, repeat): the plan its next factories start with
        self.adopted = 0
        self.shipments = {}

    def draft(self):
        """An empty plan that knows the plans for new factories: a reply is checked on it while this one is still running."""
        draft = StandingPlan()
        draft.new = self.new.copy()
        return draft

    @staticmethod
    def parse(row, builder=None):
        """The entries [command, left, count] of one plan row; builder is None in a plan for new factories."""
        orders = row.get('orders')
        if not isinstance(orders, list) or len(orders) > MOST_STEPS:
            raise ValueError(f'a plan needs a list of at most {MOST_STEPS} orders')
        if not isinstance(row.get('repeat', False), bool):
            raise ValueError('standing plan repeat must be true or false')
        entries = []
        item_count = 0
        # A Starport's plan dispatches by itself: a step that says so as well is no reason to drop the plan.
        for order in [order for order in orders if not (isinstance(order, dict) and order.get('op') == 'dispatch')] or orders:
            if not isinstance(order, dict) or order.get('op') not in ('queue', 'plan', 'upgrade'):
                raise ValueError('standing items must be explicit queue, plan or upgrade orders')
            if order['op'] == 'upgrade':
                level = order.get('to')
                if type(level) is not int or level not in UPGRADE_LEVELS or order.get('builder', builder) != builder:
                    raise ValueError('standing upgrade needs "to", the level to reach (1, 2 or 3), for its own producer')
                entries.append([dict(op='upgrade', to=level), 1, 1])
                continue
            if type(order.get('item')) is not int or order.get('builder', builder) != builder:
                raise ValueError('standing item needs a numeric item and its own producer')
            count = order.get('count', 1)
            if type(count) is not int or count < 1 or (order['op'] == 'plan' and count != 1):
                raise ValueError('standing count must be positive; construction needs distinct explicit sites')
            if 'max_price' in order and (type(order['max_price']) is not int or order['max_price'] < 1):
                raise ValueError('max_price must be a positive number of credits')
            item_count += count
            if item_count > MOST_ITEMS:
                raise ValueError(f'a plan holds at most {MOST_ITEMS} units and buildings')
            command = {key: value for key, value in order.items() if key not in ('count', 'builder')}
            if order['op'] == 'plan':
                at = order.get('at')
                if builder is None:
                    raise ValueError('a plan for new factories holds queue and upgrade orders only')
                if not isinstance(at, list) or len(at) != 2 or any(type(x) is not int for x in at):
                    raise ValueError('standing construction requires the agent\'s explicit coordinates')
            entries.append([command, count, count])
        return entries

    def update(self, rows, state, *, deployments=None):
        """Take the agent's rows. A bad row is refused and named in the ValueError; the good ones still count."""
        if rows is None:
            return
        if not isinstance(rows, list) or len(rows) > 64:
            raise ValueError('standing_plan must contain at most 64 producer plans')
        owned = {b['id'] for b in state['builders']}
        mobile = {m['id'] for m in state.get('mcvs', ()) if m.get('can_deploy') and 'future_sites' in m}
        seen, refused = set(), []
        for row in rows:
            if isinstance(row, dict) and 'mcv' in row:
                unit = row['mcv']
                try:
                    if (type(unit) is not int or unit not in mobile or ('mcv', unit) in seen or
                            'new' in row or 'builder' in row or row.get('repeat')):
                        raise ValueError('use one non-repeating plan per deployable MCV')
                    entries = self.parse(row, unit)
                    if any(cmd['op'] == 'queue' or 'max_price' in cmd for cmd, _, _ in entries):
                        raise ValueError('MCV plans contain only upgrade and plan steps')
                    seen.add(('mcv', unit))
                    # A draft has no receipts. A failed or stale deployment never leaves a template.
                    if deployments and unit in deployments:
                        self.assign(deployments[unit], entries, False)
                except ValueError as error:
                    refused.append(f'MCV plan: {error}')
                continue
            new = isinstance(row, dict) and 'new' in row and 'builder' not in row
            target = row.get('new' if new else 'builder') if isinstance(row, dict) else None
            try:
                if isinstance(row, dict) and 'new' in row and 'builder' in row:
                    raise ValueError('choose either "new" or "builder" for one plan')
                if type(target) is not int or (new, target) in seen or target not in (PLANNABLE if new else owned):
                    raise ValueError('"new" takes one plan each for ' + ', '.join(
                                         f'{item} {name}' for item, name in sorted(PLANNABLE.items()))
                                     if new else 'needs the ID of a producer you own, once')
                entries = self.parse(row, None if new else target)
                kind = target if new else next(b['item'] for b in state['builders'] if b['id'] == target)
                if kind == STARPORT and any(command['op'] != 'queue' for command, _, _ in entries):
                    raise ValueError('a Starport plan contains unit purchases only')
                if kind != STARPORT and any('max_price' in command for command, _, _ in entries):
                    raise ValueError('max_price only applies to a Starport purchase')
            except ValueError as error:
                refused.append(f'standing plan for {"new " if new else ""}{target}: {error}')
                continue
            seen.add((new, target))
            if not new:
                self.assign(target, entries, row.get('repeat', False))
            elif entries:
                self.new[target] = entries, row.get('repeat', False)
            else:
                self.new.pop(target, None)
        if refused:
            raise ValueError('; '.join(refused))

    def assign(self, builder, entries, repeat):
        self.pending[builder] = deque([dict(command), left, count] for command, left, count in entries)
        self.blocked.pop(builder, None)
        self.repeating.discard(builder)
        if repeat and any(command['op'] == 'queue' for command, _, _ in entries):
            self.repeating.add(builder)

    def adopt(self, state, fresh):
        """Give factories that have just been finished the agent's plan for their type; returns their IDs."""
        taken = set()
        for producer in state['builders']:
            if producer['id'] in fresh and producer['item'] in self.new and producer['id'] not in self.pending:
                self.assign(producer['id'], *self.new[producer['item']])
                taken.add(producer['id'])
        self.adopted += len(taken)
        return taken

    def bind_deployments(self, plan, state, orders, results):
        """Bind only the MCV rows whose matching deployment returned a native yard ID."""
        if not isinstance(plan, list):
            return
        yards = {o['unit']: r['yard'] for o, r in zip(orders, results)
                 if o.get('op') == 'deploy' and r['ok'] and 'yard' in r}
        if yards:
            try:
                self.update([p for p in plan if isinstance(p, dict) and 'mcv' in p], state, deployments=yards)
            except ValueError:
                pass  # Already reported by invoke. update applies the valid rows.

    def ready(self, state, excluded=(), limit=64):
        queue_yards = 'unit_results' in state
        owned = {b['id']: b for b in state['builders']}
        for builder in list(self.pending):
            if builder not in owned:
                del self.pending[builder]
                self.blocked.pop(builder, None)
                self.repeating.discard(builder)
        orders, credits = [], state['economy']['credits']
        reserved = Counter()
        # A manual purchase can consume stock before this batch. Wait for a fresh quote.
        manual_port = any(owned.get(key, {}).get('item') == STARPORT for key in excluded)
        self.shipments.clear()
        for builder, entries in self.pending.items():
            if len(orders) >= limit:
                break
            if builder in excluded or builder in self.blocked or not entries or builder not in owned:
                continue
            producer = owned[builder]
            # In informed-v2 a plan can reserve its next site behind existing construction.
            # Never look past an upgrade (foundation sizes depend on it), hold or blocked job.
            if queue_yards and producer['item'] == 2:
                if (producer.get('upgrading') or producer.get('hold') or any(q.get('blocked') for q in producer['queue'])
                        or (not producer['idle'] and entries[0][0]['op'] != 'plan')):
                    continue
            elif not producer['idle']:
                continue
            # An upgrade step ends at its level, or where this producer has no further upgrade.
            while entries and entries[0][0]['op'] == 'upgrade' and self.upgraded(entries[0][0], producer, state):
                entries.popleft()
            if not entries:
                continue
            if producer['item'] == STARPORT:
                if manual_port or limit - len(orders) < 2:
                    continue
                basket = self.basket(entries, producer, credits, reserved)[:limit - len(orders) - 1]
                if basket:
                    self.shipments[builder] = deque()
                    for entry, cost in basket:
                        item = entry[0]['item']
                        self.shipments[builder].append(entry)
                        reserved[item] += 1
                        credits -= cost
                        orders.append(dict(op='queue', item=item, builder=builder))
                    orders.append(dict(op='dispatch', builder=builder))
                continue
            command = entries[0][0]
            if command['op'] == 'upgrade':
                # Waits for the cash. A Starport is paid at once, so a shipment bought above, or by the model in
                # this same turn, may have spent what can_upgrade was read with.
                cost = producer.get('upgrade_cost') or 0
                if not producer.get('can_upgrade') or (cost <= state['economy']['credits']
                                                       and (manual_port or credits < cost)):
                    continue
                command = dict(op='upgrade')
            else:
                option = next((o for o in producer['options'] if o['item'] == command['item']), None)
                if option is None or option['at_unit_cap']:
                    continue  # A future prerequisite/cap may change; no substitute is selected.
            orders.append(dict({key: value for key, value in command.items() if key != 'max_price'}, builder=builder))
            if len(orders) == limit:
                break
        return orders

    @staticmethod
    def basket(entries, producer, credits, reserved):
        """[plan entry, price] of each unit an open Starport ships now: its plan in order, as far as stock and cash go. What is
        sold out, capped or above its max_price is passed over; the first unit the cash cannot pay ends the basket."""
        if producer.get('queue') or not producer.get('starport_can_order', True):
            return []
        options, bought = {option['item']: option for option in producer['options']}, []
        remaining = reserved.copy()
        for entry in entries:
            command, left, _ = entry
            option = options.get(command.get('item'))
            if command['op'] != 'queue' or option is None or option['at_unit_cap'] \
                    or option['cost'] > command.get('max_price', option['cost']):
                continue
            price = max(1, option['cost'])
            stock = option.get('stock')
            wanted = left if stock is None else min(left, stock - remaining[command['item']])
            affordable = min(max(0, wanted), int(max(0, credits) // price))
            bought += [(entry, price)] * affordable
            remaining[command['item']] += affordable
            credits -= affordable * price
            if affordable < wanted:
                break
        return bought

    @staticmethod
    def upgraded(command, producer, state):
        return producer.get('upgrade', 0) >= command['to'] or (
            not producer.get('can_upgrade') and state['economy']['credits'] >= (producer.get('upgrade_cost') or 0))

    def accept(self, orders, results):
        for order, result in zip(orders, results):
            builder = order['builder']
            selected = self.shipments[builder].popleft() if order['op'] == 'queue' and self.shipments.get(builder) else None
            if not result['ok']:
                self.blocked[builder] = result['reason']  # Explicit agent revision is required.
                continue
            self.executed += 1
            if order['op'] in ('upgrade', 'dispatch'):
                continue  # An upgrade step stays first until the producer has reached its level.
            entries = self.pending[builder]
            # Two rows can specify the same item with different price caps.
            index = next(i for i, row in enumerate(entries) if row is selected) if selected is not None else 0
            entry = entries[index]
            entry[1] -= 1
            if entry[1] < 1:
                del entries[index]
                if builder in self.repeating and order['op'] == 'queue':
                    entries.append([entry[0], entry[2], entry[2]])

    @staticmethod
    def rows(entries):
        return [dict(command, count=left) if command['op'] == 'queue' else dict(command) for command, left, _ in entries]

    def context(self):
        return [dict(builder=builder, orders=self.rows(entries), blocked_reason=self.blocked.get(builder),
                     **({'repeat': True} if builder in self.repeating else {}))
                for builder, entries in self.pending.items() if entries or builder in self.blocked]

    def new_context(self):
        return [dict(new=kind, orders=self.rows(entries), **({'repeat': True} if repeat else {}))
                for kind, (entries, repeat) in sorted(self.new.items())]
