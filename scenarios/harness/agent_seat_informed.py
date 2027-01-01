#!/usr/bin/env python3
"""Informed benchmark seat (cadences informed-v1 and informed-v2).

A builder seat started with --informed gets a written brief with pages generated for its
game, an exact per-turn intelligence section (the benchmark is played without fog), army
orders, a decision journal it keeps and reviews, and optionally the native control game as a
benchmark. Revision 1 (informed-v1) has the whole-army directive: attack, retreat and auto.
Revision 2 (informed-v2) has only the attack order, counts every launched wave, reports the
army's combat record every turn and per wave (a wave QuantBot launches ends the turn), and
compares waves, army traded and the enemy economy with the native game. The uninformed loop
never imports this module.
"""
import bisect
from contextlib import suppress
import gzip
import json
import math
import os
import re
import shutil
import tempfile
from collections import Counter, defaultdict, deque
from pathlib import Path

MANUAL = Path(__file__).with_name('agent-seat-brief.md')
PAGES_TITLE = '# Pages generated for this game'
SERIES_VERSION = 4
CYCLE_SECONDS = 0.016  # one game cycle at the default game speed
MAX_DECISIONS, MAX_REVIEWS = 6, 12
REVIEW_DELAY, DUE_SHOWINGS = 180, 3
VERDICTS = ('correct', 'partly', 'wrong', 'unclear')
MAX_FEEDBACK = 5  # interface critiques kept per game
SEVERITIES = ('minor', 'significant', 'game-changing')
FEEDBACK_CATEGORIES = ('state', 'orders', 'timing', 'rules text', 'QuantBot', 'other')
FEEDBACK_LIMITS = dict(category=40, severity=20, intent=300, obstacle=600, suggestion=400)  # characters

CONSTRUCTION_YARD, PALACE, REPAIR_YARD, WALL, HARVESTER = 2, 8, 11, 17, 31
HEAVY_FACTORY, STARPORT, WINDTRAP, MCV, ROCKET_TURRET = 4, 16, 18, 34, 12
SLAB1, SLAB4 = 14, 15  # Concrete (1x1) and Slab4 (2x2)
ZONES = (20, 21, 22)  # Residential, Commercial and Industrial zones
CIVICS = ((1, 'a Stadium (item 48) for Residential'), (2, 'an Airport (item 49) for Commercial'),
          (4, 'a Starport (item 16) for Industrial'))  # city.civic_demand_blocked_mask bits
POLLUTION_SLOWS, POLLUTION_STOPS = 80, 160  # CityEffects.h kPollutionGrowthThreshold and kPollutionGrowthBlock
REFINERIES = {10, 57, 76}  # Refinery, Worfinery, Doublefinery
FACTORIES = {7: 'Light', 4: 'Heavy', 5: 'Hi-Tech', 16: 'Starport', 1: 'Barracks', 19: 'WOR'}
TURRETS = {3: 'Gun', 12: 'Rocket'}
ORNITHOPTERS = {35, 80}  # Unit_Ornithopter and Unit_EliteOrnithopter in include/data.h
CARRYALL = 27
VEHICLES = {28, 29, 33, 36, 39, 40, 41, 42, 43}  # ground combat vehicles, the units a Repair Yard repairs
NONCOMBAT = {27, 30, 31, 34, 38, 50, 51}  # Carryall, Frigate, Harvester, MCV, Sandworm, ambient aircraft
SANDWORM = 38
HIGH_TECH = 5
POSTURES = {0: 'offensive', 1: 'withdrawing', 2: 'recovering'}
BLOCKED_SECONDS = 20  # a finished building its yard has waited this long to place is no passing unit
PLACEMENT_BLOCKS = {  # AgentSeat::blockedReason values that need words
    'refinery_without_city_side': ("the game places a Refinery only where a tile beside it, off its own and your "
                                   "planned Refineries' sand sides, is road or open rock, and none is"),
    'units_on_refinery_city_side': 'units stand on every tile beside it that could be its city side',
    'native_placement_wait': 'the game has not placed it',
}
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
    'repair_prerequisite': 'its own rule: at tech above 4 QuantBot normally sends no wave by itself until you own a Repair Yard',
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

GUIDANCE_V2 = """
INFORMED BENCHMARK SEAT. There is no fog: every enemy unit and building is visible, and the
counts below are exact. The system brief explains every rule, building, unit and terrain type,
how QuantBot decides when to attack, and this game's starting position. Use it.
Each turn starts with INTELLIGENCE: each enemy house's army, harvesters, projected income and
buildings; enemy groups near your base, with raid warnings; your own growth, producer capacity
and production; what QuantBot's army is doing and why; how each of your unit types is trading
beside QuantBot's own unit mix; and the native benchmark when it is enabled.
Army: QuantBot moves, targets and defends with every unit, and launches its own wave whenever
its attack check passes; partner.readiness.waves_launched counts the waves. Nothing recalls a
launched wave. Your one army order, "attack", sends the free ground army now, before QuantBot's
check would, skipping its waiting rules (army threshold, Repair Yard, outnumbered and readiness
checks). Check the current ground minimum and candidate estimate in partner.readiness. The order may be deferred. QuantBot applies it on its next army pass and reports it in
partner.army_directive.last_result. QuantBot's own waves need no order.
ARMY COMBAT, after QuantBot's army line, is your combat units' record (harvesters, carryalls,
MCVs and turrets are left out): enemy units and buildings killed and their value, your units
and army value lost, K/D by units and by value, and damage dealt and taken. It covers this
turn, the last few minutes and the game since 0:00, then each recent wave from its launch to
the next one, and native QuantBot's record at the same minute when the benchmark is enabled.
A wave QuantBot launches on its own ends the turn at once; the block then opens with NEW wave.
QuantBot's airlift raids (carryalls dropping a few units on an enemy target) are listed as
they happen.
UNIT TYPES, after ARMY COMBAT, gives each combat type since 0:00: built, alive and lost, enemy
value destroyed, K/D by value and damage dealt; its share now of your army and queued units by
value; and the share QuantBot's own build code would give it now (partner.unit_mix). That mix
starts from QuantBot's opening shares; once your units have dealt 3,000 credits of damage it
moves value toward the types that deal the most damage per credit lost. The state's
unit_results holds the same per-type numbers. Steer each factory toward the types furthest
below QuantBot's share, and away from those far above it.
PRODUCTION, after Capacity, gives the longest a factory whose queue runs out waits for your
next turn and, per factory type, how many factories hold less queued work than that; then what
your factories would spend building without a break against your income. QuantBot re-plans
every 0.8 s, so one queued item keeps its factories busy; you act only at turns, so queue each
factory enough to last until your next one, as far as credits in hand pay for it. While income
covers less than that spending, money and not queue depth sets what the factories build.
FULL MAP ends INTELLIGENCE: the position of every enemy building and unit and the spice left in
each 8 x 8 block. Nothing on the map is hidden from you. Use it to pick refinery sites by fields
that are still rich and free, and to put turrets on the side the enemy comes from.
When the benchmark is enabled, its page shows how native QuantBot played this seat: its
Construction Yards, Heavy Factories and their upgrades, Windtraps, refineries and harvesters by
minute, when its first wave left, how many waves it sent, which units it built and what they
killed, how much army it built and lost, and how the enemy harvesters and refineries fell.
Credits left in the bank build nothing.
DECISION JOURNAL (required): every reply lists 1 to 6 "decisions": what you decided this turn,
why, the assumptions it rests on, the measurable result you expect, and check_at (game seconds
or "m:ss") when to judge it. The harness numbers them D1, D2, ... When a decision falls due it
is shown with the numbers from then and now, including waves launched and enemy harvesters and
refineries. Judge it in "reviews": verdict correct, partly, wrong or unclear; the evidence, in
numbers; and the lesson for this game and the next.
REJECTED ORDERS: when the engine rejects an order, the same paused turn comes back at once with
a FIX REQUEST listing each rejected order and the engine's reason. Orders it accepted have
already run: reply with corrected orders only, or [] to drop them, plus decisions if you
changed your plan.
"""

LIVE = """LIVE GAME: the game runs at normal speed and does not wait for you. What you read is the moment you were asked;
your orders reach the game when your reply does, answer_delay_seconds later on average (PER-GAME CONTEXT), and
the engine checks each one against the game as it is then. Decide quickly and keep the reply short: a good
answer now beats a perfect one later. Give every yard and factory a standing plan that lasts until the
orders of your NEXT reply arrive, or it stands idle while you think. Prefer orders that stay right when they
arrive late. Rejected orders and the engine's reasons come back with your next decision.
"""

# Kept locally. No request for a separate review or a bigger reply on ordinary turns.
FEEDBACK = """INTERFACE FEEDBACK (optional): only if this turn shows an interface or QuantBot limitation
that blocked your plan, add one final field after orders:
"feedback":{"category":"state|orders|timing|rules text|QuantBot|other","severity":"minor|significant|game-changing",
"intent":"your goal","obstacle":"evidence with IDs or numbers","suggestion":"smallest fix"}
Keep it short. Omit repeats, guesses, your own errors, unmet prerequisites, private data and prompt text.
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

REPLACEMENTS_V2 = (
    (REPLACEMENTS[0][0],
     'EVERY order except the army order, including move_plan, cancel, repair and research, requires "builder":ID.'),
    (REPLACEMENTS[1][0],
     'Starport queues need dispatch. Army order (no builder): {"op":"army","command":"attack"}; '
     'no other army/movement orders. Every order is revalidated by the engine.'),
    REPLACEMENTS[2],
)

QUANTBOT_BUILD = """**How QuantBot builds when it holds this seat.** In the native control game on the benchmark page, QuantBot's own build code holds this seat. These are its rules, read from its source: one working recipe, not an optimal target.
- Each producer keeps one item queued at a time. Its build pass runs every 0.8 s, so a factory waits at most that long for its next item; you act only at turns, and section 5 says how much to queue.
- Construction Yards: it aims for clamp(max(min(credits / 4,000, 1 + harvesters / 8), 1 + credits / 10,000), 1, 8) yards, which is 8 while it holds 70,000 credits or more. Its Heavy Factories build MCVs toward that number while it holds at least 1,900 credits; the MCV needs Heavy Factory upgrade 1. In this seat only your `deploy` turns an MCV into a yard.
- Heavy Factories: 1 + spendable credits / 4,000, where spendable credits are your credits less `committed_credits` (the unpaid cost of queued orders), or two more than it has while three in four are busy and it holds 8,000 spendable credits or more; held to max(harvesters / 3, 1 + (spendable credits - 10,000) / 4,000), at most 24. While it holds 20,000 credits or more, the first two per yard come before other buildings. It adds none while its army is worth the budget its build pass plans against (`partner.planning_budget`) or more; on Brutal with a unit-count override that budget rolls above the army. Each is upgraded to level 3 before it builds combat units.
- Economy: about three harvesters per refinery, and another refinery whenever refineries x 3.5 is below harvesters. Its refineries go next to spice, and each new refinery brings one harvester. Its factories build a harvester only while its army is worth at least twice what its harvesters cost, queued ones included (equal on Brutal when its team is not outnumbered), or while it has fewer than two harvesters or its army has reached `partner.planning_budget`; otherwise they build combat units, so its first army grows with its economy.
- Repair Yards: one early, then one per 25 combat units.
- Carryalls: one per five harvesters plus one per 20 combat vehicles, rounding each up. The second part is capped at two per Repair Yard. They come from a High Tech Factory or a Starport.
- When starting credits are limited, QuantBot usually upgrades the yard to level 1, builds one Windtrap and up to four Refineries, then saves for a Starport before factories. It can import several Harvesters and a Carryall in one dispatch if cash and stock allow. It then adds a Light Factory, Outpost, Repair Yard and Heavy Factory. With ample starting credits it can prioritise factories and additional yards. Check the reference opening for this map when available.
- Upgrades: Construction Yard to 1 at once, because its 2x2 slabs lay four tiles in the time of one 1x1 slab, which saves time on larger foundations, and to 2 for Rocket Turrets; Light Factory to 1; High Tech Factory to 1 for Ornithopters.
- Starting units by value before House IX: Siege Tank 31%, Launcher 20%, Quad 20%, Trike 15%, Tank 14%. With House IX and High Tech Factory level 1: Sonic Tank 22%, Siege Tank 20%, Launcher, Quad and Ornithopter 13% each, Trike 10%, Tank 9%. It then moves value toward the types whose kills and damage outweigh their losses and toward counters of the strongest enemy army, so these starting shares are not what it ends up building: the benchmark page gives what the native control actually built of each type, its shares of army value and the units each type killed, and combat.md sets them beside your own types. Launchers get at least 20% while enemy aircraft are visible. `partner.unit_mix` gives the shares its code sets now from your own units' results (`target_bps` per type), and INTELLIGENCE's UNIT TYPES block compares them with your army. Each factory builds the affordable type furthest below its share of army value plus spendable credits; when none is below, the type least over its share once this unit is counted, so the mix never idles a factory.
- Light and High Tech Factories: one of each, then another only while none is pending, three in four of that type are busy, the light vehicles' share of the funded army (army value plus spendable credits, up to `partner.planning_budget`) is short by at least a Light Factory's price (High Tech: the Ornithopter share by one Ornithopter, with budget room for it), and spendable credits cover the factory with 1,000 to spare (High Tech: and the Ornithopter).
- Later: House IX, a Palace once it holds 5,000 credits, and Rocket Turrets up to 1 + producers / 3.
- It lays slabs under each building, repairs every damaged yard and producer at once, and keeps few Windtraps.
"""

MANUAL_V2 = (  # anchored edits that turn the informed-v1 manual into the informed-v2 one
    ('`{"op":"army","command":"attack"}`; the other commands are `"retreat"` and `"auto"`.',
     '`{"op":"army","command":"attack"}` is the only army order; this seat has no retreat or auto order.'),
    ('- `mode`: the standing directive.\n', ''),
    ('- Counters for attacks ordered, attacks launched and retreats ordered.',
     '- Counters for attacks ordered and attacks launched.\n\n'
     "`partner.readiness.waves_launched` counts every ground wave your house has launched, QuantBot's own and yours. "
     'Each launch also raises a `wave_launched` alert: its `number`, `members` (units), `value`, `front` (the target '
     'house) and `ordered` (true when your attack order sent it). A wave QuantBot launches on its own ends the turn at '
     'once, and the ARMY COMBAT block reports what each wave killed and lost.'),
    ("launches a wave at once through QuantBot's own launcher. It sets the posture to Offensive if it was held, "
     'and it ends any retreat hold.',
     "launches a wave at once through QuantBot's own launcher, before QuantBot's own check would."),
    (('**`retreat`** is accepted only while', 'Without your retreat order, QuantBot never pulls an army back in this game.'),
     'QuantBot keeps launching its own waves whenever its check in section 2 passes; they need no order. '
     'The order only makes a wave leave sooner while a viable army waits on a gate.\n\n'
     'QuantBot never pulls an army back in this game.'),
    ('3. `army_recovery`: the posture is not Offensive. Here that happens only after your `retreat`.',
     '3. `army_recovery`: the posture is not Offensive. That does not happen in this game: posture withdrawals are '
     'switched off and this seat has no retreat order.'),
    ('- Keep `power` produced at or above required mainly to protect building health.',
     '- The loss is slow: at 1 hit point per 15 s a full-health Heavy Factory (200 hit points) takes 25 minutes to '
     'reach its half-health floor, and `repair` restores it. Windtraps add no production speed.'),
    ('- Refinery: spice unloading, storage and a free harvester. It is best by the sand but need not touch it.',
     '- Refinery: spice unloading, storage and a free harvester. It is best by the sand but need not touch it. '
     'Its offered sites are legal sites near spice, best first: nearer spice, more spice tiles touched and nearer the yard rank higher.'),
    ('\n## 5. Turn discipline', '\n' + QUANTBOT_BUILD + '\n## 5. Turn discipline'),
    ('5. Repair producers whose `build_speed` is below 1 when they are not under fire. Mind power before adding consumers.',
     '5. Repair producers whose `build_speed` is below 1 when they are not under fire. A power shortage only wears '
     'health down slowly: repair it rather than build Windtraps for speed.'),
    ('2. Keep every producer and yard busy within your funds. An idle lane is lost time, and income above storage '
     'capacity is lost money.',
     '2. Keep every producer and yard busy within your funds. An idle lane is lost time, and income above storage '
     'capacity is lost money. A factory builds only what is queued and you act only at turns, so queue each factory '
     "enough work to last until your next turn, as far as credits in hand pay for it: an item takes `base_seconds` / "
     "`build_speed`, and INTELLIGENCE's Production line gives the time to cover and the factories that fall short. "
     'A queued item draws its price as it builds, and with the bank empty every build stalls and building repairs '
     'switch off. While income covers less than your factories would spend, money and not queue depth sets what '
     'they build, and more factories add nothing. Harvesters raise income only while the spice fields and refineries '
     'take them: when spice per harvester-minute falls as you add harvesters, more add little.'),
)


def instructions(text, revision=1, live=False):
    """The loop's instructions with the army orders and the journal added; live: for a game that does not wait."""
    for old, new in REPLACEMENTS_V2 if revision > 1 else REPLACEMENTS:
        if old not in text:
            raise RuntimeError(f'informed instructions: missing anchor {old[:40]!r}')
        text = text.replace(old, new)
    guidance = GUIDANCE_V2 if revision > 1 else GUIDANCE
    if live:  # No turn stands still for corrected orders.
        guidance = guidance[:guidance.index('REJECTED ORDERS:')] + LIVE
    return text.rstrip() + '\n' + guidance + "\nRead the per-producer gap estimates as alternatives, not orders. If the map has a CHOAM market, queue affordable Starport purchases before dispatch. Enemies can import stocked Ornithopters early, even before Hi-Tech or IX. On maps without a market, neither side can import units. A single aircraft can destroy your economy. On an air alert re-evaluate anti-air coverage around refineries, yards and power before continuing routine expansion. Launchers, Rocket Turrets and single Troopers can engage aircraft. Trooper squads cannot. Protect key sites before the first pass if exposed. Check live offers, upgrades and sites. Before replying, check every yard and factory by ID. Cover the gap to the next decision with affordable work. Count both live orders and the standing plan. Leave covered producers alone. Check shared cash after other commitments and protect essential income and defence. If a head order is blocked, revise it before adding work behind it. Give buildings distinct legal sites with non-overlapping footprints. If you deliberately pause a producer, record why and when to resume in notes.\n\n" + (FEEDBACK if revision > 1 else '')


ENEMY_QUANTBOT = """## 3. The enemy

The enemy is QuantBot too: {enemies}. {sides}Each plays its whole house, building included, and thinks every 50 cycles.

**Attack timing.** An enemy QuantBot attacks by the rules of section 2 with its own army and credits, not on a timetable: its first wave leaves once its army reaches its share of its military budget (about 40% on medium, 30% on hard, 25% on brutal). A richer enemy attacks earlier and more often. INTELLIGENCE shows each enemy's army, income and nearest groups; expect a wave from any enemy whose army is far larger than yours.

**How it attacks.** A wave is its whole free army in hunt mode, launched together; it is not called back. Ornithopters fly separately, and carryalls may drop a few units on one of your buildings or harvesters.

**How it defends.** Its idle units answer attacks on its buildings and harvesters, and its Rocket Turrets cover the base. Your site check refuses sites inside enemy Rocket Turret coverage.

**How it builds.** By the rules under "How QuantBot builds when it holds this seat" in section 4: refineries and harvesters first, then factories, then an army that grows with its income. A house that starts with a finished base, as the initial conditions table shows, skips that opening and is dangerous at once.

**Palaces.** Harkonnen and Sardaukar fire the Death Hand missile at a building; Ordos and Mercenary send a Saboteur; Atreides and Fremen call Fremen troopers who hunt.

"""

