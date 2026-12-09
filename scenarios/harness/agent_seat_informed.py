#!/usr/bin/env python3
"""Informed benchmark seat (cadence informed-v1).

A builder seat started with --informed gets a written brief with pages generated for its
game, an exact per-turn intelligence section (the benchmark is played without fog), the
whole-army directive, a decision journal it keeps and reviews, and optionally the native
control game as a benchmark. The uninformed loop never imports this module.
"""
import gzip
import json
import math
import os
import re
import shutil
from collections import Counter, defaultdict, deque
from pathlib import Path

MANUAL = Path(__file__).with_name('agent-seat-brief.md')
SERIES_VERSION = 2
CYCLE_SECONDS = 0.016  # one game cycle at the default game speed
MAX_DECISIONS, MAX_REVIEWS = 6, 12
REVIEW_DELAY, DUE_SHOWINGS = 180, 3
VERDICTS = ('correct', 'partly', 'wrong', 'unclear')

CONSTRUCTION_YARD, PALACE, REPAIR_YARD, WALL, HARVESTER = 2, 8, 11, 17, 31
REFINERIES = {10, 57, 76}  # Refinery, Worfinery, Doublefinery
FACTORIES = {7: 'Light', 4: 'Heavy', 5: 'Hi-Tech', 16: 'Starport', 1: 'Barracks', 19: 'WOR'}
TURRETS = {3: 'Gun', 12: 'Rocket'}
NONCOMBAT = {27, 30, 31, 34, 38, 50, 51}  # Carryall, Frigate, Harvester, MCV, Sandworm, ambient aircraft
POSTURES = {0: 'offensive', 1: 'withdrawing', 2: 'recovering'}
COMPASS = ('E', 'SE', 'S', 'SW', 'W', 'NW', 'N', 'NE')
GROUP_CELL, RAID_VALUE, RAID_NEAR, RAID_CLOSING_NEAR, IN_BASE, NEAR_STRUCTURE = 6, 1500, 25, 45, 8, 25
TREND_SECONDS, PROJECTION_MINUTES = 180, 10
BENCHMARK_MINUTES = (1, 2, 3, 5, 7, 10, 15, 20, 25, 30, 40, 50, 60, 75, 90)

HOLD_REASONS = {
    'not_checked': 'no attack check has run yet',
    'launched': 'its last check launched a wave',
    'difficulty_disabled': 'this difficulty never attacks on its own',
    'rush_mcv_garrison': 'in an MCV-rush opening (first 6 minutes) its units guard the new base',
    'army_threshold': 'army value is below the value it wants before attacking',
    'repair_prerequisite': 'it will not attack at tech above 4 without a Repair Yard',
    'army_recovery': 'its army is recovering after a retreat or heavy losses',
    'outnumbered_front': 'the enemy force at the front is stronger than the army it could send',
    'garrison': 'test-only garrison rule: no wave leaves while the enemy army outnumbers it',
    'team_wait_partner': 'it is waiting for an ally to attack together',
    'wave_readiness': 'not enough healthy free units are ready',
    'fortified': 'the target is fortified with turrets and the wave is below the value needed',
    'mass_assault': 'it is massing a larger assault first',
    'wave_strength': 'the wave is weaker than the estimated enemy threat',
    'bundle_gate': 'the wave is still gathering at its staging point',
    'home_reserve': 'too few units would remain after keeping the home reserve',
    'mcv_home_assembly': 'sending the wave would leave too little army guarding an MCV base',
    'outnumbered_planned_front': 'the planned target area is defended by a stronger force',
    'visibility_filtered': 'its targets are hidden by fog',
}

RULES = {
    'concrete_required': 'buildings placed off concrete start damaged',
    'fog_of_war': 'fog of war hides areas no unit or building watches',
    'instant_build': 'production completes instantly',
    'only_one_palace': 'a house may own only one Palace',
    'rocket_turrets_need_power': 'Rocket Turrets stop firing while power is short',
    'sandworms_respawn': 'sandworms reappear after being killed',
    'killed_sandworms_drop_spice': 'a killed sandworm leaves spice',
    'manual_carryall_drops': 'carryall drops are ordered by hand',
    'max_units_override': 'game-wide unit limit override (0: none)',
    'max_harvesters_override': 'game-wide harvester limit override (0: none)',
    'max_construction_yards_override': 'game-wide Construction Yard limit override (0: none)',
    'original_unit_damage': 'original Dune II unit damage values',
    'garrisoning_and_capturing': 'infantry may garrison and capture buildings',
    'research_lab': 'the Research Lab and research orders exist',
    'turrets_fire_on_buildings': 'turrets also fire at buildings',
    'shared_yard_queue': 'Construction Yards share one queue',
    'shared_factory_queue': 'factories of one type share one queue',
    'plan_building_sites': 'yards place planned buildings at reserved sites',
    'city_effects': 'Dune City effects (zones, tax, population) are active',
}

GUIDANCE = """
INFORMED BENCHMARK SEAT. There is no fog: every enemy unit and building is visible, and the
counts below are exact. The system brief explains every rule, building, unit and terrain type,
how QuantBot decides when to attack, and this game's starting position. Use it.
Each turn starts with INTELLIGENCE: each enemy house's army, harvesters, projected income and
buildings; enemy groups near your base, with raid warnings; your own growth and producer
capacity; what QuantBot's army is doing and why; and the native benchmark when it is enabled.
Army directive: QuantBot still moves, targets and defends with every unit. "attack" makes it
send its free ground army now, skipping its own waiting rules (army threshold, Repair Yard,
outnumbered and readiness checks). It still needs a viable wave: at least 4 free ground combat
units worth 2000 credits in this game. "retreat" recalls the hunting units to the rally and holds them while they
recover. "auto" hands the timing back to QuantBot. QuantBot applies the directive on its next
army pass and reports it in partner.army_directive.last_result. Attack when the numbers favour
you, not on a timer: a wave lost against turrets and a larger army is gone.
DECISION JOURNAL (required): every reply lists 1 to 6 "decisions": what you decided this turn,
why, the assumptions it rests on, the measurable result you expect, and check_at (game seconds
or "m:ss") when to judge it. The harness numbers them D1, D2, ... When a decision falls due it
is shown with the numbers from then and now. Judge it in "reviews": verdict correct, partly,
wrong or unclear; the evidence, in numbers; and the lesson for this game and the next.
REJECTED ORDERS: when the engine rejects an order, the same paused turn comes back at once with
a FIX REQUEST listing each rejected order and the engine's reason. Orders it accepted have
already run: reply with corrected orders only, or [] to drop them, plus decisions if you
changed your plan.
"""

REPLACEMENTS = (
    ('EVERY order, including move_plan, cancel, repair and research, requires "builder":ID.',
     'EVERY order except the army directive, including move_plan, cancel, repair and research, requires "builder":ID.'),
    ('Starport queues need dispatch. No army/movement orders. Every order is revalidated by the engine.',
     'Starport queues need dispatch. Army directive (no builder): {"op":"army","command":"attack"|"retreat"|"auto"}; '
     'no other army/movement orders. Every order is revalidated by the engine.'),
    ('{"game_id":"COPY_EXACTLY","turn_id":COPY_EXACTLY,"orders":[],"notes":"short next-step plan"}',
     '{"game_id":"COPY_EXACTLY","turn_id":COPY_EXACTLY,"orders":[],"notes":"short next-step plan",'
     '"decisions":[{"decision":"...","why":"...","assumptions":["..."],"expect":"measurable result","check_at":SECONDS}],'
     '"reviews":[{"id":"D1","verdict":"correct|partly|wrong|unclear","evidence":"numbers","lesson":"..."}]}'),
)


