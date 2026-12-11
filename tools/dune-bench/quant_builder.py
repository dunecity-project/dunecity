#!/usr/bin/env python3
"""Scripted Dune Bench builder that applies QuantBot's own build rules through --command.

One process per paused turn: it reads the informed seat's turn JSON on stdin, recomputes every target
from that state and prints one reply. It calls no model and keeps no memory between turns; an exact
order the seat rejected (decision_context.recent_rejections, order_fix) is never repeated.

The rules are QuantBot's (docs/dune-bench/SUITE.md, "Builder guidance"): Construction Yards toward
eight through MCVs; Heavy Factories by spendable credits (credits less the unpaid cost of queued orders,
as QuantBot's build pass counts them), to level 3 before they build combat units, and two more while
three in four are busy below the army budget QuantBot plans against (partner.planning_budget); about
three harvesters per refinery on the spice-facing sites the seat lists first; Repair Yards by army size;
Rocket Turrets up to 1 + producers / 3; and QuantBot's unit mix by value. The mix is the one QuantBot's
own code sets each turn from this house's combat results (partner.unit_mix); a factory builds the type
the credits cover that is furthest below its share of the army once built. Harvested credits the
factories cannot spend (economy.stored, which the house spends before its starting credits) add lanes,
as QuantBot's capital planner does: with 8,000 banked and every Light or High Tech Factory busy one more
of that type, with 15,000 and every Heavy Factory busy one more past the army budget. A plan blocked for
20 seconds moves to another offered site or is cancelled. QuantBot keeps the army and launches the waves.

Production cover (v4): QuantBot's build pass runs every 0.8 s and keeps one item queued per factory, but
this seat acts only at turns, so each combat factory is queued to last until the next turn
(decision_context.production.next_turn_seconds), least-covered factory first. A queued item draws its
price only while it builds, so those queues are funded from credits plus the income due before the next
turn (production.income_per_minute), less what queued work already draws by then and a reserve of 2,000
credits for harvesters, refineries and repairs, instead of from credits at full price. Harvesters follow
what the factories spend: the cap of 100 rises to the harvesters that spending needs at the measured
income per harvester (production.harvesters_to_fund), up to 150.

Three of QuantBot's rules are left out because they lost army on the benchmark game: its factories'
harvester priority (harvesters only while the army is worth twice their cost) held harvesters near 66 at
10:00 against 103 without it; its extra Light and High Tech Factories for the mix's shortfall gave this
seat six Light Factories and an army of mostly Trikes and Quads, so one of each is kept until income is
banked; and its factories' unit choice counts only spendable credits, which left this seat's factories
without orders while credits came in.

    tools/dune-bench/harness.py informed-v2 ... --informed 2 --preset builder --strategy direct \\
        --command "python3 tools/dune-bench/quant_builder.py" --model quant-builder-v4
"""

