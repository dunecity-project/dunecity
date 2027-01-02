"""The LLM desk: a model makes every decision of the builder seat except fighting.

QuantBot keeps the fighting: the seat's partner runs in its fighter role. Each turn the game is paused and the
desk starts Claude Code with the turn report as its prompt and the `dune` tools, served over MCP by
agent_seat_desk_mcp.py. The model looks things up, sends orders, sets standing orders and ends its turn with
notes. The game then runs the next window (30 game seconds by default) while the desk issues the model's standing
orders whenever a producer falls idle. The desk decides nothing itself: it answers lookups, sends the model's
orders and reports what happened.
"""
import json
import math
import os
import re
import secrets
import shutil
import signal
import socketserver
import subprocess
import sys
import tempfile
import threading
import time
import traceback
from collections import Counter, defaultdict
from pathlib import Path

import agent_seat
import agent_seat_informed as seat_informed
from agent_seat_informed import (CONSTRUCTION_YARD, CYCLE_SECONDS, STARPORT, TURRETS, WALL, centroid, clip, clock,
                                 counts_text, direction, distance, number, where)
from agent_seat_plans import PLANNABLE, StandingPlan

HERE = Path(__file__).resolve().parent
MANUAL = HERE / 'agent-seat-desk.md'
ENEMY_SECTIONS = {'AIPlayerHard': 'agent-seat-desk-aiplayer.md',  # section 3 of the manual, by enemy player class
                  **dict.fromkeys(('qBotEasy', 'qBotMedium', 'qBotHard', 'qBotBrutal'), 'agent-seat-desk-quantbot.md')}
PROXY = HERE / 'agent_seat_desk_mcp.py'
CARRYALL, SANDWORM = 27, 38
CYCLES_PER_SECOND = 1 / CYCLE_SECONDS
SEND_CALLS = 9  # per game turn: the first orders, then eight numbered follow-up batches
TOOL_CALLS = 60  # per model turn; after that only end_turn answers
NOTES_LIMIT = 2000
FAILURE_LIMIT = 3  # consecutive failed model turns end the run
USAGE_LIMIT = re.compile(r'usage limit|hit your limit|limit reached', re.I)
TOKEN_FIELDS = ('input_tokens', 'cache_creation_input_tokens', 'cache_read_input_tokens', 'output_tokens')
LEGEND = ('Legend: ? unexplored; B your building, A allied building, X enemy building; h your harvester, m your MCV, '
          'u your other unit, a allied unit, e enemy unit; M mountain, C concrete, R rock, * spice bloom, '
          '$ thick spice, s spice, d dunes, . sand.')

SYSTEM = """You command your house in DuneCity through the `dune` desk tools. You make every decision except \
fighting: the economy, what is built and where, every queue, upgrades, repairs, harvesters, MCVs, the Starport, \
and when the army attacks. QuantBot, the game's AI, fights with your army. The game is paused while you work: each \
turn you prepare the orders for the next {seconds} game seconds.

Each turn's message is the report: the clock, what happened since your last turn, your notes, the status, \
INTELLIGENCE and your standing orders. Look up only what you need, send orders with `order`, fix every REJECTED \
order in the same turn, and use `standing` to keep producers busy through the window. Always finish with \
`end_turn`: its notes are all you keep for the next turn, so write your plan there. Be quick: at most {calls} tool \
calls a turn.

The manual and the pages generated for this game follow.
"""

ID = {'type': 'integer'}
POINT = {'type': 'array', 'items': {'type': 'integer'}, 'minItems': 2, 'maxItems': 2, 'description': '[x, y] tile'}


def tool(name, description, required=(), **properties):
    schema = {'type': 'object', 'properties': properties, 'additionalProperties': False}
    if required:
        schema['required'] = list(required)
    return {'name': name, 'description': description, 'inputSchema': schema}


TOOLS = [
    tool('status', 'Clock, credits, storage, power, income, harvesters, army, and one line per producer.'),
    tool('producers', 'Producers in detail: queue with time left, standing orders, and every item offered with cost, '
         'build seconds at the current speed and, for yards, the first legal sites.',
         builder=dict(ID, description='one producer only')),
    tool('sites', 'Legal sites, nearest first: for a building (item, optional yard) or for an MCV to deploy a '
         'Construction Yard (unit). Refinery sites show the distance to spice.',
         unit=dict(ID, description='MCV id'), item=dict(ID, description='building item id'),
         builder=dict(ID, description='Construction Yard id (default: the first yard offering the item)'),
         near=dict(POINT, description='search around this [x, y] tile (default: the yard or the MCV)'),
         limit={'type': 'integer', 'minimum': 1, 'maximum': 24}, radius={'type': 'integer', 'minimum': 0, 'maximum': 64}),
    tool('harvesters', 'Every harvester (state, cargo, heading, nearest refinery), every refinery (bays, bookings, '
         'deliveries), trip times, carryalls and MCVs.'),
    tool('spice', 'Spice nearest a point (default: your base), per area of 8x8 tiles: spice left, the spice tile to '
         'send harvesters to, the nearest refinery, your harvesters there, and enemy units, turrets and sandworms '
         'close by.', near=POINT, limit={'type': 'integer', 'minimum': 1, 'maximum': 40}),
    tool('buildings', 'Your buildings with health and repair. Walls are counted; item 17 lists them.',
         item=dict(ID, description='one item type only'),
         damaged={'type': 'boolean', 'description': 'only damaged buildings'}),
    tool('enemy', 'Each enemy house: army, harvesters, buildings and Construction Yards; then enemy combat units near '
         'a point (default: your base), nearest first.', house={'type': 'string'}, near=POINT,
         radius={'type': 'integer', 'minimum': 1, 'maximum': 128}),
    tool('army', "Your units, QuantBot's posture and readiness, your attack orders, recent waves and its unit mix."),
    tool('map', 'The tiles around a point, one character each, with a legend.', required=('at',), at=POINT,
         radius={'type': 'integer', 'minimum': 1, 'maximum': 16}),
    tool('forecast', 'Estimate from the queues as they stand: when each item finishes, when each producer falls '
         'idle, and whether credits run short. Standing orders are not counted.',
         seconds={'type': 'integer', 'minimum': 1, 'maximum': 120}),
    tool('order', 'Send orders now, applied in order (the manual lists them). Each gets a receipt: ok, or REJECTED '
         'with the reason. Fix rejected orders in this turn.', required=('orders',),
         orders={'type': 'array', 'minItems': 1, 'maxItems': 64, 'items': {'type': 'object'}}),
    tool('standing', 'Standing orders: per producer, the next items to start whenever it falls idle during the '
         'window. Each plan is {"builder": ID, "orders": [{"op": "queue", "item": ID, "count": N} or {"op": "plan", '
         '"item": ID, "at": [x, y]} or {"op": "upgrade", "to": LEVEL}]}, at most 40 units and buildings. "repeat": true '
         'beside "builder" starts its units again when the list is finished. {"new": 4, "orders": [...]} is the list '
         'every Heavy Factory finished later starts with (also 1 Barracks, 5 Hi-Tech, 7 Light Factory, 16 Starport, '
         '19 WOR; units and upgrades only). A Starport\'s list buys what stock and cash allow each time the port is open '
         'and dispatches it; "max_price" on a unit skips a dearer quote. A plan replaces that producer\'s list; an empty '
         'list clears it. Without plans it shows the lists.', plans={'type': 'array', 'maxItems': 64, 'items': {'type': 'object'}}),
    tool('end_turn', 'End your turn; the game then runs the next window. Notes are all you keep for the next turn.',
         required=('notes',), notes={'type': 'string', 'maxLength': NOTES_LIMIT}),
]