def instructions(text):
    """The loop's instructions with the army directive and the journal added."""
    for old, new in REPLACEMENTS:
        if old not in text:
            raise RuntimeError(f'informed instructions: missing anchor {old[:40]!r}')
        text = text.replace(old, new)
    return text.rstrip() + '\n' + GUIDANCE


def last_json_object(text, key=None):
    """The last complete JSON object in a reply, preferring the last one that holds key."""
    def reject(value):
        raise ValueError(f'non-finite number {value}')

    decoder, found, index = json.JSONDecoder(parse_constant=reject), [], text.find('{')
    while index >= 0:
        try:
            value, end = decoder.raw_decode(text, index)
        except ValueError:
            index = text.find('{', index + 1)
            continue
        if isinstance(value, dict):
            found.append(value)
        index = text.find('{', end)
    keyed = [value for value in found if key is not None and key in value]
    return keyed[-1] if keyed else found[-1] if found else None


def clock(seconds):
    if seconds is None:
        return 'n/a'
    seconds = max(0, int(round(seconds)))
    return f'{seconds // 60}:{seconds % 60:02d}'


def number(value):
    return 'n/a' if value is None else f'{value:,.0f}'


def distance(a, b):
    return math.hypot(a[0] - b[0], a[1] - b[1])


def direction(origin, target):
    """Compass direction from origin to target; map y grows southward."""
    dx, dy = target[0] - origin[0], target[1] - origin[1]
    if not dx and not dy:
        return 'here'
    return COMPASS[round(math.atan2(dy, dx) / (math.pi / 4)) % 8]


def where(point, home):
    if point is None:
        return 'n/a'
    if home is None:
        return f'[{point[0]},{point[1]}]'
    return f'[{point[0]},{point[1]}] {distance(home, point):.0f} tiles {direction(home, point)}'


def centroid(points):
    points = list(points)
    return [round(sum(p[0] for p in points) / len(points)), round(sum(p[1] for p in points) / len(points))] if points else None


def counts_text(counts, limit=None):
    rows = sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))
    shown = [f'{name} {count}' for name, count in rows[:limit]]
    if limit is not None and len(rows) > limit:
        shown.append(f'{len(rows) - limit} more types')
    return ', '.join(shown) or 'none'


def clip(text, size):
    text = ' '.join(str(text).split())
    return text if len(text) <= size else text[:size - 1] + '…'


def no_limit(value):
    return 'no limit' if not value or value <= 0 else str(value)


def projection(harvesters, slope, rate):
    """Income after PROJECTION_MINUTES, and spice mined meanwhile, if the harvester trend holds."""
    future = max(0.0, harvesters + slope * PROJECTION_MINUTES) * rate
    mined = max(0.0, rate * (PROJECTION_MINUTES * harvesters + 0.5 * slope * PROJECTION_MINUTES ** 2))
    return (f' If the harvester trend ({slope:+.1f}/min) holds, in {PROJECTION_MINUTES} min: income about '
            f'{number(future)}/min, about {number(mined)} spice mined meanwhile.')


def combat_item(item):
    """Military unit types: not structures, harvesters, carriers, MCVs or sandworms."""
    name = item['name'].lower()
    return not item.get('structure') and item['id'] not in NONCOMBAT and not any(
        word in name for word in ('harvester', 'carryall', 'frigate', 'mcv', 'sandworm'))


def series_point(state):
    """One benchmark observation; the same fields for the control game and the agent."""
    economy = state['economy']
    built = Counter(b['item'] for b in state.get('buildings', ()) if b['item'] != WALL)
    partner = state.get('partner') or {}
    readiness = partner.get('readiness') or {}
    management = state.get('management') or {}
    enemy = sum(row.get('value', 0) for item, row in (state.get('enemy_army') or {}).items() if int(item) not in NONCOMBAT)
    return dict(
        seconds=round(state['seconds'], 1), credits=round(economy.get('credits', 0)),
        income=round(economy.get('mean_income_per_minute') or 0), refineries=economy.get('refineries'),
        harvesters=economy.get('harvesters'), army_value=management.get('army_value'),
        army_value_built=economy.get('army_value_built'), army_value_lost=economy.get('army_value_lost'),
        buildings=sum(built.values()), construction_yards=built[CONSTRUCTION_YARD],
        factories=sum(built[item] for item in FACTORIES), turrets=sum(built[item] for item in TURRETS),
        repair_yards=built[REPAIR_YARD], enemy_buildings=sum(b['item'] != WALL for b in state.get('enemy_buildings') or ()),
        enemy_army_value=enemy, posture=POSTURES.get(partner.get('posture')),
        hold=readiness.get('last_hold_reason'))


