#!/usr/bin/env python3
"""Scripted Dune Bench builder that applies QuantBot's build rules through --command.

One process per paused turn: it reads the informed seat's turn JSON on stdin, recomputes every target
from that state and prints one reply. It calls no model and keeps no memory between turns; an exact
order the seat rejected (decision_context.recent_rejections, order_fix) is never repeated.

It follows native QuantBot's build in the benchmark's all-against-atreides control game (seed r1), which
QuantBot won:
- Opening: every yard goes to level 1 for 2x2 concrete. The Heavy Factory stays at level 1 and builds only
  MCVs until eight yards stand (native: 5:10); the yards then add Heavy Factories, two per yard up to
  eleven (native: ten by 5:56), which go to level 3 and build only combat units.
- Harvesters while the army is worth twice their cost, and at least as many as native had at that minute
  (28 at 7:00, 66 at 10:00, 100 at 13:00); at least two per refinery and four more, at most three per
  refinery and three more. Refineries: one per three harvesters, owned or at native's pace, plus one.
- Repair Yards: one, and one more per 12,000 of army.
- Tech waits for the army: Rocket Turrets on up to six level-2 yards, a Starport, House IX and a Palace once
  the army is worth 35,000, or from 10:30 (native: from 10:04). From then harvested credits the factories
  cannot spend (economy.stored) add lanes: with 8,000 banked and every Light or High Tech Factory busy one
  more of that type. From 13:30 (native: 13:37) two more Heavy Factories, a Windtrap per seven builders,
  and with 15,000 banked and every Heavy Factory busy one more Heavy Factory.
- The unit mix by value is the one QuantBot's own code sets each turn from this house's combat results
  (partner.unit_mix). As in QuantBot's factories, every share is planned against the army the credits can
  fund (army value plus credits), so the largest shares are built first: Siege Tanks and Quads before Tanks
  and Trikes (native r1 by 7:00: Siege 14, Launcher 8, Tank 1, Quad 25, Trike 0). A factory builds the
  affordable type furthest below its planned share; with every share met, a Heavy Factory builds the type
  least over its share and the other factories wait.
- Factories, Repair Yards and Rocket Turrets take the offered site nearest the closest enemy base (in 8-tile
  bands, then the most open ground), as native's base grows toward the front: in r1 its Heavy Factories run
  west along the top edge from 50,0 and its yards stand at x 41-49, toward Ordos. Other buildings take the
  most open ground; refineries keep the seat's spice ranking.
The slabs a yard lays for a building (Concrete first) do not count against its two queued buildings. A plan
blocked for 20 seconds moves to another offered site or is cancelled. QuantBot keeps the army and launches
the waves.

    tools/dune-bench/harness.py informed-v2 ... --informed 2 --preset builder --strategy direct \\
        --concrete-first --command "python3 tools/dune-bench/quant_builder.py" --model quant-builder-v10
"""

import json
import math
import re
import sys
import traceback
from collections import Counter

YARD, HEAVY, HITECH, IX, LIGHT, PALACE, OUTPOST, REFINERY, REPAIR = 2, 4, 5, 6, 7, 8, 9, 10, 11
ROCKET_TURRET, STARPORT, WINDTRAP = 12, 16, 18
CARRYALL, HARVESTER, LAUNCHER, MCV, THOPTER, QUAD, SIEGE, SONIC, TANK, TRIKE = 27, 31, 33, 34, 35, 36, 39, 40, 41, 42
NAMES = {LAUNCHER: 'Launcher', THOPTER: 'Ornithopter', QUAD: 'Quad', SIEGE: 'Siege Tank', SONIC: 'Sonic Tank',
         TANK: 'Tank', TRIKE: 'Trike'}
NONCOMBAT = {27, 30, 31, 34, 38, 50, 51}
STRUCTURES = set(range(1, 20)) | {48, 49, 88, 89}
FACTORIES = {1, HEAVY, HITECH, LIGHT, STARPORT, 19}
# Footprints (width, height) when the brief's tech table is absent; anything else is 2x2.
SIZES = {HEAVY: (3, 2), HITECH: (3, 2), REFINERY: (3, 2), REPAIR: (3, 2), 88: (3, 2), STARPORT: (3, 3),
         PALACE: (3, 3), 48: (3, 3), 49: (4, 4), 3: (1, 1), ROCKET_TURRET: (1, 1), 14: (1, 1), 17: (1, 1), 89: (1, 1)}