class ToolError(ValueError):
    """A refusal the model reads and can correct."""


def integer(arguments, key, default, low, high):
    value = arguments.get(key, default)
    if type(value) is not int or not low <= value <= high:
        raise ToolError(f'{key} must be a whole number from {low} to {high}')
    return value


def point(arguments, key):
    value = arguments.get(key)
    if value is None:
        return None
    if not isinstance(value, list) or len(value) != 2 or any(type(v) is not int for v in value):
        raise ToolError(f'{key} must be an [x, y] tile')
    return value


def xy(at):
    return f'[{at[0]},{at[1]}]'


def compact(value):
    return json.dumps(value, separators=(',', ':'))


def receipt_text(result):
    if not result.get('ok'):
        return f"REJECTED: {result.get('reason', 'no reason given')}"
    extra = {key: value for key, value in result.items() if key not in ('ok', 'index', 'op')}
    return 'ok ' + compact(extra) if extra else 'ok'


def mcv_doing(mcv):
    if mcv.get('inside'):
        return 'in a carryall (it takes orders once it is out)'
    if mcv.get('deploy_at'):
        return f"driving to deploy at {xy(mcv['deploy_at'])}"
    return 'can deploy where it stands' if mcv.get('can_deploy') else 'cannot deploy where it stands'