import json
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
# 'Thopters High Tech level 1. One yard goes to level 2 for Rocket Turrets.
UPGRADES = {HEAVY: 3, LIGHT: 1, HITECH: 1}
REPAIR_ORDER = {YARD: 0, HEAVY: 1, REFINERY: 2, REPAIR: 3, LIGHT: 4, HITECH: 4, STARPORT: 4, IX: 5, PALACE: 5}
BASE_HARVESTERS, MAX_HARVESTERS, MAX_YARDS, MAX_ORDERS, MAX_LANES = 100, 150, 8, 64, 8
BLOCKED_SECONDS = 20
# Harvested credits banked before another busy factory is added: Light and High Tech, and Heavy past the budget.
LANE_CREDITS, SURPLUS_CREDITS = 8000, 15000
# Credits the combat queues leave for harvesters, refineries and repairs at the next turn.
RESERVE_CREDITS = 2000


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
        production = (state.get('decision_context') or {}).get('production') or {}
        # The longest a factory waits for the next turn, and income per minute: the seat's Production line, else the
        # informed turn windows (30 s for ten minutes, then 60 s) and the game-mean yield of today's harvesters.
        self.window = production.get('next_turn_seconds') or (30 if self.now < 600 else 60)
        self.income = production.get('income_per_minute')
        if self.income is None:
            self.income = self.harvesters * (economy.get('spice_per_harvester_minute') or 0)
        self.harvester_cap = min(MAX_HARVESTERS, max(BASE_HARVESTERS, production.get('harvesters_to_fund') or 0))
        self.army = {int(item): row for item, row in (state.get('army') or {}).items()}
        self.enemy_air = (state.get('enemy_army') or {}).get(str(THOPTER), {}).get('count', 0)
        partner = state.get('partner') or {}
        # QuantBot adds Heavy Factories only while its army is worth less than the budget its build pass plans against.
        self.budget = partner.get('planning_budget', partner.get('military_budget', float('inf')))
        self.military = partner.get('military_value', 0)
        self.under_budget = self.military < self.budget
        self.committed = state.get('committed_credits') or 0
        self.unit_mix = partner.get('unit_mix') or {}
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
        # Credits the queues already draw before the next turn; the Starport pays in full when it queues.
        self.drawn = sum(self.work(row)[1] for row in self.builders if row['item'] != STARPORT)
        self.added = Counter()  # seconds of work this turn's orders add to each producer
        self.covered = None
        self.upgrading = {row['id'] for row in self.builders if row.get('upgrading')}  # these build nothing meanwhile
        self.targets = {}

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

    @property
    def money(self):
        """Spendable credits as QuantBot's build pass counts them: cash less the unpaid cost of queued orders."""
        return max(0, self.cash - self.committed)

    def work(self, row):
        """Seconds of queued work left at a producer's speed, and the credits it draws before the next turn."""
        speed = row.get('build_speed') or 1
        options = {option['item']: option for option in row.get('options') or ()}
        seconds = drawn = 0.0
        for entry in row.get('queue') or ():
            option = options.get(entry['item']) or {}
            cost = entry.get('cost') or option.get('cost') or 0
            if entry.get('blocked') or not cost or not option.get('base_seconds'):
                continue
            left = max(0.0, cost - (entry.get('funded_credits') or 0))
            span = option['base_seconds'] / speed * left / cost
            if span:
                drawn += left * min(1.0, max(0.0, self.window - seconds) / span)
            seconds += span
        return seconds, drawn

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
        self.economy_units()
        self.construct()
        self.combat_units()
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
        yards = [row for row in self.builders if row['item'] == YARD]
        turret_yard = None
        if self.owned[IX] and self.credits > 3000 and yards:
            turret_yard = max(yards, key=lambda row: (row.get('upgrade', 0), -row['id']))['id']
        for row in self.builders:
            level = 2 if row['id'] == turret_yard else UPGRADES.get(row['item'], 0)
            if row.get('upgrade', 0) >= level or row.get('upgrading') or not row.get('can_upgrade'):
                continue
            cost = row.get('upgrade_cost', 0)
            if self.cash >= cost + 500 and self.add({'op': 'upgrade', 'builder': row['id']}, cost):
                self.upgrading.add(row['id'])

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

    def queue_options(self, row):
        return {option['item']: option for option in row.get('options') or ()
                if not option.get('at_unit_cap')
                and order_key({'op': 'queue', 'builder': row['id'], 'item': option['item']}) not in self.rejected}

    def economy_units(self):
        """MCVs, harvesters and Carryalls before the yards spend, on the factories with the least queued work first."""
        harvester_cap = self.harvester_target()
        carryall_target = (self.count(HARVESTER) + 4) // 5 + 1
        for row in sorted(self.builders, key=lambda row: (row['id'] in self.upgrading, self.work(row)[0], row['id'])):
            if row['item'] not in (HEAVY, HITECH):
                continue
            options = self.queue_options(row)
            mine = Counter(entry['item'] for entry in row.get('queue') or () if entry['item'] in NONCOMBAT)
            while sum(mine.values()) < (2 if self.cash >= 5000 else 1):
                item = None
                if row['item'] == HEAVY:
                    if MCV in options and not mine[MCV] and self.count(YARD) < self.targets.get('yards', self.yard_target()) \
                            and self.cash >= 1900:
                        item = MCV
                    elif HARVESTER in options and self.count(HARVESTER) < harvester_cap \
                            and self.cash >= options[HARVESTER]['cost']:
                        item = HARVESTER
                elif CARRYALL in options and self.count(CARRYALL) < carryall_target \
                        and self.cash >= options[CARRYALL]['cost'] + 1000:
                    item = CARRYALL
                if item is None or not self.add({'op': 'queue', 'builder': row['id'], 'item': item}, options[item].get('cost', 0)):
                    break
                mine[item] += 1
                self.queued[item] += 1
                self.added[row['id']] += (options[item].get('base_seconds') or 0) / (row.get('build_speed') or 1)

    def combat_units(self):
        """Each combat factory queued to last until the next turn, least-covered first, while credits plus the income due
        by then, less what queued work draws before it and the reserve, pay for what each new item draws before it."""
        mix = self.mix()
        funds = self.cash - RESERVE_CREDITS + self.income * self.window / 60 - self.drawn
        lanes = [[self.work(row)[0] + self.added[row['id']], row['id'], row] for row in self.builders
                 if row['id'] not in self.upgrading
                 and (row['item'] in (LIGHT, HITECH) or (row['item'] == HEAVY and row.get('upgrade', 0) >= 3))]
        open_lanes = list(lanes)
        while open_lanes:
            lane = min(open_lanes, key=lambda lane: lane[:2])
            start, _, row = lane
            if start >= self.window:
                break
            speed = row.get('build_speed') or 1
            options = {item: option for item, option in self.queue_options(row).items() if option.get('base_seconds')}

            def draw(item):
                return options[item].get('cost', 0) * min(1.0, (self.window - start) * speed / options[item]['base_seconds'])

            item = self.combat_unit(options, mix, lambda item: draw(item) <= funds)
            if item is None or not self.add({'op': 'queue', 'builder': row['id'], 'item': item}, options[item].get('cost', 0)):
                open_lanes.remove(lane)
                continue
            funds -= draw(item)
            lane[0] += options[item]['base_seconds'] / speed
            self.queued[item] += 1
            self.value[item] += options[item].get('cost', 0)
        self.covered = sum(lane[0] >= self.window for lane in lanes), len(lanes)

    def combat_unit(self, options, mix, affordable):
        """The mix by value: the affordable type furthest below its share once built."""
        choices = [item for item in options if item in mix and affordable(item)]
        if not choices:
            return None
        total = sum(self.value[item] for item in mix)
        return max(choices, key=lambda item: (mix[item] * (total + options[item]['cost']) - self.value[item], -item))

    def yard_target(self):
        credits, harvesters = self.credits, self.count(HARVESTER)
        return max(1, min(MAX_YARDS, int(max(min(credits / 4000, 1 + harvesters / 8), 1 + credits / 10000))))

    def harvester_target(self):
        """About three harvesters per refinery, queued refineries included, up to the cap the factories' spending sets."""
        return min(self.harvester_cap, 3 * (self.owned[REFINERY] + self.queued[REFINERY]) + 3)

    def heavy_target(self):
        """QuantBot's vanilla target from spendable credits, two lanes more while three in four are busy,
        held to harvesters or surplus."""
        money = self.money
        heavy = [row for row in self.builders if row['item'] == HEAVY]
        busy = len(heavy) > 0 and sum(bool(row.get('queue')) for row in heavy) * 4 >= len(heavy) * 3
        target = 1 + money // 4000
        if busy and money >= 8000:
            target = max(target, len(heavy) + 2)
        target = min(target, max(self.harvesters // 3, 1 + max(0, money - 10000) // 4000))
        if busy and not self.queued[HEAVY] and money >= 3600:
            target = max(target, len(heavy) + 1)  # a funded backlog opens one more lane
        return int(max(1, min(24, target)))

    def busy_lanes(self, item, banked):
        """One more factory of a type while every one is busy and that much harvested income is unspent; else 0."""
        rows = [row for row in self.builders if row['item'] == item]
        if rows and not self.queued[item] and self.stored - self.spent >= banked and all(row.get('queue') for row in rows):
            return len(rows) + 1
        return 0

    def construct(self):
        credits, harvesters = self.credits, self.count(HARVESTER)
        refineries = self.owned[REFINERY] + self.queued[REFINERY]
        refinery_target = max(1, (min(self.harvester_cap, harvesters + 3) + 2) // 3)
        if refineries * 3.5 < harvesters:
            refinery_target = max(refinery_target, refineries + 1)
        heavy = self.heavy_target() if self.under_budget else 1
        if credits >= 20000:  # QuantBot's opening puts two per yard ahead of other buildings
            heavy = min(heavy, 2 * max(1, self.owned[YARD]))
        heavy = max(heavy, min(24, self.busy_lanes(HEAVY, SURPLUS_CREDITS)))  # banked credits, past the budget
        combat = sum(row.get('count', 0) for item, row in self.army.items() if item not in NONCOMBAT)
        late = bool(self.owned[IX])
        producers = sum(row['item'] in FACTORIES or row['item'] == YARD for row in self.builders)
        turrets = any(ROCKET_TURRET in {option['item'] for option in row.get('options') or ()}
                      for row in self.builders if row['item'] == YARD)
        self.targets = dict(yards=self.yard_target(), heavy=int(heavy), refineries=refinery_target,
                            harvesters=self.harvester_target(),
                            repair=min(16, max(1, (combat + 24) // 25)) if credits >= 1700 or self.owned[REPAIR] else 0,
                            light=max(1, min(MAX_LANES, self.busy_lanes(LIGHT, LANE_CREDITS))),
                            hitech=max(1, min(MAX_LANES, self.busy_lanes(HITECH, LANE_CREDITS))),
                            turrets=1 + producers // 3 if turrets else 0)
        tiers = [[(WINDTRAP, 1)], [(REFINERY, 1)], [(OUTPOST, 1)], [(LIGHT, 1)], [(HEAVY, 1)],
                 [(REPAIR, min(1, self.targets['repair']))], [(HITECH, 1)],
                 [(REPAIR, self.targets['repair'])],
                 [(HEAVY, self.targets['heavy']), (REFINERY, refinery_target)],
                 [(LIGHT, self.targets['light']), (HITECH, self.targets['hitech'])],
                 [(STARPORT, int(self.owned[HEAVY] >= 8))], [(IX, int(self.owned[HEAVY] >= 8))],
                 [(PALACE, int(late and credits > 5000))],
                 [(WINDTRAP, max(1, len(self.builders) // 7))],
                 [(ROCKET_TURRET, self.targets['turrets'])]]
        yards = sorted((row for row in self.builders if row['item'] == YARD),
                       key=lambda row: (len(row.get('queue') or ()), row['id']))
        for yard in yards:
            room = (2 if self.cash >= 1500 else 1) - len(yard.get('queue') or ())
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
        """An offered site clear of this turn's plans; refineries keep the seat's spice ranking."""
        best = None
        for index, at in enumerate(sites):
            if any(tile in self.tiles for tile in self.box(item, at)) \
                    or order_key({'op': 'plan', 'builder': yard['id'], 'item': item, 'at': at}) in self.rejected:
                continue
            rank = (0 if item == REFINERY else self.crowding(item, at), index)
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
        covered = f'{self.covered[0]}/{self.covered[1]}' if self.covered else '-'
        return (f"yards {self.count(YARD)}/{targets.get('yards', '-')}, Heavy Factories {len(heavy)} ({level3} at level 3)"
                f"/{targets.get('heavy', '-')}, Light {self.owned[LIGHT]}/{targets.get('light', '-')}, High Tech "
                f"{self.owned[HITECH]}/{targets.get('hitech', '-')}, refineries {self.owned[REFINERY]}/"
                f"{targets.get('refineries', '-')}, harvesters {self.harvesters}/{targets.get('harvesters', '-')}, "
                f"Repair Yards {self.owned[REPAIR]}/{targets.get('repair', '-')}, Rocket Turrets "
                f"{self.owned[ROCKET_TURRET]}/{targets.get('turrets', '-')}, credits {round(self.credits)}, "
                f"factories queued for {self.window:.0f} s {covered}; {source} mix {mix}")

    def decision(self):
        return dict(decision='Apply QuantBot build targets: ' + self.summary(),
                    why="QuantBot's own build rules won this match natively; the targets follow its formulas from the "
                        "current state and its unit mix from this house's combat results, and each factory's queue "
                        "lasts until the next turn because this seat acts only at turns",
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