PALACES = {  # What the seat's own Palace does, by house; Atreides and Fremen keep the manual's text.
    'Harkonnen': 'the Death Hand', 'Sardaukar': 'the Death Hand', 'Ordos': 'a Saboteur', 'Mercenary': 'a Saboteur'}


def playing(catalog):
    """The other houses that a computer player plays or that own something, without the sandworms' Natives."""
    return [house for house in catalog['houses'] if not house['seat'] and house['name'] != 'Natives'
            and (house.get('controllers') or house.get('structures') or house.get('units'))]


def quantbot_enemies(catalog):
    team = next(house['team'] for house in catalog['houses'] if house['seat'])
    return [(house, bot) for house in playing(catalog) if house['team'] != team
            for bot in (house.get('controllers') or ()) if bot.startswith('QuantBot')]


def game_edits(catalog, benchmark):
    """Edits that make the manual, written for "All against Atreides", true for a game against QuantBots."""
    seat = next(house for house in catalog['houses'] if house['seat'])
    house, rules = seat['name'], catalog.get('rules') or {}
    bot = next((name for name in seat.get('controllers') or () if name.startswith('QuantBot')), 'QuantBot')
    difficulty = bot.removeprefix('QuantBot').strip() or 'medium'
    share = dict(medium='40%', hard='30%', brutal='25%').get(difficulty)
    enemies = quantbot_enemies(catalog)
    others = [row['name'] for row in playing(catalog) if row['team'] != seat['team'] and not row.get('controllers')]
    teams = {row['team'] for row, _ in enemies}
    if len(enemies) == 1:
        sides = f'This is a duel: {house} against {enemies[0][0]["name"]}. '
        split = f'You are {house}, alone against {enemies[0][0]["name"]}.'
    elif len(teams) == len(enemies):
        sides = ('Every house is on its own team, so the enemies also fight each other: a house weakened by another is '
                 'the cheapest to finish, and you must outlast or destroy all of them. ')
        split = f'You are {house}. Every other house is on its own team: an enemy of you and of each other.'
    else:
        sides = 'The initial conditions table shows who is allied with whom. '
        split = f'You are {house}, on team {seat["team"]}. The initial conditions table shows every house\'s team.'
    if others:
        sides += f'{" and ".join(others)} {"has" if len(others) == 1 else "have"} no player: what it owns only defends itself. '
    if not seat.get('construction_yards'):
        split += ' You start without a Construction Yard: `deploy` your MCV in your first orders, because nothing can be built before.'
    repair = difficulty != 'medium' or (seat.get('structures') or {}).get('Repair')
    decay = dict(Harkonnen=3, Ordos=2).get(house, 1)
    worms = ('Wild sandworms leave after 3 kills or when defeated and can return after 160–800 seconds'
             if rules.get('sandworms_respawn') else 'A wild sandworm disappears permanently after 3 kills or when defeated') + (
        ', and a killed sandworm leaves spice.' if rules.get('killed_sandworms_drop_spice') else '.')
    edits = [
        ('# Informed manual: the Atreides builder seat in "All against Atreides"', f'# Informed manual: the {house} builder seat'),
        ('You are Atreides, alone on team 2. Harkonnen, Ordos, Fremen and Sardaukar are all on team 1: allied with each '
         'other, enemies only of you.', split),
        ('QuantBot is the native AI at difficulty brutal.', f'QuantBot is the native AI at difficulty {difficulty}.'),
        ("Brutal's posture withdrawals are switched off", 'Posture withdrawals are switched off'),
        ("   - brutal's share of its military budget (`partner.military_budget`);",
         f"   - {difficulty}'s share{f' (about {share})' if share else ''} of its military budget (`partner.military_budget`);"),
        (('## 3. The enemy', '## 4. Game concepts'), ENEMY_QUANTBOT.format(
            enemies=', '.join(f'{row["name"]} ({name.removeprefix("QuantBot").strip()})' for row, name in enemies),
            sides=sides) + '## 4. Game concepts'),
        ('- You win when every house of team 1 is out.', '- You win when every enemy house is out, whoever destroyed it.'),
        (("- For scale: in the benchmark's reference run", 'in about 1900 s.\n'),
         '- For scale: the benchmark page at the end shows how native QuantBot did in your seat in this same game.\n'
         if benchmark else ''),
        ('- Sandworms respawn, and a killed sandworm leaves spice.', '- ' + worms),
        ('1 hit point per 180 s for Atreides', f'{decay} hit point{"s" if decay > 1 else ""} per 180 s for {house}'),
        ('- House IX: unlocks your Sonic Tank and Ornithopter.',
         '- House IX: unlocks the units whose Requires column in the tech tree names IX.'),
        (('- Starting units by value before House IX:', 'Ornithopter 13% each, Trike 10%, Tank 9%. It then moves'),
         '- Units: it starts from opening shares by value for its house. It then moves')]
    if difficulty != 'brutal':
        edits.append((' While the army is below the value threshold it rechecks within 15 s.', ''))
    if not repair:
        edits += [
            (('2. `repair_prerequisite`: you own no Repair Yard.', 'Losing your last one re-arms this gate.'),
             f'2. `repair_prerequisite`: does not hold the army at difficulty {difficulty}. A Repair Yard is still worth '
             'having: damaged vehicles return to the fight.'),
            ('- Repair Yard: unit repair, and the key to QuantBot\'s own waves.', '- Repair Yard: unit repair.'),
            (('3. A big army holding on `repair_prerequisite`', 'or order `attack` deliberately.'),
             '3. When a big army stays home, read `last_hold_reason`: it names the gate that holds it.'),
            ('skips the threshold and Repair Yard gates', 'skips the threshold gate')]
    if house in PALACES:
        call = PALACES[house]
        edits += [
            (('- It calls Fremen: 15 rolls', 'The call stops when you reach the cap.\n'),
             f'- It fires {call} at the enemy. The weapon recharges after each use.\n' if 'Death' in call else
             f'- It sends {call} that hunts an enemy building or vehicle. It recharges after each use.\n'),
            ('- Palace: the Fremen call.', f'- Palace: {call}.'),
            ('- Palace troopers count toward your unit cap. `at_unit_cap`', '- `at_unit_cap`')]
    return edits


def edited(text, edits):
    for old, new in edits:
        pattern = re.escape(old[0]) + '.*?' + re.escape(old[1]) if isinstance(old, tuple) else re.escape(old)
        text, found = re.subn(pattern, lambda _: new, text, count=1, flags=re.DOTALL)
        if not found:
            raise RuntimeError(f'informed manual: missing anchor {str(old)[:60]!r}')
    return text


def manual_text(revision=1, manual=MANUAL, catalog=None, benchmark=None):
    """The written manual; informed-v2 removes the retreat and auto orders from it, and a game against
    QuantBots replaces what is only true of "All against Atreides"."""
    text = edited(Path(manual).read_text(encoding='utf-8'), MANUAL_V2 if revision > 1 else ())
    # The unit shares are in the text informed-v2 adds, so an informed-v1 game keeps the manual as written.
    if revision > 1 and catalog and quantbot_enemies(catalog):
        text = edited(text, game_edits(catalog, benchmark))
    if revision > 1:
        text = text.replace('The state shows every enemy building and unit, and the readiness fields show real values.',
                            "FULL MAP, at the end of each turn's INTELLIGENCE, gives the position of every enemy building and "
                            'unit and the spice left in every block, and the readiness fields show real values.')
    if revision > 1:
        text = text.replace("**Selling.**", "**Cancel unfinished work.** Cancelling a partially funded building or unit "
                            "can return its funded_credits immediately, subject to storage limits for earned credits. "
                            "Cancel a yard plan by plan_id. Factory cancel by item removes the last matching copy, so "
                            "progress is refunded only when the active copy is cancelled. Check the receipt and cash. "
                            "Dispatched shipments cannot be cancelled.\n\n**Selling.**")
        text = text.replace("Every credit spent on a building stays in it", "Every credit spent on a completed building stays in it")
    if revision > 1:
        text = text.replace("launches a wave at once through QuantBot's own launcher, before QuantBot's own check would.", "requests an early wave through QuantBot's launcher.")
        text = text.replace("at least 4 free ground combat units worth at least 2000 credits of purchase value", "enough available ground units and value. See partner.readiness for current estimates")
        text = text.replace("or they are fewer than 4 units, or worth less than 2000", "or they fall short of the current ground minimum")
        text = text.replace(" (4+ free units, 2000+ value)", "")
    if revision > 1 and not benchmark:
        text = text.replace("In the native control game on the benchmark page, QuantBot's own build code holds this seat. ", "")
        text = text.replace(": the benchmark page gives what the native control actually built of each type, its shares of army value and the units each type killed, and combat.md sets them beside your own types.", ".")
    return text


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


def without_feedback(text, key):
    """A reply whose JSON breaks inside its trailing "feedback" field, read without that field; None when
    that does not give an object with key and orders."""
    for match in reversed(list(re.finditer(r',\s*"feedback"\s*:', text))[-3:]):
        value = last_json_object(text[:match.start()] + '}', key)
        if value is not None and key in value and isinstance(value.get('orders'), list):
            return value
    return None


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


def nearest_spice(state):
    """The native preview is ordered by map cell. Prefer representative cells close to home."""
    refs = [b for b in state.get('refineries', ()) if b.get('hp', 0) > 0]
    anchors = refs or [b for b in state.get('buildings', ()) if b['item'] == CONSTRUCTION_YARD and b.get('hp', 0) > 0]
    anchors = anchors or state.get('mcvs', ())
    if not anchors:
        return state.get('spice_patches', [])
    patches = []
    for x, y, amount in state.get('spice_cells', ()):
        at = [x, y]
        d, key = min((distance(at, ref['at']), ref['id']) for ref in anchors)
        patches.append(dict(at=at, remaining=amount, distance=round(d, 1),
                            nearest_refinery=key if refs else None))
    return sorted(patches, key=lambda p: (p['distance'], -p['remaining']))[:12]


def measured_spice_rate(state):
    """A first unloading can begin before any complete round trip is observed."""
    economy = state['economy']
    if ((state.get('fleet') or {}).get('completed_trips', 0) < 3
            or (economy.get('harvester_seconds') or 0) < 300):
        return None
    return economy.get('spice_per_harvester_minute')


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


ARMY_FIELDS = ('kills', 'buildings_killed', 'killed_value', 'damage_hp', 'damage_value', 'taken_hp', 'taken_value',
               'lost', 'lost_value')  # management.army_record: combat units only, cumulative since the seat started


def kd_ratio(gained, lost):
    return f'{gained / lost:.2f}' if lost else 'no losses' if gained else 'n/a'


def army_change(after, before):
    """What an army record gained between two cumulative records."""
    return {key: after[key] - before[key] for key in ARMY_FIELDS}


def point_army(point):
    """The army record kept in a series point; None when its trace predates the record."""
    if not point or point.get('army_kills') is None:
        return None
    return {key: point['army_' + key] for key in ARMY_FIELDS}


def exchange_text(record, damage=True):
    """What an army destroyed against what it lost."""
    if not any(record[key] for key in ARMY_FIELDS):
        return 'no kills, losses or damage'
    text = (f"killed {number(record['kills'])} units and {number(record['buildings_killed'])} buildings worth "
            f"{number(record['killed_value'])}; lost {number(record['lost'])} units worth {number(record['lost_value'])}; "
            f"K/D {kd_ratio(record['kills'], record['lost'])} by units, "
            f"{kd_ratio(record['killed_value'], record['lost_value'])} by value")
    if damage:
        text += (f"; damage dealt {number(record['damage_hp'])} HP worth {number(record['damage_value'])}, taken "
                 f"{number(record['taken_hp'])} HP worth {number(record['taken_value'])}")
    return text


def wave_text(wave):
    sender = 'your attack order' if wave.get('ordered') else "QuantBot's own check"
    front = f" toward {wave['front']}" if wave.get('front') else ''
    return (f"wave {wave['number']} at {clock(wave['seconds'])} ({sender}): {number(wave.get('members'))} units worth "
            f"{number(wave.get('value'))}{front}")


def wave_results(waves, final):
    """Each wave, when its window closed (None: still open) and what the army traded from its launch to the next."""
    return [(wave, after['seconds'] if after else None,
             army_change(after['at_launch'] if after else final, wave['at_launch']))
            for wave, after in zip(waves, list(waves[1:]) + [None])]


def wave_table(waves, final):
    if not waves:
        return ['No ground wave was launched.']
    rows = ['| Wave | Left | Sent by | Units | Value | Front | Until | Units killed | Buildings killed | '
            'Value destroyed | Units lost | Value lost | K/D by value |', '|' + '---|' * 13]
    for wave, until, result in wave_results(waves, final):
        rows.append(f"| {wave['number']} | {clock(wave['seconds'])} | {'you' if wave.get('ordered') else 'QuantBot'} | "
                    f"{number(wave.get('members'))} | {number(wave.get('value'))} | {wave.get('front') or '-'} | "
                    f"{clock(until) if until is not None else 'end'} | {number(result['kills'])} | "
                    f"{number(result['buildings_killed'])} | {number(result['killed_value'])} | "
                    f"{number(result['lost'])} | {number(result['lost_value'])} | "
                    f"{kd_ratio(result['killed_value'], result['lost_value'])} |")
    return rows


def series_point(state):
    """One benchmark observation; the same fields for the control game and the agent."""
    economy = state['economy']
    built = Counter(b['item'] for b in state.get('buildings', ()) if b['item'] != WALL)
    heavy = [b.get('upgrade') or 0 for b in state.get('builders') or () if b['item'] == HEAVY_FACTORY]
    partner = state.get('partner') or {}
    readiness = partner.get('readiness') or {}
    management = state.get('management') or {}
    army = management.get('army_record') or {}
    enemy_army = state.get('enemy_army') or {}
    enemy = sum(row.get('value', 0) for item, row in enemy_army.items() if int(item) not in NONCOMBAT)
    enemy_built = Counter(b['item'] for b in state.get('enemy_buildings') or () if b['item'] != WALL)
    return dict(
        seconds=round(state['seconds'], 1), credits=round(economy.get('credits', 0)),
        income=round(economy.get('mean_income_per_minute') or 0), refineries=economy.get('refineries'),
        harvesters=economy.get('harvesters'), army_value=management.get('army_value'),
        army_value_built=economy.get('army_value_built'), army_value_lost=economy.get('army_value_lost'),
        buildings=sum(built.values()), construction_yards=built[CONSTRUCTION_YARD],
        heavy_factories=len(heavy), heavy_factories_l3=sum(level >= 3 for level in heavy), windtraps=built[WINDTRAP],
        factories=sum(built[item] for item in FACTORIES), turrets=sum(built[item] for item in TURRETS),
        repair_yards=built[REPAIR_YARD], carryalls=((state.get('army') or {}).get(str(CARRYALL)) or {}).get('count', 0),
        enemy_buildings=sum(enemy_built.values()),
        enemy_army_value=enemy, enemy_harvesters=(enemy_army.get(str(HARVESTER)) or {}).get('count', 0),
        enemy_refineries=sum(enemy_built[item] for item in REFINERIES),
        enemy_turrets=sum(enemy_built[item] for item in TURRETS), waves=readiness.get('waves_launched'),
        posture=POSTURES.get(partner.get('posture')), hold=readiness.get('last_hold_reason'),
        **{'army_' + key: army.get(key) for key in ARMY_FIELDS})