# QuantBot's army by value: before, and after, House IX with a level-1 High Tech Factory.
EARLY_MIX = {SIEGE: .31, LAUNCHER: .20, QUAD: .20, TRIKE: .15, TANK: .14}
LATE_MIX = {SONIC: .22, SIEGE: .20, LAUNCHER: .13, QUAD: .13, THOPTER: .13, TRIKE: .10, TANK: .09}
# Levels QuantBot buys: MCVs need Heavy level 1 and Siege Tanks level 3, Quads Light level 1 and
# 'Thopters High Tech level 1. Yards go to level 1 for 2x2 concrete and level 2 for Rocket Turrets.
UPGRADES = {HEAVY: 3, LIGHT: 1, HITECH: 1}
REPAIR_ORDER = {YARD: 0, HEAVY: 1, REFINERY: 2, REPAIR: 3, LIGHT: 4, HITECH: 4, STARPORT: 4, IX: 5, PALACE: 5}
MAX_HARVESTERS, MAX_YARDS, MAX_ORDERS, MAX_LANES, MAX_REPAIR, TURRET_YARDS = 100, 8, 64, 8, 16, 6
SLABS = {14, 15}
BLOCKED_SECONDS = 20
# Native QuantBot's timeline: MCVs until 8:00 at the latest, eleven Heavy Factories, tech once the army is
# worth 35,000 or from 10:30, and two more Heavy Factories and Windtraps from 13:30. Army value per harvester
# (twice its cost) and per Repair Yard.
OPENING_SECONDS, OPENING_HEAVY, LATE_HEAVY, LATE_ARMY, LATE_SECONDS, GROWTH_SECONDS = 480, 11, 13, 35000, 630, 810
ARMY_PER_HARVESTER, ARMY_PER_REPAIR = 600, 12000
# Native QuantBot's harvesters at each minute from 5:00 to 13:00 (seconds, harvesters).
NATIVE_HARVESTERS = ((300, 3), (360, 16), (420, 28), (480, 42), (540, 58), (600, 66), (660, 82), (720, 89), (780, 100))
# Harvested credits banked before another busy factory is added: Light and High Tech, and Heavy.
LANE_CREDITS, SURPLUS_CREDITS = 8000, 15000
# Enemy bases in the informed intelligence ("- Ordos: ...; base [11,83] 89 tiles SW."); sites for FRONT_ITEMS
# are ranked by their distance to the closest one in FRONT_BAND-tile bands.
ENEMY_BASE = re.compile(r'^- \w+:.*?base \[(\d+),(\d+)\] (\d+) tiles', re.M)
FRONT_ITEMS, FRONT_BAND = FACTORIES | {REPAIR, ROCKET_TURRET}, 8


def native_harvesters(seconds):
    """Native QuantBot's harvester count at this game time, linear between its minutes."""
    before_at, before = 0, 0
    for at, count in NATIVE_HARVESTERS:
        if seconds < at:
            return before + int((count - before) * (seconds - before_at) / (at - before_at))
        before_at, before = at, count
    return before


def order_key(order):
    return json.dumps(order, sort_keys=True, separators=(',', ':'))


def rejected_keys(rows):
    return {order_key(row['order']) for row in rows or () if isinstance(row, dict) and isinstance(row.get('order'), dict)}


def clock(seconds):
    return f'{int(seconds) // 60}:{int(seconds) % 60:02d}'


