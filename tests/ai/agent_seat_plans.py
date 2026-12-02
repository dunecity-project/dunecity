"""Finite agent-authored standing orders; execution chooses no items or placement sites."""
from collections import deque


class StandingPlan:
    def __init__(self):
        self.pending = {}
        self.blocked = {}
        self.executed = 0

    def update(self, rows, state):
        if rows is None:
            return
        if not isinstance(rows, list) or len(rows) > 64:
            raise ValueError('standing_plan must contain at most 64 producer plans')
        owned = {b['id'] for b in state['builders']}
        updates = {}
        for row in rows:
            builder = row.get('builder') if isinstance(row, dict) else None
            if type(builder) is not int or builder not in owned or builder in updates:
                raise ValueError('standing plan needs distinct active owned producer IDs')
            orders = row.get('orders')
            if not isinstance(orders, list) or len(orders) > 10:
                raise ValueError('standing plan permits at most ten next items per producer')
            commands = []
            item_count = 0
            for order in orders:
                if not isinstance(order, dict) or order.get('op') not in ('queue', 'plan'):
                    raise ValueError('standing items must be explicit queue or plan orders')
                if type(order.get('item')) is not int or order.get('builder', builder) != builder:
                    raise ValueError('standing item needs a numeric item and its own producer')
                count = order.get('count', 1)
                if type(count) is not int or count < 1 or (order['op'] == 'plan' and count != 1):
                    raise ValueError('standing count must be positive; construction needs distinct explicit sites')
                item_count += count
                if item_count > 10:
                    raise ValueError('standing plan permits at most ten next items per producer')
                command = dict(order, builder=builder)
                command.pop('count', None)
                if order['op'] == 'plan':
                    at = order.get('at')
                    if not isinstance(at, list) or len(at) != 2 or any(type(x) is not int for x in at):
                        raise ValueError('standing construction requires the agent\'s explicit coordinates')
                commands.append([command, count])
            updates[builder] = deque(commands)
        for builder, commands in updates.items():
            self.pending[builder] = commands
            self.blocked.pop(builder, None)

    def ready(self, state, excluded=(), limit=64):
        owned = {b['id']: b for b in state['builders']}
        for builder in list(self.pending):
            if builder not in owned:
                del self.pending[builder]
                self.blocked.pop(builder, None)
        orders = []
        for builder, commands in self.pending.items():
            if builder in excluded or builder in self.blocked or not commands or builder not in owned:
                continue
            producer = owned[builder]
            if not producer['idle']:
                continue
            command = commands[0][0]
            option = next((o for o in producer['options'] if o['item'] == command['item']), None)
            if option is None or option['at_unit_cap']:
                continue  # A future prerequisite/cap may change; no substitute is selected.
            orders.append(command)
            if len(orders) == limit:
                break
        return orders

    def accept(self, orders, results):
        for order, result in zip(orders, results):
            builder = order['builder']
            if result['ok']:
                entry = self.pending[builder][0]
                if entry[1] > 1:
                    entry[1] -= 1
                else:
                    self.pending[builder].popleft()
                self.executed += 1
            else:
                self.blocked[builder] = result['reason']  # Explicit agent revision is required.

    def context(self):
        return [dict(builder=builder,
                     orders=[dict(command, count=count) if command['op'] == 'queue' else command
                             for command, count in entries],
                     blocked_reason=self.blocked.get(builder))
                for builder, entries in self.pending.items() if entries or builder in self.blocked]