def minute_points(points, point):
    """Append point once for every whole minute it is the first observation of."""
    while len(points) <= int(point['seconds'] // 60):
        points.append(dict(point, minute=len(points)))


OPENING_SECONDS, OPENING_ROWS = 720, 24  # how much of the control's build order the benchmark page gives
NOT_IN_OPENING = (SLAB1, SLAB4, WALL)


def note_opening(opening, state):
    """Add what one observation shows of the control's opening: producer upgrades, every new largest number of
    Harvesters and the names of its buildings."""
    opening['names'].update((row['item'], row['name']) for row in state.get('buildings') or ())
    for builder in state.get('builders') or ():
        level = builder.get('upgrade') or 0
        if level > opening['levels'].get(builder['id'], 0):
            opening['levels'][builder['id']] = level
            opening['built'].append([round(state['seconds'], 1), f"{builder['name']} upgrade {level}"])
    harvesters = state['economy'].get('harvesters') or 0
    if harvesters > (opening['harvesters'][-1][1] if opening['harvesters'] else 0):
        opening['harvesters'].append([round(state['seconds'], 1), harvesters])


def finished_buildings(control_dir, names):
    """[game seconds, item, name] of every building the control finished in its opening. Its turn log holds every
    alert; the states in its trace leave out those of the steps between them."""
    built = []
    try:
        with (Path(control_dir) / 'model-turns.jsonl').open(encoding='utf-8') as stream:
            for line in stream:
                turn = json.loads(line)
                if turn['seconds'] > OPENING_SECONDS:
                    break
                built += [(round(alert['cycle'] * CYCLE_SECONDS, 1), alert['item'], names[alert['item']])
                          for alert in turn.get('alerts') or () if alert['event'] == 'build_finished'
                          and alert['cycle'] * CYCLE_SECONDS <= OPENING_SECONDS
                          and alert['item'] in names and alert['item'] not in NOT_IN_OPENING]
    except OSError:
        pass
    return built


def opening_text(opening):
    """The control's build order in one line, runs of the same item joined, and its first Starport delivery."""
    runs = []
    for seconds, name in sorted(opening.get('built') or ()):
        if runs and runs[-1][0] == name:
            runs[-1][1].append(seconds)
        else:
            runs.append((name, [seconds]))
    if not runs:
        return ''
    text = ' Its opening, with observed completion times, was ' + '; '.join(
        (f'{name} ' + ', '.join(map(clock, times)) if len(times) < 5 else
         f'{len(times)} {name} {clock(times[0])} to {clock(times[-1])}') for name, times in runs[:OPENING_ROWS]) + '.'
    port, fleet = opening.get('starport'), opening.get('harvesters') or []
    delivery = next(((before, after) for before, after in zip(fleet, fleet[1:])
                     if port and after[0] >= port + 30 and after[1] - before[1] > 1), None)
    if delivery:
        text += (f' After the Starport opened, its Harvester count rose from {delivery[0][1]} to {delivery[1][1]} at '
                 f'{clock(delivery[1][0])}, consistent with a shipment.')
    return text


STATE_SECONDS = re.compile(r'"schema":1,"seconds":(-?[0-9.eE+]+)')


def wave_launches(attempt_dir, house):
    """Game seconds of every ground wave the house launched, from QuantBot's decision log."""
    seconds = []
    for path in sorted((Path(attempt_dir) / 'game' / 'profile' / 'ai-decisions').glob('*/events.jsonl')):
        with path.open(encoding='utf-8') as stream:
            for line in stream:
                if '"ground_hunt"' in line:
                    row = json.loads(line)
                    if row.get('event') == 'ground_hunt' and row.get('house') == house:
                        seconds.append(row['cycle'] * CYCLE_SECONDS)
    return sorted(seconds)


def benchmark_series(control_dir):
    """Per-minute series of the native control game, cached beside its trace."""
    control_dir = Path(control_dir)
    cache = control_dir / 'benchmark-series.json'
    try:
        series = json.loads(cache.read_text(encoding='utf-8'))
        if series.get('version') == SERIES_VERSION and (
                'opening' in series and all('carryalls' in point for point in series['points'])
                or not (control_dir / 'turns.jsonl.gz').exists()):
            return series  # a series published without its trace keeps what it has
    except (OSError, ValueError):
        pass
    points, last = [], None
    opening = dict(built=[], levels={}, harvesters=[], names={})
    with gzip.open(control_dir / 'turns.jsonl.gz', 'rt', encoding='utf-8') as stream:
        for line in stream:
            tail = line[-200:]
            if '"kind":"state"' not in tail:
                if '"kind":"end"' in tail:
                    last = line
                continue
            last = line
            match = STATE_SECONDS.search(line)
            if match and OPENING_SECONDS < float(match.group(1)) < len(points) * 60:
                continue
            record = json.loads(line)
            if record.get('kind') != 'state':
                continue
            if record['data']['seconds'] <= OPENING_SECONDS:
                note_opening(opening, record['data'])
            if record['data']['seconds'] < len(points) * 60:
                continue
            minute_points(points, series_point(record['data']))
    built = finished_buildings(control_dir, opening['names'])
    opening = dict(built=opening['built'] + [[seconds, name] for seconds, _, name in built],
                   harvesters=opening['harvesters'],
                   starport=next((seconds if item == STARPORT else None for seconds, item, _ in built
                                  if item in (STARPORT, HEAVY_FACTORY)), None))  # None when a Heavy Factory came first
    score = json.loads((control_dir / 'score.json').read_text(encoding='utf-8'))
    final = json.loads(last) if last else {}
    data = (final.get('data') or {}) if final.get('kind') in ('state', 'end') else {}
    management = data.get('management') or {}
    waves = management.get('waves')
    launches = (sorted(row['seconds'] for row in waves if 'seconds' in row)
                if waves is not None else wave_launches(control_dir, score.get('house')))
    for point in points:
        point['waves'] = bisect.bisect_right(launches, point['seconds'])
    kills = management.get('combat_types') or {}
    units = sorted(({'name': row['name'], 'built': row['built'], 'kills': (kills.get(item) or {}).get('kills', 0)}
                    for item, row in ((data.get('unit_stats') or {}).get('types') or {}).items() if row.get('built')),
                   key=lambda row: (-row['built'], row['name']))
    series = dict(version=SERIES_VERSION, control=str(control_dir), outcome=score.get('outcome'),
                  seconds=score.get('seconds'), launches=[round(value, 1) for value in launches], points=points,
                  waves=management.get('waves'), raids=management.get('raids'), army=management.get('army_record'),
                  units=units, opening=opening)
    temporary = cache.with_name(f'{cache.name}.{os.getpid()}.tmp')
    temporary.write_text(json.dumps(series, separators=(',', ':')), encoding='utf-8')
    os.replace(temporary, cache)
    return series


COMPARED = (('refineries', 'refineries'), ('harvesters', 'harvesters'), ('income', 'mean income/min'),
            ('army_value', 'army value'), ('buildings', 'buildings'), ('construction_yards', 'Construction Yards'),
            ('factories', 'factories'), ('turrets', 'turrets'), ('repair_yards', 'Repair Yards'),
            ('enemy_buildings', 'enemy buildings'), ('enemy_army_value', 'enemy army value'))
COMPARED_V2 = (('refineries', 'refineries'), ('harvesters', 'harvesters'), ('income', 'mean income/min'),
               ('credits', 'credits banked'), ('army_value', 'army value'), ('army_value_built', 'army built'),
               ('army_value_lost', 'army lost'), ('army_killed_value', 'enemy value destroyed'),
               ('waves', 'waves launched'), ('construction_yards', 'Construction Yards'),
               ('heavy_factories', 'Heavy Factories'), ('heavy_factories_l3', 'Heavy Factories at upgrade 3'),
               ('windtraps', 'Windtraps'), ('factories', 'factories'), ('turrets', 'turrets'),
               ('repair_yards', 'Repair Yards'), ('carryalls', 'Carryalls'), ('enemy_harvesters', 'enemy harvesters'),
               ('enemy_refineries', 'enemy refineries'), ('enemy_turrets', 'enemy turrets'),
               ('enemy_army_value', 'enemy army value'))


class Benchmark:
    def __init__(self, series, revision=1):
        self.series, self.points = series, series['points']
        self.revision = revision  # a series published before Carryalls were counted has no such column
        self.compared = [row for row in (COMPARED_V2 if revision > 1 else COMPARED)
                         if row[0] != 'carryalls' or any('carryalls' in point for point in self.points)]

    @classmethod
    def load(cls, control_dir, revision=1):
        return cls(benchmark_series(control_dir), revision)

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
        pairs = '; '.join(f'{label} {number(point.get(key))} (you {number(own.get(key))})' for key, label in self.compared)
        return (f"Benchmark: native QuantBot building in this seat ({self.outcome()}) at {clock(point['seconds'])}: {pairs}.")

    def facts(self, prices=None):
        """How the native game went, from its own series: waves, army traded, the army it built and the enemy
        economy. prices (unit name to the seat's price) turns its units built into shares of army value."""
        launches, first, last = self.series.get('launches') or [], self.points[0], self.points[-1]
        if launches:
            text = (f'Its first ground wave left at {clock(launches[0])}; it launched {len(launches)} in all ('
                    + ', '.join(f'{sum(value <= minute * 60 for value in launches)} by {minute}:00' for minute in (10, 15, 20))
                    + ').')
        else:
            text = 'It launched no ground wave.'
        text += opening_text(self.series.get('opening') or {})
        built, lost = last.get('army_value_built') or 0, last.get('army_value_lost') or 0
        if built:
            text += (f" By {clock(last['seconds'])} it had built {number(built)} credits of army and lost {number(lost)} "
                     f'({lost / built:.0%}).')
        if last.get('army_killed_value') is not None:
            text += (f" Its combat units killed {number(last['army_kills'])} units and "
                     f"{number(last['army_buildings_killed'])} buildings worth {number(last['army_killed_value'])} and "
                     f"lost {number(last['army_lost'])} worth {number(last['army_lost_value'])} (K/D "
                     f"{kd_ratio(last['army_kills'], last['army_lost'])} by units, "
                     f"{kd_ratio(last['army_killed_value'], last['army_lost_value'])} by value).")
        units = self.series.get('units')
        if units:
            text += (' It built ' + ', '.join(f"{number(row['built'])} {row['name']}" + (
                f" ({number(row['kills'])} kills)" if row['kills'] else '') for row in units) + '.')
            values = {row['name']: row['built'] * prices[row['name']] for row in units if (prices or {}).get(row['name'])}
            total = sum(values.values())
            if total:
                text += (' Its combat units by value: ' + ', '.join(
                    f'{name} {value / total:.0%}' for name, value in sorted(values.items(), key=lambda pair: -pair[1])) + '.')
        peak = max(self.points, key=lambda point: point.get('enemy_harvesters') or 0)
        return text + (f" Enemy harvesters went from {number(first.get('enemy_harvesters'))} at the start to "
                       f"{number(peak.get('enemy_harvesters'))} at {clock(peak['seconds'])} and "
                       f"{number(last.get('enemy_harvesters'))} at {clock(last['seconds'])}; enemy refineries from "
                       f"{number(first.get('enemy_refineries'))} to {number(last.get('enemy_refineries'))}; enemy turrets "
                       f"from {number(first.get('enemy_turrets'))} to {number(last.get('enemy_turrets'))}.")

    def page(self, prices=None):
        intro = (f'QuantBot played this seat in this same game, making its own build decisions, and {self.outcome()}. '
                 'It is one measured game, not an optimal target.')
        lines = ['## Benchmark: the native control game', '']
        if self.revision > 1:
            lines += [intro + ' ' + self.facts(prices), '', 'Values at the first observation at or after each minute:', '']
        else:
            lines += [intro + ' Values at the first observation at or after each minute:', '']
        lines += ['| Minute | ' + ' | '.join(label for _, label in self.compared) + ' |',
                  '|---|' + '---|' * len(self.compared)]
        for minute in BENCHMARK_MINUTES:
            if minute < len(self.points):
                point = self.points[minute]
                lines.append(f'| {minute} | ' + ' | '.join(number(point.get(key)) for key, _ in self.compared) + ' |')
        return '\n'.join(lines)

    def comparison(self, own_points):
        rows = [dict(minute=minute, control=self.points[minute] if minute < len(self.points) else None, agent=point)
                for minute, point in enumerate(own_points)]
        return dict(control=dict(path=self.series.get('control'), outcome=self.series.get('outcome'),
                                 seconds=self.series.get('seconds')), minutes=rows)


def draw_standings(state, catalog):
    """Rank a no-fog solo house and all its rivals at surviving asset list prices."""
    houses = [h for h in catalog['houses'] if h['id'] < 6]
    seat = next(h for h in houses if h['seat'])
    if state.get('fog') or any(h['team'] == seat['team'] and not h['seat'] for h in houses):
        return None  # The visible enemy lists omit allies and unseen assets.
    rows = {h['name']: dict(house=h['name'], buildings=0, units=0, unit_count=0) for h in houses}
    items = {i['id']: i for i in catalog['items']}
    own = seat['name']
    def add(name, item, count=1):
        if name not in rows or item in (30, 38, 50, 51):
            return  # Delivery frigates, wild sandworms and ambient aircraft.
        data = items[item]
        price = data['houses'][name]['price']
        if data['structure']:
            rows[name]['buildings'] += count * price
        else:
            rows[name]['units'] += count * price
            rows[name]['unit_count'] += count
    for key in ('buildings', 'enemy_buildings', 'harvesters', 'enemy_units'):
        for obj in state.get(key, ()):
            if obj['hp'] > 0:
                add(obj['house'] if key.startswith('enemy_') else own, obj['item'])
    # The army summary includes MCVs, but lists harvesters separately.
    for item, group in state['army'].items():
        add(own, int(item), group['count'])
    for row in rows.values():
        row['total'] = row['buildings'] + row['units']
    ordered = sorted(rows.values(), key=lambda row: (-row['total'], row['house']))
    for row in ordered:
        row['rank'] = 1 + sum(r['total'] > row['total'] for r in ordered)
    def difference(key):
        other = max((r for r in ordered if r['house'] != own), key=lambda r: r[key], default=None)
        if not other:
            return None
        delta = rows[own][key] - other[key]
        return dict(vs=other['house'], difference=delta, percent=100*delta/other[key] if other[key] else None)
    return dict(houses=ordered, player=own, rank=rows[own]['rank'], value_gap=difference('total'),
                unit_count_gap=difference('unit_count'))


def draw_text(result):
    lines = ['## Draw standings', '', 'Surviving buildings and units at current house list prices. '
             'Cash, unfinished work and delivery ships are excluded.', '',
             '| Rank | House | Buildings | Units | Total credits | Unit count |',
             '|---:|---|---:|---:|---:|---:|']
    lines.extend('| {rank} | {house} | {buildings:,} | {units:,} | {total:,} | {unit_count} |'.format(**r)
                 for r in result['houses'])
    for label, key in [('asset value', 'value_gap'), ('unit count', 'unit_count_gap')]:
        gap = result[key]
        if gap:
            pct = f" ({gap['percent']:+.1f}%)" if gap['percent'] is not None else ' (rival has zero)'
            lines.append(f"\n{result['player']} {label} vs {gap['vs']} {gap['difference']:+,}{pct}.")
    return '\n'.join(lines)


def rules_page(catalog):
    lines = ['## Rules of this game (engine options)', '']
    for key, value in sorted((catalog.get('rules') or {}).items()):
        meaning = RULES.get(key, 'engine option')
        lines.append(f'- {key} = {json.dumps(value)} ' + (f'(when true: {meaning})' if isinstance(value, bool) else f'({meaning})'))
    return '\n'.join(lines)


# QuantBot's own ceilings in custom games by map size: army value, then harvesters (config/QuantBot Config.ini.default,
# EasiestPolicy.h, QuantBot::configuredCustomHarvesterLimit). Maps of 64 x 64 and smaller have no harvester ceiling.
QUANTBOT_ARMY = dict(easiest=(1800, 4800, 9000, 15000), easy=(3000, 8000, 15000, 25000), medium=(5000, 12000, 25000, 40000),
                     hard=(8000, 20000, 50000, 70000), brutal=(20000, 40000, 80000, 100000), defend=(4000, 10000, 25000, 30000))
QUANTBOT_FLEET = dict(easiest=(0, 0, 4, 8), easy=(0, 0, 8, 15), medium=(0, 0, 15, 25), hard=(0, 0, 40, 40), brutal=(0, 0, 100, 50),
                      defend=(0, 0, 15, 20))


def quantbot_defaults(catalog):
    """What each enemy QuantBot builds up to on this map size, kept apart from the game's own rules."""
    width, height = catalog['map']
    size = next((i for i, tiles in enumerate((1024, 4096, 16384)) if width * height <= tiles), 3)
    lines = ['The table shows game rules. QuantBot also limits itself. These default targets depend on map '
             'size. Check INTELLIGENCE for observed forces each turn.']
    for house, bot in quantbot_enemies(catalog):
        level = bot.removeprefix('QuantBot').strip()
        if level not in QUANTBOT_ARMY:
            continue
        fleet = QUANTBOT_FLEET[level][size]
        text = f"- {house['name']} ({level}): builds up to an army worth about {number(QUANTBOT_ARMY[level][size])}, "
        text += (f'and up to {fleet} harvesters' if fleet else
                 'and has no harvester ceiling on a map this small, so it can race you for the remaining spice')
        if level == 'easiest':
            text += '. Its first automatic ground wave normally waits until 10:00'
        lines.append(text + '.')
    return lines if len(lines) > 1 else ['The table shows game rules. The enemy may choose a smaller fleet.']


def initial_page(catalog, state, deadline):
    houses = catalog['houses']
    home = next((house.get('base') for house in houses if house['seat']), None)
    width, height = catalog['map']
    teams = defaultdict(list)
    for house in houses:
        teams[house['team']].append(house['name'] + (' (you)' if house['seat'] else ''))
    lines = ['## Initial conditions', '',
             f'Map {width} x {height} tiles; [x,y] counts from the top-left corner and y grows southward. '
             f'Time limit {clock(deadline)}: reaching it with any enemy house alive is a draw.'
             + (' You lose as soon as your last building other than walls and parks is destroyed, even with units left.'
                if state.get('match', {}).get('loss_on_last_building') else '')
             + (" Your Construction Yards' Concrete first switch is on: each building you plan gets the slabs it lacks "
                'planned and paid ahead of it, and is placed at full health.'
                if state.get('match', {}).get('concrete_first') else ''),
             'Teams: ' + '; '.join(f'team {team}: {", ".join(names)}' for team, names in sorted(teams.items())) + '.', '',
             '| House | Team | Controller | Credits at start | Tech | Game unit limit | Game harvester limit | Base | Construction Yards | Buildings | Units |',
             '|---|---|---|---|---|---|---|---|---|---|---|']
    for house in houses:
        base = 'yours' if house['seat'] else where(house.get('base'), home)
        yards = ', '.join(f'[{x},{y}]' for x, y in house.get('construction_yards') or ()) or 'none'
        lines.append(f"| {house['name']} | {house['team']} | {', '.join(house.get('controllers') or ()) or 'none'} | "
                     f"{number(house.get('starting_credits'))} | {house.get('tech_level')} | {no_limit(house.get('max_units'))} | "
                     f"{no_limit(house.get('max_harvesters'))} | {base} | {yards} | {counts_text(house.get('structures') or {})} | "
                     f"{counts_text(house.get('units') or {})} |")
    if quantbot_enemies(catalog):
        lines += quantbot_defaults(catalog)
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


ROLES = {  # item id: what it is for; the generated lines add what builds it, what it builds and what it unlocks
    1: 'Trains light infantry.',
    2: 'Places every building, slab, wall and turret, one at a time: each yard is one building lane. '
       'More yards come only from deploying MCVs; without a yard you build nothing.',
    3: 'Gun turret: cheap base defence against ground units. It cannot hit aircraft.',
    4: 'Builds Harvesters, MCVs and tanks.',
    5: 'Builds aircraft.',
    6: 'Research centre: the prerequisite for the advanced units in its Needed for list.',
    7: 'Builds fast light vehicles for scouting, raids and hunting infantry.',
    8: 'House superweapon that recharges and that QuantBot fires: the Death Hand missile (Harkonnen, '
       'Sardaukar), Fremen warriors (Atreides, Fremen), a Saboteur (Ordos, Mercenary) or light vehicles (others).',
    9: 'Radar: the prerequisite for most military buildings.',
    10: 'Turns the spice Harvesters bring into credits and stores it; each comes with a free Harvester. '
        'Your main income.',
    11: 'Repairs vehicles: QuantBot sends damaged ones there. At tech level 5 and above QuantBot keeps the army '
        'home until you own one.',
    12: 'Rocket turret: long-range base defence against ground units and aircraft.',
    13: 'Extra spice storage and nothing else: build one only when storage fills.',
    14: '1x1 foundation slab. Where concrete is required, a building placed off concrete starts damaged.',
    15: '2x2 foundation slab: the same credits per tile as Concrete in a quarter of the yard time.',
    16: "Orders units from CHOAM at changing prices, delivered by Frigate. In a city it also lifts the "
        "Industrial demand cap, and a city game may offer it only once your city has enough people.",
    17: 'Blocks ground units; it has no weapon.',
    18: 'Produces power (a negative Power value in the tech tree). Power never changes build speed. A shortage '
        'drains city zones, silences Rocket Turrets where they need power, and wears every building down (see '
        'Production speed); a Windtrap adds no speed.',
    19: 'Trains Troopers, rocket infantry.',
    20: 'City zone: grows population that pays tax. It needs power and the jobs of Commercial and Industrial '
        'zones, and grows slowly or not at all near polluting buildings.',
    21: 'City zone: jobs and tax. It grows slowly or not at all near polluting buildings.',
    22: 'City zone: jobs and tax. It pollutes the ground within five tiles.',
    23: 'Road tile. Every building placed gets a ring of road, so you rarely need it.',
    24: 'Carries power to city zones.',
    25: 'Large power plant for a big city.',
    26: 'Police coverage, which keeps crime down in the zones around it.',
    27: 'Unarmed aircraft that airlifts your Harvesters to spice and back and vehicles to repair.',
    28: 'The heaviest and slowest tank.',
    29: 'Fires gas that turns the enemy units it hits to your side for a time.',
    30: "CHOAM's ship that delivers Starport orders.",
    31: 'Gathers spice from the sand and unloads it at a Refinery: your income. Sandworms eat it on sand and '
        'raiders hunt it.',
    32: 'One light infantryman: cheap, weak against vehicles.',
    33: 'Rocket artillery: long range and heavy damage, weak armour and poor up close. It hits aircraft. '
        'Keep it behind tanks.',
    34: 'Deploys into a new Construction Yard (another building lane) once can_deploy is true.',
    35: 'Armed aircraft for fast strikes on units and bases. Only Rocket Turrets, Launchers and Troopers hit it.',
    36: 'Light vehicle, tougher and harder-hitting than a Trike; good against infantry.',
    37: 'Infantry that destroys the building it reaches.',
    38: 'Neutral: swallows ground units on sand and spice, never on rock.',
    39: 'Heavy tank: more armour and range than the Tank.',
    40: 'Sonic wave that hurts every unit along its path, your own included.',
    41: 'Main battle tank: the backbone of a ground army.',
    42: 'Fast, lightly armed scout and raider.',
    43: 'Faster, lighter Trike.',
    44: 'One rocket infantryman: good against vehicles, and it hits aircraft.',
    46: 'A squad of three Soldiers from one order.',
    47: 'A squad of three Troopers from one order: good against vehicles, and they hit aircraft.',
    48: 'Civic building: Residential demand stays capped until you own one.',
    49: 'Civic building: Commercial demand stays capped until you own one.',
    50: 'City air traffic from an Airport; harmless.',
    51: 'City air traffic from an Airport; harmless.',
    52: 'Trike armed with rockets.',
    53: 'Tank firing fire missiles.',
    54: 'Stronger Launcher.',
    55: 'Stronger Siege Tank.',
    56: 'Larger Windtrap.',
    57: 'Refinery that also trains Troopers.',
    58: 'Larger Windtrap.',
    61: 'Larger Windtrap.',
    62: 'Small power, defence and radar post.',
    76: 'Larger Refinery.',
    88: "Researches your house's next tech level.",
    89: '1x1 park: raises the land value around it, so zones grow.',
}
CITY_ONLY = {20, 21, 22, 23, 24, 25, 26, 48, 49, 89}  # DuneCity::isCityOnlyStructure
RESEARCH_LAB = 88
UPGRADE_TICKS = 600  # BuilderBase::update: an upgrade is paid in 30 * 100 / 5 equal per-cycle shares


def offer_block(item, rules):
    """Why the game leaves an item a house owns data for out of every producer's options, or None
    (BuilderBase::updateBuildList)."""
    if item['id'] in CITY_ONLY and not rules.get('city_effects'):
        return 'city effects are off in this game'
    if item['id'] in (SLAB1, SLAB4) and not rules.get('concrete_required'):
        return 'concrete is not required in this game, so yards never offer it'
    if item['id'] == RESEARCH_LAB and not rules.get('research_lab'):
        return 'the Research Lab rule is off in this game'
    return None


def _seat_tree(catalog):
    """The seat's rows by item id, the reason each unreachable item is out of reach, and the reachable
    products of each producer (item, row). An item is reachable when its producer and every building in
    its Requires are; the Construction Yard comes from the start or an MCV."""
    house = catalog['seat_house']
    tech = next(h for h in catalog['houses'] if h['seat'])['tech_level']
    rules = catalog.get('rules') or {}
    rows = {item['id']: (item, item['houses'][house]) for item in catalog['items'] if house in item['houses']}
    blocked = {}
    for ident, (item, row) in rows.items():
        reason = offer_block(item, rules) or (f"needs tech level {row['tech_level']}" if row['tech_level'] > tech else None)
        if reason is None and not row.get('builder') and ident != CONSTRUCTION_YARD:
            reason = 'no producer builds it'
        if reason:
            blocked[item['name']] = reason
    names = {item['name'] for item, _ in rows.values()}
    changed = True
    while changed:  # a producer or prerequisite out of reach puts what depends on it out of reach
        changed = False
        for item, row in rows.values():
            if item['name'] in blocked:
                continue
            missing = [name for name in [row.get('builder')] + row['requires'] if name and (name in blocked or name not in names)]
            if missing:
                blocked[item['name']] = f'needs {missing[0]}, which is out of your reach'
                changed = True
    built = defaultdict(list)
    for item, row in rows.values():
        if row.get('builder') and item['name'] not in blocked:
            built[row['builder']].append((item, row))
    return rows, blocked, built, tech, rules


def roles_page(catalog):
    """What every building and unit is for. The role texts ship with the game; producers, unlocks and the
    reasons an item is out of reach come from this game's catalog and rules."""
    rows, blocked, built, tech, rules = _seat_tree(catalog)
    needed = defaultdict(set)
    for products in built.values():
        for item, row in products:
            for name in row['requires']:
                needed[name].add(item['name'])
    lines = ['## What each building and unit does', '',
             'Production speed: a producer builds at its health share (builders[].build_speed), so a damaged '
             'factory or yard builds slower until repaired. Power has no effect on speed. A power shortage instead '
             'costs every building 1 health per 15 seconds until it is down to half its health, or to the share of '
             'the power you need that you make if that is more, and that damage is what slows your producers. '
             'Repair restores the speed.', '',
             'Items you can own in this game, with what they are for. "Built at": its producer and the producer '
             'level it needs (see Upgrades). "Builds": what it produces, by level. "Needed for": items that list '
             'it in Requires.', '']
    out_of_reach = []
    for item, row in sorted(rows.values(), key=lambda e: (not e[0].get('structure'), e[1]['tech_level'], e[0]['id'])):
        name, role = item['name'], ROLES.get(item['id'], '')
        head = f'- {name} (item {item["id"]}): {role + " " if role else ""}'
        if name in blocked:
            out_of_reach.append(f'{head}Out of reach: {blocked[name]}.')
            continue
        facts = []
        if row.get('builder'):
            level = row['upgrade_level']
            facts.append(f"Built at: {row['builder']}" + (f' level {level}' if level else ''))
        if built.get(name):
            by_level = defaultdict(list)
            for product, product_row in sorted(built[name], key=lambda e: (e[1]['upgrade_level'], e[1]['price'], e[0]['id'])):
                by_level[product_row['upgrade_level']].append(product['name'])
            facts.append('Builds: ' + '; '.join((f'level {level}: ' if level else '') + ', '.join(products)
                                                for level, products in sorted(by_level.items())))
        if needed.get(name):
            facts.append('Needed for: ' + ', '.join(sorted(needed[name])))
        if row.get('capacity') and item['id'] in REFINERIES | {13}:
            facts.append(f"Stores {number(row['capacity'])} spice")
        if item.get('air'):
            facts.append('Aircraft')
        lines.append(head + '. '.join(facts) + '.')
    if out_of_reach:
        lines += ['', 'In the game data but out of your reach in this game:', ''] + out_of_reach
    return '\n'.join(lines)


def upgrades_page(catalog):
    """Each producer's upgrade levels in this game, what each unlocks, and how an upgrade works
    (BuilderBase::getMaxUpgradeLevel, getUpgradeCost and update)."""
    rows, blocked, built, tech, rules = _seat_tree(catalog)
    by_name = {item['name']: (item, row) for item, row in rows.values()}
    lines = ['## Upgrades', '',
             'Each producer building has its own upgrade level, starting at 0; a new building starts at 0 again. '
             '{"op":"upgrade","builder":ID} buys its next level while can_upgrade is true (STATE shows upgrade, '
             'upgrade_cost, can_upgrade, upgrading and upgrade_progress_credits). A level costs half the '
             f'producer\'s price, paid in equal parts over {UPGRADE_TICKS * CYCLE_SECONDS:.0f} game seconds while you '
             'have the credits. The producer builds nothing while it upgrades. Levels are bought in order: '
             'reaching level 3 means buying 1, 2 and 3.', '']
    for producer in sorted(built, key=lambda name: by_name[name][0]['id'] if name in by_name else 0):
        # The engine's top level counts every item enabled here at the seat's tech, buildable or not.
        products = [(item, row) for item, row in rows.values() if row.get('builder') == producer
                    and row['tech_level'] <= tech and not (item['id'] in CITY_ONLY and not rules.get('city_effects'))]
        top = max((row['upgrade_level'] for _, row in products), default=0)
        if top <= 0:
            continue
        unlocks = []
        for level in range(1, top + 1):
            here = [item['name'] for item, row in products if row['upgrade_level'] == level]
            reachable = [name for name in here if name not in blocked]
            text = ', '.join(reachable) or 'nothing you can build'
            text += ''.join(f' ({name}: {blocked[name]})' for name in here if name in blocked)
            unlocks.append(f'level {level}: {text}')
        price = by_name[producer][1]['price'] if producer in by_name else 0
        cost = f' ({number(price // 2)} credits a level)' if price else ''
        lines.append(f'- {producer}{cost}: ' + '; '.join(unlocks) + '.')
    return '\n'.join(lines)


def city_note(catalog):
    """The instructions' city and concrete advice, corrected for the rules of this game."""
    rules = catalog.get('rules') or {}
    notes = []
    if not rules.get('city_effects'):
        notes.append('City effects are off in this game: there are no zones, Police Station, Stadium, Airport, '
                     'Park or city tax. Ignore the advice about the city and spend on Refineries, Harvesters, '
                     'producers and the army.')
    if not rules.get('concrete_required'):
        notes.append('Concrete is not required in this game: buildings need no slabs, and Construction Yard '
                     'level 1 matters only as the step to level 2.')
    return ' '.join(notes)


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


def no_market(custom_map):
    """True when a map file gives the Starport no stock: without entries under [CHOAM] no house can import anything."""
    try:
        lines = Path(custom_map).read_text(encoding='latin-1').splitlines()
    except (OSError, TypeError):
        return False
    section = ''
    for line in map(str.strip, lines):
        if line.startswith('['):
            section = line.partition(']')[0].strip().lower() + ']'
        elif section == '[choam]' and '=' in line and not line.startswith((';', '#')):
            return False
    return True


def no_market_page(catalog):
    house = catalog['seat_house']
    port = next((item['name'] for item in catalog['items'] if item['id'] == STARPORT), 'Starport')
    unlocks = [item['name'] for item in catalog['items'] if port in (item['houses'].get(house) or {}).get('requires', ())]
    return ('The Starport sells nothing in this game: the map gives no house any CHOAM stock, so neither you nor an enemy '
            'can import units. ' + (f"Yours only unlocks {', '.join(unlocks)}." if unlocks else 'You have no use for one.'))


def build_brief(catalog, state, *, deadline, benchmark=None, revision=1, manual=MANUAL):
    pages = [manual_text(revision, manual, catalog, benchmark).rstrip(), PAGES_TITLE,
             rules_page(catalog), initial_page(catalog, state, deadline), tech_page(catalog, catalog['seat_house']),
             enemy_page(catalog), terrain_page(catalog)]
    if revision > 1:
        house = catalog['seat_house']
        repair = next((i for i in catalog['items'] if i['id'] == REPAIR_YARD), None)
        products = [i['houses'][house] for i in catalog['items'] if not i['structure'] and house in i['houses']]
        if repair and house in repair['houses'] and products and not any(
                repair['name'] in p.get('requires', ()) or p.get('builder') == repair['name'] for p in products):
            pages.insert(1, f"A Repair Yard ({repair['houses'][house]['price']} credits) repairs vehicles and can clear "
                         "QuantBot's own attack gate. It unlocks no units here. You can order an attack without one.")
    if catalog.get('no_market'):
        pages[0] = re.sub(r'(?ms)^\*\*Starport \(CHOAM\)\.\*\*.*?(?=^\*\*|\Z)', '', pages[0])
        pages[0] = re.sub(r'(?m)^- (?:When starting credits are limited,|Starport: CHOAM imports\.).*\n?', '', pages[0])
        pages.insert(0, no_market_page(catalog))
    if benchmark is not None:
        house = catalog['seat_house']
        pages.append(benchmark.page({item['name']: item['houses'][house]['price'] for item in catalog['items']
                                     if combat_item(item) and (item['houses'].get(house) or {}).get('price')}))
    return '\n\n'.join(pages) + '\n'


def hosted_brief(catalog):
    """A hosted seat's pages, generated from its game: the rules, what every building and unit is for, each
    producer's upgrade levels, the seat's tech tree and the enemy's weapons. Bases, holdings and terrain stay
    out: a player's game may hide them under fog of war."""
    seat = next(house for house in catalog['houses'] if house['seat'])
    intro = (f"You play {catalog['seat_house']} at tech level {seat['tech_level']}: items of a higher Tech never "
             'appear. ' + city_note(catalog)).rstrip()
    return '\n\n'.join((PAGES_TITLE, intro, rules_page(catalog), roles_page(catalog),
                        upgrades_page(catalog), tech_page(catalog, catalog['seat_house']), enemy_page(catalog))) + '\n'


def armed_aircraft(catalog):
    """enemy_army keys of the aircraft that carry a weapon: a hosted turn that sees one opens with
    ENEMY AIRCRAFT IN SIGHT."""
    return frozenset(str(item['id']) for item in catalog['items']
                     if item.get('air') and any(row.get('damage') for row in item['houses'].values()))


class HostedEconomy:
    """A hosted turn's ECONOMY CHECK, computed from the snapshot the turn answers: the seat's economy
    beside the enemy's in sight, what a Harvester and a zone repay, the zones a yard can place before
    the next orders land and the yards the enemy runs, power, the concrete a yard lays a tile at a time
    until it is upgraded, storage, yards held by a building they cannot place, waiting credits, the
    Heavy Factories an income above the factories' spending would
    keep building, producers beside what QuantBot's own rules would run, and the producers whose work
    runs out before the seat's next orders land."""

    def __init__(self, catalog):
        house = catalog['seat_house']
        rows = {item['id']: item['houses'][house] for item in catalog['items'] if house in item['houses']}
        self.harvester_price = (rows.get(HARVESTER) or {}).get('price')
        self.build_seconds = {item: row['build_seconds'] for item, row in rows.items() if row.get('build_seconds')}
        self.power = {item: row['power'] for item, row in rows.items() if row.get('power')}  # negative: made
        self.capacity = {item: row['capacity'] for item, row in rows.items() if row.get('capacity')}
        self.mcv_level = (rows.get(MCV) or {}).get('upgrade_level')
        self.turret = rows.get(ROCKET_TURRET)
        self.slabs = (rows.get(SLAB1), rows.get(SLAB4)) if (catalog.get('rules') or {}).get('concrete_required') else ()
        self.names = {item['id']: item['name'] for item in catalog['items']}
        self.ids = {name: item for item, name in self.names.items()}
        self.heavy_units = [row for item, row in rows.items() if row.get('builder') == self.names.get(HEAVY_FACTORY)
                            and item not in NONCOMBAT and row.get('price') and row.get('build_seconds')]
        self.delivered = deque()  # (seconds, spice delivered plus tax) over about TREND_SECONDS
        self.lost = 0  # storage_lost at the previous check

    def income(self, state):
        """Credits delivered per minute over about the last three minutes."""
        economy, seconds = state['economy'], state['seconds']
        delivered = (economy.get('spice_delivered') or 0) + (economy.get('tax_received') or 0)
        self.delivered.append((seconds, delivered))
        while len(self.delivered) > 2 and self.delivered[1][0] <= seconds - TREND_SECONDS:
            self.delivered.popleft()
        then, before = self.delivered[0]
        if seconds - then >= 30:
            return (delivered - before) * 60 / (seconds - then)
        return economy.get('mean_income_per_minute') or 0

    def power_line(self, own, builders, made, needed):
        """Power beside the spare QuantBot keeps (QuantBotBuildPolicy::cityPowerReserve: a quarter of the
        need, or its largest generator's output up to half the need), counting the queued buildings."""
        queued = sum(self.power.get(entry['item'], 0) for builder in builders for entry in builder.get('queue') or ())
        spare = made - needed - queued
        largest = max((-power for item, power in self.power.items() if power < 0 and own[item]), default=0)
        reserve = max(-(-needed // 4), min(largest, needed // 2))
        text = f'- Power {made} made, {needed} needed'
        if made < needed:
            text += f': SHORT by {needed - made}, so every zone is losing population'
        text += f"; {spare} spare{' once your queued buildings stand' if queued else ''}"
        if spare >= reserve:
            return text + f' (QuantBot keeps {reserve}).'
        gap = reserve - spare
        text += f'. QuantBot keeps {reserve} spare because zones draw more as they grow: add {gap} power before other buildings'
        offers = sorted({o['item']: o['cost'] for builder in builders for o in builder.get('options') or ()
                         if self.power.get(o['item'], 0) < 0}.items(), key=lambda offer: -self.power[offer[0]])
        if offers:
            text += ', with ' + ' or '.join(
                f"{self.names[item]} (item {item}) x{-(-gap // -self.power[item])}, {number(cost)} credits and "
                f"{-self.power[item]:,} power each" for item, cost in offers)
        return text + '.'

    def concrete_line(self, state, builders):
        """Concrete while no Construction Yard lays 2x2 slabs. The yard plans the foundation under every
        building it is ordered to place (ConstructionYard foundationOrders) with Slab4 once it may build one,
        so the upgrade that unlocks Slab4 cuts the yard time every later building's concrete takes. QuantBot
        buys that upgrade first (QuantBotBuildProducers: a yard upgrade that unlocks Slab4 under
        concrete_required)."""
        slab, slab4 = self.slabs or (None, None)
        yards = [builder for builder in builders if builder['item'] == CONSTRUCTION_YARD]
        if not (slab and slab4 and yards) or (state.get('tech_level') or 0) < slab4['tech_level'] \
                or any((yard.get('upgrade') or 0) >= slab4['upgrade_level'] for yard in yards):
            return []
        yard = max(yards, key=lambda builder: builder.get('upgrade') or 0)
        seconds = slab['build_seconds'] / (yard.get('build_speed') or 1)
        text = (f"- Concrete: {yard['name']} #{yard['id']} lays the concrete under each building you plan one tile at a "
                f"time, {seconds:.0f} s and {number(slab['price'])} credits a tile")
        queued = sum(entry['item'] == SLAB1 for builder in yards for entry in builder.get('queue') or ())
        if queued:
            text += f'; the {queued} tiles queued now hold it {queued * seconds:.0f} s'
        text += (f". At level {slab4['upgrade_level']} it lays 2x2 slabs (Slab4, item {SLAB4}), "
                 f"{slab4['build_seconds'] / (yard.get('build_speed') or 1):.0f} s and {number(slab4['price'])} credits "
                 f"for four tiles: {slab4['build_seconds'] / (4 * slab['build_seconds']):.0%} of the yard time, so QuantBot "
                 'buys that level first')
        if yard.get('upgrading'):
            text += f"; {yard['name']} #{yard['id']} is upgrading now"
        elif yard.get('upgrade_cost'):
            text += f"; upgrade {yard['name']} #{yard['id']} for {number(yard['upgrade_cost'])}"
        return [text + '.']

    def turret_line(self, own, builders):
        """Rocket Turrets until two stand or are queued: in test games QuantBot Hard and Brutal upgraded a
        Construction Yard twice by 3 minutes and built two by 5, before their first attacks."""
        row = self.turret
        turrets = own[ROCKET_TURRET] + sum(entry['item'] == ROCKET_TURRET for builder in builders
                                           for entry in builder.get('queue') or ())
        yards = [builder for builder in builders if builder['item'] == CONSTRUCTION_YARD]
        if turrets >= 2 or not yards:
            return []
        text = (f'- Rocket Turrets {turrets}: QuantBot Hard and Brutal upgrade a Construction Yard twice by 3 minutes '
                'and build two Rocket Turrets by 5, before their first attacks')
        needs = [name for name in row.get('requires') or () if not own[self.ids.get(name)]]
        ready = next((yard for yard in yards if (yard.get('upgrade') or 0) >= row['upgrade_level']), None)
        if not ready:
            yard = max(yards, key=lambda builder: builder.get('upgrade') or 0)
            level = (f"Construction Yard level {row['upgrade_level']} ({yard['name']} #{yard['id']} is at level "
                     f"{yard.get('upgrade') or 0}")
            if yard.get('upgrading'):
                level += ' and upgrading'
            elif yard.get('can_upgrade'):
                level += f", upgrade it for {number(yard.get('upgrade_cost'))}"
            needs.append(level + ')')
        if needs:
            text += '; they need ' + ' and '.join(needs)
        elif ready:
            text += (f"; build them (item {ROCKET_TURRET}, {number(row['price'])} credits each) at {ready['name']} "
                     f"#{ready['id']} by your yards and Refineries")
        return [text + '.']

    def blocked_lines(self, builders):
        """A yard holding a finished building it cannot place builds nothing else: every order behind it
        waits until the plan is moved or cancelled."""
        lines = []
        for builder in builders:
            queue = builder.get('queue') or ()
            head = queue[0] if queue else {}
            if not head.get('blocked') or (head.get('blocked_seconds') or 0) < BLOCKED_SECONDS:
                continue
            reason = head.get('blocked_reason') or 'native_placement_wait'
            text = (f"- {builder['name']} #{builder['id']} has held its finished {self.names.get(head['item'], head['item'])} "
                    f"(plan {head.get('plan_id')}) at {','.join(map(str, head.get('at') or ()))} for "
                    f"{head['blocked_seconds']:.0f} s and builds nothing else meanwhile: "
                    f"{PLACEMENT_BLOCKS.get(reason, reason.replace('_', ' '))}")
            if len(queue) > 1:
                text += (f"; {len(queue) - 1} more orders worth {number(sum(entry.get('cost') or 0 for entry in queue[1:]))} "
                         'credits wait behind it')
            lines.append(text + '. Move it to an offered site with move_plan (it is built again there), or cancel it '
                         'for a refund.')
        return lines

    def work_seconds(self, builder, orders=()):
        """Build seconds a producer has left: the unfunded part of each queue entry plus planned orders."""
        speed = builder.get('build_speed') or 1
        seconds = {o['item']: o['base_seconds'] / speed for o in builder.get('options') or () if o.get('base_seconds')}
        work = sum(seconds.get(entry['item'], 0) * max(0.0, 1 - (entry.get('funded_credits') or 0) / entry['cost'])
                   for entry in builder.get('queue') or () if entry.get('cost'))
        # A conditional Refinery can be on the plan before it is on the yard's build list.
        return work + sum(seconds.get(order.get('item'), self.build_seconds.get(order.get('item'), 0) / speed)
                          * order.get('count', 1) for order in orders)

    def mcv_text(self, builders, state):
        """How the seat gets another Construction Yard: the MCV on offer, else the Heavy Factory upgrade it needs."""
        mcv = next(((builder, option) for builder in builders for option in builder.get('options') or ()
                    if option['item'] == MCV), None)
        if mcv:
            driver = (state.get("partner") or {}).get("ownership", {}).get("mcv_movement") == "agent"
            return (f"an MCV (item {MCV}, {number(mcv[1]['cost'])} credits at {mcv[0]['name']} #{mcv[0]['id']}) "
                    + ('becomes another yard. Deploy here if legal or use deploy with an offered site.' if driver else
                       'becomes another yard: QuantBot drives it to open ground, and you deploy it once can_deploy is true'))
        upgradable = next((builder for builder in builders
                           if builder['item'] == HEAVY_FACTORY and builder.get('can_upgrade')), None)
        if self.mcv_level and upgradable:
            return (f"MCVs need Heavy Factory level {self.mcv_level}: upgrade {upgradable['name']} "
                    f"#{upgradable['id']} for {number(upgradable.get('upgrade_cost'))}")
        return ''

    def render(self, state, lag=None, gap=None, standing=()):
        """lag: measured game seconds from a snapshot until the orders answering it land (None before the
        first lands); gap: game seconds between landings; standing: the standing plans' context rows."""
        economy, builders = state['economy'], state.get('builders') or ()
        own = Counter(b['item'] for b in state.get('buildings') or ())
        seen = Counter(b['item'] for b in state.get('enemy_buildings') or ())
        harvesters = economy.get('harvesters') or 0
        rivals = ((state.get('enemy_army') or {}).get(str(HARVESTER)) or {}).get('count', 0)
        refineries = sum(own[item] for item in REFINERIES)
        factories = ''.join(f', {label} {own[item]} vs {seen[item]}' for item, label in FACTORIES.items()
                            if own[item] or seen[item])
        lines = [f"ECONOMY CHECK at {clock(state['seconds'])} (from STATE; enemy counts cover only what you can see):",
                 f'- Harvesters {harvesters} vs {rivals}, Refineries {refineries} vs {sum(seen[item] for item in REFINERIES)}, '
                 f'Construction Yards {own[CONSTRUCTION_YARD]} vs {seen[CONSTRUCTION_YARD]}{factories}.']
        income, rate, price = self.income(state), measured_spice_rate(state), self.harvester_price
        text = '- '
        if rate and price:
            text += (f'A Harvester delivers about {rate:.0f} credits a minute, so one ({price} credits) repays itself '
                     f'in {price / rate:.1f} minutes')
            if rivals:
                text += f"; at that rate the enemy's {rivals} Harvesters earn about {number(rivals * rate)} a minute"
            text += '. '
        text += f'Your income: {number(income)} a minute recently'
        if refineries:
            text += f', {harvesters / refineries:.1f} Harvesters per Refinery'
        lines.append(text + '.')
        city = economy.get('city')
        if city:
            text = (f"- City zones R/C/I {'/'.join(map(str, city.get('zones') or (0, 0, 0)))} vs "
                    f"{'/'.join(str(seen[item]) for item in ZONES)}; tax "
                    f"{number((economy.get('per_minute') or {}).get('city_tax'))} a minute")
            demand = city.get('demand')
            if demand:
                text += ('; demand R/C/I ' + '/'.join(number(demand.get(key)) for key in ('residential', 'commercial', 'industrial'))
                         + ' (above 0: the city wants more)')
            capped = [civic for bit, civic in CIVICS if (city.get('civic_demand_blocked_mask') or 0) & bit]
            if capped:
                text += '; demand capped until you build ' + ' and '.join(capped)
            pollution = (city.get('environment') or {}).get('pollution')
            if pollution is not None and pollution >= POLLUTION_SLOWS:
                text += (f'; pollution averages {pollution:.0f} across your city: Residential and Commercial zones '
                         f'grow slowly from {POLLUTION_SLOWS} and not at all from {POLLUTION_STOPS}')
            lines.append(text + '.')
            zones, tax = sum(city.get('zones') or ()), (economy.get('per_minute') or {}).get('city_tax') or 0
            offer = next(((builder, option) for builder in builders for option in builder.get('options') or ()
                          if option['item'] in ZONES and option.get('cost')), None)
            if zones >= 3 and tax > 0 and offer:
                builder, option = offer
                each = tax / zones
                text = (f"- Your {zones} zones pay {number(tax)} a minute in tax, about {each:.0f} each, so a zone "
                        f"({number(option['cost'])} credits) repays itself in about {option['cost'] / each:.1f} minutes")
                rivals_zones = sum(seen[item] for item in ZONES)
                if rivals_zones > zones:
                    text += f'; the enemy has {rivals_zones} zones'
                if option.get('base_seconds'):
                    seconds = option['base_seconds'] / (builder.get('build_speed') or 1)
                    text += f". {builder['name']} #{builder['id']} places one every {seconds:.0f} s"
                    if lag:
                        target = lag + (gap or lag)
                        sites = {tuple(site) for other in builder.get('options') or () if other['item'] in ZONES
                                 for site in other.get('sites') or ()}
                        fit = min(len(sites), int(max(0.0, target - self.work_seconds(builder)) // seconds))
                        if fit:
                            text += (f'; beside its queued work about {fit} fill the {target:.0f} s until your next orders '
                                     'land: plan that many at the offered sites while demand stays above 0')
                    else:
                        text += ': plan several each turn at the offered sites while demand stays above 0'
                    if seen[CONSTRUCTION_YARD] > own[CONSTRUCTION_YARD]:
                        text += (f'. Each Construction Yard is another such lane, and the enemy runs {seen[CONSTRUCTION_YARD]} '
                                 f'to your {own[CONSTRUCTION_YARD]}')
                        expand = self.mcv_text(builders, state)
                        if expand:
                            text += ': ' + expand
                lines.append(text + '.')
        power = economy.get('power') or ()
        if len(power) == 2:
            lines.append(self.power_line(own, builders, *power))
        lines += self.concrete_line(state, builders)
        army, rival_army = (sum(row.get('value') or 0 for item, row in (state.get(key) or {}).items() if int(item) not in NONCOMBAT)
                            for key in ('army', 'enemy_army'))
        text = f'- Army {number(army)} vs {number(rival_army)} (combat units at their price)'
        if harvesters and price:
            text += f'; twice your Harvesters cost {number(2 * harvesters * price)}'
        readiness = (state.get('partner') or {}).get('readiness') or {}
        if readiness.get('last_hold_reason') == 'repair_prerequisite':
            text += '; QuantBot keeps it home until a Repair Yard stands'
        elif readiness.get('last_hold_reason') == 'army_threshold' and readiness.get('required_military_value'):
            text += f"; QuantBot attacks once it is worth {number(readiness['required_military_value'])}"
        lines.append(text + '.')
        if self.turret and state['seconds'] >= 150 and (state.get('tech_level') or 0) >= self.turret['tech_level']:
            lines += self.turret_line(own, builders)
        credits = economy.get('credits') or 0
        idle = [f"{b['name']} #{b['id']}" for b in builders if b.get('idle')]
        text = f'- Credits {number(credits)}' + (f' ({credits / income:.1f} minutes of income)' if income > 0 else '')
        text += ('; idle now: ' + ', '.join(idle)) if idle else '; no producer idle'
        lines.append(text + '.')
        lines += self.blocked_lines(builders)
        stored, capacity, lost = economy.get('stored') or 0, economy.get('capacity') or 0, economy.get('storage_lost') or 0
        recent, self.lost = lost - self.lost, lost
        if capacity and (stored >= 0.8 * capacity or recent > 0):
            text = f'- Storage {number(stored)} of {number(capacity)} credits'
            if lost:
                text += f'; full storage has thrown away {number(lost)} of delivered spice' + (
                    f', {number(recent)} since the last check' if 0 < recent < lost else '')
            text += '. Spend it before storage fills: producers, zones and power'
            stores = [(self.capacity[o['item']], o['item'], o['cost']) for builder in builders
                      for o in builder.get('options') or () if self.capacity.get(o['item'])]
            if stores:
                size, item, cost = max(stores)
                text += f'; a {self.names[item]} (item {item}, {number(cost)} credits) stores {number(size)} more'
            lines.append(text + '.')
        spend = 0.0
        for builder in builders:
            if builder['item'] in FACTORIES and builder['item'] != STARPORT:
                options = [o for o in builder.get('options') or ()
                           if o.get('base_seconds') and o.get('cost') and o['item'] not in NONCOMBAT]
                if options:  # the mean of its combat units, built without a break
                    spend += sum(o['cost'] / o['base_seconds'] for o in options) / len(options) * (builder.get('build_speed') or 1) * 60
        if spend:
            text = f'- Your factories building without a break would spend about {number(spend)} a minute; '
            tax = (economy.get('per_minute') or {}).get('city_tax') or 0
            # What the Harvesters standing now and the city bring, ahead of the trend that trails new Harvesters.
            earning = harvesters * rate + tax if rate and (economy.get('harvester_seconds') or 0) >= 300 else 0
            if max(income, earning) < spend:
                text += f'your income covers {income / spend:.0%} of that.'
            else:
                surplus = max(income, earning) - spend
                text += (f'your {harvesters} Harvesters and city tax bring about {number(earning)} a minute, '
                         f'{number(surplus)} more than that' if earning > income else
                         f'your income exceeds that by {number(surplus)} a minute')
                rates = [row['price'] / row['build_seconds'] * 60 for row in self.heavy_units
                         if (row.get('tech_level') or 0) <= (state.get('tech_level') or 0)
                         and all(own[self.ids.get(name)] for name in row.get('requires') or ())]
                factory = sum(rates) / len(rates) if rates else 0  # a Heavy Factory's units, built without a break
                count = int(surplus / factory + 0.5) if factory else 0
                if count:
                    text += f": about {count} more Heavy {'Factory' if count == 1 else 'Factories'}"
                    offer = next(((builder, option) for builder in builders for option in builder.get('options') or ()
                                  if option['item'] == HEAVY_FACTORY), None)
                    if offer:
                        text += (f" (item {HEAVY_FACTORY}, {number(offer[1]['cost'])} credits at {offer[0]['name']} "
                                 f"#{offer[0]['id']})")
                    text += (f', each spending about {number(factory)} a minute on units, would turn it into army; '
                             'until they stand it piles up as credits')
                text += '.'
            lines.append(text)
        heavy = ((state.get('production_lanes') or {}).get('heavy') or {}).get('policy_factory_target') or 0
        yards = min(8, max(min(credits // 4000, 1 + harvesters // 8), 1 + credits // 10000))  # QUANTBOT_BUILD's yard rule
        missing = []
        if heavy >= 2 and own[HEAVY_FACTORY] < heavy:
            missing.append(f'{heavy} Heavy Factories (you have {own[HEAVY_FACTORY]})')
        if yards >= 2 and own[CONSTRUCTION_YARD] < yards:
            missing.append(f'{yards} Construction Yards (you have {own[CONSTRUCTION_YARD]})')
        if missing:
            text = f"- QuantBot's own rules would run {' and '.join(missing)} with your {number(credits)} credits"
            if own[CONSTRUCTION_YARD] < yards:
                expand = self.mcv_text(builders, state)
                if expand:
                    text += '; ' + expand
            lines.append(text + '.')
        if lag:
            target = lag + (gap or lag)
            plans = {row['builder']: row['orders'] for row in standing or () if not row.get('blocked_reason')}
            short = []
            for builder in builders:
                if builder.get('upgrading') or builder['item'] == STARPORT:
                    continue
                work = self.work_seconds(builder, plans.get(builder['id'], ()))
                if work < target:
                    short.append(f"{builder['name']} #{builder['id']} {work:.0f} s")
            lines.append(f'- Your orders land about {lag:.0f} game seconds after the state they answer and the next ones '
                         f'about {gap or lag:.0f} s later: give each producer at least {target:.0f} s of queued or planned '
                         'work. ' + (f"Short now: {', '.join(short)}." if short else 'Every producer has that now.'))
        return '\n'.join(lines) + '\n'


class Intelligence:
    """The exact per-turn summary that replaces the raw enemy rows in the prompt."""

    def __init__(self, catalog, benchmark=None, revision=1):
        self.catalog, self.benchmark, self.revision = catalog, benchmark, revision
        seat = next(house for house in catalog['houses'] if house['seat'])
        self.pilot_power = (catalog.get('rules') or {}).get('rocket_turrets_need_power', False)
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
        self.waves_seen = self.raids_seen = 0  # informed-v2: waves and raids already shown
        self.army_last = None  # informed-v2: (seconds, army record) at the previous turn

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

    def section(self, state, next_turn=None):
        """INTELLIGENCE for one turn; next_turn is the longest a factory whose queue runs out waits for the next one."""
        seconds = state['seconds']
        economy = state['economy']
        houses = self.survey(state)
        home = self.home(state)
        own = [b['at'] for b in state.get('buildings', ())]
        alerts, disrupted = self.routes(state)
        alerts.extend(self.remaining_spice(state))
        if 'spice_cells' in state and not state['spice_cells']:
            disrupted = True
        rate = measured_spice_rate(state) if not disrupted else None
        if not disrupted and not rate:
            trips = (state.get('fleet') or {}).get('completed_trips') or 0
            alerts.append(f"Spice forecast pending. {trips} complete trips observed. Use cash and actual deliveries for now.")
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
            text += f" (about {number(house['harvesters'] * rate)}/min at your measured {rate:.0f} per harvester-minute)" if rate and any(built[i] for i in REFINERIES) else ''
            text += (f"; buildings {sum(built.values())} (+{house['walls']} walls): Construction Yards {built[CONSTRUCTION_YARD]}, refineries "
                     f"{sum(built[i] for i in REFINERIES)}, factories {factories}, turrets Gun {built[3]} Rocket {built[12]}, "
                     f"Repair Yards {built[REPAIR_YARD]}, Palace {built[PALACE]}; base {where(centroid(house['at']), home)}.")
            before = past[1].get(name) if past else None
            if before and minutes >= 1:
                text += (f" Last {clock(seconds - past[0])}: army {house['value'] - before['value']:+,.0f}, "
                         f"harvesters {house['harvesters'] - before['harvesters']:+d}, buildings "
                         f"{sum(built.values()) - before['buildings']:+d}.")
                if seconds >= 300 and rate and any(built[i] for i in REFINERIES):
                    text += projection(house['harvesters'], (house['harvesters'] - before['harvesters']) / minutes, rate)
            lines.append(text)
        army = (state.get('management') or {}).get('army_value') or 0
        ratio = f'{enemy_value / army:.1f}x yours' if army else 'you have no army'
        lines.append(f'Enemy total: army {enemy_units} units worth {number(enemy_value)} ({ratio}); harvesters '
                     f'{enemy_harvesters}; buildings {enemy_buildings}; Construction Yards {enemy_yards}.')
        lines += self.threats(state, own, home)
        lines += self.nearby_structures(state, own)
        air = self.air_warning(state)
        confirmed = self.verified_hits(state)
        if confirmed: air = confirmed+[line for line in air if not line.startswith(('UNDER ATTACK','AIR RAID ALERT'))]
        lines[1:1] = ((air + self.air_options(state) if air else []) + self.attack_option(state, houses, home) + alerts
                      + self.port_receipts(state))
        lines += self.growth(state, income, rate, past, minutes)
        lines += self.capacity(state)
        if self.revision > 1:
            lines += self.production_line(state, income if rate else None, next_turn)
            lines += self.delivery_changes(state,next_turn)
        lines += self.quantbot(state)
        if self.revision > 1:
            lines += self.army_combat(state, past)
            lines += self.unit_types(state)
            lines += self.full_map(state)
        point = series_point(state)
        metrics = dict(seconds=round(seconds), credits=round(economy.get('credits', 0)), income=income,
                       harvesters=economy.get('harvesters'), refineries=economy.get('refineries'), army_value=army,
                       buildings=sum(b['item'] != WALL for b in state.get('buildings', ())),
                       construction_yards=sum(1 for b in state.get('buildings', ()) if b['item'] == CONSTRUCTION_YARD),
                       enemy_army_value=enemy_value, enemy_buildings=enemy_buildings,
                       posture=(state.get('partner') or {}).get('posture_name'))
        if self.revision > 1:
            metrics.update(waves=point['waves'], enemy_harvesters=point['enemy_harvesters'],
                           enemy_refineries=point['enemy_refineries'], army_kills=point['army_kills'],
                           army_killed_value=point['army_killed_value'], army_lost=point['army_lost'],
                           army_lost_value=point['army_lost_value'])
        self.metrics = metrics
        minute_points(self.own_points, point)
        if self.benchmark is not None:
            lines.append(self.benchmark.line(point))
        snapshot = {name: dict(value=house['value'], harvesters=house['harvesters'],
                               buildings=sum(house['buildings'].values())) for name, house in houses.items()}
        self.history.append((seconds, snapshot, dict(spice=economy.get('spice_delivered') or 0,
                                                     harvesters=economy.get('harvesters') or 0,
                                                     army=(state.get('management') or {}).get('army_record'))))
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
        if state['seconds'] >= 300 and rate and past and minutes >= 1:
            text += projection(harvesters, (harvesters - past[2]['harvesters']) / minutes, rate)
        return [text]

    def capacity(self, state):
        builders = state.get('builders') or []
        times = state.get('production_time') or {}
        groups = defaultdict(lambda: dict(count=0, idle=0, idle_seconds=0.0, seconds=0.0, levels=Counter()))
        for builder in builders:
            label = 'Construction Yards' if builder['item'] == CONSTRUCTION_YARD else FACTORIES.get(builder['item'], self.name(builder['item']))
            group = groups[label]
            group['count'] += 1
            group['idle'] += bool(builder.get('idle'))
            group['levels'][builder.get('upgrade') or 0] += 1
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
            if self.revision > 1:
                part += '; levels ' + ', '.join(f'{count} at L{level}' for level, count in sorted(group['levels'].items(), reverse=True))
            parts.append(part + ')')
        built = Counter(b['item'] for b in state.get('buildings', ()))
        power = state['economy'].get('power')
        text = 'Capacity: ' + ('; '.join(parts) or 'no producers') + f'; Repair Yards {built[REPAIR_YARD]}'
        army = state.get('army') or {}
        carryalls = (army.get(str(CARRYALL)) or {}).get('count', 0)
        if self.revision > 1:
            text += f'; Carryalls {carryalls}'
        if isinstance(power, list) and len(power) == 2:
            text += f'; power {number(power[0])} produced vs {number(power[1])} needed'
        text += '.'
        vehicles = sum(row.get('count', 0) for item, row in army.items() if int(item) in VEHICLES)
        if self.revision > 1 and state['seconds'] >= 480 and vehicles >= 8 and not (built[REPAIR_YARD] and carryalls):
            text += (f' Your {vehicles} combat vehicles get no repairs: you own no Repair Yard.' if not built[REPAIR_YARD] else
                     ' No Carryall. Damaged vehicles have to drive to the yard and the automatic repair check below 50% health is off.')
        return [text]

    def port_receipts(self, state):
        active = [b for b in state['builders'] if b['item']==STARPORT]
        if not active: return []
        items={}
        for b in active:
            for o in b.get('options',[]):
                items[o['item']]=o
        result=["Starport stock is shared by your ports. Never order more than stock. Pay the quote immediately. Dispatch a nonempty basket. A list price does not unlock local production."]
        for b in active:
            status = ('paid basket ready to dispatch' if b.get('shipment_awaits_dispatch') and b.get('queue') else
                      'open, empty' if b.get('starport_can_order',b.get('shipment_awaits_dispatch')) else
                      f"delivery pending {b.get('shipment_seconds',0):.0f}s")
            result.append(f"#{b['id']} {status}")
        for i,o in sorted(items.items()):
            quote=o['cost']
            stock=o.get('stock')
            normal=o.get('factory_price')
            if normal is None:
                normal=self.price(i,self.seat)
            delta=(f"{(quote/normal-1)*100:+.0f}%" if normal else 'no comparison')
            status=('stock unknown' if stock is None else 'SOLD OUT' if not stock else f"{stock} left")
            if o.get('at_unit_cap'):status+=' capped'
            builder=(self.items.get(i,{}).get('houses',{}).get(self.seat) or {}).get('builder')
            source='factory' if o.get('factory_producible', builder) else 'list price, import only'
            result.append(f"{o['name']} {i}: {status}, quote {quote}, {source} {normal} ({delta})")
        return result

    def verified_hits(self,state):
        recent=(state.get('management') or {}).get('ornithopter_hits',[])
        records=getattr(self,'air_records',{})
        alerts=[]
        for hit in recent:
            key=hit['target']
            count,hp=records.get(key,(0,0))
            if hit['hits']>count:
                age=max(0,state['seconds']-hit['cycle']*CYCLE_SECONDS)
                alerts.append((hit['damage_hp']-hp, f"{self.name(hit['item'])} #{key} took {hit['hits']-count} hit(s) for {hit['damage_hp']-hp:.0f} HP, last hit {age:.0f}s ago"))
            records[key]=(hit['hits'],hit['damage_hp'])
        self.air_records=records
        if not alerts: return []
        return ["CONFIRMED ORNITHOPTER ATTACK since last decision. "+'; '.join(t for _,t in sorted(alerts,reverse=True)[:4])+". Check surviving assets, air defence and repairs now."]


    def air_warning(self,state):
        # Use proximity for warnings. Only the separate hit log proves the attacker.
        enemy = [u for u in state.get('enemy_units',()) if u.get('hp',1)>0 and u['item'] in ORNITHOPTERS]
        ports = sorted({b['house'] for b in state.get('enemy_buildings',()) if b['item']==STARPORT and b.get('hp',1)>0})
        assets = [b for b in state['buildings'] if b['item']!=WALL] + list(state.get('harvesters',()))
        dmg = {int(k):v['damage_hp'] for k,v in (state.get('management',{}).get('damage_taken') or {}).items()}
        prev, health, old_dist = getattr(self,'air_snapshot',({}, {}, {}))
        contacts = []
        dist = {}
        for u in enemy:
            if not assets: continue
            target=min(assets,key=lambda b:distance(u['at'],b['at']))
            d=distance(u['at'],target['at'])
            dist[u['id']]=d
            contacts.append((d,u,target))
        self.air_snapshot = dmg,{b['id']:b.get('hp',0) for b in assets},dist
        factories = {b['house'] for b in state.get('enemy_buildings', ()) if b['item'] == HIGH_TECH and b.get('hp', 1) > 0}
        if self.catalog.get('no_market'): ports = []  # An enemy Starport imports nothing here.
        if not ports and not factories and not enemy: return []
        rows=[]
        if ports:
            rows.append("EARLY AIR RISK. Enemy Starports: "+', '.join(ports)+". A Starport can import Ornithopters before Hi-Tech or IX if stocked. No purchase is confirmed by the building alone.")
        elif factories:
            rows.append("AIR PRODUCTION RISK. Enemy houses with Hi-Tech: " + ', '.join(sorted(factories))
                        + ". Check prerequisites. A factory alone does not confirm any aircraft.")
        if not enemy: return rows
        rows.append("Enemy Ornithopters: "+', '.join(f"{h} ×{n}" for h,n in sorted(Counter(u['house'] for u in enemy).items())))
        if contacts:
            d,u,b=min(contacts,key=lambda row:row[0])
            delta=old_dist.get(u['id'],d)-d
            movement=f", {delta:.0f} tiles closer since last decision" if delta>=3 else ""
            rows.append(f"Nearest: {u['house']} at {u['at']}, {d:.0f} tiles from {b['name']} #{b['id']}{movement}.")
            hurt=[]
            for b in assets:
                hit=dmg.get(b['item'],0)-prev.get(b['item'],0)
                loss=health.get(b['id'],b.get('hp',0))-b.get('hp',0)
                if hit>0 and loss>2 and min(distance(z['at'],b['at']) for z in enemy)<=16:
                    hurt.append((loss,b))
            if hurt and 'ornithopter_hits' not in (state.get('management') or {}):
                details=', '.join(f"{b['name']} #{b['id']} {b['hp']}/{b['max_hp']} HP (−{loss:.0f})" for loss,b in sorted(hurt,key=lambda row:-row[0])[:3])
                rows.insert(0,"UNDER ATTACK — likely Ornithopter strike. "+details+". Hostile damage to this type and aircraft nearby. Attacker unconfirmed.")
            elif d<=16:
                rows.insert(0,"AIR RAID ALERT — Ornithopters near your assets. Check damage and air defence now. Proximity alone does not confirm hits.")
            elif d<=45 and delta>0:
                rows.insert(0,"INCOMING — Ornithopter closing on your base or harvesters.")
        return rows

    def air_flight(self, state, targets):
        """Compare nominal flight and build times. A production site does not imply a launch."""
        candidates = []
        for site in state.get('enemy_buildings', ()):
            if site['item'] == STARPORT and self.catalog.get('no_market'):
                continue
            if site['item'] not in (STARPORT, HIGH_TECH) or site.get('hp', 0) <= 0:
                continue
            speed = (self.items.get(35, {}).get('houses', {}).get(site['house']) or {}).get('speed')
            if not speed:
                continue
            pace = speed / 64 / CYCLE_SECONDS  # AirUnit::move, TILESIZE
            for target in targets:
                candidates.append((distance(site['at'], target['at']) / pace, site, target))
        if not candidates:
            return ''
        seconds, site, target = min(candidates, key=lambda row: row[0])
        duration = (self.items.get(ROCKET_TURRET, {}).get('houses', {}).get(self.seat) or {}).get('build_seconds')
        build = f" A Rocket Turret takes about {duration:.0f}s at full speed, plus any upgrades or delays." if duration else ''
        return (f" An Ornithopter could fly straight from the {site['house']} {self.name(site['item'])} at {site['at']} "
                f"to your {target['name']} #{target['id']} in about {max(1, seconds):.0f}s once airborne.{build} "
                "Waiting for a sighting can leave too little time for the first raid.")

    def air_options(self,state):
        types={ROCKET_TURRET:'Rocket Turret',33:'Launcher',44:'single Trooper'}
        builders=state['builders']
        owned=Counter(b['name'] for b in state['buildings'] if b['hp']>0)
        army=state.get('army') or {}
        bank=state['economy']['credits']
        towers=[b for b in state['buildings'] if b['item']==ROCKET_TURRET and b['hp']>0]
        reach=(self.items.get(ROCKET_TURRET,{}).get('houses',{}).get(self.seat) or {}).get('range') or 0
        targets=[b for b in state['buildings'] if b['item'] in (*REFINERIES,CONSTRUCTION_YARD) and b['hp']>0]
        exposed=[b for b in targets if not any(distance(t['at'],b['at'])<=reach for t in towers)]
        lines=[f"Air defence on hand: {len(towers)} Rocket Turrets, {(army.get('33') or {}).get('count',0)} Launchers, {(army.get('44') or {}).get('count',0)} single Troopers. Mobile units may be elsewhere."]
        if targets and not towers and not any((army.get(k) or {}).get('count') for k in ('33', '44')):
            lines.append("One Ornithopter can destroy undefended refineries and cut off income. Consider covering them before the first raid." + self.air_flight(state, targets))
        if reach and exposed:
            lines.append(f"Outside approximate {reach}-tile turret radius: {len(exposed)} yards/refineries. "+', '.join(f"{b['name']} #{b['id']} {b['at']}" for b in sorted(exposed,key=lambda b:b['hp']/max(1,b['max_hp']))[:3])+'.')
        if self.pilot_power and state['economy']['power'][0]<state['economy']['power'][1]:
            lines.append("Rocket Turrets need power in this match and supply is short.")
        if bank < 650 and exposed:
            refundable = []
            for b in builders:
                if b['item'] == STARPORT or not b.get('queue'):
                    continue
                q = b['queue'][0]
                paid = q.get('funded_credits') or 0
                if paid < 1 or q['item'] in (*types, 14, 15) or q.get('concrete_for'):
                    continue
                if b['item'] == CONSTRUCTION_YARD and q.get('plan_id'):
                    field = f"plan_id {q['plan_id']}"
                elif b['item'] != CONSTRUCTION_YARD and sum(row['item']==q['item'] for row in b['queue']) == 1:
                    field = f"item {q['item']}"
                else:
                    continue
                refundable.append((paid, f"{self.name(q['item'])} at #{b['id']} ({field}) up to {paid:.0f}cr"))
            if refundable:
                lines.append("Emergency funding option. Cancelling unfinished work loses progress and may refund cash "
                             "within storage limits. " + "; ".join(msg for _,msg in sorted(refundable, reverse=True)[:3]) + ".")
        for item,label in types.items():
            spec=self.items.get(item,{}).get('houses',{}).get(self.seat,{})
            maker=spec.get('builder')
            available=[]
            for b in builders:
                for o in b.get('options',[]):
                    if o['item']!=item or o.get('at_unit_cap'):continue
                    if item==ROCKET_TURRET and not o.get('sites'): continue
                    if b['item']==STARPORT and (not b.get('starport_can_order',b.get('shipment_awaits_dispatch')) or o.get('stock')==0):continue
                    info=f"{b['name']} #{b['id']} {o['cost']}cr"
                    if b['item']==STARPORT:
                        info+=(" pay now, then dispatch" if bank>=o['cost'] else " insufficient cash for import")
                    else:
                        if o.get('base_seconds') and b.get('build_speed'):
                            info += f", {o['base_seconds']/b['build_speed']:.0f}s at current speed before delays"
                        if not b.get('idle'): info+=' busy'
                    if item==ROCKET_TURRET and exposed:
                        sites=sorted(o['sites'],key=lambda site:-sum(distance(site,t['at'])<=reach for t in exposed))
                        n=sum(distance(sites[0],t['at'])<=reach for t in exposed)
                        if n: info+=f", offered site {sites[0]} within radius of {n} exposed yards/refineries"
                    available.append(info)
            if available:
                lines.append(f"{label} (item {item}) offered: "+' / '.join(available[:2])+'.')
                continue
            if not maker:continue
            prereq=[k for k in spec.get('requires',[]) if not owned[k]]
            if not owned[maker]:prereq.append(maker)
            if (state.get('tech_level') or 0)<spec.get('tech_level',0):prereq.append(f"tech {spec['tech_level']}")
            level=spec.get('upgrade_level',0)
            producer=max((b for b in builders if b['name']==maker),key=lambda b:b.get('upgrade',0),default={})
            highest=producer.get('upgrade',0)
            estimate = ''
            if not prereq and producer and highest < level and producer.get('upgrade_cost'):
                # Only quote a route when we can verify every missing step from this producer.
                paid = (producer.get('upgrade_progress_credits') or 0) if producer.get('upgrading') else 0
                cost = producer['upgrade_cost']
                remaining = max(0, (level-highest)*cost-paid)
                nominal = remaining/cost * UPGRADE_TICKS*CYCLE_SECONDS + spec['build_seconds']
                estimate = (f". Remaining upgrades and {label} total {remaining+spec['price']:.0f}cr, "
                            f"about {nominal:.0f}s at full speed before queue, foundation or funding delays. Recheck sites and caps")
            if highest<level:
                tip=f"{maker} level {level} (now {highest})"
                if producer.get('upgrading'): tip+=' upgrading'
                elif producer.get('can_upgrade'): tip+=f", next upgrade #{producer['id']} {producer['upgrade_cost']}cr"
                elif producer.get('upgrade_cost') and bank < producer['upgrade_cost']:
                    tip+=f", next upgrade #{producer['id']} {producer['upgrade_cost']}cr (short {producer['upgrade_cost']-bank:.0f}cr, recheck can_upgrade before ordering)"
                else: tip+=", upgrade unavailable now"
                prereq.append(tip)
            lines.append(f"{label} ({spec['price']}cr) "+('needs '+' and '.join(prereq) if prereq else 'not offered. Check sites, caps and producer status.')+estimate)
        return lines


    def full_map(self, state):
        """Fog is off, so the seat may see everything: each enemy building and unit where it stands and the
        spice left in every terrain block. Equal types share a label and equal positions a count."""
        if state.get('fog') or 'spice_cells' not in state:
            return []
        first = (CONSTRUCTION_YARD, *sorted(REFINERIES), *FACTORIES, 3, 12, REPAIR_YARD, PALACE, HARVESTER, 34)  # 3 Gun Turret, 12 Rocket Turret, 34 MCV
        order = {item: place for place, item in enumerate(first)}

        def placed(rows):
            types = defaultdict(Counter)
            for row in rows:
                types[row['item']][tuple(row['at'])] += 1
            texts = []
            for item, at in sorted(types.items(), key=lambda entry: (order.get(entry[0], 99), entry[0])):
                inside = at.pop((-1, -1), 0)  # The engine's position for a unit in a refinery or a Carryall.
                spots = [f'{x},{y}' + (f'x{n}' if n > 1 else '') for (x, y), n in sorted(at.items())]
                texts.append(' '.join([self.name(item), *spots, *([f'({inside} inside a building or Carryall)'] if inside else [])]))
            return '; '.join(texts)

        def by_house(rows):
            houses = defaultdict(list)
            for row in rows:
                houses[row['house']].append(row)
            return [f'- {name}: {placed(houses[name])}.' for name in sorted(houses)] or ['- none']

        lines = ['FULL MAP now (no fog). Positions are x,y; x2 means two on one tile.',
                 'Every enemy building:', *by_house(state.get('enemy_buildings') or ()),
                 'Every enemy unit:', *by_house(state.get('enemy_units') or ())]
        if state.get('own_units'):
            lines.append(f"Your units: {placed(state['own_units'])}.")
        cell = self.catalog.get('terrain_cell', 8)
        width, height = self.catalog['map']
        columns = math.ceil(width / cell)
        grid = [[0] * columns for _ in range(math.ceil(height / cell))]
        for x, y, amount in state['spice_cells']:
            grid[y // cell][x // cell] += amount
        mark = lambda left: '.' if left <= 0 else '+' if left >= 9500 else str((left + 500) // 1000)
        lines += [f'Spice left per {cell} x {cell} block, in thousands (. none, 0 under 500, + at least 9,500). Column c covers '
                  f'x {cell}c to {cell}c+{cell - 1}, row r covers y {cell}r to {cell}r+{cell - 1}:',
                  '     ' + ' '.join(str(c // 10) if c >= 10 else ' ' for c in range(columns)),
                  '     ' + ' '.join(str(c % 10) for c in range(columns))]
        return lines + [f'{r:>3}  ' + ' '.join(map(mark, row)) for r, row in enumerate(grid)]

    def remaining_spice(self, state):
        """Approximate totals. The engine rounds each 8x8 cell down to whole credits."""
        if 'spice_cells' not in state or state.get('fog'):
            return []
        now = state['seconds']
        left = sum(c[2] for c in state['spice_cells'])
        if not hasattr(self, 'field_history'):
            self.opening_spice = left
            self.field_history = deque()
        history = self.field_history
        if not history or history[-1][0] < now:
            history.append((now, left))
        while len(history) > 1 and history[1][0] <= now - 300:
            history.popleft()
        start = self.opening_spice
        label = f"about {number(left)} of {number(start)} ({left/start:.0%})" if start else number(left)
        text = f"Map spice remaining {label}. Your deliveries so far {number(state['economy']['spice_delivered'])}."
        if left <= 0:
            text += " No substantial fields left. Allow for cargo still in transit. Conserve reserves."
        elif now - history[0][0] >= 300 and history[0][1] > left:
            rate = (history[0][1] - left) * 60 / (now - history[0][0])
            text += (f" Net field depletion across all houses {number(rate)}/min over the last ~5 min. "
                     f"About {left/rate:.1f} min left if unchanged. This includes cargo still in transit.")
        return [text + " STATE lists the closest spice blocks by straight-line distance to a refinery, else yard or MCV. Routes may differ."]

    def routes(self, state):
        now = state['seconds']
        e = state['economy']
        refs = state.get('refineries') or []
        old = getattr(self,'last_refinery_hp',{})
        hp = {b['id']:b['hp'] for b in refs}
        self.last_refinery_hp = hp
        cumulative = e.get('spice_delivered',0)
        if cumulative > getattr(self,'last_spice',0):
            self.last_unload = now
        self.last_spice = cumulative
        delay = now-getattr(self,'last_unload',0)
        alert = []
        if (not refs or not e.get('harvesters')) and (cumulative>0 or now>100):
            lacks = "no refinery" if not refs else "no harvester"
            alert.append(f"Spice income offline ({lacks}). No delivery budget. Prior income is historical. Check recovery options against current cash.")
        elif delay>=60 and cumulative>0:
            alert.append(f"No spice delivery in {delay:.0f}s. Treat income history as uncertain. Check cargo, route and bays.")
        if delay >= 45 and refs and not any(r.get('unloading_bays') for r in refs):
            threatened = [r for r in refs if any(u['item'] in ORNITHOPTERS and u.get('hp', 1)>0
                          and distance(r['at'], u['at']) <= 16 for u in state.get('enemy_units', ()))]
            waiting = [h for h in state.get('harvesters', ()) if not h.get('inside') and h.get('cargo',0)>0 and
                       any(distance(h['at'], r['at'])<=20 for r in threatened)]
            if waiting:
                cargo = sum(h['cargo'] for h in waiting)
                alert.append(f"Air threat near refinery #{threatened[0]['id']}. {len(waiting)} loaded harvesters nearby carry "
                             f"{cargo:.0f} credits. No unloading observed now. QuantBot may divert harvesters until a route and dropoff are safe. Check air defence "
                             "and routes before counting on that cargo.")
        lost = old.keys()-hp.keys()
        if lost: alert.append(f"Refineries lost since last decision: {len(lost)}. Remaining: {len(refs)}.")
        damaged = [(b['hp']/max(1,b['max_hp']),b,old.get(b['id'],b['hp'])-b['hp']) for b in refs]
        for frac,b,drop in sorted(damaged,key=lambda r:(-r[2],r[0]))[:3]:
            if drop>2 or frac<.5:
                alert.append(f"Refinery #{b['id']} at {b['at']} HP {b['hp']}/{b['max_hp']} (net change {-drop:+.0f}), repairing {bool(b.get('repairing'))}.")
        return alert, bool(not refs or not e.get('harvesters') or delay>=60 or lost)

    def enclosed_harvesters(self, state, idle):
        """Prove small pockets from own footprints alone. Open terrain may still be impassable."""
        if not idle:
            return []
        width, height = self.catalog['map']
        occupied = {}
        for b in state.get('buildings', ()):
            if b['item'] in (14, 15) or b.get('hp', 0) <= 0:
                continue  # Concrete is passable.
            x, y = b['at']
            w, h = self.items[b['item']]['size']
            for i in range(x, x+w):
                for j in range(y, y+h):
                    occupied[i,j] = b['id']
        alerts = []
        for u in idle:
            origin = tuple(u['at'])
            if origin in occupied or not (0 <= origin[0] < width and 0 <= origin[1] < height):
                continue
            cells, edge, todo = {origin}, set(), [origin]
            while todo and len(cells) <= 6:
                x, y = todo.pop()
                for i in range(max(x-1, 0), min(width, x+2)):
                    for j in range(max(y-1, 0), min(height, y+2)):
                        if (i,j) in occupied:
                            edge.add(occupied[i,j])
                        elif (i,j) not in cells:
                            cells.add((i,j))
                            todo.append((i,j))
            if len(cells) <= 6 and edge:
                alerts.append(f"Harvester #{u['id']} at {u['at']} is enclosed in {len(cells)} tiles by your buildings "
                              f"{sorted(edge)} and any map edges. No ground exit. Check carryall access. "
                              "Leave a way out beside new refineries.")
        return alerts[:3]

    def delivery_changes(self, state, next_turn):
        e = state['economy']
        now = state['seconds']
        last, seen, earned = getattr(self, 'pilot_last', (now,{},0))
        fleet = {}
        returning = 0
        watching = []
        for h in state.get('harvesters',[]):
            key = h['id']
            old = seen.get(key)
            point = (h.get('at'), h.get('state'), round(h.get('cargo',0),1))
            since = old[1] if old and old[0] == point else now
            fleet[key] = point, since
            if h.get('state') == 'returning':
                returning += h.get('cargo',0)
            if now - since >= 45:
                watching.append((now-since,key,h.get('state')))
        self.pilot_last = now, fleet, e.get('spice_delivered',0)
        if not next_turn or now <= last:
            return []
        text = f"Delivered since last decision ({now-last:.0f}s): {e.get('spice_delivered',0)-earned:.0f} credits. Returning cargo {returning:.0f} (arrival uncertain, not cash). Bays unloading {sum(r.get('unloading_bays',0) for r in state.get('refineries',[]))}."
        trips = state.get('fleet') or {}
        count = trips.get('completed_trips') or 0
        total = count*(trips.get('trip_mean_seconds') or 0)
        if not hasattr(self,'trip_points'):
            self.trip_points = deque(maxlen=50)
        if not self.trip_points: self.trip_points.append((0,0))
        if count > self.trip_points[-1][0]:
            self.trip_points.append((count,total))
        if count:
            n, before = next(((n,v) for n,v in reversed(self.trip_points) if count-n>=10),self.trip_points[0])
            if count > n:
                text += f" Recent {count-n:.0f} completed trips averaged {(total-before)/(count-n):.0f}s. Open trips excluded."
        if watching:
            text += " Same position, activity and cargo at checks (not proof of being stuck): " + ', '.join(
                f"#{key} {activity} {age:.0f}s" for age,key,activity in sorted(watching,reverse=True)[:3])
        idle = {key for _,key,activity in watching if activity == 'idle'}
        stranded = [h for h in state.get('harvesters', ()) if h['id'] in idle and not h.get('inside')]
        return self.enclosed_harvesters(state, stranded) + [text]

    def production_line(self, state, income, next_turn):
        plans = {p['builder']: p for p in getattr(self, 'pilot_plans', [])}
        lines = []
        bills = 0
        incomplete = False
        for b in state.get('builders', []):
            key = b['id']
            if b['item'] == STARPORT:
                continue
            opts = {o['item']:o for o in b.get('options', [])}
            p = plans.get(key, {})
            speed = b.get('build_speed',1)
            work = planned = quote = 0
            flags = []
            valid = True
            if b.get('hold'): flags.append('on hold')
            if b.get('upgrading'): flags.append(f"upgrading, {max(0,b['upgrade_cost']-b.get('upgrade_progress_credits',0)):.0f}cr remaining")
            if b.get('repairing'): flags.append('repairing')
            if not speed: flags.append('no speed')
            if any(o.get('repeating') for o in opts.values()): flags.append('repeat enabled')
            for q in b.get('queue',[]):
                if q.get('blocked'):
                    flags.append(q.get('blocked_reason') or 'placement blocked')
                    valid = False
                    break
                o = opts.get(q['item'])
                if not o or not o.get('base_seconds') or not speed:
                    valid = False
                    break
                work += o['base_seconds']/speed * max(0,1-(q.get('funded_credits') or 0)/max(1,q.get('cost') or o['cost']))
            if p.get('blocked_reason'):
                flags.append('revise plan: '+str(p['blocked_reason']))
            head = True
            unlocking = False
            for q in p.get('orders',[]):
                if q['op'] == 'upgrade':
                    unlocking = q['to'] > b.get('upgrade',0)
                    left = max(0, q['to']-b.get('upgrade',0)-bool(b.get('upgrading')))
                    quote += left*(b.get('upgrade_cost') or 0)
                    if left: flags.append(f"plan upgrades it to level {q['to']}" + ('' if b.get('can_upgrade') or b.get('upgrading') or not b.get('idle') else ', waiting for cash'))
                    continue
                o = opts.get(q['item'])
                if not o:
                    if not unlocking: flags.append("item %s unavailable" % q['item'])
                    incomplete = True
                    head = False
                    continue
                quote += o['cost'] * q.get('count',1)
                if o.get('at_unit_cap'):
                    flags.append('cap now')
                    head = False
                if head and not p.get('blocked_reason') and speed:
                    planned += o['base_seconds']/speed*q.get('count',1)
            bills += quote
            if p.get('repeat'): flags.append('plan repeats')
            status = (f"{work:.0f}s" if valid else "unknown") + f" live + {planned:.0f}s planned ({quote} cr)"
            if not flags and valid and next_turn and b['item'] in FACTORIES and work+planned < next_turn:
                gap = next_turn-work-planned
                examples = []
                for opt in opts.values():
                    if opt.get('at_unit_cap') or not opt.get('base_seconds') or not opt.get('cost'): continue
                    qty = math.ceil(gap*speed/opt['base_seconds'])
                    examples.append(f"{qty}×{opt['name']} {qty*opt['cost']}cr")
                status += f", gap {gap:.1f}s"
                if examples:
                    status += ", alternatives for full gap (shared cash, partial batches OK): " + " or ".join(examples)
            if flags: status += ', '+', '.join(dict.fromkeys(flags))
            lines.append(f"{b['name']} #{key} {status}")
        cash = state['economy']['credits']
        # Native committed_credits includes paid Starport orders and excludes ongoing upgrades.
        live = sum(max(0, q.get('cost',0)-(q.get('funded_credits') or 0))
                   for b in state['builders'] if b['item'] != STARPORT for q in b.get('queue',[]))
        upgrades = sum(max(0, (b.get('upgrade_cost') or 0)-(b.get('upgrade_progress_credits') or 0))
                       for b in state['builders'] if b.get('upgrading'))
        left = cash-live-upgrades
        future = (next_turn or 0)*max(0,income or 0)/60
        base = self.old_production_line(state,income or 0,None)
        if left <= 0:
            base.append("Cash after live work is exhausted. Time gaps show capacity only. Check actual deliveries before buying more production.")
        return [f"Production to next scheduled check ({next_turn or 0:.0f}s, may wake sooner). Times assume funding and present speed. Future sites and caps need revalidation.",
                f"Shared cash {cash:.0f} less unpaid queues {live:.0f} and upgrades {upgrades:.0f} = {left:.0f}. Paid Starport purchases excluded. Standing plans quote {'at least ' if incomplete else ''}{bills:.0f} extra. After all quoted work {'at most ' if incomplete else ''}{left-bills:.0f} before repairs and future foundations.",
                "No reliable delivery forecast yet. Budget from current cash." if income is None else f"At the recent delivery rate another {future:.0f} credits would arrive over this window. This is uncertain. Do not add cargo to that estimate. Queued production draws gradually. A short funded batch can use ongoing deliveries.",
                *lines,*base]

    def old_production_line(self, state, income, next_turn):
        """informed-v2: whether each factory's queue lasts until the next turn, and whether income pays for the factories."""
        groups = defaultdict(lambda: dict(count=0, short=0, empty=0))
        spend = 0.0
        for builder in state.get('builders') or ():
            label = FACTORIES.get(builder['item'])
            if label is None or builder['item'] == STARPORT:  # the Starport pays in full when it queues
                continue
            speed = builder.get('build_speed') or 1
            options = {option['item']: option for option in builder.get('options') or ()
                       if option.get('base_seconds') and option.get('cost')}
            queue = [entry for entry in builder.get('queue') or () if entry['item'] in options]
            work = sum(options[entry['item']]['base_seconds'] / speed * max(
                0.0, 1 - (entry.get('funded_credits') or 0) / (entry.get('cost') or options[entry['item']]['cost']))
                for entry in queue)
            pool = [options[queue[0]['item']]] if queue else [option for item, option in options.items() if item not in NONCOMBAT]
            if pool:  # the item it builds now, else the mean of its combat units
                spend += sum(option['cost'] / option['base_seconds'] for option in pool) / len(pool) * speed * 60
            group = groups[label]
            group['count'] += 1
            if next_turn and not builder.get('upgrading') and work < next_turn:
                group['short'] += 1
                group['empty'] += not queue
        if not groups:
            return []
        text = 'Production:'
        if next_turn:
            shown = ', '.join(f"{label} {group['short']} of {group['count']}" + (f" ({group['empty']} empty)" if group['empty'] else '')
                              for label, group in sorted(groups.items()))
            text += (f' a factory whose queue runs out waits up to {next_turn:.0f} s for your next turn (one falling idle '
                     f'wakes you sooner, but not within 10 s of this turn); factories whose queued work ends sooner: {shown}.')
        if spend:
            text += f' Building without a break, your factories would spend about {number(spend)} credits/min'
            if income > 0:
                text += f'; income {number(income)}/min ' + ('covers it' if income >= spend else f'covers {income / spend:.0%} of it')
            text += '.'
        return [text]

    def worms_on_route(self, state, goal):
        """Estimate exposure along a straight line. The fighter chooses the actual destination and route."""
        worms = [unit['at'] for unit in state.get('enemy_units') or () if unit['item'] == SANDWORM and min(unit['at']) >= 0]
        army = [unit['at'] for unit in state.get('own_units') or () if unit['item'] in self.combat
                and not self.items[unit['item']].get('air') and min(unit['at']) >= 0]
        if not worms or not army or goal is None:
            return ''
        (ax, ay), (bx, by) = (sorted(at[0] for at in army)[len(army) // 2], sorted(at[1] for at in army)[len(army) // 2]), goal
        dx, dy = bx - ax, by - ay
        length = dx * dx + dy * dy or 1

        def gap(at):
            along = max(0, min(1, ((at[0] - ax) * dx + (at[1] - ay) * dy) / length))
            return math.hypot(at[0] - ax - along * dx, at[1] - ay - along * dy)

        near = sorted(at for at in worms if gap(at) <= 8)
        if not near:
            return ''
        return (f"Sandworm risk. {len(near)} within 8 tiles of the straight line from your ground force to {where(goal, None)} "
                f"at {' '.join(f'[{x},{y}]' for x, y in near)}. Each can eat up to 3 ground units on sand before leaving. "
                "The actual target and route can differ. ")

    def attack_option(self, state, houses, home):
        """Candidate strength excludes aircraft. The engine chooses the actual wave on the next pass."""
        partner = state.get('partner') or {}
        r, directive = partner.get('readiness') or {}, partner.get('army_directive')
        rivals = [(h['value'], name, h) for name,h in houses.items() if sum(h['units'].values()) or h['buildings']]
        if self.revision < 2 or not directive or not rivals or 'ground_candidates' not in r or r.get('deployable_observed_cycle') is None:
            return []
        value, name, rival = max(rivals, key=lambda row: row[0])
        units, free = r['ground_candidates'], r['ground_candidate_value']
        floor, cost = r['ground_min_units'], r['ground_min_value']
        total = (state.get('management') or {}).get('army_value') or 0
        ready = units >= floor and free >= cost
        if directive.get('pending') not in (None, 'none'):
            return []
        if ready and free >= 1.25 * value:
            b = rival['buildings']
            text = (f"ATTACK OPTION. Estimated ground candidates {units} worth {number(free)} at launch prices (minimum 100 per unit). Whole army at list prices {number(total)}. "
                    f"Strongest enemy {name} has combat units worth {number(value)}, {b[3]} gun and {b[12]} rocket turrets, "
                    f"{where(centroid(rival['at']), home)}. ")
            if len(rivals)>1:
                text += f"All enemy houses together {number(sum(row[0] for row in rivals))}. "
            text += self.worms_on_route(state, centroid(rival['at']))
            return [text + '{"op":"army","command":"attack"} requests a wave without waiting for a Repair Yard. '
                    'Reservations, targets and routes can still prevent a launch. Check last_result.']
        if state['seconds'] >= 600 and not r.get('waves_launched'):
            return [f"No ground wave launched in {clock(state['seconds'])}. Estimated candidates {units} worth {number(free)}. "
                    f"Current minimum {floor} worth {number(cost)}. Strongest enemy {name} has combat units worth {number(value)}."]
        return []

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
        text += f"; last survey deployable value including aircraft {number(readiness.get('deployable_value'))}"
        if reason == 'not_checked':
            text += '; no attack check has run yet'
        elif reason:
            age = readiness.get('last_check_age_seconds')
            when = '' if age is None else f' {age:.0f} s ago'
            result = 'launched a wave' if reason == 'launched' else (
                f'held: {reason} ({HOLD_REASONS.get(reason, "see the brief")})')
            text += f'; last attack check{when} {result}'
        if readiness.get('next_check_seconds') is not None:
            text += f"; next check in {readiness['next_check_seconds']:.0f} s"
        text += (f"; units hunting {management.get('hunting_units', 'n/a')}; units in its tracked wave "
                 f"{partner.get('wave_members', 'n/a')}")
        if self.revision > 1:
            text += f"; ground waves launched so far {number(readiness.get('waves_launched'))}"
        lines = [text + '.']
        directive = partner.get('army_directive')
        if directive:
            if self.revision > 1:
                line = (f"Your attack orders: {directive.get('attacks_ordered')}, launched {directive.get('attacks_launched')} "
                        f"(pending: {directive.get('pending')}). Your order skips QuantBot's Repair Yard gate. "
                        "It can be deferred. Check last_result.")
                if 'ground_candidates' in readiness and readiness.get('deployable_observed_cycle') is not None:
                    line += (f" Ground candidates now (estimate) {readiness['ground_candidates']} units worth "
                             f"{number(readiness['ground_candidate_value'])}. Current minimum "
                             f"{readiness['ground_min_units']} units worth {number(readiness['ground_min_value'])}.")
            else:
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

    def army_combat(self, state, past):
        """informed-v2: what the army traded this turn, recently, per wave and since 0:00, beside native QuantBot."""
        management = state.get('management') or {}
        record = management.get('army_record')
        if record is None:
            return []
        seconds = state['seconds']
        waves, raids = management.get('waves') or [], management.get('raids') or []
        lines = ['ARMY COMBAT (your combat units only; harvesters, carryalls, MCVs and turrets are left out):']
        lines += [f'NEW {wave_text(wave)}.' for wave in waves[self.waves_seen:]]
        if len(raids) > self.raids_seen:
            lines.append('New QuantBot airlift raids: ' + '; '.join(
                f"{clock(raid['seconds'])} {raid['kind']} raid, {raid['units']} units on a {raid['target']}"
                for raid in raids[self.raids_seen:]) + '.')
        self.waves_seen, self.raids_seen = len(waves), len(raids)
        if self.army_last is not None and seconds > self.army_last[0]:
            lines.append(f'This turn ({clock(self.army_last[0])} to {clock(seconds)}): '
                         f'{exchange_text(army_change(record, self.army_last[1]))}.')
        self.army_last = (seconds, record)
        earlier = past[2].get('army') if past else None
        if earlier is not None and any(earlier[key] for key in ARMY_FIELDS) and seconds - past[0] >= 60:
            lines.append(f'Last {clock(seconds - past[0])}: {exchange_text(army_change(record, earlier))}.')
        ordered = sum(bool(wave.get('ordered')) for wave in waves)
        lines.append(f'Since 0:00: {exchange_text(record)}. Ground waves {len(waves)} ({ordered} on your order), '
                     f'airlift raids {len(raids)}.')
        for wave, until, result in wave_results(waves, record)[-3:]:
            window = f'to {clock(until)}' if until is not None else 'so far'
            lines.append(f'Result of {wave_text(wave)}, {window}: {exchange_text(result, damage=False)}.')
        point = self.benchmark.at(seconds) if self.benchmark is not None else None
        native = point_army(point)
        if native is not None:
            lines.append(f"Native QuantBot by {clock(point['seconds'])}: {exchange_text(native, damage=False)}; "
                         f"ground waves {number(point.get('waves'))}.")
        return lines

    def unit_types(self, state):
        """informed-v2: each combat type's record since 0:00 beside the share of army value QuantBot's mix gives it now."""
        results = state.get('unit_results') or {}
        mix = (state.get('partner') or {}).get('unit_mix') or {}
        targets = {slot['item']: slot for slot in mix.get('slots') or () if slot['available']} if mix.get('ready') else {}
        if not results and not targets:
            return []
        held = Counter({int(key): row['alive_value'] for key, row in results.items()})
        for builder in state.get('builders') or ():
            if builder['item'] != CONSTRUCTION_YARD:
                for order in builder.get('queue') or ():
                    if order['item'] in self.combat:
                        held[order['item']] += order.get('cost') or 0
        # Shares count the types QuantBot's mix covers (vehicles and aircraft), as its own production does.
        shared = set(targets) or set(held)
        total = sum(held[item] for item in shared)

        def percent(share):
            return '-' if share is None else f'{share:.0%}'

        lines = ['UNIT TYPES (your combat units since 0:00; "Army now" is the share of your army and queued units by '
                 'value; "QuantBot" is the share its own build code would give the type now, from these results; '
                 '"Score" is its measure of a type, credited damage per credit lost):',
                 '| Type | Built | Alive | Lost | Value lost | Value destroyed | K/D by value | Damage dealt | Score '
                 '| Army now | QuantBot |', '|' + '---|' * 11]
        rows, gaps = [], []
        for item in {int(key) for key in results} | set(targets):
            row, slot = results.get(str(item)) or {}, targets.get(item)
            share = held[item] / total if total and item in shared else None
            target = slot['target_bps'] / 10000 if slot else None
            if share is not None and target is not None:
                gaps.append((target - share, self.name(item), share, target))
            lost, killed = row.get('lost_value') or 0, row.get('killed_value') or 0
            score = f"{slot['score'] / 1e6:.2f}" if slot else '-'
            rows.append(((-target if slot else 1, -lost, item),
                         f"| {self.name(item)} | {number(row.get('built') or 0)} | {number(row.get('alive') or 0)} | "
                         f"{number(row.get('lost') or 0)} | {number(lost)} | {number(killed)} | {kd_ratio(killed, lost)} | "
                         f"{number(row.get('damage_value') or 0)} | {score} | {percent(share)} | {percent(target)} |"))
        lines += [text for _, text in sorted(rows)]
        if not targets:
            return lines + ["QuantBot's mix has no type yet: none of your factories can build one."]
        text = ("QuantBot's mix is learning from these results" if mix.get('learning') else
                "QuantBot's mix is still its starting mix: it learns once your units have dealt 3,000 credits of damage")
        if mix.get('anti_air_floor_bps'):
            text += f"; Launchers keep at least {percent(mix['anti_air_floor_bps'] / 10000)} while enemy aircraft are visible"
        lines.append(text + '.')
        under = [f'{name} {percent(share)} of {percent(target)}' for gap, name, share, target in sorted(gaps, reverse=True)[:3]
                 if gap >= 0.05]
        over = [f'{name} {percent(share)} for {percent(target)}' for gap, name, share, target in sorted(gaps)[:3]
                if gap <= -0.05]
        if under:
            lines.append('Furthest below its share: ' + '; '.join(under) + '.')
        if over:
            lines.append('Furthest above its share: ' + '; '.join(over) + '.')
        return lines

    def combat_page(self, state, heading):
        """combat.md: the army's game wave by wave, every PERIOD_MINUTES and by unit type, beside native QuantBot."""
        management = state.get('management') or {}
        record = management.get('army_record')
        if record is None:
            return f'{heading}\n\nNo army record was kept in this game.\n'
        waves, raids = management.get('waves') or [], management.get('raids') or []
        ordered = sum(bool(wave.get('ordered')) for wave in waves)
        lines = [heading, '', 'Combat units only: harvesters, carryalls, MCVs and turrets are left out. K/D by units is '
                 'units killed over units lost; by value it is enemy value destroyed over army value lost.', '',
                 f"Whole game, to {clock(state['seconds'])}: {exchange_text(record)}. Ground waves {len(waves)} "
                 f"({ordered} on your order); QuantBot airlift raids {len(raids)}."]
        series = self.benchmark.series if self.benchmark is not None else {}
        native = series.get('army')
        if native:
            lines.append(f"Native QuantBot in this seat, same game ({self.benchmark.outcome()}): "
                         f"{exchange_text(native)}. Ground waves {len(series.get('waves') or [])}; airlift raids "
                         f"{len(series.get('raids') or [])}.")
        lines += ['', '## Waves', '', 'Each wave from its launch until the next one left.', ''] + wave_table(waves, record)
        if native and series.get('waves'):
            lines += ['', "Native QuantBot's waves:", ''] + wave_table(series['waves'], native)
        lines += ['', f'## Every {PERIOD_MINUTES} minutes', '',
                  '| Minutes | Units killed | Buildings killed | Value destroyed | Units lost | Value lost | K/D by value '
                  '| Native K/D by value |', '|' + '---|' * 8]
        for start in range(0, int(state['seconds'] // 60) + 1, PERIOD_MINUTES):
            stop = start + PERIOD_MINUTES
            before = point_army(self.own_points[start]) if start < len(self.own_points) else None
            if before is None:
                continue
            after = point_army(self.own_points[stop]) if stop < len(self.own_points) else None
            change = army_change(after or record, before)
            native_kd = '-'
            if self.benchmark is not None:
                first = point_army(self.benchmark.at(start * 60))
                closing = self.benchmark.at(stop * 60 if after else state['seconds'])
                closing = point_army(closing) if closing is not None else native
                if first is not None and closing is not None:
                    gained = army_change(closing, first)
                    native_kd = kd_ratio(gained['killed_value'], gained['lost_value'])
            lines.append(f"| {start}:00 to {clock(stop * 60) if after else clock(state['seconds'])} | "
                         f"{number(change['kills'])} | {number(change['buildings_killed'])} | "
                         f"{number(change['killed_value'])} | {number(change['lost'])} | {number(change['lost_value'])} | "
                         f"{kd_ratio(change['killed_value'], change['lost_value'])} | {native_kd} |")
        combat_names = {self.name(ident) for ident in self.combat}
        native_units = {row['name']: row for row in series.get('units') or () if row['name'] in combat_names}
        compare = bool(native_units)
        lines += ['', '## By unit type', '']
        if compare:
            lines += ['Native built and Native units killed: what native QuantBot built of each type in this seat in the '
                      'same game, and the units those killed.', '']
        lines += ['| Type | Built | Lost | Value lost | Units killed | Buildings killed | Value destroyed | K/D by value '
                  '| Damage dealt HP | Damage taken HP |' + (' Native built | Native units killed |' if compare else ''),
                  '|' + '---|' * (12 if compare else 10)]
        stats = (state.get('unit_stats') or {}).get('types') or {}
        dealt, taken = management.get('combat_types') or {}, management.get('damage_taken') or {}
        rows = []
        for key in set(stats) | set(dealt) | set(taken):
            if int(key) not in self.combat:
                continue
            name = self.name(int(key))
            stat, hit, hurt = stats.get(key) or {}, dealt.get(key) or {}, taken.get(key) or {}
            lost = (stat.get('lost') or 0) * (stat.get('price') or 0)
            killed = hit.get('killed_value') or 0
            row = (f"| {name} | {number(stat.get('built'))} | {number(stat.get('lost'))} | "
                   f"{number(lost)} | {number(hit.get('kills') or 0)} | {number(hit.get('buildings_killed') or 0)} | "
                   f"{number(killed)} | {kd_ratio(killed, lost)} | {number(hit.get('damage_hp') or 0)} | "
                   f"{number(hurt.get('damage_hp') or 0)} |")
            if compare:
                theirs = native_units.pop(name, None) or {}
                row += f" {number(theirs.get('built', 0))} | {number(theirs.get('kills', 0))} |"
            rows.append((-(killed + lost), name, row))
        for name, theirs in native_units.items():  # types only native QuantBot built
            rows.append((0, name, f"| {name} | 0 | 0 | 0 | 0 | 0 | 0 | n/a | 0 | 0 | {number(theirs['built'])} | "
                                  f"{number(theirs['kills'])} |"))
        lines += [row for _, _, row in sorted(rows)] or ['No combat unit was built, lost or credited.']
        return '\n'.join(lines) + '\n'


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
    text = (f"credits {number(metrics['credits'])}, income {number(metrics['income'])}/min, harvesters {metrics['harvesters']}, "
            f"refineries {metrics['refineries']}, army {number(metrics['army_value'])}, buildings {metrics['buildings']}, "
            f"Construction Yards {metrics['construction_yards']}, enemy army {number(metrics['enemy_army_value'])}, "
            f"enemy buildings {metrics['enemy_buildings']}, posture {metrics['posture']}")
    if 'waves' in metrics:
        text += (f", waves launched {number(metrics['waves'])}, enemy harvesters {metrics['enemy_harvesters']}, "
                 f"enemy refineries {metrics['enemy_refineries']}")
        if metrics.get('army_kills') is not None:
            text += (f", army destroyed {number(metrics['army_killed_value'])} (units killed "
                     f"{number(metrics['army_kills'])}) and lost {number(metrics['army_lost'])} units worth "
                     f"{number(metrics['army_lost_value'])}")
    return text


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

    def validate(self, response, *, now, deadline, required):
        """A reply's journal: the valid entries, and what was wrong with the others."""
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
        return dict(decisions=decisions, reviews=reviews, problems=problems)

    def commit(self, result, *, turn, metrics, fix=False):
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
        self.problems = (self.problems if fix else []) + result['problems']
        if result['problems']:
            self.write(dict(type='problems', turn=turn, problems=result['problems']))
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
            lines.append('Problems in your last reply (your valid orders were played, the parts named here were dropped): ' + '; '.join(self.problems[:4]))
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


class InterfaceFeedback:
    """The model's critiques of the interface and of QuantBot, kept in feedback.jsonl beside the game's other files.
    Nothing reads them back into a prompt, the journal or the score, and nothing here ever raises: a bad critique
    or a full disk costs the critique, never the orders it came with."""

    def __init__(self, path):
        self.path, self.records, self.seen = Path(path), [], set()
        with suppress(OSError):
            self.path.unlink()  # A restarted game keeps only its own critiques, as the journal does.

    @staticmethod
    def critique(row):
        """The five bounded fields, or None when one is missing or wrong."""
        if not isinstance(row, dict) or any(
                not isinstance(row.get(key), str) or not row[key].strip() for key in FEEDBACK_LIMITS):
            return None
        entry = {key: clip(''.join(c if c.isprintable() else ' ' for c in row[key][:limit]), limit)
                 for key, limit in FEEDBACK_LIMITS.items()}
        if not all(entry.values()):
            return None
        entry['category'] = next((c for c in FEEDBACK_CATEGORIES if c.lower() == entry['category'].lower()), 'other')
        entry['severity'] = re.sub(r'[\s_]+', '-', entry['severity'].lower())
        return entry if entry['severity'] in SEVERITIES else None

    def add(self, row, *, turn, seconds):
        """Keep one critique; turn and seconds are the harness's own, from the state the model answered."""
        if len(self.records) >= MAX_FEEDBACK:
            return
        entry = self.critique(row)
        if entry is None:
            return
        same = ' '.join(re.findall(r'\w+', entry['obstacle'].casefold())) or entry['obstacle']
        if same in self.seen:
            return
        self.seen.add(same)
        self.records.append(dict(turn=turn, seconds=seconds, **entry))
        # Replace whole so a failed write leaves no torn line. The next critique retries this one too.
        with suppress(OSError):
            part = tempfile.NamedTemporaryFile('w', dir=self.path.parent, delete=False)
            try:
                with part:
                    for record in self.records:
                        part.write(json.dumps(record, separators=(',', ':')) + '\n')
                os.replace(part.name, self.path)
            finally:
                Path(part.name).unlink(missing_ok=True)


class Waker:
    """Informed wake rules inside a decision window."""

    def __init__(self):
        self.notified = set()

    def reason(self, state, start, elapsed, standing, previous):
        if any(alert['event'] == 'wave_launched' and not alert.get('ordered') for alert in state.get('alerts') or ()):
            return 'quantbot_wave_launched'  # informed-v2 only: the engine raises this alert for revision 2
        # Use existing advance boundaries. One early alert on new contact, with a cooldown.
        def near_air(snapshot):
            assets = [b['at'] for b in snapshot.get('buildings',[]) if b['item']!=WALL] + [h['at'] for h in snapshot.get('harvesters',[])]
            return any(u['item'] in ORNITHOPTERS and u.get('hp', 1) > 0 and any(distance(u['at'],a)<=25 for a in assets) for u in snapshot.get('enemy_units',[]))
        confirmed=any(hit['cycle']>start['cycle'] for hit in state.get('management',{}).get('ornithopter_hits',[]))
        if confirmed and elapsed>=5 and state['seconds']-getattr(self,'hit_wake',-100)>=30:
            self.hit_wake=state['seconds']
            return 'ornithopter_strike'
        if elapsed>=10 and state['seconds']-getattr(self,'last_air',-100)>=60 and near_air(state) and not near_air(start):
            self.last_air=state['seconds']
            return 'ornithopter_approaching'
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

REFLECTION_MEMORY_RULES = """Rules for strategy_memory. The harness keeps every earlier round's result above your memory; do not restate them.
1. Change at most 3 things from the previous strategy memory. List them first as CHANGE 1 to CHANGE 3, each with the
   evidence behind it. Round 1 has no earlier memory: write the first one.
2. Mark every claim [checked] when a round's numbers or a decision verdict confirmed it, or [unchecked] while it is
   untested. Delete claims the logs refuted.
3. Delete anything that contradicts the manual or brief.md: they state the real rules of this game.
4. When the round showed the benchmark, every claim about the opening, the economy, factories or the unit mix cites
   what native QuantBot did in this seat in the same game: a number at a minute from benchmark, or a type's Native
   built and Native units killed from combat.md (for example "native: 10 Heavy Factories by 6:00"). A claim that departs
   from native's choice also names the round whose numbers beat it; without one it stays [unchecked].
5. End with "TEST NEXT ROUND:" and at most 5 assumptions, each naming the number that would confirm it.

"""
REFLECTION_RULES = """INFORMED SERIES. Each round-N/ folder also holds brief.md (the rules sheet, tech tree and initial
conditions of that round), decision-summary.md (every decision journalled in the game: what, why, the assumptions and
expected numbers, and the later verdicts), quantbot.md (what QuantBot's army did: attack checks and why they were
deferred, launches, your army orders, defence), losses.md (what was lost, interval by interval, beside the economy)
and, when the benchmark was shown, benchmark.json (native QuantBot alone building in this seat in the same game). The
prompt carries the latest round's pages as decision_summary, quantbot, losses and benchmark, and the manual as manual.

""" + REFLECTION_MEMORY_RULES
REFLECTION_RULES_V2 = """INFORMED SERIES. Each round-N/ folder also holds brief.md (the rules sheet, tech tree and initial
conditions of that round), decision-summary.md (every decision journalled in the game: what, why, the assumptions and
expected numbers, and the later verdicts), quantbot.md (what QuantBot's army did: attack checks and why they were
deferred, launches, your attack orders, defence), combat.md (what your army killed and lost: the whole game, wave by
wave, every 5 minutes and by unit type, beside native QuantBot's waves), losses.md (what was lost, interval by
interval, beside the economy) and, when the benchmark was shown, benchmark.json (native QuantBot alone building in
this seat in the same game). The prompt carries the latest round's pages as decision_summary, quantbot, combat, losses
and benchmark, and the manual as manual.

""" + REFLECTION_MEMORY_RULES

ARMY_EVENTS = {'attack_schedule', 'attack_deferred', 'ground_hunt', 'launcher_wave_resumed', 'airlift_raid',
               'defence_response', 'defence_declined', 'base_scramble', 'structure_lost', 'unit_lost'}
LAUNCHES = (('ground_hunt', 'ground attacks'), ('launcher_wave_resumed', 'launcher waves resumed'),
            ('airlift_raid', 'airlift raids'))
PERIOD_MINUTES = 5
REFLECTION_BENCHMARK = (('refineries', 'refineries'), ('harvesters', 'harvesters'), ('income', 'income/min'),
                        ('army_value', 'army value'), ('buildings', 'buildings'), ('enemy_buildings', 'enemy buildings'))
REFLECTION_BENCHMARK_V2 = (('refineries', 'refineries'), ('harvesters', 'harvesters'), ('income', 'income/min'),
                           ('credits', 'credits'), ('army_value', 'army value'), ('army_value_built', 'army built'),
                           ('army_value_lost', 'army lost'), ('army_killed_value', 'enemy value destroyed'),
                           ('waves', 'waves'), ('enemy_harvesters', 'enemy harvesters'),
                           ('enemy_refineries', 'enemy refineries'), ('enemy_buildings', 'enemy buildings'))


def bounded(text, limit):
    if len(text) <= limit:
        return text
    return text[:limit - 60].rsplit('\n', 1)[0] + '\n- (cut to fit; the full page is in the round folder)\n'


def quantbot_page(attempt_dir, round_number, score, revision=1):
    """What QuantBot's army did for the seat's house, from its seat summary or decision log."""
    house, strategy = score.get('house'), {}
    counts, deferred, periods, first = Counter(), Counter(), defaultdict(Counter), {}
    summary = (score.get('management') or {}).get('quantbot_summary')
    if isinstance(summary, dict):
        strategy = summary.get('strategy') or {}
        counts.update({key: int(value) for key, value in (summary.get('counts') or {}).items()})
        deferred.update({key: int(value) for key, value in (summary.get('deferred') or {}).items()})
        first.update(summary.get('first') or {})
        for period, rows in (summary.get('periods') or {}).items():
            periods[int(period)].update({key: int(value) for key, value in (rows or {}).items()})
        has_log = True
    else:
        logs = sorted((attempt_dir / 'game' / 'profile' / 'ai-decisions').glob('*/events.jsonl'))
        has_log = bool(logs)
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
    if not has_log:
        return '\n'.join(lines + ['No QuantBot decision log was recorded for this round.']) + '\n'
    directive = (score.get('partner') or {}).get('army_directive') or {}
    launches = ', '.join(f'{label} {counts[event]}' + (f' (first at {clock(first[event])})' if event in first else '')
                         for event, label in LAUNCHES)
    lines += [f"QuantBot ran the army, defence and harvesters with strategy mix {strategy.get('mix', 'unknown')}, "
              f"tempo {strategy.get('tempo', 'unknown')}.",
              f"Attack checks: {counts['attack_schedule']} scheduled, {counts['attack_deferred']} deferred "
              f"(reasons: {counts_text(deferred)}). Launches: {launches}.",
              (f"Your army orders: attack {directive.get('attacks_ordered', 0)} "
               f"(launched {directive.get('attacks_launched', 0)})." if revision > 1 else
               f"Your army orders: attack {directive.get('attacks_ordered', 0)} (launched {directive.get('attacks_launched', 0)}), "
               f"retreat {directive.get('retreats_ordered', 0)}; mode at the end: {directive.get('mode', 'auto')}."),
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


def benchmark_text(data, revision=1):
    """The round beside the native control game at the benchmark minutes; empty when it was not shown."""
    columns = REFLECTION_BENCHMARK_V2 if revision > 1 else REFLECTION_BENCHMARK
    control = data.get('control')
    if not control:
        return ''
    rows = {row['minute']: row for row in data.get('minutes') or ()}
    lines = [f"Native QuantBot alone in this seat, same game: {control.get('outcome')} at {clock(control.get('seconds'))}. "
             'Each cell is you / native.', '',
             '| Minute | ' + ' | '.join(label for _, label in columns) + ' |',
             '|---|' + '---|' * len(columns)]
    for minute in BENCHMARK_MINUTES:
        row = rows.get(minute)
        if row is None:
            break
        own, native = row['agent'], row['control']
        lines.append(f'| {minute} | ' + ' | '.join(
            f"{number(own.get(key))} / {number(native.get(key)) if native else 'ended'}"
            for key, _ in columns) + ' |')
    return '\n'.join(lines) + '\n'


def round_pages(attempt_dir, folder, round_number, score, timeline, revision=1):
    """Write the informed pages of one finished round into folder; return their file names."""
    names = []
    for name, text in (('quantbot.md', quantbot_page(attempt_dir, round_number, score, revision)),
                       ('losses.md', losses_page(round_number, timeline))):
        (folder / name).write_text(text, encoding='utf-8')
        names.append(name)
    for name in ('decision-summary.md', 'brief.md', 'benchmark.json', 'combat.md'):
        source = attempt_dir / name
        if not source.is_file():
            continue
        if name == 'benchmark.json' and 'control' not in json.loads(source.read_text(encoding='utf-8')):
            continue  # the benchmark was not shown in this round
        shutil.copyfile(source, folder / name)
        names.append(name)
    return names


def latest_pages(folder, revision=1):
    """The latest round's informed pages and the manual, bounded, for the reflection prompt."""
    def page(name, limit):
        path = folder / name
        return bounded(path.read_text(encoding='utf-8'), limit) if path.is_file() else ''
    pages = dict(decision_summary=page('decision-summary.md', 9000), quantbot=page('quantbot.md', 5000),
                 losses=page('losses.md', 6000), manual=page('brief.md', 10 ** 6).split(PAGES_TITLE)[0] or manual_text(revision))
    if revision > 1:
        pages['combat'] = page('combat.md', 8000)
    if (folder / 'benchmark.json').is_file():
        pages['benchmark'] = benchmark_text(json.loads((folder / 'benchmark.json').read_text(encoding='utf-8')), revision)
    return pages