class Turn:
    """Orders for one paused state, in QuantBot's priority order."""

    def __init__(self, state, rejected):
        self.now = float(state.get('seconds') or 0)
        economy = state.get('economy') or {}
        # The compact informed state drops economy.credits; the house holds starting plus stored credits.
        self.credits = economy['credits'] if 'credits' in economy else economy.get('starting', 0) + economy.get('stored', 0)
        # Spending takes stored (harvested) credits first, so what remains there is income the factories did not use.
        self.stored = economy.get('stored', self.credits)
        self.spent = 0
        self.rejected = rejected
        self.orders = []
        self.sizes = dict(SIZES)
        for match in re.finditer(r'^\| (\d+) \| [^|\n]+ \| (\d+)x(\d+) \|', state.get('brief') or '', re.M):
            self.sizes[int(match[1])] = int(match[2]), int(match[3])
        self.builders = sorted(state.get('builders') or [], key=lambda row: row['id'])
        self.buildings = state.get('buildings') or []
        self.mcvs = state.get('mcvs') or []
        self.harvesters = len(state.get('harvesters') or ())
        self.army = {int(item): row for item, row in (state.get('army') or {}).items()}
        self.enemy_air = (state.get('enemy_army') or {}).get(str(THOPTER), {}).get('count', 0)
        self.unit_mix = (state.get('partner') or {}).get('unit_mix') or {}
        self.owned = Counter(row['item'] for row in self.buildings)
        self.queued = Counter(entry['item'] for row in self.builders for entry in row.get('queue') or ())
        self.value = Counter({item: row.get('value', 0) for item, row in self.army.items() if item not in NONCOMBAT})
        self.tiles = set()
        for row in self.buildings:
            self.cover(row['item'], row['at'])
        for row in self.builders:
            for entry in row.get('queue') or ():
                if row['item'] != YARD and entry['item'] not in NONCOMBAT:
                    self.value[entry['item']] += entry.get('cost', 0)
                if entry.get('at'):
                    self.cover(entry['item'], entry['at'])
        self.targets = {}
        self.army_value = sum(row.get('value', 0) for item, row in self.army.items() if item not in NONCOMBAT)
        self.opening = self.now < OPENING_SECONDS and self.count(YARD) < self.yard_target()
        self.late = self.army_value >= LATE_ARMY or self.now >= LATE_SECONDS
        bases = sorted((int(match[3]), int(match[1]), int(match[2]))
                       for match in ENEMY_BASE.finditer(state.get('intelligence') or ''))
        self.front = bases[0][1:] if bases else None

    # Counts include queued items and this turn's orders.
    def count(self, item):
        if item == HARVESTER:
            return self.harvesters + self.queued[HARVESTER]
        if item == YARD:
            return self.owned[YARD] + len(self.mcvs) + self.queued[MCV]
        if item in STRUCTURES:
            return self.owned[item] + self.queued[item]
        return self.army.get(item, {}).get('count', 0) + self.queued[item]

    @property
    def cash(self):
        return self.credits - self.spent

    def box(self, item, at):
        width, height = self.sizes.get(item, (2, 2))
        return [(x, y) for x in range(at[0], at[0] + width) for y in range(at[1], at[1] + height)]

    def cover(self, item, at):
        self.tiles.update(self.box(item, at))

    def crowding(self, item, at):
        """Own tiles in the ring around a footprint; open ground keeps exits and later sites free."""
        width, height = self.sizes.get(item, (2, 2))
        return sum((x, y) in self.tiles for x in range(at[0] - 1, at[0] + width + 1)
                   for y in range(at[1] - 1, at[1] + height + 1)
                   if not (at[0] <= x < at[0] + width and at[1] <= y < at[1] + height))

    def add(self, order, cost=0):
        if len(self.orders) >= MAX_ORDERS or order_key(order) in self.rejected:
            return False
        self.orders.append(order)
        self.spent += cost
        return True

    def plan(self):
        for mcv in self.mcvs:
            if mcv.get('can_deploy'):
                self.add({'op': 'deploy', 'unit': mcv['id']})
        self.unblock()
        self.repair()
        self.upgrade()
        self.produce(economy=True)
        self.construct()
        self.produce(economy=False)
        return self.orders

    def repair(self):
        damaged = [row for row in self.buildings if not row.get('repairing')
                   and row['hp'] < row['max_hp'] * (0.9 if row['item'] in REPAIR_ORDER else 0.75)]
        damaged.sort(key=lambda row: (REPAIR_ORDER.get(row['item'], 6), row['hp'] / row['max_hp'], row['id']))
        for row in damaged[:24]:
            if self.cash <= 200:
                return
            self.add({'op': 'repair', 'builder': row['id']})

    def upgrade(self):
        """Yards to level 1, and up to six to level 2 once tech is due; Heavy Factories stay at level 1 for
        MCVs through the opening, then go to level 3."""
        yards = sorted((row for row in self.builders if row['item'] == YARD),
                       key=lambda row: (-row.get('upgrade', 0), row['id']))
        turret_yards = {row['id'] for row in yards[:TURRET_YARDS]} if self.late else set()
        for row in self.builders:
            if row['item'] == YARD:
                level = 2 if row['id'] in turret_yards else 1
            elif row['item'] == HEAVY and self.opening:
                level = 1
            else:
                level = UPGRADES.get(row['item'], 0)
            if row.get('upgrade', 0) >= level or row.get('upgrading') or not row.get('can_upgrade'):
                continue
            cost = row.get('upgrade_cost', 0)
            if self.cash >= cost + 500:
                self.add({'op': 'upgrade', 'builder': row['id']}, cost)

    def unblock(self):
        """Move a long-blocked plan to another offered site; cancel it when none is free."""
        for yard in self.builders:
            if yard['item'] != YARD:
                continue
            options = {option['item']: option for option in yard.get('options') or ()}
            for entry in yard.get('queue') or ():
                if not entry.get('blocked') or entry.get('plan_id') is None \
                        or (entry.get('blocked_seconds') or 0) < BLOCKED_SECONDS:
                    continue
                order = {'builder': yard['id'], 'plan_id': entry['plan_id']}
                at = self.site(yard, entry['item'], (options.get(entry['item']) or {}).get('sites') or ())
                if at is not None and self.add(dict(order, op='move_plan', at=at)):
                    self.cover(entry['item'], at)
                elif self.add(dict(order, op='cancel')):
                    self.queued[entry['item']] -= 1

    def mix(self):
        """QuantBot's unit mix: the shares its own code sets now from this house's results, else its starting shares.
        A type it gives no share still counts toward the army it shares out, and is never built."""
        if self.unit_mix.get('ready'):
            learned = {slot['item']: slot['target_bps'] / 10000 for slot in self.unit_mix.get('slots') or ()
                       if slot['available']}
            if any(learned.values()):
                return learned
        late = self.owned[IX] and any(row['item'] == HITECH and row.get('upgrade', 0) >= 1 for row in self.builders)
        mix = dict(LATE_MIX if late else EARLY_MIX)
        if self.enemy_air:
            mix[LAUNCHER] = max(mix[LAUNCHER], .20)
        return mix

    def produce(self, *, economy):
        """MCVs, harvesters and Carryalls before the yards spend; combat units after them."""
        harvester_cap = self.harvester_target()
        carryall_target = (self.count(HARVESTER) + 4) // 5 + 1
        mix = self.mix()
        for row in self.builders:
            if row['item'] not in (HEAVY, LIGHT, HITECH):
                continue
            options = {option['item']: option for option in row.get('options') or ()
                       if not option.get('at_unit_cap')
                       and order_key({'op': 'queue', 'builder': row['id'], 'item': option['item']}) not in self.rejected}
            mine = Counter(entry['item'] for entry in row.get('queue') or ())
            while sum(mine.values()) < (2 if self.cash >= 5000 else 1):
                item = None
                if economy and row['item'] == HEAVY:
                    if MCV in options and mine[MCV] < 2 and self.count(YARD) < self.targets.get('yards', self.yard_target()) \
                            and self.cash >= 1900:
                        item = MCV
                    elif not self.opening and HARVESTER in options and self.count(HARVESTER) < harvester_cap \
                            and self.cash >= options[HARVESTER]['cost']:
                        item = HARVESTER
                elif economy and row['item'] == HITECH:
                    if CARRYALL in options and self.count(CARRYALL) < carryall_target and self.cash >= options[CARRYALL]['cost'] + 1000:
                        item = CARRYALL
                elif not economy and (row['item'] != HEAVY or row.get('upgrade', 0) >= 3):
                    item = self.combat_unit(options, mix, fill=row['item'] == HEAVY)
                if item is None:
                    break
                cost = options[item].get('cost', 0)
                if not self.add({'op': 'queue', 'builder': row['id'], 'item': item}, cost):
                    break
                mine[item] += 1
                self.queued[item] += 1
                if item not in NONCOMBAT:
                    self.value[item] += cost

    def combat_unit(self, options, mix, *, fill):
        """QuantBot's allocation: each share of the army the credits can fund, largest deficit first."""
        choices = [item for item in options if mix.get(item, 0) > 0 and self.cash >= options[item].get('cost', 0)]
        if not choices:
            return None
        plan = sum(self.value.values()) + self.cash
        best = max(choices, key=lambda item: (mix[item] * plan - self.value[item], -item))
        if mix[best] * plan > self.value[best]:
            return best
        if not fill:
            return None
        return min(choices, key=lambda item: ((self.value[item] + options[item]['cost']) / mix[item], item))

    def yard_target(self):
        credits, harvesters = self.credits, self.count(HARVESTER)
        return max(1, min(MAX_YARDS, int(max(min(credits / 4000, 1 + harvesters / 8), 1 + credits / 10000))))

    def harvester_goal(self):
        """Native's harvesters at this minute, or more while the army is worth twice their cost."""
        return min(MAX_HARVESTERS, max(native_harvesters(self.now), self.army_value // ARMY_PER_HARVESTER))

    def harvester_target(self):
        """The goal, at least two per refinery and four more, at most three per refinery and three more, queued
        refineries included."""
        refineries = self.owned[REFINERY] + self.queued[REFINERY]
        return min(MAX_HARVESTERS, 3 * refineries + 3, max(2 * refineries + 4, self.harvester_goal()))

    def busy_lanes(self, item, banked):
        """One more factory of a type while every one is busy and that much harvested income is unspent; else 0."""
        rows = [row for row in self.builders if row['item'] == item]
        if rows and not self.queued[item] and self.stored - self.spent >= banked and all(row.get('queue') for row in rows):
            return len(rows) + 1
        return 0

    def construct(self):
        late = self.late
        heavy = min(OPENING_HEAVY, 2 * max(1, self.owned[YARD]))
        if self.now >= GROWTH_SECONDS:
            heavy = max(LATE_HEAVY, min(24, self.busy_lanes(HEAVY, SURPLUS_CREDITS)))
        producers = sum(row['item'] in FACTORIES or row['item'] == YARD for row in self.builders)
        turrets = any(ROCKET_TURRET in {option['item'] for option in row.get('options') or ()}
                      for row in self.builders if row['item'] == YARD)
        self.targets = targets = dict(
            yards=self.yard_target(), heavy=heavy, refineries=max(self.count(HARVESTER), native_harvesters(self.now)) // 3 + 1,
            harvesters=self.harvester_target(), repair=min(MAX_REPAIR, 1 + self.army_value // ARMY_PER_REPAIR),
            light=max(1, min(MAX_LANES, self.busy_lanes(LIGHT, LANE_CREDITS))) if late else 1,
            hitech=max(1, min(MAX_LANES, self.busy_lanes(HITECH, LANE_CREDITS))) if late else 1,
            turrets=1 + producers // 2 if late and turrets else 0)
        tiers = [[(WINDTRAP, 1)], [(REFINERY, 1)], [(OUTPOST, 1)], [(LIGHT, 1)], [(HEAVY, 1)], [(HITECH, 1)],
                 [(REPAIR, 1)],
                 [(HEAVY, targets['heavy']), (REFINERY, targets['refineries'])],
                 [(REPAIR, targets['repair'])],
                 [(ROCKET_TURRET, targets['turrets'])],
                 [(STARPORT, int(late))], [(IX, int(late))], [(PALACE, int(late and self.credits > 5000))],
                 [(LIGHT, targets['light']), (HITECH, targets['hitech'])],
                 [(WINDTRAP, max(1, len(self.builders) // 7) if self.now >= GROWTH_SECONDS else 1)]]
        yards = sorted((row for row in self.builders if row['item'] == YARD),
                       key=lambda row: (len(row.get('queue') or ()), row['id']))
        for yard in yards:
            room = (2 if self.cash >= 1500 else 1) - sum(entry['item'] not in SLABS for entry in yard.get('queue') or ())
            while room > 0 and self.place(yard, tiers):
                room -= 1

    def place(self, yard, tiers):
        options = {option['item']: option for option in yard.get('options') or () if not option.get('at_unit_cap')}
        for tier in tiers:
            wanted = sorted((self.count(item) / target, index, item) for index, (item, target) in enumerate(tier)
                            if item in options and self.count(item) < target)
            for _, _, item in wanted:
                cost = options[item].get('cost', 0)
                at = self.site(yard, item, options[item].get('sites') or ())
                if self.cash < cost or at is None:
                    continue
                if self.add({'op': 'plan', 'builder': yard['id'], 'item': item, 'at': at}, cost):
                    self.queued[item] += 1
                    self.cover(item, at)
                    return True
        return False

    def site(self, yard, item, sites):
        """An offered site clear of this turn's plans: toward the front for FRONT_ITEMS, then open ground;
        refineries keep the seat's spice ranking."""
        best = None
        for index, at in enumerate(sites):
            if any(tile in self.tiles for tile in self.box(item, at)) \
                    or order_key({'op': 'plan', 'builder': yard['id'], 'item': item, 'at': at}) in self.rejected:
                continue
            if item == REFINERY:
                rank = (0, 0, index)
            else:
                band = 0 if self.front is None or item not in FRONT_ITEMS \
                    else int(math.dist(at, self.front)) // FRONT_BAND
                rank = (band, self.crowding(item, at), index)
            if best is None or rank < best[0]:
                best = rank, at
        return None if best is None else list(best[1])

    def summary(self):
        heavy = [row for row in self.builders if row['item'] == HEAVY]
        level3 = sum(row.get('upgrade', 0) >= 3 for row in heavy)
        targets = self.targets
        shares = sorted(((share, item) for item, share in self.mix().items() if share), reverse=True)[:4]
        mix = ', '.join(f'{NAMES.get(item, item)} {share:.0%}' for share, item in shares)
        source = ('learned' if self.unit_mix.get('learning') else 'starting') if self.unit_mix.get('ready') else 'static'
        return (f"yards {self.count(YARD)}/{targets.get('yards', '-')}, Heavy Factories {len(heavy)} ({level3} at level 3)"
                f"/{targets.get('heavy', '-')}, Light {self.owned[LIGHT]}/{targets.get('light', '-')}, High Tech "
                f"{self.owned[HITECH]}/{targets.get('hitech', '-')}, refineries {self.owned[REFINERY]}/"
                f"{targets.get('refineries', '-')}, harvesters {self.harvesters}/{targets.get('harvesters', '-')}, "
                f"Repair Yards {self.owned[REPAIR]}/{targets.get('repair', '-')}, Rocket Turrets "
                f"{self.owned[ROCKET_TURRET]}/{targets.get('turrets', '-')}, credits {round(self.credits)}; "
                f"{source} mix {mix}")

    def decision(self):
        return dict(decision='Apply QuantBot build targets: ' + self.summary(),
                    why="Native QuantBot won this match with this build; the targets follow its timeline and "
                        "formulas from the current state and its unit mix from this house's combat results",
                    assumptions=['Offered sites stay legal until the orders run',
                                 'QuantBot launches attack waves itself once a Repair Yard exists'],
                    expect=f"By {clock(self.now + 120)} the yards, Heavy Factories and refineries reach their targets or credits run short",
                    check_at=int(self.now) + 120)


def respond(payload):
    context = payload.get('decision_context') or {}
    fix = payload.get('order_fix')
    rejected = rejected_keys(context.get('recent_rejections'))
    if fix:
        rejected |= rejected_keys(fix.get('rejected'))
    turn = Turn(payload, rejected)
    orders = turn.plan()
    reply = dict(game_id=payload.get('game_id'), turn_id=payload.get('turn_id'), orders=orders,
                 notes='quant-builder: ' + turn.summary())
    if fix:
        # Accepted orders already ran; answer only for the builders and units whose orders failed.
        targets = {row['order'].get('builder', row['order'].get('unit'))
                   for row in fix.get('rejected') or () if isinstance(row, dict) and isinstance(row.get('order'), dict)}
        reply['orders'] = [order for order in orders if order.get('builder', order.get('unit')) in targets]
    else:
        reply['decisions'] = [turn.decision()]
    return reply


def main():
    payload = json.load(sys.stdin)
    try:
        reply = respond(payload)
    except Exception:  # A planning bug must not end a benchmark game; the harness keeps stderr per turn.
        traceback.print_exc()
        reply = dict(game_id=payload.get('game_id'), turn_id=payload.get('turn_id'), orders=[], notes='quant-builder error; see stderr')
        if not payload.get('order_fix'):
            now = int(payload.get('seconds') or 0)
            reply['decisions'] = [dict(decision='Skip this turn after a script error', why='The planner raised; see stderr',
                                       assumptions=['The next turn recovers'], expect='Normal orders next turn',
                                       check_at=now + 60)]
    json.dump(reply, sys.stdout, separators=(',', ':'))


if __name__ == '__main__':
    main()