class Desk:
    """The model's tools on one game: lookups, checked orders and the window run. It makes no decision."""

    def __init__(self, game, catalog, intel, results, turn_seconds=30):
        self.game, self.catalog, self.intel = game, catalog, intel
        self.results, self.turn_seconds = Path(results), turn_seconds
        self.standing = StandingPlan()
        self.builders = None  # The producers when standing orders last went out; a later one is new.
        self.sends = Counter()  # order sends per game turn_id
        self.lock = threading.Lock()
        self.token, self.turn, self.notes = None, 0, ''
        self.calls, self.ordered, self.ended = Counter(), [], False
        self.dirty, self.desk_errors = False, 0
        self.events_seen = len(game.state['management']['events'])
        self.idle_seen = {}
        self.tools = {entry['name']: getattr(self, 'tool_' + entry['name']) for entry in TOOLS}

    # Turn plumbing

    def open_turn(self):
        with self.lock:
            self.turn += 1
            self.token = secrets.token_hex(16)
            self.calls, self.ordered, self.ended = Counter(), [], False
            return self.token

    def close_turn(self):
        with self.lock:
            self.token = None

    def handle(self, request):
        """One tool call from the MCP proxy; only the open turn's token is answered."""
        with self.lock:
            if not isinstance(request, dict) or self.token is None or request.get('token') != self.token:
                return dict(text='This turn is over. Stop now.', error=True)
            if request.get('list'):
                return dict(tools=TOOLS)
            name, arguments = request.get('tool'), request.get('arguments')
            started, error = time.monotonic(), True
            if name not in self.tools:
                text = f'Unknown tool {name}.'
            elif self.ended:
                text = 'You ended this turn. Stop now.'
            elif sum(self.calls.values()) >= TOOL_CALLS and name != 'end_turn':
                text = f'You have used all {TOOL_CALLS} tool calls of this turn: call end_turn now.'
            elif not isinstance(arguments, dict):
                text = 'arguments must be an object.'
            else:
                self.calls[name] += 1
                try:
                    text, error = self.tools[name](arguments), False
                except ValueError as refusal:  # the desk's checks and the game's refusals
                    text = f'Refused: {refusal}'
                except Exception:
                    self.desk_errors += 1
                    detail = traceback.format_exc()
                    print(f'desk error in {name}:\n{detail}', file=sys.stderr, flush=True)
                    text = 'desk error: ' + detail.strip().splitlines()[-1]
            with (self.results / 'tool-calls.jsonl').open('a', encoding='utf-8') as log:
                log.write(compact(dict(turn=self.turn, seconds=self.game.state['seconds'], tool=name,
                                       arguments=arguments, error=error,
                                       ms=round((time.monotonic() - started) * 1000), text=text)) + '\n')
            return dict(text=text, error=error)

    def state(self):
        if self.dirty:
            self.refresh()
        return self.game.state

    def refresh(self):
        self.dirty = False
        return self.game.get_state()

    def name(self, item):
        return self.intel.name(item)

    def send(self, orders):
        """Every order goes through here, the model's and the standing ones: per game turn the game takes one
        plain send and then numbered follow-up batches."""
        turn = self.game.turn_id
        sent = self.sends[turn]
        if sent >= SEND_CALLS:
            raise ToolError(f'this turn already took {SEND_CALLS} order sends: put the rest in one list or in '
                            'standing orders')
        response = self.game.send_orders(orders, **({'batch': sent} if sent else {}))
        self.sends[turn] = sent + 1
        self.dirty = True
        return response['results']

    # Text shared by the report and the tools

    @staticmethod
    def seconds_left(entry, option, speed):
        """Build seconds an entry still needs at this speed, if credits last; None when unknown."""
        if not option or not option.get('base_seconds') or speed <= 0:
            return None
        cost = entry.get('cost') or option.get('cost') or 0
        done = min(1.0, (entry.get('funded_credits') or 0) / cost) if cost else 0.0
        return option['base_seconds'] * (1 - done) / speed

    def starport_text(self, builder):
        queue = builder.get('queue') or []
        if not queue:
            text = ': nothing ordered'
        else:
            text = f": {counts_text(Counter(self.name(entry['item']) for entry in queue))} ordered and paid"
        if builder.get('shipment_seconds'):
            text += f"; a shipment lands in {builder['shipment_seconds']:.0f} s"
        elif queue:
            text += '; nothing ships until you dispatch'
        return text

    def standing_items(self, row, builder=None):
        names = []
        for order in row['orders']:
            if order['op'] == 'plan':
                names.append(f"{self.name(order['item'])} at {xy(order['at'])}")
            elif order['op'] == 'upgrade':
                names.append(f"upgrade to level {order['to']}")
            else:
                names.append(f"{self.name(order['item'])} x{order['count']}")
        text = (', '.join(names) or 'nothing left') + (', then again' if row.get('repeat') else '')
        if builder is not None and row['orders'] and row['orders'][0]['op'] != 'upgrade':
            offered = {option['item']: option for option in builder.get('options') or ()}
            head = offered.get(row['orders'][0]['item'])
            if head is None:
                text += ' (next item not offered now: it waits)'
            elif head.get('at_unit_cap'):
                text += ' (next item at the unit cap: it waits)'
        if row['blocked_reason']:
            text += f"; PAUSED by a rejection: {row['blocked_reason']} (set this producer's list again)"
        return text

    def standing_text(self, state):
        rows, new = self.standing.context(), self.standing.new_context()
        if not rows and not new:
            return 'STANDING ORDERS: none.'
        producers = {builder['id']: builder for builder in state['builders']}
        lines = ['STANDING ORDERS (each producer starts its next item whenever it is idle during the window):']
        for row in rows:
            builder = producers.get(row['builder'])
            label = builder['name'] if builder else '(gone)'
            lines.append(f"- #{row['builder']} {label}: {self.standing_items(row, builder)}")
        lines += [f"- every new {PLANNABLE[row['new']]}: {self.standing_items(dict(row, blocked_reason=None))}" for row in new]
        return '\n'.join(lines)

    def producer_line(self, builder, standing):
        speed = builder.get('build_speed') or 0
        queue = builder.get('queue') or []
        text = f"- #{builder['id']} {builder['name']}"
        if builder.get('upgrading'):
            text += ' UPGRADING'
        if builder['item'] == STARPORT:
            text += self.starport_text(builder)
        elif queue:
            head = queue[0]
            paid = (head.get('funded_credits') or 0) / head['cost'] if head.get('cost') else 0
            text += f": {self.name(head['item'])} {paid:.0%} paid"
            if head.get('blocked'):
                text += f" BLOCKED ({head.get('blocked_reason', 'waiting to be placed')})"
            if len(queue) > 1:
                text += f', {len(queue) - 1} more queued'
            options = {option['item']: option for option in builder.get('options') or ()}
            left = [self.seconds_left(entry, options.get(entry['item']), speed) for entry in queue]
            if None not in left:
                text += f'; queue clears in {sum(left):.0f} s if credits last'
        elif not builder.get('upgrading'):
            text += ': IDLE'
        if speed < 0.995:
            text += f"; speed {speed:.2f}, hp {builder['hp']}/{builder['max_hp']}"
        if builder.get('repairing'):
            text += ', repairing'
        if builder.get('hold'):
            text += ', ON HOLD'
        if standing:
            text += f'; standing: {self.standing_items(standing, builder)}'
        return text

    def status_text(self, state):
        economy = state['economy']
        power = economy.get('power') or [0, 0]
        match = state.get('match') or {}
        lines = [f"Clock {clock(state['seconds'])} of {clock(match.get('deadline_seconds'))}.",
                 f"Credits {number(economy.get('credits'))}, of which {number(state.get('committed_credits'))} will pay "
                 f"for queued work; spice stored {number(economy.get('stored'))} of capacity "
                 f"{number(economy.get('capacity'))}"
                 + ('; STORAGE FULL: income above capacity is lost' if economy.get('storage_full') else '')
                 + f'; power {number(power[0])} produced for {number(power[1])} needed.',
                 f'Income about {number(self.intel.income(state))}/min recently, game mean '
                 f"{number(economy.get('mean_income_per_minute'))}/min, "
                 f"{number(economy.get('spice_per_harvester_minute'))} per harvester-minute; spent "
                 f"{number(economy.get('spent_total'))}, {number(economy.get('military_spent'))} of it on the army; "
                 f"storage lost {number(economy.get('storage_lost'))}."]
        harvesters = state.get('harvesters') or []
        mcvs = state.get('mcvs') or []
        carryalls = ((state.get('army') or {}).get(str(CARRYALL)) or {}).get('count', 0)
        inside = sum(1 for row in harvesters if row.get('inside'))
        text = (f"Harvesters {len(harvesters)} ({counts_text(Counter(row['state'] for row in harvesters))}"
                + (f'; {inside} in a refinery or a carryall' if inside else '')
                + f"); refineries {len(state.get('refineries') or [])}; carryalls {carryalls}; MCVs {len(mcvs)}")
        for mcv in mcvs:
            text += f"; MCV #{mcv['id']} at {xy(mcv['at'])} {mcv_doing(mcv)}"
        lines.append(text + '.')
        partner = state.get('partner') or {}
        readiness = partner.get('readiness') or {}
        cap = state.get('unit_cap') or [0, 0]
        lines.append(f"Army worth {number((state.get('management') or {}).get('army_value'))}; QuantBot posture "
                     f"{partner.get('posture_name', 'n/a')}, waves launched {readiness.get('waves_launched', 0)}, "
                     f"attack check held by {readiness.get('last_hold_reason', 'n/a')}; units {cap[0]}"
                     + (f' of a cap of {cap[1]}.' if cap[1] else ', no unit cap.'))
        standing = {row['builder']: row for row in self.standing.context()}
        lines.append('Producers:')
        lines += [self.producer_line(builder, standing.get(builder['id'])) for builder in state['builders']]
        if not state['builders']:
            lines.append('- none')
        return '\n'.join(lines)

    # The tools: each answers compact text

    def tool_status(self, arguments):
        return self.status_text(self.state())

    def tool_producers(self, arguments):
        state = self.state()
        rows = state['builders']
        wanted = arguments.get('builder')
        if wanted is not None:
            rows = [builder for builder in rows if builder['id'] == wanted]
            if not rows:
                raise ToolError(f'{wanted} is not one of your producers; `status` lists them')
        standing = {row['builder']: row for row in self.standing.context()}
        return '\n\n'.join(self.producer_detail(builder, standing.get(builder['id'])) for builder in rows) or \
            'You have no producers.'

    def producer_detail(self, builder, standing):
        speed = builder.get('build_speed') or 0
        options = {option['item']: option for option in builder.get('options') or ()}
        head = (f"#{builder['id']} {builder['name']} at {xy(builder['at'])}: hp {builder['hp']}/{builder['max_hp']}, "
                f"speed {speed:.2f}, upgrade level {builder.get('upgrade', 0)}")
        if builder.get('upgrading'):
            head += (f" (UPGRADING: {number(builder.get('upgrade_progress_credits'))} of "
                     f"{number(builder.get('upgrade_cost'))} paid)")
        elif builder.get('can_upgrade'):
            head += f" (upgrade available for {number(builder.get('upgrade_cost'))})"
        if builder.get('repairing'):
            head += ', repairing'
        if builder.get('hold'):
            head += ', ON HOLD'
        lines = [head]
        starport = builder['item'] == STARPORT
        if starport:
            lines.append('Starport' + self.starport_text(builder) + '.')
        queue = builder.get('queue') or []
        lines.append('Queue:' if queue else 'Queue: empty.')
        for entry in queue:
            text = (f"- {entry['sequence']}. {self.name(entry['item'])}, {number(entry.get('funded_credits'))} of "
                    f"{number(entry.get('cost'))} paid")
            if entry.get('plan_id'):
                text += f", plan_id {entry['plan_id']} (shared_sequence {entry.get('shared_sequence')})"
                if entry.get('at'):
                    text += f" at {xy(entry['at'])}"
            if entry.get('concrete_for'):
                text += f", slab for shared_sequence {entry['concrete_for']}"
            if entry.get('blocked'):
                text += f", BLOCKED ({entry.get('blocked_reason', 'waiting to be placed')}"
                if entry.get('blocked_seconds'):
                    text += f" for {entry['blocked_seconds']:.0f} s"
                text += ')'
            if entry.get('awaiting_concrete'):
                text += ', finished, waiting for its concrete'
            if entry.get('awaiting_range'):
                text += (f", finished, waiting for plan_id {entry['awaiting_range']['plan_id']} of builder "
                         f"{entry['awaiting_range']['builder']} to bring it into build range")
            seconds = None if starport else self.seconds_left(entry, options.get(entry['item']), speed)
            if seconds is not None:
                text += f', {seconds:.0f} s of building left'
            lines.append(text)
        if standing:
            lines.append('Standing: ' + self.standing_items(standing, builder))
        lines.append('Offers:' if options else 'Offers: none.')
        for option in options.values():
            text = f"- {option['item']} {option['name']}: {number(option['cost'])} credits"
            if not starport and speed > 0 and option.get('base_seconds'):
                text += f", {option['base_seconds'] / speed:.0f} s"
            if option.get('repeating'):
                text += ', REPEATING'
            if option.get('at_unit_cap'):
                text += ', at the unit cap'
            if option.get('sites'):
                text += '; sites ' + ' '.join(xy(site) for site in option['sites'][:3])
            lines.append(text)
        return '\n'.join(lines)

    def tool_sites(self, arguments):
        state = self.state()
        unit, item, builder = arguments.get('unit'), arguments.get('item'), arguments.get('builder')
        near = point(arguments, 'near')
        limit = integer(arguments, 'limit', 8, 1, 24)
        radius = integer(arguments, 'radius', 24, 0, 64)
        parameters = dict(limit=limit, radius=radius)
        if near is not None:
            parameters['near'] = near
        if unit is not None:
            if item is not None or builder is not None:
                raise ToolError('ask for an MCV (unit) or for a building (item, builder), not both')
            parameters['unit'] = unit
            what = f'MCV #{unit} to deploy a Construction Yard'
        else:
            if item is None:
                raise ToolError('sites needs item (a building) or unit (an MCV)')
            if builder is None:
                builder = next((row['id'] for row in state['builders'] if row['item'] == CONSTRUCTION_YARD
                                and any(option['item'] == item for option in row.get('options') or ())), None)
                if builder is None:
                    raise ToolError(f'none of your Construction Yards offers item {item} now; `producers` lists '
                                    'what each offers')
            parameters.update(builder=builder, item=item)
            what = f'{self.name(item)} from yard #{builder}'
        response = self.game.request('get_sites', **parameters)
        sites = response['sites']
        if not sites:
            return f"No legal site for {what} within {radius} tiles of {xy(response['near'])}."
        lines = [f"Sites for {what} near {xy(response['near'])}, nearest first ([x, y] is the top-left tile):"]
        for site in sites:
            text = f"- {xy(site['at'])}: {site['distance']} tiles away"
            if 'spice_distance' in site:
                spice = site['spice_distance']
                text += f', spice {spice} tiles away' if spice is not None else ', no spice near'
            lines.append(text)
        return '\n'.join(lines)

    def tool_harvesters(self, arguments):
        state = self.state()
        home = self.intel.home(state)
        refineries = state.get('refineries') or []
        harvesters = sorted(state.get('harvesters') or [], key=lambda row: row['id'])
        lines = [f"Harvesters {len(harvesters)}: {counts_text(Counter(row['state'] for row in harvesters))}."]
        for row in harvesters:
            text = f"- #{row['id']} {row['state']}"
            if row.get('inside'):
                text += ' in a refinery or a carryall (it takes orders once it is out)'
            else:
                text += f" at {xy(row['at'])}"
            text += f", cargo {row.get('cargo') or 0:.0f}, hp {row['hp']}/{row['max_hp']}"
            if row.get('heading'):
                text += f", heading {xy(row['heading'])}"
            refinery = min(refineries, key=lambda r: distance(r['at'], row['at']), default=None)
            if refinery is not None and not row.get('inside'):
                text += f"; refinery #{refinery['id']} {distance(refinery['at'], row['at']):.0f} tiles"
            lines.append(text)
        lines.append(f'Refineries {len(refineries)}' + (':' if refineries else '.'))
        for row in refineries:
            text = (f"- #{row['id']} at {where(row['at'], home)}: hp {row['hp']}/{row['max_hp']}, "
                    f"{row.get('booked_harvesters', 0)} harvesters booked, {row.get('nearby_harvesters', 0)} assigned")
            if 'bays' in row:
                text += f", {row['bays']} bays ({row.get('unloading_bays', 0)} unloading)"
            text += f", {number(row.get('delivery_per_minute'))} spice/min over the game"
            lines.append(text)
        fleet = state.get('fleet') or {}
        if fleet.get('trip_mean_seconds') is not None:
            text = f"Trips: {fleet['completed_trips']:.0f} completed, mean {fleet['trip_mean_seconds']:.0f} s"
            if fleet.get('recent_trip_mean_seconds') is not None:
                text += f", recently {fleet['recent_trip_mean_seconds']:.0f} s"
            lines.append(text + '.')
        carryalls = ((state.get('army') or {}).get(str(CARRYALL)) or {}).get('count', 0)
        lines.append(f'Carryalls {carryalls}: they lift harvesters on trips of 6 tiles or more, and damaged vehicles to a '
                     'Repair Yard.')
        mcvs = state.get('mcvs') or []
        for mcv in mcvs:
            lines.append(f"MCV #{mcv['id']} at {where(mcv['at'], home)}, hp {mcv['hp']}/{mcv['max_hp']}: {mcv_doing(mcv)}.")
        if not mcvs:
            lines.append('MCVs: none.')
        return '\n'.join(lines)

    def tool_spice(self, arguments):
        state = self.state()
        near = point(arguments, 'near') or self.intel.home(state)
        if near is None:
            raise ToolError('you have no base: give near')
        limit = integer(arguments, 'limit', 10, 1, 40)
        # The game reports spice per 8x8 area: one spice tile of the area and the area's total.
        cells = sorted(state.get('spice_cells') or [], key=lambda cell: distance(cell, near))
        if not cells:
            return 'No spice is known on the map.'
        refineries = state.get('refineries') or []
        harvesters = [row for row in state.get('harvesters') or () if not row.get('inside')]
        enemies = [unit for unit in state.get('enemy_units') or () if unit['item'] in self.intel.combat]
        worms = [unit for unit in state.get('enemy_units') or () if unit['item'] == SANDWORM]
        turrets = [building for building in state.get('enemy_buildings') or () if building['item'] in TURRETS]
        lines = [f'{len(cells)} areas of 8x8 tiles hold {number(sum(cell[2] for cell in cells))} spice; nearest to '
                 f'{xy(near)} first. Send harvesters to the spice tile shown.']
        for cell in cells[:limit]:
            tile, corner = cell[:2], [cell[0] // 8 * 8, cell[1] // 8 * 8]
            centre = [corner[0] + 3.5, corner[1] + 3.5]

            def close(at, reach, tile=tile, centre=centre):
                return min(distance(at, tile), distance(at, centre)) <= reach

            text = (f"- {number(cell[2])} spice in the area from {xy(corner)}: spice tile {xy(tile)}, "
                    f'{distance(tile, near):.0f} tiles {direction(near, tile)}')
            refinery = min(refineries, key=lambda row: distance(row['at'], tile), default=None)
            if refinery is not None:
                text += f"; refinery #{refinery['id']} {distance(refinery['at'], tile):.0f} tiles"
            mine = sum(close(row['at'], 8) for row in harvesters)
            if mine:
                text += f'; your harvesters there {mine}'
            danger = []
            units = [unit for unit in enemies if close(unit['at'], 10)]
            if units:
                danger.append(f"{len(units)} enemy combat units ({counts_text(Counter(unit['house'] for unit in units))})")
            guns = [building for building in turrets if close(building['at'], 10)]
            if guns:
                danger.append(f'{len(guns)} enemy turrets')
            if any(close(unit['at'], 10) for unit in worms):
                danger.append('a sandworm')
            if danger:
                text += '; within 10 tiles: ' + ', '.join(danger)
            lines.append(text)
        if len(cells) > limit:
            lines.append(f'{len(cells) - limit} farther areas not shown.')
        return '\n'.join(lines)

    def tool_buildings(self, arguments):
        state = self.state()
        item = arguments.get('item')
        everything = state.get('buildings') or []
        walls = sum(row['item'] == WALL for row in everything)
        rows = [row for row in everything if (row['item'] == item if item is not None else row['item'] != WALL)]
        if arguments.get('damaged'):
            rows = [row for row in rows if row['hp'] < row['max_hp']]
        home = self.intel.home(state)
        lines = [f"Buildings: {counts_text(Counter(row['name'] for row in everything if row['item'] != WALL))}; "
                 f'walls {walls}.']
        for row in sorted(rows, key=lambda row: (row['name'], row['id'])):
            text = f"- #{row['id']} {row['name']} at {where(row['at'], home)}: hp {row['hp']}/{row['max_hp']}"
            if row.get('repairing'):
                text += ', repairing'
            lines.append(text)
        return '\n'.join(lines)

    def tool_enemy(self, arguments):
        state = self.state()
        home = self.intel.home(state)
        near = point(arguments, 'near') or home
        if near is None:
            raise ToolError('you have no base: give near')
        radius = integer(arguments, 'radius', 25, 1, 128)
        houses = self.intel.survey(state)
        wanted = arguments.get('house')
        if wanted is not None:
            chosen = [house for house in houses if house.lower() == str(wanted).lower()]
            if not chosen:
                raise ToolError(f"house must be one of {', '.join(sorted(houses))}")
            houses = {chosen[0]: houses[chosen[0]]}
        lines = []
        for house, row in sorted(houses.items(), key=lambda entry: -entry[1]['value']):
            if not (row['buildings'] or row['units'] or row['harvesters'] or row['walls']):
                lines.append(f'{house}: nothing left in sight.')
                continue
            army = counts_text(Counter({self.name(item): count for item, count in row['units'].items()}), 6)
            built = counts_text(Counter({self.name(item): count for item, count in row['buildings'].items()}), 8)
            lines.append(f"{house}: army {sum(row['units'].values())} units worth {number(row['value'])} ({army}), "
                         f"{row['hunting']} hunting; harvesters {row['harvesters']}; buildings {built}; walls "
                         f"{row['walls']}; base {where(centroid(row['at']), home)}.")
            yards = [building for building in state.get('enemy_buildings') or ()
                     if building.get('house') == house and building['item'] == CONSTRUCTION_YARD]
            if yards:
                lines.append('  Construction Yards: ' + ', '.join(
                    f"#{yard['id']} at {where(yard['at'], home)}, hp {yard['hp']}/{yard['max_hp']}" for yard in yards))
        units = sorted((unit for unit in state.get('enemy_units') or ()
                        if unit['item'] in self.intel.combat and unit['house'] in houses
                        and distance(unit['at'], near) <= radius), key=lambda unit: distance(unit['at'], near))
        lines.append(f'Enemy combat units within {radius} tiles of {xy(near)}: {len(units)}' + (':' if units else '.'))
        for unit in units[:30]:
            lines.append(f"- {self.name(unit['item'])} ({unit['house']}) #{unit['id']} at {where(unit['at'], near)}, "
                         f"hp {unit['hp']}/{unit['max_hp']}, {unit.get('mode')}")
        if len(units) > 30:
            lines.append(f'- {len(units) - 30} more')
        return '\n'.join(lines)

    def tool_army(self, arguments):
        state = self.state()
        units = {int(item): row for item, row in (state.get('army') or {}).items()}
        fighting = {item: row for item, row in units.items() if item in self.intel.combat}
        others = {item: row for item, row in units.items() if item not in self.intel.combat}
        lines = [f"Your combat units: {counts_text(Counter({row['name']: row['count'] for row in fighting.values()}))}; "
                 f"worth {number(sum(row['value'] for row in fighting.values()))}."]
        if others:
            lines.append(f"Other units: {counts_text(Counter({row['name']: row['count'] for row in others.values()}))}.")
        lines += self.intel.quantbot(state)
        partner = state.get('partner') or {}
        for wave in ((state.get('management') or {}).get('waves') or [])[-3:]:
            lines.append('Recent ' + seat_informed.wave_text(wave) + '.')
        slots = [slot for slot in (partner.get('unit_mix') or {}).get('slots') or () if slot.get('target_bps')]
        if slots:
            lines.append("QuantBot's own unit mix by value (what it would build; you decide): " + ', '.join(
                f"{slot['name']} {slot['target_bps'] / 100:.0f}%" for slot in slots) + '.')
        return '\n'.join(lines)

    def tool_map(self, arguments):
        at = point(arguments, 'at')
        if at is None:
            raise ToolError('map needs at: [x, y]')
        radius = integer(arguments, 'radius', 8, 1, 16)
        response = self.game.request('get_tiles', at=at, radius=radius)
        (x0, y0), rows = response['origin'], response['rows']
        width = max((len(row) for row in rows), default=0)
        xs = [x0 + n for n in range(width)]
        lines = [f'Tiles from [{x0},{y0}], {width} wide and {len(rows)} high; read x down the header digits and y at '
                 'the left of each row.']
        if xs and xs[-1] >= 100:
            lines.append('     ' + ''.join(str(x // 100 % 10) if x >= 100 else ' ' for x in xs))
        lines.append('     ' + ''.join(str(x // 10 % 10) if x >= 10 else ' ' for x in xs))
        lines.append('     ' + ''.join(str(x % 10) for x in xs))
        lines += [f'{y0 + n:4d} {row}' for n, row in enumerate(rows)]
        lines.append(LEGEND)
        return '\n'.join(lines)

    def tool_forecast(self, arguments):
        horizon = integer(arguments, 'seconds', self.turn_seconds, 1, 120)
        state = self.state()
        credits = start = float(state['economy']['credits'])
        income = max(0, self.intel.income(state)) / 60
        lanes = []
        for builder in state['builders']:
            if builder['item'] == STARPORT:
                continue
            speed = builder.get('build_speed') or 0
            options = {option['item']: option for option in builder.get('options') or ()}
            work = []
            if not builder.get('upgrading'):
                for entry in builder.get('queue') or ():
                    option = options.get(entry['item'])
                    cost = entry.get('cost') or (option or {}).get('cost') or 0
                    duration = option['base_seconds'] / speed if option and option.get('base_seconds') and speed > 0 \
                        else None
                    progress = min(1.0, (entry.get('funded_credits') or 0) / cost) if cost else 0.0
                    work.append(dict(item=entry['item'], cost=cost, duration=duration, progress=progress))
            lanes.append(dict(builder=builder, work=work, done=[], idle_at=None))
        short_at, spent = None, 0.0
        for second in range(horizon):
            credits += income
            active = [lane for lane in lanes if lane['work'] and lane['work'][0]['duration']]
            wanted = sum(lane['work'][0]['cost'] / lane['work'][0]['duration'] for lane in active)
            share = 1.0 if wanted <= credits else max(0.0, credits / wanted)
            if share < 1 and short_at is None:
                short_at = second
            for lane in active:
                job = lane['work'][0]
                step = min(share / job['duration'], 1 - job['progress'])
                job['progress'] += step
                credits -= step * job['cost']
                spent += step * job['cost']
                if job['progress'] >= 1 - 1e-9:
                    lane['done'].append((self.name(job['item']), second + 1))
                    lane['work'].pop(0)
                    if not lane['work']:
                        lane['idle_at'] = second + 1
        lines = [f'Forecast for the next {horizon} s. Estimate: the queues as they stand, today\'s speeds, income '
                 f'{number(income * 60)}/min, credits shared out when short, standing orders not counted.']
        for lane in lanes:
            builder = lane['builder']
            done = ', '.join(f'{name} +{at} s' for name, at in lane['done'])
            if builder.get('upgrading'):
                status = 'upgrading'
            elif not builder.get('queue'):
                status = 'IDLE now'
            elif lane['work'] and not lane['work'][0]['duration']:
                status = 'stalled: no build speed'
            elif lane['work']:
                status = f'busy past +{horizon} s'
            else:
                status = f"IDLE from +{lane['idle_at']} s"
            lines.append(f"- #{builder['id']} {builder['name']}: " + (f'finishes {done}; ' if done else '') + status)
        lines.append(f'Credits {number(start)} now, about {number(credits)} at +{horizon} s: queued work takes '
                     f'{number(spent)}, harvesters bring {number(income * horizon)}.')
        if short_at is not None:
            lines.append(f'Credits run short from about +{short_at} s: producers then build only as fast as income '
                         'pays.')
        return '\n'.join(lines)

    def tool_order(self, arguments):
        orders = arguments.get('orders')
        if not isinstance(orders, list) or not 1 <= len(orders) <= 64 or \
                not all(isinstance(order, dict) for order in orders):
            raise ToolError('orders must be a list of 1 to 64 order objects')
        results = self.send(orders)
        self.ordered += list(zip(orders, results))
        lines = [f'{n}. {compact(order)} -> {receipt_text(result)}'
                 for n, (order, result) in enumerate(zip(orders, results), 1)]
        rejected = sum(not result.get('ok') for result in results)
        lines.append(f'{len(results) - rejected} accepted, {rejected} rejected.'
                     + (' Fix the rejected ones now.' if rejected else ''))
        return '\n'.join(lines)

    def tool_standing(self, arguments):
        plans = arguments.get('plans')
        if plans is not None:
            self.standing.update(plans, self.state())
        return self.standing_text(self.state())

    def tool_end_turn(self, arguments):
        notes = arguments.get('notes')
        if not isinstance(notes, str) or not notes.strip():
            raise ToolError('end_turn needs notes: your plan and what to check next turn')
        if len(notes) > NOTES_LIMIT:
            raise ToolError(f'notes must be at most {NOTES_LIMIT} characters; yours have {len(notes)}')
        self.notes, self.ended = notes.strip(), True
        return f'Turn ended. The game now runs {self.turn_seconds} s. Stop here: make no further tool calls.'

    # The window between turns

    def issue_standing(self, state, issued):
        if self.sends[self.game.turn_id] >= SEND_CALLS:
            return state
        builders = {builder['id'] for builder in state['builders']}
        self.standing.adopt(state, builders - self.builders if self.builders is not None else ())
        self.builders = builders
        orders = self.standing.ready(state)
        if not orders:
            return state
        results = self.send(orders)
        self.standing.accept(orders, results)
        issued.append(dict(seconds=state['seconds'], orders=orders, results=results))
        return self.refresh()

    def window(self):
        """Run the next window. Standing orders go out at its start, after every stop and at its end."""
        state = self.refresh()
        start, target = state['seconds'], state['cycle'] + round(self.turn_seconds * CYCLES_PER_SECOND)
        alerts, issued, segments = [], [], 0
        while not state['done']:
            state = self.issue_standing(state, issued)
            if state['cycle'] >= target:
                break
            cycle = state['cycle']
            state = self.game.advance_cycles(target - cycle)
            if state['cycle'] <= cycle:
                raise RuntimeError(f'the game did not advance from cycle {cycle}')
            segments += 1
            alerts += state.get('alerts') or []
        self.dirty = False
        return state, dict(start=start, alerts=alerts, issued=issued, segments=segments)

    # The turn report

    def report(self, state, window):
        lines = [f"- The game ran {clock(state['seconds'] - window['start'])}"
                 + (f" and stopped {window['segments'] - 1} times for alerts." if window['segments'] > 1 else '.')]
        groups = defaultdict(list)
        for alert in window['alerts']:
            groups[alert['event']].append(alert)
        for event, rows in groups.items():
            if event == 'wave_launched':
                for wave in rows:
                    lines.append(f"- wave {wave.get('number')} launched: {number(wave.get('members'))} units worth "
                                 f"{number(wave.get('value'))} toward {wave.get('front')}"
                                 + (' (your attack order)' if wave.get('ordered') else ''))
                continue
            names = Counter(self.name(alert['item']) for alert in rows if alert.get('item'))
            lines.append(f'- alert {event} x{len(rows)}' + (f': {counts_text(names, 6)}' if names else ''))
        events = state['management']['events']
        fresh, self.events_seen = events[self.events_seen:], len(events)
        grouped = defaultdict(Counter)
        for event in fresh:
            kind = event['event']
            if kind == 'mcv_deploy':
                lines.append(f"- MCV #{event['id']} deploying at {xy(event['at'])}: {event.get('result')}")
            elif kind == 'repair_stopped':
                grouped['repair stopped: ' + str(event.get('reason'))][event.get('name')] += 1
            else:
                grouped[kind.replace('_', ' ')][event.get('name')] += 1
        for kind, names in grouped.items():
            lines.append(f'- {kind}: {counts_text(names, 8)}')
        idle = self.idle_lines(state)
        if idle:
            lines.append('- producers idle in the window: ' + ', '.join(idle))
        issued = [(order, result) for batch in window['issued'] for order, result in zip(batch['orders'], batch['results'])]
        accepted = Counter(self.name(order['item']) if 'item' in order else 'upgrade'
                           for order, result in issued if result.get('ok'))
        if accepted:
            lines.append(f'- standing orders issued: {counts_text(accepted)}')
        for order, result in issued:
            if not result.get('ok'):
                lines.append(f"- standing order REJECTED, #{order['builder']}'s list is paused: {compact(order)}: "
                             f"{result.get('reason')}")
        return lines

    def idle_lines(self, state):
        times = state.get('production_time') or {}
        names = {str(builder['id']): builder['name'] for builder in state['builders']}
        lines = []
        for key, now in times.items():
            before = self.idle_seen.get(key)
            if before is not None and key in names and now['idle_seconds'] - before >= 1:
                lines.append(f"#{key} {names[key]} {now['idle_seconds'] - before:.0f} s")
        self.idle_seen = {key: row['idle_seconds'] for key, row in times.items()}
        return lines

    def prompt(self, state, window):
        """The turn report: called once per turn, since the INTELLIGENCE section keeps history."""
        seconds = state['seconds']
        deadline = (state.get('match') or {}).get('deadline_seconds') or 0
        lines = [f'TURN {self.turn} at {clock(seconds)}. You plan {clock(seconds)} to '
                 f'{clock(seconds + self.turn_seconds)}. Time limit {clock(deadline)}: '
                 f'{clock(max(0, deadline - seconds))} left.']
        if window is None:
            self.idle_lines(state)
            lines += ['', 'This is the first turn of the game.']
        else:
            lines += ['', 'SINCE YOUR LAST TURN'] + self.report(state, window)
        lines += ['', 'YOUR NOTES FROM LAST TURN', self.notes or '(none)', '', 'STATUS', self.status_text(state), '',
                  self.intel.section(state, None), '', self.standing_text(state), '',
                  f'Prepare your orders for the next {self.turn_seconds} s, then call end_turn with your notes.']
        return '\n'.join(lines)


class DeskHandler(socketserver.StreamRequestHandler):
    def handle(self):
        line = self.rfile.readline(1 << 20)
        try:
            request = json.loads(line)
        except ValueError:
            reply = dict(text='The desk could not read the request.', error=True)
        else:
            reply = self.server.desk.handle(request)
        try:
            self.wfile.write(json.dumps(reply).encode() + b'\n')
        except OSError:
            pass  # the model's CLI was stopped mid-call


class DeskServer(socketserver.ThreadingUnixStreamServer):
    daemon_threads = True

    def __init__(self, path, desk):
        self.desk = desk
        super().__init__(path, DeskHandler)


def stop_group(process):
    """End the CLI and everything it started, the MCP proxy included."""
    for sig, wait in ((signal.SIGTERM, 2), (signal.SIGKILL, None)):
        try:
            os.killpg(process.pid, sig)
        except (ProcessLookupError, PermissionError):
            pass
        try:
            process.wait(timeout=wait)
            if sig == signal.SIGTERM:
                break
        except subprocess.TimeoutExpired:
            pass


def model_turn(desk, args, system, prompt, socket_path, workdir, results):
    """One model turn on an open desk turn: Claude Code with the desk tools only, no settings or memory files."""
    n, state = desk.turn, desk.game.state
    (results / f'turn-{n}.prompt.txt').write_text(prompt, encoding='utf-8')
    config = compact({'mcpServers': {'dune': {'type': 'stdio', 'command': sys.executable,
                                              'args': [str(PROXY), socket_path, desk.token]}}})
    command = ['claude', '-p', '--setting-sources', '', '--disable-slash-commands', '--tools', '',
               '--strict-mcp-config', '--mcp-config', config, '--allowed-tools', 'mcp__dune',
               '--no-session-persistence', '--output-format', 'json', '--system-prompt', system]
    if args.effort != 'auto':
        command += ['--effort', args.effort]
    command += ['--model', args.model, prompt]  # variadic options above would swallow a prompt placed earlier
    out_path, err_path = results / f'turn-{n}.agent.json', results / f'turn-{n}.agent.stderr'
    started, timed_out = time.monotonic(), False
    with out_path.open('wb') as stdout, err_path.open('wb') as stderr:
        process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr, cwd=workdir,
                                   start_new_session=True)
        try:
            process.wait(timeout=args.agent_timeout)
        except subprocess.TimeoutExpired:
            timed_out = True
        finally:
            stop_group(process)
            desk.close_turn()
    raw = out_path.read_text(encoding='utf-8', errors='replace')
    try:
        result = json.loads(raw) if raw.strip() else None
    except ValueError:
        result = None
    if not isinstance(result, dict):
        result = None
    record = dict(turn=n, seconds=state['seconds'], turn_id=desk.game.turn_id, prompt_chars=len(prompt),
                  wall_seconds=round(time.monotonic() - started, 1), returncode=process.returncode,
                  timed_out=timed_out, tool_calls=sum(desk.calls.values()), tools=dict(desk.calls), ended=desk.ended,
                  orders=len(desk.ordered), rejected=sum(not receipt.get('ok') for _, receipt in desk.ordered),
                  notes=desk.notes if desk.ended else None)
    if result is not None:
        usage = result.get('usage') or {}
        record.update(is_error=bool(result.get('is_error')), num_turns=result.get('num_turns'),
                      duration_ms=result.get('duration_ms'), cost_usd=result.get('total_cost_usd'),
                      usage={key: usage.get(key) for key in TOKEN_FIELDS}, models=list(result.get('modelUsage') or ()),
                      stop_reason=result.get('stop_reason'), terminal_reason=result.get('terminal_reason'),
                      permission_denials=len(result.get('permission_denials') or ()),
                      reply=clip(result.get('result') or '', 500))
    stderr_text = err_path.read_text(encoding='utf-8', errors='replace')
    if timed_out:
        record['failure'] = f'the model took longer than {args.agent_timeout} s'
    elif result is None:
        record['failure'] = f'no JSON result (exit {process.returncode}): ' + clip(stderr_text or raw, 300)
    elif result.get('is_error'):
        record['failure'] = 'Claude Code reported an error: ' + clip(result.get('result') or '', 300)
    if 'failure' in record:
        record['usage_limit'] = bool(USAGE_LIMIT.search(record['failure'] + ' ' + stderr_text))
    return record


def load_benchmark(directory):
    """The native control game's series, read as it is: Benchmark.load would rebuild it inside that folder."""
    if directory is None:
        return None
    series = json.loads((Path(directory) / 'benchmark-series.json').read_text(encoding='utf-8'))
    if series.get('version') != seat_informed.SERIES_VERSION:
        raise RuntimeError(f"{directory} holds benchmark series version {series.get('version')}, not "
                           f'{seat_informed.SERIES_VERSION}')
    return seat_informed.Benchmark(series, 2)


def desk_manual(enemy_classes):
    """The manual with section 3 describing the AI that runs the seat's enemies in this game."""
    if not enemy_classes:
        raise SystemExit('agent-seat-desk: the manual covers skirmish and custom-map matches only')
    unknown = sorted(set(enemy_classes) - ENEMY_SECTIONS.keys())
    if unknown:
        raise SystemExit(f"agent-seat-desk: the manual describes no enemy of class {', '.join(unknown)}")
    sections = dict.fromkeys(ENEMY_SECTIONS[name] for name in enemy_classes)
    enemy = '\n'.join((HERE / name).read_text(encoding='utf-8') for name in sections)
    return MANUAL.read_text(encoding='utf-8').replace('<!-- enemy -->\n', enemy, 1)


def turn_line(record):
    text = (f"turn {record['turn']} at {clock(record['seconds'])}: {record['tool_calls']} calls, {record['orders']} "
            f"orders ({record['rejected']} rejected), {record['wall_seconds']:.0f} s")
    if record.get('cost_usd') is not None:
        text += f", ${record['cost_usd']:.2f}"
    if not record['ended']:
        text += ', no end_turn'
    if 'failure' in record:
        text += f"; FAILED: {record['failure']}"
    return text


def scorecard(initial, final, turns, windows, desk):
    start, end = initial['economy'], final['economy']
    elapsed = final['seconds'] - initial['seconds']
    times = final.get('production_time') or {}
    idle = sum(row['idle_seconds'] for row in times.values())
    available = sum(row['available_seconds'] for row in times.values())
    latencies = sorted(turn['wall_seconds'] for turn in turns)
    count = len(latencies)
    tokens = Counter()
    for turn in turns:
        for key, value in (turn.get('usage') or {}).items():
            tokens[key] += value or 0
    issued = [result for window in windows for batch in window['issued'] for result in batch['results']]
    income = end['spice_delivered'] - start['spice_delivered'] + end['tax_received'] - start['tax_received']
    return dict(turns=count, failed_turns=sum('failure' in turn for turn in turns),
                turns_without_end_turn=sum(not turn['ended'] for turn in turns),
                tool_calls=sum(turn['tool_calls'] for turn in turns), desk_errors=desk.desk_errors,
                orders=sum(turn['orders'] for turn in turns), rejected_orders=sum(turn['rejected'] for turn in turns),
                standing_issued=len(issued), standing_rejected=sum(not result.get('ok') for result in issued),
                game_seconds=elapsed,
                latency_mean_seconds=sum(latencies) / count if count else None,
                latency_p50_seconds=(latencies[(count - 1) // 2] + latencies[count // 2]) / 2 if count else None,
                latency_p95_seconds=latencies[math.ceil(count * .95) - 1] if count else None,
                tokens=dict(tokens), cost_usd=round(sum(turn.get('cost_usd') or 0 for turn in turns), 4),
                producer_idle_seconds=idle, producer_available_seconds=available,
                producer_idle_fraction=idle / available if available else None,
                income_per_game_minute=income * 60 / elapsed if elapsed else None,
                credits_start=start['credits'], credits_end=end['credits'],
                spent=end['spent_total'] - start['spent_total'],
                military_spent=end['military_spent'] - start['military_spent'],
                army_value_built=end['army_value_built'], army_value_lost=end['army_value_lost'],
                harvesters_start=start['harvesters'], harvesters_end=end['harvesters'],
                refineries_start=start['refineries'], refineries_end=end['refineries'],
                buildings_placed=final['activation']['placed_buildings'],
                storage_lost=end['storage_lost'] - start['storage_lost'])


def source_revision():
    done = subprocess.run(['git', '-C', str(HERE), 'rev-parse', 'HEAD'], capture_output=True, text=True)
    return done.stdout.strip() or None


def run(args):
    """Play one game with the model at the desk; returns the exit status."""
    if shutil.which('claude') is None:
        raise SystemExit('agent-seat-desk: the claude CLI is not on PATH')
    args.results = args.results.resolve()
    results = args.results
    results.mkdir(parents=True, exist_ok=True)
    workdir = results / 'agent-cwd'
    workdir.mkdir(exist_ok=True)
    bench = load_benchmark(args.benchmark_dir)
    socket_dir = tempfile.mkdtemp(prefix='desk-', dir='/tmp')
    socket_path = os.path.join(socket_dir, 's')
    turns, windows, failure = [], [], None
    try:
        with agent_seat.game_from_args(args) as game, \
                (results / 'desk-turns.jsonl').open('a', encoding='utf-8') as log:
            catalog = game.request('get_catalog')
            initial = game.state
            intel = seat_informed.Intelligence(catalog, bench, 2)
            desk = Desk(game, catalog, intel, results, args.turn_seconds)
            manual = results / 'manual.md'
            manual.write_text(desk_manual(game.enemy_classes), encoding='utf-8')
            system = SYSTEM.format(seconds=args.turn_seconds, calls=TOOL_CALLS) + '\n' + seat_informed.build_brief(
                catalog, initial, deadline=args.minutes * 60, benchmark=bench, revision=1, manual=manual)
            (results / 'brief.md').write_text(system, encoding='utf-8')
            server = DeskServer(socket_path, desk)
            threading.Thread(target=server.serve_forever, name='desk', daemon=True).start()
            try:
                state, window, failures = initial, None, 0
                while not state['done'] and (not args.max_turns or len(turns) < args.max_turns):
                    desk.open_turn()
                    record = model_turn(desk, args, system, desk.prompt(state, window), socket_path, workdir, results)
                    turns.append(record)
                    log.write(compact(dict(kind='turn', **record)) + '\n')
                    log.flush()
                    print(turn_line(record), flush=True)
                    failures = failures + 1 if 'failure' in record else 0
                    if record.get('usage_limit') or failures >= FAILURE_LIMIT:
                        failure = dict(type='usage_limit' if record.get('usage_limit') else 'model_failures',
                                       turn=record['turn'], message=record['failure'])
                        break
                    state, window = desk.window()
                    windows.append(window)
                    log.write(compact(dict(kind='window', turn=record['turn'], start=window['start'],
                                           end=state['seconds'], segments=window['segments'],
                                           alerts=dict(Counter(alert['event'] for alert in window['alerts'])),
                                           issued=window['issued'])) + '\n')
                    log.flush()
            except Exception as error:
                failure = dict(type='harness', message=f'{type(error).__name__}: {error}',
                               traceback=traceback.format_exc())
                print(failure['traceback'], file=sys.stderr, flush=True)
            finally:
                server.shutdown()
                server.server_close()
            try:
                final = game.end_game()
            except agent_seat.NativeShutdownError as error:
                final = error.final_state
                final['native_shutdown_failure'] = dict(message=str(error), returncode=game.process.returncode)
            except (RuntimeError, TimeoutError, ValueError) as error:  # the game itself went away
                final = dict(game.state, end_game_failure=f'{type(error).__name__}: {error}')
                failure = failure or dict(type='game', message=final['end_game_failure'])
            intel.section(final, None)
            comparison = bench.comparison(intel.own_points) if bench is not None else dict(agent=intel.own_points)
            (results / 'benchmark.json').write_text(json.dumps(comparison, indent=2) + '\n', encoding='utf-8')
            (results / 'combat.md').write_text(intel.combat_page(final, '# Army combat'), encoding='utf-8')
            final['run'] = dict(harness='agent-seat-desk', model=args.model, effort=args.effort,
                                turn_seconds=args.turn_seconds, agent_timeout=args.agent_timeout,
                                max_turns=args.max_turns, tool_calls_per_turn=TOOL_CALLS, seed=args.seed,
                                minutes=args.minutes, house=args.house, partner_role=args.partner_role,
                                scenario_sides=args.scenario_sides, skirmish=args.skirmish,
                                custom_map=str(args.custom_map) if args.custom_map else None,
                                game_options=str(args.game_options) if args.game_options else None,
                                build_dir=str(args.build_dir), source=source_revision(),
                                benchmark=str(args.benchmark_dir) if args.benchmark_dir else None)
            final['agent_notes'] = desk.notes
            final['execution_status'] = 'failed' if failure else 'completed'
            if failure:
                final['failure'] = failure
            final['scorecard'] = scorecard(initial, final, turns, windows, desk)
            (results / 'score.json').write_text(json.dumps(final, indent=1) + '\n', encoding='utf-8')
            print(compact(dict(outcome=final.get('outcome'), seconds=final.get('seconds'), turns=len(turns),
                               execution_status=final['execution_status'],
                               cost_usd=final['scorecard']['cost_usd'])), flush=True)
    finally:
        shutil.rmtree(socket_dir, ignore_errors=True)
    return 1 if failure else 0