def minute_points(points, point):
    """Append point once for every whole minute it is the first observation of."""
    while len(points) <= int(point['seconds'] // 60):
        points.append(dict(point, minute=len(points)))


STATE_SECONDS = re.compile(r'"schema":1,"seconds":(-?[0-9.eE+]+)')


def benchmark_series(control_dir):
    """Per-minute series of the native control game, cached beside its trace."""
    control_dir = Path(control_dir)
    cache = control_dir / 'benchmark-series.json'
    try:
        series = json.loads(cache.read_text(encoding='utf-8'))
        if series.get('version') == SERIES_VERSION:
            return series
    except (OSError, ValueError):
        pass
    points = []
    with gzip.open(control_dir / 'turns.jsonl.gz', 'rt', encoding='utf-8') as stream:
        for line in stream:
            if '"kind":"state"' not in line[-200:]:
                continue
            match = STATE_SECONDS.search(line)
            if match and float(match.group(1)) < len(points) * 60:
                continue
            record = json.loads(line)
            if record.get('kind') != 'state' or record['data']['seconds'] < len(points) * 60:
                continue
            minute_points(points, series_point(record['data']))
    score = json.loads((control_dir / 'score.json').read_text(encoding='utf-8'))
    series = dict(version=SERIES_VERSION, control=str(control_dir), outcome=score.get('outcome'),
                  seconds=score.get('seconds'), points=points)
    temporary = cache.with_name(f'{cache.name}.{os.getpid()}.tmp')
    temporary.write_text(json.dumps(series, separators=(',', ':')), encoding='utf-8')
    os.replace(temporary, cache)
    return series


COMPARED = (('refineries', 'refineries'), ('harvesters', 'harvesters'), ('income', 'mean income/min'),
            ('army_value', 'army value'), ('buildings', 'buildings'), ('construction_yards', 'Construction Yards'),
            ('factories', 'factories'), ('turrets', 'turrets'), ('repair_yards', 'Repair Yards'),
            ('enemy_buildings', 'enemy buildings'), ('enemy_army_value', 'enemy army value'))


class Benchmark:
    def __init__(self, series):
        self.series, self.points = series, series['points']

    @classmethod
    def load(cls, control_dir):
        return cls(benchmark_series(control_dir))

    def outcome(self):
        outcome, seconds = self.series.get('outcome'), self.series.get('seconds')
        return f'{outcome} at {clock(seconds)}' if outcome and seconds is not None else outcome or 'unknown result'

    def at(self, seconds):
        minute = int(seconds // 60)
        return self.points[minute] if minute < len(self.points) else None

    def line(self, own):
        point = self.at(own['seconds'])
        if point is None:
            return f'Benchmark: the native control game had already ended ({self.outcome()}).'
        pairs = '; '.join(f'{label} {number(point.get(key))} (you {number(own.get(key))})' for key, label in COMPARED)
        return (f"Benchmark: native QuantBot building in this seat ({self.outcome()}) at {clock(point['seconds'])}: {pairs}.")

    def page(self):
        lines = ['## Benchmark: the native control game', '',
                 f'QuantBot played this seat in this same game, making its own build decisions, and {self.outcome()}. '
                 'It is one measured game, not an optimal target. Values at the first observation at or after each minute:', '',
                 '| Minute | ' + ' | '.join(label for _, label in COMPARED) + ' |',
                 '|---|' + '---|' * len(COMPARED)]
        for minute in BENCHMARK_MINUTES:
            if minute < len(self.points):
                point = self.points[minute]
                lines.append(f'| {minute} | ' + ' | '.join(number(point.get(key)) for key, _ in COMPARED) + ' |')
        return '\n'.join(lines)

    def comparison(self, own_points):
        rows = [dict(minute=minute, control=self.points[minute] if minute < len(self.points) else None, agent=point)
                for minute, point in enumerate(own_points)]
        return dict(control=dict(path=self.series.get('control'), outcome=self.series.get('outcome'),
                                 seconds=self.series.get('seconds')), minutes=rows)


def rules_page(catalog):
    lines = ['## Rules of this game (engine options)', '']
    for key, value in sorted((catalog.get('rules') or {}).items()):
        meaning = RULES.get(key, 'engine option')
        lines.append(f'- {key} = {json.dumps(value)} ' + (f'(when true: {meaning})' if isinstance(value, bool) else f'({meaning})'))
    return '\n'.join(lines)


def initial_page(catalog, state, deadline):
    houses = catalog['houses']
    home = next((house.get('base') for house in houses if house['seat']), None)
    width, height = catalog['map']
    teams = defaultdict(list)
    for house in houses:
        teams[house['team']].append(house['name'] + (' (you)' if house['seat'] else ''))
    lines = ['## Initial conditions', '',
             f'Map {width} x {height} tiles; [x,y] counts from the top-left corner and y grows southward. '
             f'Time limit {clock(deadline)}: reaching it with any enemy house alive is a draw.',
             'Teams: ' + '; '.join(f'team {team}: {", ".join(names)}' for team, names in sorted(teams.items())) + '.', '',
             '| House | Team | Controller | Credits at start | Tech | Unit limit | Harvester limit | Base | Construction Yards | Buildings | Units |',
             '|---|---|---|---|---|---|---|---|---|---|---|']
    for house in houses:
        base = 'yours' if house['seat'] else where(house.get('base'), home)
        yards = ', '.join(f'[{x},{y}]' for x, y in house.get('construction_yards') or ()) or 'none'
        lines.append(f"| {house['name']} | {house['team']} | {', '.join(house.get('controllers') or ()) or 'none'} | "
                     f"{number(house.get('starting_credits'))} | {house.get('tech_level')} | {no_limit(house.get('max_units'))} | "
                     f"{no_limit(house.get('max_harvesters'))} | {base} | {yards} | {counts_text(house.get('structures') or {})} | "
                     f"{counts_text(house.get('units') or {})} |")
    cells = state.get('spice_cells') or []
    if cells and home:
        cell = catalog.get('terrain_cell', 8)
        lines += ['', f'Spice: {len(cells)} blocks of {cell} x {cell} tiles hold {number(sum(c[2] for c in cells))} spice. '
                  'The 12 nearest your base:']
        lines += [f'- {where(c[:2], home)}: {number(c[2])} spice' for c in sorted(cells, key=lambda c: distance(home, c))[:12]]
    return '\n'.join(lines)


def tech_page(catalog, house):
    structures, units = [], []
    for item in catalog['items']:
        data = item['houses'].get(house)
        if data is not None:
            (structures if item.get('structure') else units).append((item, data))
    lines = [f'## Your tech tree ({house})', '',
             'Price in credits. Build time in game seconds at full producer health; a damaged producer builds slower. '
             'Power: positive uses power, negative produces it (Windtrap -100). Requires: buildings you must own. '
             'Upgrade: producer upgrade level needed.', '',
             '| ID | Building | Size | Price | Build s | Power | HP | Requires | Tech | Upgrade |', '|---|---|---|---|---|---|---|---|---|---|']
    for item, d in sorted(structures, key=lambda e: (e[1].get('tech_level', 0), e[0]['id'])):
        size = item.get('size') or (0, 0)
        lines.append(f"| {item['id']} | {item['name']} | {size[0]}x{size[1]} | {d['price']} | {d['build_seconds']:.0f} | "
                     f"{d['power']} | {d['hp']} | {', '.join(d['requires']) or '-'} | {d['tech_level']} | {d['upgrade_level']} |")
    lines += ['', 'Units. Reload in seconds; damage per second = damage / reload; speed is engine units per cycle (higher is faster).', '',
              '| ID | Unit | Built at | Requires | Price | Build s | HP | Damage | Range | Reload s | Damage/s | Speed | View | Upgrade |',
              '|---|---|---|---|---|---|---|---|---|---|---|---|---|---|']
    for item, d in sorted(units, key=lambda e: (str(e[1].get('builder')), e[1]['price'], e[0]['id'])):
        reload = d['reload_cycles'] * CYCLE_SECONDS if d.get('reload_cycles') else None
        rate = d['damage'] / reload if reload else None
        lines.append(f"| {item['id']} | {item['name']} | {d.get('builder') or '-'} | {', '.join(d['requires']) or '-'} | "
                     f"{d['price']} | {d['build_seconds']:.0f} | {d['hp']} | {d.get('damage', '-')} | {d.get('range', '-')} | "
                     f"{'-' if reload is None else f'{reload:.2f}'} | {'-' if rate is None else f'{rate:.0f}'} | "
                     f"{d.get('speed', 0):.2f} | {d['view']} | {d['upgrade_level']} |")
    return '\n'.join(lines)


def enemy_page(catalog):
    seat = next(house for house in catalog['houses'] if house['seat'])
    enemies = [house['name'] for house in catalog['houses'] if house['team'] != seat['team']]
    rows = defaultdict(list)
    for item in catalog['items']:
        for name in enemies:
            d = item['houses'].get(name)
            if d and d.get('damage'):
                key = (item['id'], item['name'], d['price'], d['hp'], d['damage'], d.get('range'), d.get('reload_cycles'),
                       round(d.get('speed', 0), 2), d.get('builder') or '-')
                rows[key].append(name)
    lines = ['## Enemy weapons (units and turrets the enemy houses can field)', '',
             '| ID | Item | Houses | Price | HP | Damage | Range | Reload s | Speed | Built at |', '|---|---|---|---|---|---|---|---|---|---|']
    for key in sorted(rows, key=lambda k: (k[0], k[2])):
        ident, name, price, hp, damage, reach, reload, speed, builder = key
        lines.append(f"| {ident} | {name} | {', '.join(rows[key])} | {price} | {hp} | {damage} | {reach} | "
                     f"{reload * CYCLE_SECONDS:.2f} | {speed:.2f} | {builder} |")
    return '\n'.join(lines)


def terrain_page(catalog):
    cell = catalog.get('terrain_cell', 8)
    grid = [list(line) for line in catalog['terrain']]
    marks = []
    for house in catalog['houses']:
        for x, y in house.get('construction_yards') or ([house['base']] if house.get('base') else ()):
            row, col = y // cell, x // cell
            if 0 <= row < len(grid) and 0 <= col < len(grid[row]):
                grid[row][col] = str(house['id'] % 10)
        marks.append(f"{house['id'] % 10} {house['name']}{' (you)' if house['seat'] else ''}")
    columns = max((len(row) for row in grid), default=0)
    lines = ['## Terrain', '',
             f'One character per {cell} x {cell} tile block: column c covers x {cell}c to {cell}c+{cell - 1}, '
             f'row r covers y {cell}r to {cell}r+{cell - 1}. M mountain (impassable for vehicles), R rock (buildable), '
             '$ spice, r mixed rock and mountain, d dunes (slow), . sand. Digits mark each house\'s starting '
             'Construction Yard: ' + ', '.join(marks) + '.', '', '```',
             '     ' + ' '.join(str(c // 10) if c >= 10 else ' ' for c in range(columns)),
             '     ' + ' '.join(str(c % 10) for c in range(columns))]
    lines += [f'{r:>3}  ' + ' '.join(row) for r, row in enumerate(grid)]
    lines.append('```')
    return '\n'.join(lines)


def build_brief(catalog, state, *, deadline, benchmark=None, manual=MANUAL):
    pages = [Path(manual).read_text(encoding='utf-8').rstrip(), '# Pages generated for this game',
             rules_page(catalog), initial_page(catalog, state, deadline), tech_page(catalog, catalog['seat_house']),
             enemy_page(catalog), terrain_page(catalog)]
    if benchmark is not None:
        pages.append(benchmark.page())
    return '\n\n'.join(pages) + '\n'


class Intelligence:
    """The exact per-turn summary that replaces the raw enemy rows in the prompt."""

    def __init__(self, catalog, benchmark=None):
        self.catalog, self.benchmark = catalog, benchmark
        seat = next(house for house in catalog['houses'] if house['seat'])
        self.seat, self.team = seat['name'], seat['team']
        self.enemies = [house['name'] for house in catalog['houses'] if house['team'] != self.team]
        self.items = {item['id']: item for item in catalog['items']}
        self.combat = {ident for ident, item in self.items.items() if combat_item(item)}
        self.start_base = seat.get('base')
        self.history = deque()
        self.distances = {}
        self.production = {}
        self.own_points = []
        self.metrics = None

    def name(self, item):
        entry = self.items.get(item)
        return entry['name'] if entry else f'item {item}'

    def price(self, item, house):
        data = (self.items.get(item) or {}).get('houses', {}).get(house) or {}
        return data.get('price', 0)

    def home(self, state):
        yards = [b['at'] for b in state.get('buildings', ()) if b['item'] == CONSTRUCTION_YARD]
        if yards:
            return yards[0]
        return centroid(b['at'] for b in state.get('buildings', ())) or self.start_base

    def survey(self, state):
        def blank():
            return dict(units=Counter(), value=0, hunting=0, harvesters=0, buildings=Counter(), walls=0, at=[])

        houses = {name: blank() for name in self.enemies}
        for unit in state.get('enemy_units') or ():
            house = houses.setdefault(unit['house'], blank())
            if unit['item'] in self.combat:
                house['units'][unit['item']] += 1
                house['value'] += self.price(unit['item'], unit['house'])
                house['hunting'] += unit.get('mode') == 'Hunt'
            elif unit['item'] == HARVESTER:
                house['harvesters'] += 1
        for building in state.get('enemy_buildings') or ():
            house = houses.setdefault(building['house'], blank())
            if building['item'] == WALL:
                house['walls'] += 1
            else:
                house['buildings'][building['item']] += 1
                house['at'].append(building['at'])
        return houses

    def trend(self, seconds):
        """The oldest kept observation at least TREND_SECONDS old, else the oldest one."""
        older = [entry for entry in self.history if entry[0] <= seconds - TREND_SECONDS]
        return older[-1] if older else (self.history[0] if self.history else None)

    def section(self, state):
        seconds = state['seconds']
        economy = state['economy']
        houses = self.survey(state)
        home = self.home(state)
        own = [b['at'] for b in state.get('buildings', ())]
        rate = economy.get('spice_per_harvester_minute')
        income = self.income(state)
        past = self.trend(seconds)
        minutes = (seconds - past[0]) / 60 if past and seconds > past[0] else 0
        lines = [f'INTELLIGENCE at {clock(seconds)} (exact; no fog)', 'Enemy houses:']
        enemy_value = enemy_units = enemy_harvesters = enemy_buildings = enemy_yards = 0
        for name in sorted(houses, key=lambda n: -houses[n]['value']):
            house = houses[name]
            count, built = sum(house['units'].values()), house['buildings']
            enemy_value += house['value']
            enemy_units += count
            enemy_harvesters += house['harvesters']
            enemy_buildings += sum(built.values())
            enemy_yards += built[CONSTRUCTION_YARD]
            if not count and not house['harvesters'] and not built and not house['walls']:
                lines.append(f'- {name}: no units or buildings left.')
                continue
            top = counts_text({self.name(item): n for item, n in house['units'].items()}, 4)
            factories = ' '.join(f'{label} {built[item]}' for item, label in FACTORIES.items() if built[item]) or 'none'
            text = (f"- {name}: army {count} units worth {number(house['value'])} ({top}), {house['hunting']} hunting; "
                    f"harvesters {house['harvesters']}")
            text += f" (about {number(house['harvesters'] * rate)}/min at your measured {rate:.0f} per harvester-minute)" if rate else ''
            text += (f"; buildings {sum(built.values())} (+{house['walls']} walls): Construction Yards {built[CONSTRUCTION_YARD]}, refineries "
                     f"{sum(built[i] for i in REFINERIES)}, factories {factories}, turrets Gun {built[3]} Rocket {built[12]}, "
                     f"Repair Yards {built[REPAIR_YARD]}, Palace {built[PALACE]}; base {where(centroid(house['at']), home)}.")
            before = past[1].get(name) if past else None
            if before and minutes >= 1:
                text += (f" Last {clock(seconds - past[0])}: army {house['value'] - before['value']:+,.0f}, "
                         f"harvesters {house['harvesters'] - before['harvesters']:+d}, buildings "
                         f"{sum(built.values()) - before['buildings']:+d}.")
                if rate:
                    text += projection(house['harvesters'], (house['harvesters'] - before['harvesters']) / minutes, rate)
            lines.append(text)
        army = (state.get('management') or {}).get('army_value') or 0
        ratio = f'{enemy_value / army:.1f}x yours' if army else 'you have no army'
        lines.append(f'Enemy total: army {enemy_units} units worth {number(enemy_value)} ({ratio}); harvesters '
                     f'{enemy_harvesters}; buildings {enemy_buildings}; Construction Yards {enemy_yards}.')
        lines += self.threats(state, own, home)
        lines += self.nearby_structures(state, own)
        lines += self.growth(state, income, rate, past, minutes)
        lines += self.capacity(state)
        lines += self.quantbot(state)
        metrics = dict(seconds=round(seconds), credits=round(economy.get('credits', 0)), income=income,
                       harvesters=economy.get('harvesters'), refineries=economy.get('refineries'), army_value=army,
                       buildings=sum(b['item'] != WALL for b in state.get('buildings', ())),
                       construction_yards=sum(1 for b in state.get('buildings', ()) if b['item'] == CONSTRUCTION_YARD),
                       enemy_army_value=enemy_value, enemy_buildings=enemy_buildings,
                       posture=(state.get('partner') or {}).get('posture_name'))
        self.metrics = metrics
        point = series_point(state)
        minute_points(self.own_points, point)
        if self.benchmark is not None:
            lines.append(self.benchmark.line(point))
        snapshot = {name: dict(value=house['value'], harvesters=house['harvesters'],
                               buildings=sum(house['buildings'].values())) for name, house in houses.items()}
        self.history.append((seconds, snapshot, dict(spice=economy.get('spice_delivered') or 0,
                                                     harvesters=economy.get('harvesters') or 0)))
        while len(self.history) > 2 and self.history[1][0] <= seconds - 2 * TREND_SECONDS:
            self.history.popleft()
        return '\n'.join(lines)

    def income(self, state):
        """Spice delivered per minute over about the last three minutes."""
        economy, seconds = state['economy'], state['seconds']
        past = self.trend(seconds)
        if past and seconds - past[0] >= 30:
            return round(((economy.get('spice_delivered') or 0) - past[2]['spice']) * 60 / (seconds - past[0]))
        return round(economy.get('mean_income_per_minute') or 0)

    def nearest(self, point, own):
        return min((distance(point, at) for at in own), default=None)

    def threats(self, state, own, home):
        units = [u for u in state.get('enemy_units') or () if u['item'] in self.combat]
        if not units or not own:
            return []
        cells = defaultdict(list)
        for unit in units:
            cells[(unit['at'][0] // GROUP_CELL, unit['at'][1] // GROUP_CELL)].append(unit)
        seen, groups = set(), []
        for start in cells:
            if start in seen:
                continue
            seen.add(start)
            stack, members = [start], []
            while stack:
                cx, cy = stack.pop()
                members += cells[(cx, cy)]
                for neighbour in ((cx + dx, cy + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)):
                    if neighbour in cells and neighbour not in seen:
                        seen.add(neighbour)
                        stack.append(neighbour)
            groups.append(members)
        distances, rows = {}, []
        for members in groups:
            near = [self.nearest(unit['at'], own) for unit in members]
            for unit, gap in zip(members, near):
                distances[unit['id']] = gap
            moved = [self.distances[unit['id']] - gap for unit, gap in zip(members, near) if unit['id'] in self.distances]
            closing = sum(moved) / len(moved) if moved else 0.0
            value = sum(self.price(unit['item'], unit['house']) for unit in members)
            rows.append(dict(members=members, value=value, near=min(near), closing=closing,
                             at=centroid(unit['at'] for unit in members)))
        self.distances = distances
        rows.sort(key=lambda row: row['value'] / max(row['near'], 5), reverse=True)
        lines = ['Enemy army groups by threat (value / distance to your nearest building):']
        for row in rows[:8]:
            houses = Counter(unit['house'] for unit in row['members'])
            hunting = sum(unit.get('mode') == 'Hunt' for unit in row['members'])
            flag = ''
            if row['value'] >= RAID_VALUE and row['near'] <= IN_BASE:
                flag = 'IN YOUR BASE: '
            elif row['value'] >= RAID_VALUE and (row['near'] <= RAID_NEAR or (row['closing'] >= 3 and row['near'] <= RAID_CLOSING_NEAR)):
                flag = 'RAID WARNING: '
            movement = (f"closing {row['closing']:.0f} tiles since last turn" if row['closing'] >= 3
                        else f"moving away {-row['closing']:.0f} tiles" if row['closing'] <= -3 else 'holding position')
            lines.append(f"- {flag}{len(row['members'])} units worth {number(row['value'])} ({counts_text(houses)}; "
                         f"{hunting} hunting; {counts_text({self.name(u): n for u, n in Counter(m['item'] for m in row['members']).items()}, 3)}) "
                         f"at {where(row['at'], home)} from your base, {row['near']:.0f} tiles from your nearest building, {movement}.")
        if len(rows) > 8:
            rest = rows[8:]
            lines.append(f'- {len(rest)} smaller or farther groups: {sum(len(r["members"]) for r in rest)} units worth '
                         f'{number(sum(r["value"] for r in rest))}.')
        return lines

    def nearby_structures(self, state, own):
        if not own:
            return []
        rows = []
        for building in (b for b in state.get('enemy_buildings') or () if b['item'] != WALL):
            gap = self.nearest(building['at'], own)
            if gap is not None and gap <= NEAR_STRUCTURE:
                rows.append((gap, building))
        if not rows:
            return [f'No enemy building within {NEAR_STRUCTURE} tiles of yours.']
        rows.sort(key=lambda row: row[0])
        shown = '; '.join(f"{self.name(b['item'])} ({b['house']}) at [{b['at'][0]},{b['at'][1]}], {gap:.0f} tiles"
                          for gap, b in rows[:8])
        more = f'; {len(rows) - 8} more' if len(rows) > 8 else ''
        return [f'Enemy buildings within {NEAR_STRUCTURE} tiles of yours: {shown}{more}.']

    def growth(self, state, income, rate, past, minutes):
        economy = state['economy']
        harvesters, credits = economy.get('harvesters') or 0, economy.get('credits', 0)
        text = (f"You: army worth {number((state.get('management') or {}).get('army_value'))}; harvesters {harvesters}; "
                f"refineries {economy.get('refineries') or 0}; income {number(income)}/min recently "
                f"(game mean {number(economy.get('mean_income_per_minute'))}/min)")
        if rate:
            text += f'; measured {rate:.0f} spice per harvester-minute'
        text += f'; credits {number(credits)}'
        if income > 0:
            text += f', {credits / income:.1f} minutes of income'
        text += '.'
        if rate and past and minutes >= 1:
            text += projection(harvesters, (harvesters - past[2]['harvesters']) / minutes, rate)
        return [text]

    def capacity(self, state):
        builders = state.get('builders') or []
        times = state.get('production_time') or {}
        groups = defaultdict(lambda: dict(count=0, idle=0, idle_seconds=0.0, seconds=0.0))
        for builder in builders:
            label = 'Construction Yards' if builder['item'] == CONSTRUCTION_YARD else FACTORIES.get(builder['item'], self.name(builder['item']))
            group = groups[label]
            group['count'] += 1
            group['idle'] += bool(builder.get('idle'))
            now = times.get(str(builder['id']))
            before = self.production.get(str(builder['id']))
            if now and before:
                group['seconds'] += max(0.0, now['available_seconds'] - before['available_seconds'])
                group['idle_seconds'] += max(0.0, now['idle_seconds'] - before['idle_seconds'])
        self.production = {key: dict(value) for key, value in times.items()}
        parts = []
        for label, group in sorted(groups.items(), key=lambda kv: (kv[0] != 'Construction Yards', kv[0])):
            part = f"{label} {group['count']} ({group['idle']} idle now"
            if group['seconds']:
                part += f", idle {group['idle_seconds']:.0f} of {group['seconds']:.0f} producer-seconds since last turn"
            parts.append(part + ')')
        built = Counter(b['item'] for b in state.get('buildings', ()))
        power = state['economy'].get('power')
        text = 'Capacity: ' + ('; '.join(parts) or 'no producers') + f'; Repair Yards {built[REPAIR_YARD]}'
        if isinstance(power, list) and len(power) == 2:
            text += f'; power {number(power[0])} produced vs {number(power[1])} needed'
        return [text + '.']

    def quantbot(self, state):
        partner = state.get('partner') or {}
        if not partner:
            return []
        readiness = partner.get('readiness') or {}
        management = state.get('management') or {}
        reason = readiness.get('last_hold_reason')
        posture = partner.get('posture_name') or POSTURES.get(partner.get('posture'), 'unknown')
        text = (f"QuantBot army: posture {posture}" + (' (recovery rules active)' if partner.get('recovery_active') else '') +
                f"; military value {number(readiness.get('current_military_value'))}")
        if readiness.get('required_military_value') is not None:
            text += f" of {number(readiness['required_military_value'])} it wants before attacking"
        text += f"; healthy and free {number(readiness.get('deployable_value'))}"
        if reason:
            age = readiness.get('last_check_age_seconds')
            text += f'; last attack check {"" if age is None else f"{age:.0f} s ago "}held: {reason} ({HOLD_REASONS.get(reason, "see the brief")})'
        if readiness.get('next_check_seconds') is not None:
            text += f"; next check in {readiness['next_check_seconds']:.0f} s"
        text += (f"; units hunting {management.get('hunting_units', 'n/a')}; units in its tracked wave "
                 f"{partner.get('wave_members', 'n/a')}.")
        lines = [text]
        directive = partner.get('army_directive')
        if directive:
            line = (f"Your army directive: {directive.get('mode')} (pending: {directive.get('pending')}); attacks ordered "
                    f"{directive.get('attacks_ordered')}, launched {directive.get('attacks_launched')}; retreats ordered "
                    f"{directive.get('retreats_ordered')}.")
            result = directive.get('last_result')
            if result:
                shown = {key: value for key, value in result.items() if key != 'details'}
                line += ' Last result: ' + json.dumps(shown, separators=(',', ':'))
                if result.get('reason') in HOLD_REASONS:
                    line += f" ({HOLD_REASONS[result['reason']]})"
            lines.append(line)
        return lines


def parse_check(value, now):
    if value is None:
        return now + REVIEW_DELAY
    if isinstance(value, bool):
        return None
    if isinstance(value, (int, float)):
        return float(value) if math.isfinite(value) else None
    if isinstance(value, str):
        text = value.strip()
        match = re.fullmatch(r'(\d+):([0-5]\d)', text)
        if match:
            return int(match.group(1)) * 60 + int(match.group(2))
        if re.fullmatch(r'\d+(\.\d+)?', text):
            return float(text)
    return None


def metrics_text(metrics):
    if not metrics:
        return 'n/a'
    return (f"credits {number(metrics['credits'])}, income {number(metrics['income'])}/min, harvesters {metrics['harvesters']}, "
            f"refineries {metrics['refineries']}, army {number(metrics['army_value'])}, buildings {metrics['buildings']}, "
            f"Construction Yards {metrics['construction_yards']}, enemy army {number(metrics['enemy_army_value'])}, "
            f"enemy buildings {metrics['enemy_buildings']}, posture {metrics['posture']}")


class DecisionJournal:
    """Decisions with reasons and assumptions, reviewed against measured results."""

    def __init__(self, path):
        self.path = Path(path)
        self.entries = {}
        self.problems = []
        self.path.write_text('', encoding='utf-8')

    def write(self, record):
        with self.path.open('a', encoding='utf-8') as out:
            out.write(json.dumps(record, separators=(',', ':')) + '\n')

    def decision(self, row, now, deadline):
        if not isinstance(row, dict):
            return None, 'must be an object'
        for key in ('decision', 'why', 'expect'):
            if not isinstance(row.get(key), str) or not row[key].strip():
                return None, f'"{key}" must be non-empty text'
        assumptions = row.get('assumptions')
        if isinstance(assumptions, str):
            assumptions = [assumptions]
        if (not isinstance(assumptions, list) or not assumptions
                or any(not isinstance(text, str) or not text.strip() for text in assumptions)):
            return None, '"assumptions" must list the assumptions as text'
        check = parse_check(row.get('check_at'), now)
        if check is None:
            return None, '"check_at" must be game seconds or "m:ss"'
        return dict(decision=clip(row['decision'], 300), why=clip(row['why'], 600),
                    assumptions=[clip(text, 300) for text in assumptions[:5]], expect=clip(row['expect'], 300),
                    check_at=round(min(max(check, now + 30), max(deadline, now + 30)))), None

    def review(self, row):
        if not isinstance(row, dict):
            return None, 'must be an object'
        ident = row.get('id')
        ident = f'D{ident}' if isinstance(ident, int) and not isinstance(ident, bool) else ident
        ident = ident.strip().upper() if isinstance(ident, str) else ident
        if ident not in self.entries:
            return None, f'id {ident!r} is not a decision in the journal'
        verdict = row.get('verdict')
        if not isinstance(verdict, str) or verdict.strip().lower() not in VERDICTS:
            return None, 'verdict must be correct, partly, wrong or unclear'
        if not isinstance(row.get('evidence'), str) or not row['evidence'].strip():
            return None, '"evidence" must be non-empty text'
        lesson = row.get('lesson', '')
        if not isinstance(lesson, str):
            return None, '"lesson" must be text'
        return dict(id=ident, verdict=verdict.strip().lower(), evidence=clip(row['evidence'], 600),
                    lesson=clip(lesson, 400)), None

    def validate(self, response, *, now, deadline, required, strict):
        """Check a reply's journal; strict raises the problems so the model corrects them."""
        problems, decisions, reviews = [], [], []
        rows = response.get('decisions')
        if rows is None:
            rows = []
            if required:
                problems.append('"decisions" is missing: list 1 to 6 decisions, each with decision, why, assumptions, expect and check_at')
        elif not isinstance(rows, list):
            problems.append('"decisions" must be a list')
            rows = []
        elif len(rows) > MAX_DECISIONS:
            problems.append(f'"decisions" lists {len(rows)} entries; the limit is {MAX_DECISIONS}')
            rows = rows[:MAX_DECISIONS]
        for index, row in enumerate(rows, 1):
            entry, problem = self.decision(row, now, deadline)
            if problem:
                problems.append(f'decision {index}: {problem}')
            else:
                decisions.append(entry)
        if required and not decisions and not problems:
            problems.append('"decisions" must list at least one decision')
        rows = response.get('reviews')
        if rows is None:
            rows = []
        elif not isinstance(rows, list):
            problems.append('"reviews" must be a list')
            rows = []
        elif len(rows) > MAX_REVIEWS:
            problems.append(f'"reviews" lists {len(rows)} entries; the limit is {MAX_REVIEWS}')
            rows = rows[:MAX_REVIEWS]
        for index, row in enumerate(rows, 1):
            entry, problem = self.review(row)
            if problem:
                problems.append(f'review {index}: {problem}')
            else:
                reviews.append(entry)
        if problems and strict:
            raise ValueError('decision journal: ' + '; '.join(problems[:4]))
        return dict(decisions=decisions, reviews=reviews, problems=problems)

    def commit(self, result, *, turn, metrics):
        made = []
        for decision in result['decisions']:
            entry = dict(id=f'D{len(self.entries) + 1}', turn=turn, seconds=metrics['seconds'], **decision)
            self.write(dict(type='decision', then=metrics, **entry))
            entry.update(then=metrics, reviews=[], shown=0, at_check=None, expired=False)
            self.entries[entry['id']] = entry
            made.append(entry['id'])
        for review in result['reviews']:
            record = dict(review, turn=turn, seconds=metrics['seconds'])
            self.write(dict(type='review', now=metrics, **record))
            self.entries[review['id']]['reviews'].append(record)
        self.problems = result['problems']
        if self.problems:
            self.write(dict(type='problems', turn=turn, problems=self.problems))
        return dict(decisions=made, reviews=[review['id'] for review in result['reviews']], problems=result['problems'])

    def view(self, metrics):
        now = metrics['seconds']
        due, expired = [], []
        for entry in self.entries.values():
            if entry['reviews'] or entry['expired'] or entry['check_at'] > now:
                continue
            if entry['at_check'] is None:
                entry['at_check'] = metrics
            entry['shown'] += 1
            if entry['shown'] > DUE_SHOWINGS:
                entry['expired'] = True
                expired.append(entry['id'])
                self.write(dict(type='expired', id=entry['id'], seconds=now))
            else:
                due.append(entry)
        verdicts = Counter(entry['reviews'][-1]['verdict'] for entry in self.entries.values() if entry['reviews'])
        lines = [f'DECISION JOURNAL: {len(self.entries)} decisions; reviewed {sum(verdicts.values())} ('
                 + ', '.join(f'{verdict} {verdicts[verdict]}' for verdict in VERDICTS)
                 + f"); expired unreviewed {sum(entry['expired'] for entry in self.entries.values())}."]
        if due:
            lines.append(f'DUE FOR REVIEW: judge each in "reviews" with numbers (each is shown at most {DUE_SHOWINGS} turns):')
            for entry in sorted(due, key=lambda e: e['check_at'])[:6]:
                lines.append(f"- {entry['id']}, made {clock(entry['seconds'])}, check {clock(entry['check_at'])}: {entry['decision']} "
                             f"Why: {entry['why']} Assumed: {'; '.join(entry['assumptions'])}. Expected: {entry['expect']}")
                lines.append(f"  then: {metrics_text(entry['then'])}")
                lines.append(f'  now: {metrics_text(metrics)}')
        if expired:
            lines.append('No longer shown, never reviewed: ' + ', '.join(expired) + '.')
        pending = [entry for entry in self.entries.values() if not entry['reviews'] and entry['check_at'] > now]
        if pending:
            lines.append('Open: ' + '; '.join(f"{e['id']} (check {clock(e['check_at'])}) {clip(e['decision'], 100)}"
                                              for e in sorted(pending, key=lambda e: e['check_at'])[:8]))
        lessons = [(entry['id'], entry['reviews'][-1]) for entry in self.entries.values()
                   if entry['reviews'] and entry['reviews'][-1]['lesson']]
        if lessons:
            lines.append('Lessons so far: ' + ' | '.join(f"{ident} {review['verdict']}: {clip(review['lesson'], 200)}"
                                                         for ident, review in lessons[-6:]))
        if self.problems:
            lines.append('Journal problems in your last reply (those entries were dropped): ' + '; '.join(self.problems[:4]))
        return '\n'.join(lines)

    def stats(self):
        verdicts = Counter(entry['reviews'][-1]['verdict'] for entry in self.entries.values() if entry['reviews'])
        return dict(decisions=len(self.entries), reviewed=sum(verdicts.values()), verdicts=dict(verdicts),
                    expired=sum(entry['expired'] for entry in self.entries.values()),
                    unreviewed=sum(not entry['reviews'] for entry in self.entries.values()))

    def summary(self, header, metrics, limit=8000):
        stats = self.stats()
        lines = ['# Decision journal summary', '', header,
                 f"Decisions {stats['decisions']}; reviewed {stats['reviewed']} ("
                 + ', '.join(f'{verdict} {stats["verdicts"].get(verdict, 0)}' for verdict in VERDICTS)
                 + f"); never reviewed {stats['unreviewed']}.", '', '## Lessons from decisions judged wrong or partly right', '']
        reviewed = [entry for entry in self.entries.values() if entry['reviews']]
        for entry in reviewed:
            review = entry['reviews'][-1]
            if review['verdict'] in ('wrong', 'partly'):
                lines.append(f"- {entry['id']} ({clock(entry['seconds'])}, {review['verdict']}): {entry['decision']} "
                             f"Assumed: {'; '.join(entry['assumptions'])}. Evidence: {review['evidence']} Lesson: {review['lesson'] or 'none'}")
        lines += ['', '## Decisions that held up', '']
        for entry in reviewed:
            review = entry['reviews'][-1]
            if review['verdict'] == 'correct':
                lines.append(f"- {entry['id']} ({clock(entry['seconds'])}): {entry['decision']} Evidence: {review['evidence']}"
                             + (f" Lesson: {review['lesson']}" if review['lesson'] else ''))
        lines += ['', '## Never reviewed: expectation and measured numbers', '']
        for entry in self.entries.values():
            if not entry['reviews']:
                measured = entry['at_check'] or metrics
                lines.append(f"- {entry['id']} ({clock(entry['seconds'])}, check {clock(entry['check_at'])}): {entry['decision']} "
                             f"Expected: {entry['expect']} Then: {metrics_text(entry['then'])}. "
                             f"{'At check' if entry['at_check'] else 'At game end'}: {metrics_text(measured)}.")
        text, size = '', 0
        for line in lines:
            if size + len(line) + 1 > limit:
                text += '- (cut to fit; the full record is decision-journal.jsonl)\n'
                break
            text += line + '\n'
            size += len(line) + 1
        return text


class Waker:
    """Informed wake rules inside a decision window."""

    def __init__(self):
        self.notified = set()

    def reason(self, state, start, elapsed, standing, previous):
        plans = standing.pending if standing is not None else {}
        idle = {builder['id'] for builder in state.get('builders') or ()
                if builder.get('idle') and not plans.get(builder['id'])
                and any(not option.get('at_unit_cap') for option in builder.get('options') or ())}
        self.notified &= idle
        if elapsed >= 10 and idle - self.notified:
            self.notified |= idle
            return 'idle_producer_without_plan'
        banked = state['economy'].get('credits', 0) - start['economy'].get('credits', 0)
        if elapsed >= 15 and banked >= 3000 and previous != 'credits_banked':
            return 'credits_banked'
        return None


def save_prompt(path, record):
    with gzip.open(path, 'wt', encoding='utf-8') as out:
        json.dump(record, out, separators=(',', ':'))


# Between rounds: the pages agent_seat_reflection.py --informed adds to every round's logs.

REFLECTION_RULES = """INFORMED SERIES. Each round-N/ folder also holds brief.md (the rules sheet, tech tree and initial
conditions of that round), decision-summary.md (every decision journalled in the game: what, why, the assumptions and
expected numbers, and the later verdicts), quantbot.md (what QuantBot's army did: attack checks and why they were
deferred, launches, your army orders, defence), losses.md (what was lost, interval by interval, beside the economy)
and, when the benchmark was shown, benchmark.json (native QuantBot alone building in this seat in the same game). The
prompt carries the latest round's pages as decision_summary, quantbot, losses and benchmark, and the manual as manual.

Rules for strategy_memory. The harness keeps every earlier round's result above your memory; do not restate them.
1. Change at most 3 things from the previous strategy memory. List them first as CHANGE 1 to CHANGE 3, each with the
   evidence behind it. Round 1 has no earlier memory: write the first one.
2. Mark every claim [checked] when a round's numbers or a decision verdict confirmed it, or [unchecked] while it is
   untested. Delete claims the logs refuted.
3. Delete anything that contradicts the manual or brief.md: they state the real rules of this game.
4. End with "TEST NEXT ROUND:" and at most 5 assumptions, each naming the number that would confirm it.

"""

ARMY_EVENTS = {'attack_schedule', 'attack_deferred', 'ground_hunt', 'launcher_wave_resumed', 'airlift_raid',
               'defence_response', 'defence_declined', 'base_scramble', 'structure_lost', 'unit_lost'}
LAUNCHES = (('ground_hunt', 'ground attacks'), ('launcher_wave_resumed', 'launcher waves resumed'),
            ('airlift_raid', 'airlift raids'))
PERIOD_MINUTES = 5
REFLECTION_BENCHMARK = (('refineries', 'refineries'), ('harvesters', 'harvesters'), ('income', 'income/min'),
                        ('army_value', 'army value'), ('buildings', 'buildings'), ('enemy_buildings', 'enemy buildings'))


def bounded(text, limit):
    if len(text) <= limit:
        return text
    return text[:limit - 60].rsplit('\n', 1)[0] + '\n- (cut to fit; the full page is in the round folder)\n'


def quantbot_page(attempt_dir, round_number, score):
    """What QuantBot's army did for the seat's house, counted from its decision log."""
    house, strategy = score.get('house'), {}
    counts, deferred, periods, first = Counter(), Counter(), defaultdict(Counter), {}
    logs = sorted((attempt_dir / 'game' / 'profile' / 'ai-decisions').glob('*/events.jsonl'))
    for path in logs:
        with path.open(encoding='utf-8') as stream:
            for line in stream:
                row = json.loads(line)
                if row.get('house') != house:
                    continue
                event = row.get('event')
                if event == 'strategy':
                    strategy = row.get('data') or {}
                elif event in ARMY_EVENTS:
                    seconds = row['cycle'] * CYCLE_SECONDS
                    counts[event] += 1
                    first.setdefault(event, seconds)
                    periods[int(seconds // (PERIOD_MINUTES * 60))][event] += 1
                    if event == 'attack_deferred':
                        deferred[(row.get('data') or {}).get('reason', 'unknown')] += 1
    lines = [f"# QuantBot's army in round {round_number}", '']
    if not logs:
        return '\n'.join(lines + ['No QuantBot decision log was recorded for this round.']) + '\n'
    directive = (score.get('partner') or {}).get('army_directive') or {}
    launches = ', '.join(f'{label} {counts[event]}' + (f' (first at {clock(first[event])})' if event in first else '')
                         for event, label in LAUNCHES)
    lines += [f"QuantBot ran the army, defence and harvesters with strategy mix {strategy.get('mix', 'unknown')}, "
              f"tempo {strategy.get('tempo', 'unknown')}.",
              f"Attack checks: {counts['attack_schedule']} scheduled, {counts['attack_deferred']} deferred "
              f"(reasons: {counts_text(deferred)}). Launches: {launches}.",
              f"Your army orders: attack {directive.get('attacks_ordered', 0)} (launched {directive.get('attacks_launched', 0)}), "
              f"retreat {directive.get('retreats_ordered', 0)}; mode at the end: {directive.get('mode', 'auto')}.",
              f"Defence: {counts['defence_response']} responses, {counts['defence_declined']} calls declined for want of "
              f"reachable force, {counts['base_scramble']} base scrambles.",
              f"Losses in QuantBot's log: {counts['structure_lost']} structures, {counts['unit_lost']} units.", '',
              '| Minutes | Attack checks deferred | Launches | Defence responses | Declined | Scrambles | Structures lost | Units lost |',
              '|---|---|---|---|---|---|---|---|']
    for period in sorted(periods):
        row = periods[period]
        lines.append(f'| {period * PERIOD_MINUTES}-{(period + 1) * PERIOD_MINUTES} | {row["attack_deferred"]} | '
                     f'{sum(row[event] for event, _ in LAUNCHES)} | {row["defence_response"]} | {row["defence_declined"]} | '
                     f'{row["base_scramble"]} | {row["structure_lost"]} | {row["unit_lost"]} |')
    return '\n'.join(lines) + '\n'


def losses_page(round_number, timeline):
    """Buildings and army value lost between consecutive observations, beside the economy after them."""
    losses = timeline.get('own_building_lost') or []
    curve = timeline.get('economy_army_curve') or []
    lines = [f'# Losses in round {round_number}', '']
    if not curve:
        return '\n'.join(lines + ['No game trace was recorded for this round.']) + '\n'
    army_lost = curve[-1].get('army_lost') or 0
    lines += [f"Buildings lost: {len(losses)}{' or more' if len(losses) >= 160 else ''} "
              f"({counts_text(Counter(row['name'] for row in losses), 10)}); first at "
              f"{clock(losses[0]['seconds']) if losses else 'n/a'}. Army value lost: {number(army_lost)}.", '',
              '| From | To | Buildings lost | Army value lost | Buildings left | Refineries | Harvesters | Income/min |',
              '|---|---|---|---|---|---|---|---|']
    for index, point in enumerate(curve):
        after = curve[index + 1] if index + 1 < len(curve) else None
        stop = after['seconds'] if after else math.inf
        names = Counter(row['name'] for row in losses if point['seconds'] <= row['seconds'] < stop)
        after = after or point
        army = (after.get('army_lost') or 0) - (point.get('army_lost') or 0)
        if army > 0 or names:
            lines.append(f"| {clock(point['seconds'])} | {clock(after['seconds']) if after is not point else 'end'} | "
                         f"{counts_text(names, 6) if names else '-'} | {number(army)} | {after['own_buildings']} | "
                         f"{after['refineries']} | {after['harvesters']} | {number(after['income_per_minute'])} |")
    return '\n'.join(lines) + '\n'


def benchmark_text(data):
    """The round beside the native control game at the benchmark minutes; empty when it was not shown."""
    control = data.get('control')
    if not control:
        return ''
    rows = {row['minute']: row for row in data.get('minutes') or ()}
    lines = [f"Native QuantBot alone in this seat, same game: {control.get('outcome')} at {clock(control.get('seconds'))}. "
             'Each cell is you / native.', '',
             '| Minute | ' + ' | '.join(label for _, label in REFLECTION_BENCHMARK) + ' |',
             '|---|' + '---|' * len(REFLECTION_BENCHMARK)]
    for minute in BENCHMARK_MINUTES:
        row = rows.get(minute)
        if row is None:
            break
        own, native = row['agent'], row['control']
        lines.append(f'| {minute} | ' + ' | '.join(
            f"{number(own.get(key))} / {number(native.get(key)) if native else 'ended'}"
            for key, _ in REFLECTION_BENCHMARK) + ' |')
    return '\n'.join(lines) + '\n'


def round_pages(attempt_dir, folder, round_number, score, timeline):
    """Write the informed pages of one finished round into folder; return their file names."""
    names = []
    for name, text in (('quantbot.md', quantbot_page(attempt_dir, round_number, score)),
                       ('losses.md', losses_page(round_number, timeline))):
        (folder / name).write_text(text, encoding='utf-8')
        names.append(name)
    for name in ('decision-summary.md', 'brief.md', 'benchmark.json'):
        source = attempt_dir / name
        if not source.is_file():
            continue
        if name == 'benchmark.json' and 'control' not in json.loads(source.read_text(encoding='utf-8')):
            continue  # the benchmark was not shown in this round
        shutil.copyfile(source, folder / name)
        names.append(name)
    return names


def latest_pages(folder):
    """The latest round's informed pages and the manual, bounded, for the reflection prompt."""
    def page(name, limit):
        path = folder / name
        return bounded(path.read_text(encoding='utf-8'), limit) if path.is_file() else ''
    pages = dict(decision_summary=page('decision-summary.md', 9000), quantbot=page('quantbot.md', 5000),
                 losses=page('losses.md', 6000), manual=MANUAL.read_text(encoding='utf-8'))
    if (folder / 'benchmark.json').is_file():
        pages['benchmark'] = benchmark_text(json.loads((folder / 'benchmark.json').read_text(encoding='utf-8')))
    return pages
