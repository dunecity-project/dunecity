#!/usr/bin/env python3
"""Outside-the-LLM turn loop, with explicit CLI or direct-API model calls."""
import argparse
from collections import Counter, deque
from contextlib import suppress
import functools
from itertools import islice
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time
from agent_seat import NativeShutdownError, arguments, game_from_args, request_bytes
import agent_seat_platform
from agent_seat_report import ManagementReport, compact_state, picture, summary
from agent_seat_watch import write_watch_page

HARNESS_REVISION = 'cadence-v2'
MAX_ANALYST_BYTES = 4000
MAX_PRIOR_MEMORY_BYTES = 14000
# The informed seat reads the last complete JSON object holding this key, so prose around a reply is tolerated.
TOLERANT_JSON_KEY = None
# Engines called over HTTP inside the planner thread: no model process to start or kill. chatgpt (a
# ChatGPT plan's) needs a sign-in, so only dunecity-agent's play starts it.
API_ENGINES = ('minimax', 'anthropic', 'openai', 'chatgpt')


def read_prior_memory(path):
    text = Path(path).read_text(encoding='utf-8')
    if len(text.encode('utf-8')) > MAX_PRIOR_MEMORY_BYTES:
        raise ValueError(f'Prior memory exceeds {MAX_PRIOR_MEMORY_BYTES} UTF-8 bytes')
    return text


def read_analyst_brief(path):
    text = Path(path).read_text()
    if not text.strip() or len(text.encode()) > MAX_ANALYST_BYTES:
        raise ValueError('Analyst brief must be nonempty and at most 4000 UTF-8 bytes')
    return text


INSTRUCTIONS = """You are DuneCity's economy and production planner. QuantBot moves the army,
defends and drives harvesters. You choose EVERY building, unit, upgrade and research item.
Only issue orders for actual owned builder IDs and items in that builder's options.
EVERY order, including move_plan, cancel, repair and research, requires "builder":ID.

Orders (numeric IDs, coordinates [x,y]):
plan: {"op":"plan","builder":ID,"item":ITEM,"at":[x,y]}
queue: {"op":"queue","builder":ID,"item":ITEM}
repeat: {"op":"repeat","builder":ID,"item":ITEM,"enabled":true} (or false to stop).
Only supports_repeat options accept it; disabling repeat does not cancel an already queued item.
move_plan: {"op":"move_plan","builder":ID,"plan_id":PLAN,"at":[x,y]}
cancel: {"op":"cancel","builder":ID,"plan_id":PLAN} or {"op":"cancel","builder":ID,"item":ITEM}
reorder_plans: {"op":"reorder_plans","builder":ID,"plan_ids":[ALL_PLAN_IDS_IN_ORDER]}
upgrade, repair, sell, research, dispatch: {"op":"OP","builder":ID}.
Yards use plan, factories queue units. Research needs an owned Research Lab.
Starport queues need dispatch. No army/movement orders. Every order is revalidated by the engine.

State: power=[produced,required]; unit_cap=[used,limit]; city zones=[R,C,I].
progress_credits is paid credits, NOT percent. base_seconds assumes full-health production.
Queues and plans PERSIST: do not repeat an existing order. Unfunded plans wait for income.
committed_credits is remaining quoted work, NOT escrow or a second balance to spend.
State values override recalled static prices, prerequisites and times from other builds/mods.
Offered sites belong to THAT item at THIS turn; two individually legal sites may overlap.
Choose non-overlapping footprints; don't copy a Windtrap site for a Refinery. Read previous
order receipts and fix rejected fields/sites rather than repeating them. A blocked plan may
need move_plan or cancel; accepted does not mean completed. Do not waste yards on concrete spam.
Low building HP alone does not prove an attack: bare-rock construction can start damaged.

Stefan's rules: Refineries are best by the sand with no road between, but need not touch it. Do not build under fire
(repairing existing buildings under fire is allowed). Only Rocket Turrets may be within enemy
Rocket Turret range, and only where at most ONE enemy Rocket Turret reaches the site.
Prioritize a functioning income source and power; consider harvester/refinery throughput,
storage headroom, finite affordable queues, idle producers and a military mix QuantBot can use.
Commander/bottleneck fields are observations or labelled policy hints, not extra authority.
Combat return is a noisy sample, not a strength score. Never treat a hypothesis as a rule.

Reply ONLY a JSON object, no markdown or prose:
{"game_id":"COPY_EXACTLY","turn_id":COPY_EXACTLY,"orders":[],"notes":"short next-step plan"}
At most 64 orders; [] is valid. turn_id may jump after coalesced wakes: copy it, never guess.
Optional notes (ideally under 400 characters, maximum 4000) replace your per-game notes file,
which returns next turn. Record intended next investment and what a rejection taught you.
State measurable goals in notes. Optionally also return "goals":[{"metric":"refineries",
"target":8}] for native progress checks next turn. Metrics: refineries, harvesters,
income_per_minute (game mean), army_value (surviving), army_value_built. These are your
own targets, not engine requirements; omit goals to keep them or use [] to clear them.
"""

ECONOMY_GUIDANCE = """Do not confuse spare refinery bays with adequate income: empty unload capacity earns nothing.
Compare delivered income and income per harvester-minute, not just cargo or bank balance.
Short interval income is lumpy; use cumulative income and observed trip/exposure data too.
The reference is one measured control game, NOT an engine requirement or an optimal target.
In vanilla, a completed refinery supplies a harvester subject to the harvester cap: expanding
refineries can buy both income fleet and unloading/storage. Verify the current mod and state.
Early positive cash flow can fund further legal refineries and power before sustained military
spending. A long military queue can consume all future income and starve an economic plan.
Use finite queues and revise priorities explicitly; do not wait for every bay to be occupied.
Avoid upgrading idle factories or buying surplus power while income is the binding constraint.
Production speed does NOT depend on power balance in this engine. Do not wait for enough
power before queuing units or treat a power shortage as a factory-production bottleneck.
Producer health DOES scale build speed. Repairing a damaged factory can restore throughput;
repairing a damaged Windtrap restores output without spending a yard slot on another one.
Power may matter to other systems; it is not a reason to starve income or military queues.
unit_cap limit 0 means UNLIMITED, not zero permitted units. Each option's at_unit_cap
is the authoritative current cap check; do not wait for a positive global limit.
Offered Refinery sites ALREADY pass the native rules, by the sand or inland; do not
defer a legal offered site because you cannot separately inspect its terrain.
Record in notes your next income investment and its trigger.
"""

MILITARY_GUIDANCE = """Compare ground strength and enemy turrets before deciding whether to invest in more income,
keep combat factories busy, or request a wave. A Repair Yard can hold up QuantBot's own
attack. You can request an attack without one. ATTACK OPTION highlights estimated ground
candidates worth at least 25% more than the strongest individual enemy army when the current
minimums appear met. Account for allies, defences and distance. Check last_result next turn.
"""

PLANNING_GUIDANCE = """
Win the scenario before match.deadline_seconds. A time limit is NOT a win. Use remaining
game time to choose investments that can repay and field an army before that deadline.
""" + ECONOMY_GUIDANCE

# A game a player started (dunecity-agent play): named opponents and no deadline. The game's own
# pages (agent_seat_informed.hosted_brief) follow these instructions in the system prompt.
DEPLOYMENT_GUIDANCE = """
LIVE OPENING: send the build order WITH deployment in your first reply. Example (replace U, X, Y,
A and B with numbers from STATE):
{"orders":[{"op":"deploy","unit":U}],"standing_plan":[{"mcv":U,"orders":[
{"op":"upgrade","to":1},{"op":"plan","item":18,"at":[X,Y]},{"op":"plan","item":10,"at":[A,B]}]}]}.
Use your own sequence and sites. Plan several funded steps, including further Refineries if useful.
mcvs[].future_sites previews sites around that MCV's future yard. builders[].future_sites previews
locked buildings for an existing yard (use builder ID). Different items' sites can overlap. Check size
and use distinct footprints. Use previews only in standing_plan. Include prerequisite steps yourself.
The yard waits for each upgrade to finish and each item to unlock, then rechecks the exact site.
If using a yard upgrade for 2x2 concrete, put it BEFORE the building in the plan. Ordering both
directly can reserve four single slabs. Do not repeat work in queues or outstanding standing plans.
"""

HOSTED_GUIDANCE = """
Win the game by defeating every house in match.opponents, as match.objective says. There is no
time limit and the game never waits for you: choose investments that repay and field an army that wins.
You are the house's only builder. QuantBot drives harvesters, moves and fights with the army, repairs
buildings an enemy damages, sends damaged vehicles to a Repair Yard and fires the Palace. It never
builds, upgrades or queues anything: "defence" in partner.ownership means its units fight off attacks.
Turrets, the Repair Yard, upgrades and every other building exist only if you order them.
ECONOMY decides this game. QuantBot at Hard and Brutal out-produces its enemies: it spends its first
credits on Refineries and city zones, its producers never wait for orders, and its growing income
buys more Refineries, Construction Yards, factories and zones until its city's tax adds thousands of
credits a minute after about 20 minutes and its army outnumbers yours many times over. Each turn
opens with an ECONOMY CHECK computed from STATE: your Harvesters, Refineries, Construction Yards,
factories, army and city beside the enemy's in sight, what a Harvester and a zone earn and repay,
power, your first Rocket Turrets and storage, a yard held up by a finished building it cannot place,
waiting credits, the Heavy Factories an income above your factories' spending would keep building,
producers beside what QuantBot's own rules would run, and the producers whose work runs out before
your next orders land.
QuantBot Hard's own opening from 2,000 credits: a Windtrap, three Refineries by 2 minutes, two more
Windtraps, two Construction Yard upgrades by 3 minutes, four zones, an Outpost and two Rocket Turrets
by 5 minutes, five Refineries by 6 minutes, a Police Station, eight Refineries by about 8 minutes,
then the Light and Heavy Factories, an MCV at about 10 minutes and only then the Repair Yard; its
starting army and the turrets defend it meanwhile. Brutal opens the same way and owns twelve
Refineries by 10 minutes. Out-produce it:
- Refineries first. Each brings a free Harvester, the cheapest income you can buy. From the first
  Windtrap on, plan Refineries at their offered sites, which rank nearest spice first, several in a
  turn, and keep adding them until you own as many as the enemy.
- City from about 3 minutes: zones pay tax. Place Residential, Commercial and Industrial zones (items
  20, 21 and 22: 100 credits, 2x2) at their offered sites, about two Residential to each Commercial
  and Industrial, and a Police Station (item 26) once four zones stand. Every building placed gets a
  ring of road, so zones placed side by side share one network. Refineries, factories, the Repair
  Yard and Industrial zones pollute the ground within five tiles, where Residential and Commercial
  zones grow slowly or not at all. Offered sites keep the two more than five tiles apart where they
  can, as QuantBot's own placement does; keep them apart when you choose a site yourself.
  Every zone loses population whenever your buildings need more power than you make, and zones draw
  more as they grow: order the power the CHECK asks for before other buildings. Add zones each turn
  while the CHECK shows city demand, and the civic building it names when demand is capped.
  QuantBot's city is where its late production comes from: in test games Hard placed about 30 zones
  between 15 and 20 minutes and 40 more by 25, and its tax rose from about 250 to 4,400 a minute.
- The Heavy Factory builds Harvesters: keep about three per Refinery while spice per harvester-minute
  holds up. A Harvester repays its price within minutes; QuantBot Hard and Brutal grow to dozens.
- Expand: an MCV (Heavy Factory level 1) deploys another Construction Yard, another building lane
  with room for Refineries and zones by fresh spice. QuantBot drives your MCV to an open site; deploy
  it there once can_deploy is true. In test games QuantBot Hard built MCVs at about 10, 13 and 18
  minutes and Brutal at about 17, 18 and 22, four yards in all.
- Spend what comes in: banked credits build nothing and full storage throws spice away. Once your
  income exceeds what your factories can spend, add Heavy Factories before credits pile up: the CHECK
  says how many your income would keep building, and how many Heavy Factories and Construction Yards
  QuantBot's own rules would run with your credits.
- Give each producer queued or planned work that lasts until your next orders land, as the ECONOMY
  CHECK measures.
- Army: in test games Hard attacked from about 11 minutes and Brutal from about 20, each wave larger
  than the last. Keep your army worth at least the enemy's in sight and at least twice what your
  Harvesters cost (QuantBot's own rule), and grow it as income grows; the CHECK compares the armies.
Options list what a producer can make NOW. The pages below say what every building and unit is for,
what each producer upgrade level unlocks in this game, and the full tech tree: an item needs every
building in Requires, house tech level Tech and its producer upgraded to level Upgrade.
{"op":"upgrade","builder":ID} buys the next level for upgrade_cost while can_upgrade is true. The
producer's own queue waits while it upgrades, which is soon repaid when the level unlocks what you need.
Where concrete is required, Construction Yard level 1 unlocks the 2x2 slab (Slab4, item 15): the yard
can lay four tiles in one step for the same price per tile. An early upgrade saves about 11 seconds
per Refinery on bare rock with automatic concrete and full funding. Level 2 unlocks the Rocket Turret
(R-Turret, item 12, tech level 6); QuantBot Hard and Brutal own two by 5 minutes. Heavy Factory levels
unlock the MCV, Launcher and Siege Tank. Buy an upgrade that unlocks an item you need: the advice below
against upgrading idle factories does not cover it.
At tech level 5 and above QuantBot keeps your army at home while you own no Repair Yard (Repair, item
11; hold reason repair_prerequisite). Once one stands, QuantBot sends the army at the enemy base as
soon as it judges it ready, and an attack at parity into turrets throws it away. Build the Repair Yard
once your army is worth about twice the enemy army in sight, as the ECONOMY CHECK compares them.
Only Rocket Turrets, Launchers and Troopers can hit aircraft; enemy Ornithopters strike a base
without them unopposed. By 5 minutes, and at once when the enemy has a Hi-Tech Factory, prepare before
they come: take a Construction Yard to level 2, then put Rocket Turrets by your yards, refineries and
factories, and keep some Launchers in the army. When a
turn opens with ENEMY AIRCRAFT IN SIGHT, order what you still lack of this first.
A Harkonnen or Sardaukar Palace fires the Death Hand, a missile that wrecks everything within
about two tiles of where it lands: keep your yards, factories and refineries apart.
""" + ECONOMY_GUIDANCE

DEEP_QUEUE_GUIDANCE = """
Target: no producer idle through lack of agent orders. Plan several legal non-overlapping
buildings ahead and queue up to ten desired units per producer in one turn, even if unfunded.
The batch limit is 64 orders, not one per producer. Native queues persist. Prefer
{"op":"repeat","builder":ID,"item":ITEM,"enabled":true} for sustainable continuous unit
production where supports_repeat is true; disable it explicitly when priorities change.
Deep military queues must not starve the refinery/power investments needed to fund them.
"""

STANDING_GUIDANCE = """
In addition to orders, return "standing_plan":[{"builder":ID,"repeat":false,"orders":[
{"op":"upgrade","to":LEVEL},{"op":"queue","item":ITEM,"count":N},{"op":"plan","item":ITEM,"at":[x,y]}]}].
Keep EVERY producer's plan filled with work you can FUND, choosing the mix yourself.
One plan holds up to 20 orders and 40 units or buildings in total, so plan several minutes ahead. Join identical
units with count, e.g. {"op":"queue","item":36,"count":10}, not ten repeated objects. Count is
private shorthand, not a native order field; the loop emits one item at each idle boundary.
{"op":"upgrade","to":2} is a step in a plan: the loop upgrades that producer until it is at
level 2, waiting for the cash, and then goes on with the next order. One plan can hold
"upgrade to 2, then 5 Launchers".
"repeat":true starts the queue orders of that plan again whenever they are finished, until you
replace the plan. Upgrades and building sites are not repeated.
A factory that does not exist yet can have its plan now: {"new":4,"repeat":true,"orders":[...]}
is what every Heavy Factory finished from now on starts with. "new" takes 1 Barracks, 4 Heavy
Factory, 5 Hi-Tech, 7 Light Factory, 16 Starport or 19 WOR, with queue and upgrade orders only. Give
it together with the order for the factory. Clear that template with {"new":4,"orders":[]}.
A Starport's plan buys its units in order, as far as stock and cash go, each time the port is open, and
dispatches them at once; the rest follows in later shipments. "max_price" on such an order skips a dearer
quote: {"new":16,"orders":[{"op":"queue","item":31,"count":6,"max_price":330},{"op":"queue","item":27}]}.
Plans are future intentions, not paid escrow. A deep UNFUNDED queue only looks busy.
Budget all producers together against credits and measured delivered income; reserve the
next economic investment first. Refill/revise plans as funding, remaining time or goals
change. A shorter funded plan beats a long unaffordable one. For yards, plan the next
buildings at known legal non-overlapping sites; never invent sites or filler.
You may revise any producer's plan at every decision. Do not enable native repeat.
Included producers replace their plan. Omitted producers keep it. {"builder":ID,"orders":[]} clears one.
These are YOUR explicit future item/site decisions. The loop immediately executes the
next item when that producer becomes idle, without waiting for another model call.
It never selects items/sites, skips a rejected head, or silently changes your plan.
Read standing_plans, plans_for_new_factories and blocked reasons; revise stale sites or
unmet-prerequisite heads.
Already accepted native queues/plans are separate and persist until explicitly cancelled.
Use orders to start now and standing_plan for follow-ups. For example, an idle Light Factory with
Quads at 200 credits each, 11.52s per Quad and 600 spare credits can cover 30s with
{"orders":[{"op":"queue","builder":98,"item":36}],"standing_plan":[{"builder":98,"orders":[{"op":"queue","item":36,"count":2}]}]}.
Use live IDs and prices. Count work already in the queue and plan before ordering more.
"""

REALTIME_GUIDANCE = """
REAL TIME: the game does NOT pause while you think. STATE is a snapshot from when you were called.
PER-GAME CONTEXT realtime gives the game speed, the decision mode, the snapshot time, your think
limit and how many planners are deciding at once. Your orders apply when your reply arrives, each
revalidated against the game as it is then; a reply after the think limit is discarded.
Prefer orders that stay right when they land late: finite queues, offered sites, repairs.
Every second you think, the game moves on. In relay mode other planners work from earlier or later
snapshots: add only what your snapshot shows is missing and never duplicate listed queues or plans.
"""


def opponents(args):
    """Enemy houses of an explicit --scenario-sides roster that names its houses."""
    sides = getattr(args, 'scenario_sides', None)
    if not sides:
        return None
    entries = [entry.split(':') for entry in sides.split(',')]
    own = next((team for house, team, _ in entries if house == args.house), None)
    if own is None:
        return None
    return [dict(house=house, ai=player.replace('qBot', 'QuantBot ').replace('AIPlayer', 'AI Player '))
            for house, team, player in entries if team != own]


def mobile_orders(state):
    return state.get('partner',{}).get('ownership',{}).get('mcv_movement')=='agent'


def driver_notes(state, game):
    if not mobile_orders(state): return ''
    tips=[]
    for m in state.get('mcvs', []):
        if len(tips) >= 4: break
        if m.get('inside') or m.get('deploy_at'): continue
        if m.get('can_deploy'):
            tips.append(f"MCV #{m['id']} can deploy here.")
            continue
        for radius in (12,40):
            try:
                result=game.request('get_sites',unit=m['id'],limit=4,radius=radius)
            except ValueError:
                result={'sites': []}
                break
            if result['sites']: break
        sites=[s['at'] for s in result['sites']]
        tips.append(f"MCV #{m['id']} cannot deploy here. Legal sites near it {sites}.")
    if tips:
        if not any(b['item']==2 for b in state['builders']):
            tips.insert(0,"NO CONSTRUCTION YARD. You can recover by deploying an MCV. QuantBot will not move it for you.")
        tips.append('Choose a safe, distinct site. A site check does not guarantee a clear route. If it stops short and deploy_at clears, deploy here when can_deploy is true, or choose a different site. A new move cancels pending deployment.')
    return '\n'.join(tips)+'\n' if tips else ''


def correct_authority(text):
    text=text.replace('moves the army,\ndefends and drives harvesters.', 'moves the army and defends. You direct harvesters, repairs and MCVs.')
    text=text.replace('Only issue orders for actual owned builder IDs', 'Only issue production orders for actual owned builder IDs')
    text=text.replace('EVERY order except the army order,', 'Every order except army, deploy, return and move,')
    text=text.replace('EVERY order except the army directive,', 'Every order except army, deploy, return and move,')
    text=text.replace('QuantBot drives harvesters,', 'You can redirect harvesters. QuantBot')
    text=text.replace('defends and drives harvesters.', 'and defends. You own MCVs, repairs and harvester movement.').replace('no other army/movement orders','no other combat movement orders')
    text=text.replace('QuantBot retains MCV movement; deployment belongs to you.', 'You can also send the MCV to an offered site for automatic deployment.')
    text=text.replace('EVERY order, including','Every producer order, including').replace('defends with every unit','defends with every combat unit')
    text=text.replace('QuantBot drives the harvesters;', 'Harvesters can gather automatically. You can redirect them;')
    text=text.replace('QuantBot drives your MCV to an open site; deploy','You direct MCV movement; deploy')
    return '\n'.join('**QuantBot commands combat units and defence.** You issue MCV, harvester and repair orders. QuantBot may pull harvesters away from danger and handles Palace fire.' if line.startswith('**QuantBot controls everything that moves.') else
                     '- Check repairing before ordering a repair. Repairs compete for credits with ongoing production.' if line.startswith('- When an enemy damages one of your buildings, QuantBot') else line for line in text.split('\n'))


def driver_instructions():
    return """
Use direct unit orders without builder IDs for owned MCVs and harvesters only.
For an owned MCV with can_deploy=true, {"op":"deploy","unit":ID} deploys here. Otherwise use {"op":"deploy","unit":ID,"at":[x,y]} with a current offered site. The engine drives it there and attempts deployment. Recheck the result. Do not wait indefinitely for a stationary MCV to move.
{"op":"return","unit":ID} returns a loaded harvester to a refinery. {"op":"move","unit":ID,"at":[x,y]} redirects an MCV or harvester. Leave healthy routes alone. Never order a unit while inside a carrier or refinery. QuantBot controls all combat movement.
"""


def planning_view(state, args):
    view = observation_view(state, getattr(args, 'observation_detail', 6))
    if getattr(args, 'planning_guidance', 'tuned') == 'baseline':
        view = dict(view)
        view.pop('match', None)
        view['economy'] = {key: value for key, value in view['economy'].items()
                           if key not in ('mean_income_per_minute', 'harvester_seconds', 'spice_per_harvester_minute')}
        return view
    if getattr(args, 'planning_guidance', 'tuned') == 'hosted':
        return view  # The hosting game's own match block names the opponents and has no deadline.
    view = dict(view)
    deadline = args.minutes * 60
    skirmish = bool(getattr(args, 'skirmish', None) or getattr(args, 'custom_map', None))
    roster = opponents(args)
    total_rounds = getattr(args, 'total_rounds', None)
    round_num = getattr(args, 'round', None)
    if total_rounds and total_rounds > 1:
        if getattr(args, 'multi_map', False):
            objective = (
                f'Game {round_num} of {total_rounds} in a multi-map learning series ({args.minutes}-minute draw limit). '
                'Eliminate every opposing house to win — every game counts toward your final win rate. '
                f'A {args.minutes}-minute time_limit without elimination is a draw. '
                f"QuantBot {args.partner_difficulty} commands your army; you alone choose this house's builds."
            )
        else:
            objective = (
                f'Round {round_num} of {total_rounds} on this scenario ({args.minutes}-minute draw limit). '
                'Eliminate every opposing house to win — winning on an earlier round achieves a better benchmark score. '
                f'A {args.minutes}-minute time_limit without elimination is a draw; if you cannot win yet, survive as long as possible. '
                f"QuantBot {args.partner_difficulty} commands your army; you alone choose this house's builds."
            )
        if roster:
            objective += ' match.opponents lists the enemy houses and their AI.'
        if round_num and round_num > 1:
            if getattr(args, 'multi_map', False):
                objective += (' Your own post-game assessment and strategy memory from earlier game(s) are in '
                              'decision_context.play_knowledge — apply the transferable lessons to this map.')
            else:
                objective += (' Your own post-game assessment and strategy memory from earlier round(s) are in '
                              'decision_context.play_knowledge — apply what you learned and adapt.')
    else:
        objective = ('Eliminate every opposing house: destroy their bases until the native game declares victory. '
                     f'Income, surviving army and a time_limit are NOT wins. QuantBot {args.partner_difficulty} commands '
                     "your army; you alone choose this house's builds. match.opponents lists the enemy houses and their AI."
                     if roster else
                     'Eliminate the opposing house: destroy its base until the native game declares victory. '
                     'Income, surviving army and a time_limit are NOT wins. QuantBot commands both armies at '
                     "the same selected difficulty; you alone choose this house's builds." if skirmish else
                     'Win the scenario by defeating its opponents before the simulation deadline; time_limit is not a win.')
    view['match'] = dict(deadline_seconds=deadline, remaining_seconds=max(0, deadline - state['seconds']),
                         objective=objective)
    if getattr(args, 'loss_on_last_building', False):
        view['match']['objective'] += (' You lose as soon as your last building other than walls and parks is '
                                       'destroyed, even with units left.')
        view['match']['loss_on_last_building'] = True
    if state.get('match', {}).get('concrete_first'):
        view['match']['concrete_first'] = True
    if total_rounds:
        view['match'].update(round=round_num, total_rounds=total_rounds)
        prior_rounds = getattr(args, 'prior_rounds', None)
        if prior_rounds is not None:
            view['match']['prior_rounds'] = prior_rounds
    if getattr(args, 'describe_match', False):
        view['match'].update(map=args.skirmish or (args.custom_map.name if args.custom_map else f'campaign-balance/level-{args.level}'),
                             controlled_house=args.house, army_commander_difficulty=args.partner_difficulty,
                             enemy_difficulty=args.enemy_difficulty)
        if roster:
            view['match']['opponents'] = roster
            if args.scenario_sides:
                view['match'].pop('enemy_difficulty',None)
                view['builders'] = [dict(b) for b in view['builders']]
                for ship in view['builders']:
                    if 'shipment_awaits_dispatch' in ship and 'starport_can_order' not in ship:
                        ship['starport_can_order'] = bool(ship['shipment_awaits_dispatch'])
                        ship['shipment_awaits_dispatch'] = bool(ship['starport_can_order'] and ship.get('queue'))
                teams = {h:t for h,t,c in (r.split(':') for r in args.scenario_sides.split(','))}
                for r in roster:
                    r['team'] = teams[r['house']]
    if not skirmish and args.mod == 'vanilla' and args.level == 4:
        view['economy_reference'] = dict(source='single plain QuantBot control, seed 42, fog OFF, 20-minute limit',
                                         won_at_seconds=1091.088, mean_income_per_minute=972.59,
                                         final_refineries=8, final_harvesters=8, advisory=True)
    return view



def pace_model_start(path, spacing):
    """Serialize subscription request starts across games, without changing simulation time."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('a+') as clock:
        agent_seat_platform.lock(clock)
        clock.seek(0)
        prior = clock.read()
        delay = max(0, (float(prior) if prior else 0) + spacing - time.time())
        if delay:
            time.sleep(delay)
        clock.seek(0)
        clock.truncate()
        clock.write(str(time.time()))
        clock.flush()


# Agent/hook processes still running: a real-time game ends the calls whose replies can no longer land.
AGENT_PROCESSES = set()
AGENT_REGISTRY = threading.Lock()
AGENTS_ENDED = threading.Event()  # Set once a real-time game is over: no agent process starts after it.


def end_agent_processes(force=False):
    """Real time: the game is over. Stop every running agent process group (SIGTERM, or SIGKILL with
    force); none starts afterwards."""
    with AGENT_REGISTRY:
        AGENTS_ENDED.set()
        processes = list(AGENT_PROCESSES)
    for process in processes:
        agent_seat_platform.end(process, force)


def admitted_command(command, payload, stdout_path, stderr_path, timeout):
    start = time.monotonic()
    clock = os.environ.get('AGENT_SEAT_MODEL_CLOCK')
    if command[0] == 'omp' and clock:
        pace_model_start(clock, float(os.environ.get('AGENT_SEAT_MODEL_START_SPACING', '10')))
    cwd = None
    if command and command[0] == 'agy':
        # Keep Antigravity out of the game install folder or user workspace so it loads no project context.
        agy_cwd = Path(stdout_path).parent / 'agy-cwd'
        agy_cwd.mkdir(parents=True, exist_ok=True)
        cwd = str(agy_cwd)
    with stdout_path.open('wb') as stdout, stderr_path.open('wb') as stderr:
        with AGENT_REGISTRY:
            if AGENTS_ENDED.is_set():
                raise RuntimeError('The game ended before the agent started')
            process = subprocess.Popen(agent_seat_platform.command(command), cwd=cwd,
                                       stdin=subprocess.PIPE if payload is not None else subprocess.DEVNULL,
                                       stdout=stdout, stderr=stderr, **agent_seat_platform.NEW_GROUP)
            AGENT_PROCESSES.add(process)
        try:
            process.communicate(None if payload is None else payload.encode(), timeout=timeout)
            if process.returncode:
                raise RuntimeError(f'Agent/hook exited {process.returncode}; see {stderr_path}')
        finally:
            agent_seat_platform.end(process)
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                pass
            agent_seat_platform.end(process, force=True)
            process.wait()
            with AGENT_REGISTRY:
                AGENT_PROCESSES.discard(process)  # Only now: end_agent_processes still reaches a lingering group.
    if stdout_path.stat().st_size > 2 * 1024 * 1024:
        raise DecisionFormatError('Agent/hook response exceeds 2 MiB', None, None)
    try:
        return stdout_path.read_text(encoding='utf-8'), time.monotonic() - start
    except UnicodeDecodeError as error:
        raise DecisionFormatError('Agent/hook response is not UTF-8 text', None, None) from error


def run_command(command, payload, stdout_path, stderr_path, timeout):
    if command[0] != 'omp':
        return admitted_command(command, payload, stdout_path, stderr_path, timeout)
    command = [command[0], '--config', str(Path(__file__).with_name('agent-seat-omp.yml')), *command[1:]]
    clock = os.environ.get('AGENT_SEAT_MODEL_CLOCK')
    if not clock:
        return admitted_command(command, payload, stdout_path, stderr_path, timeout)
    started = time.monotonic()
    path = Path(clock)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.with_name(path.name + '.active').open('a') as active:
        agent_seat_platform.lock(active)
        raw, _ = admitted_command(command, payload, stdout_path, stderr_path, timeout)
    return raw, time.monotonic() - started


def run_cli(command, payload, stdout_path, stderr_path, timeout, engine):
    """run_command for a model CLI: one that exits non-zero after printing its own error (a usage limit,
    an expired login) raises that error, not only its exit status."""
    try:
        with agent_seat_platform.long_arguments(
                engine, command, payload, Path(stdout_path).with_suffix('.system-prompt.txt')) as (call, stdin):
            return run_command(call, stdin, stdout_path, stderr_path, timeout)
    except RuntimeError as failure:
        try:
            decode_reply(stdout_path.read_text(encoding='utf-8', errors='replace'), engine)
        except RuntimeError as reported:
            raise RuntimeError(f'{reported} ({failure})') from failure
        except (ValueError, OSError):
            pass
        raise


class DecisionFormatError(ValueError):
    def __init__(self, error, usage, model):
        super().__init__(str(error))
        self.usage, self.model = usage, model
        self.attempts = []


def parse_decision(text, usage, model):
    if not isinstance(text, str):
        raise DecisionFormatError('Agent decision must be JSON text', usage, model)
    try:
        return decision_json(text)
    except ValueError as error:
        raise DecisionFormatError(error, usage, model) from error


def reject_nonfinite(value):
    raise ValueError('Non-finite JSON number: ' + value)


def decision_json(text):
    """Unwrap one Markdown JSON fence, not prose or a guessed JSON substring (informed: the last keyed object)."""
    text = text.strip()
    if TOLERANT_JSON_KEY is not None:
        from agent_seat_informed import last_json_object, without_feedback
        value = last_json_object(text, TOLERANT_JSON_KEY)
        # A command's {"decision":{...}} wrapper has no turn_id of its own and is whole.
        if TOLERANT_JSON_KEY == 'turn_id' and (value is None or (
                TOLERANT_JSON_KEY not in value and not isinstance(value.get('decision'), dict))):
            value = without_feedback(text, TOLERANT_JSON_KEY) or value
        if value is None:
            raise ValueError('reply contains no complete JSON object')
        return value
    fenced = re.fullmatch(r'```(?:json)?\s*\n(.*?)\n```', text, re.DOTALL)
    value = json.loads(fenced.group(1) if fenced else text, parse_constant=reject_nonfinite)
    if not isinstance(value, dict):
        raise ValueError('Agent decision must be a JSON object')
    return value


def decode_reply(raw, engine):
    """Retain the provider's usage receipt; never estimate missing token counts."""
    if engine == 'command':
        response = parse_decision(raw, None, None)
        if 'decision' in response:
            decision, usage, model = response['decision'], response.get('usage'), response.get('model')
            if not isinstance(decision, dict):
                raise DecisionFormatError('Agent decision must be a JSON object', usage, model)
            return decision, usage, model
        return response, None, None
    if engine == 'claude':
        result = parse_decision(raw, None, None)
        if result.get('is_error'):
            raise RuntimeError('Claude Code reported an error: ' + str(result.get('result')))
        # Claude Code has small questions of its own answered by Haiku and lists that model as well: the one that played
        # is the one that cost the most.
        used = result.get('modelUsage') or {}
        model = result.get('model') or max(used, key=lambda name: used[name].get('costUSD') or 0, default=None)
        usage = result.get('usage')
        return parse_decision(result.get('result'), usage, model), usage, model
    if engine == 'antigravity':
        result = parse_decision(raw, None, None)
        status = result.get('status')
        if status not in (None, 'SUCCESS') or result.get('error'):
            raise RuntimeError('Antigravity reported an error: ' + str(result.get('error') or status))
        usage = result.get('usage')
        model = result.get('model')
        return parse_decision(result.get('response'), usage, model), usage, model
    response, usage, model, last_error = None, None, None, None
    for line in raw.splitlines():
        event = parse_decision(line, usage, model)
        if engine == 'codex':
            if event.get('type') == 'item.completed' and event.get('item', {}).get('type') == 'agent_message':
                response = parse_decision(event['item']['text'], usage, model)
            if event.get('type') == 'turn.completed':
                usage = event.get('usage')
                last_error = None
            if event.get('type') == 'error' and str(event.get('message')).startswith('Reconnecting...'):
                # Codex may recover internally and emit a complete response in this same stream.
                last_error = event['message']
                continue
            if event.get('type') in ('turn.failed', 'error'):
                failure = event.get('error')
                message = event.get('message') or (failure.get('message') if isinstance(failure, dict) else None)
                raise RuntimeError('Codex reported an error: ' + (message if isinstance(message, str) else json.dumps(event)))
        else:
            # OMP's JSON print stream carries complete assistant messages and their usage.
            message = event.get('message', {})
            if event.get('type') == 'message_end' and message.get('role') == 'assistant':
                if message.get('stopReason') in ('error', 'aborted'):
                    last_error = message.get('errorMessage') or message.get('stopReason')
                    continue  # OMP can emit a transient error before its own successful retry.
                text = ''.join(part['text'] for part in message.get('content', []) if part.get('type') == 'text')
                usage, model = message.get('usage'), message.get('model')
                response = parse_decision(text, usage, model)
    if engine == 'codex' and last_error:
        raise RuntimeError('Codex reconnect did not complete: ' + last_error)
    if response is None:
        if last_error:
            raise RuntimeError('OMP did not recover its provider error: ' + str(last_error))
        raise DecisionFormatError('CLI did not return a complete JSON decision; raw output is retained', usage, model)
    return response, usage, model


def observation_view(state, detail):
    """Ablate only the six new advisory groups; never truncate producers or action data."""
    if detail == 6:
        return state
    view = dict(state)
    if detail < 1:
        view['partner'] = {key: value for key, value in state['partner'].items() if key != 'readiness'}
    if detail < 2:
        view.pop('production_lanes', None)
        view.pop('production_time', None)
    if detail < 3:
        view.pop('unit_stats', None)
    if detail < 4:
        view.pop('fleet', None)
        view['refineries'] = [{key: value for key, value in row.items() if key not in ('bays', 'occupied_bays', 'unloading_bays')}
                              for row in state['refineries']]
    if detail < 5 and 'city' in state['economy']:
        city = {key: value for key, value in state['economy']['city'].items() if key not in ('demand', 'civic_demand_blocked_mask')}
        view['economy'] = dict(state['economy'], city=city)
    if detail < 6:
        view['builders'] = [dict(builder, queue=[{key: value for key, value in order.items()
                                                if key not in ('blocked_reason', 'blocked_since_cycle', 'blocked_seconds')}
                                               for order in builder['queue']]) for builder in state['builders']]
    return view


AGY_EFFORT_SUFFIXES = ('-none', '-low', '-medium', '-high', '-xhigh', '-max')
# A plan stays a plan: Google's paid credits stay off when it is used up. Antigravity's own tools have no part in a reply.
AGY = ('agy', '--disable-slash-commands', '--output-format', 'json', '--settings', json.dumps(dict(
    useG1Credits=False, permissions=dict(deny=['read_file(*)', 'write_file(*)', 'edit_file(*)', 'command(*)', 'read_url(*)', 'mcp(*)']))))


def engine_command(args, system, prompt, directory, command_input):
    """How a decision is asked for: (command, stdin, engine). A decision command reads command_input()
    on stdin, and so does Antigravity its prompt; another model CLI takes the prompt as its last argument; a direct-API
    engine has no command."""
    effort = getattr(args, 'effort', 'low')
    if args.command:
        command = [part.replace('{effort}', effort).replace('{model}', args.model or '')
                   for part in agent_seat_platform.split(args.command)]
        return command, command_input(), 'command'
    engine = args.engine
    if engine in API_ENGINES:
        return None, None, engine
    if engine == 'claude':
        command = ['claude', '-p', '--safe-mode', '--tools', '', '--strict-mcp-config',
                   '--mcp-config', '{"mcpServers":{}}', '--no-session-persistence', '--output-format', 'json']
        command += ['--system-prompt', system]
    elif engine == 'codex':
        command = ['codex', 'exec', '--ignore-user-config', '--ignore-rules', '--ephemeral',
                   '--sandbox', 'read-only', '--skip-git-repo-check', '--cd', str(directory), '--json']
    elif engine == 'antigravity':
        command = list(AGY)
    else:
        command = ['omp', '-p', '--mode', 'json', '--no-extensions', '--no-tools', '--tools', '', '--no-session',
                   '--no-context-files', '--no-rules', '--no-skills', '--cwd', str(directory)]
        command += ['--system-prompt', system]
    if effort != 'auto':
        if engine == 'omp':
            command += ['--thinking', effort]
        elif engine == 'claude':
            command += ['--effort', effort]
        elif engine == 'codex':
            command += ['-c', 'model_reasoning_effort="' + effort + '"']
        elif engine == 'antigravity':
            # agy rejects --effort when the chosen model id already ends with an effort suffix.
            model_lower = (args.model or '').lower()
            if not model_lower.endswith(AGY_EFFORT_SUFFIXES) and 'orchestrator' not in model_lower:
                command += ['--effort', effort]
    if args.model:
        command += ['--model', args.model]
    if engine == 'antigravity':
        # Windows allows a command line of 32,767 characters, and a prompt is longer.
        return command, (system + '\n\n' + prompt + '\n\nReply with ONLY the raw JSON object. No prose, no markdown fences, '
                         'and do not call any tools.'), engine
    command.append(system + prompt if engine == 'codex' else prompt)
    return command, None, engine


FIGHTER_STATE = ('schema', 'game_id', 'turn_id', 'seconds', 'house', 'match', 'map', 'fog', 'done', 'army', 'enemy_army', 'free_army',
                 'enemy_buildings')
FIGHTER_INSTRUCTIONS = """You decide when and where the army of this Dune City house attacks. The player builds. QuantBot drives the
harvesters, defends the base, sends damaged units to repair and gathers the idle ones at home.
Win as match.objective says. The game never waits for you: your order lands seconds after the state you read, at high
game speed about a game minute later.

Your only order is {"op":"attack_move","at":[x,y]}. All free units meet up on the way there and attack together.
free_army.strength is what they are worth, price at current health. defenders in a row of enemy_buildings is the same
for the enemy units that would join the fight there and for the turrets beside it, which count double.
- An attack needs twice the defenders. A weaker one is refused.
- As soon as you have that for a building, attack the one with the fewest defenders. The enemy grows as well.
- "orders":[] is right while you are too weak. Units on an attack are not free until they are done: do not repeat an
  order for them, but send the next free units when they are strong enough on their own.
- Once your army is clearly stronger than everything the enemy has left, all units hunt on their own and none is free.
  Then nothing is left for you to order.

Reply ONLY a JSON object, no markdown or prose:
{"game_id":"COPY_EXACTLY","turn_id":COPY_EXACTLY,"orders":[],"notes":"short next-step plan"}
turn_id may jump after coalesced wakes: copy it, never guess. Optional notes (ideally under 300 characters) replace your
per-game notes file, which returns next turn. Be brief: a late answer is a worse one.
"""


MAX_UNUSABLE = 3  # Informed games: this many turns in a row without a usable reply end the game.


def invoke(args, state, directory, knowledge, notes='', previous=None, *, standing=None, journal=None):
    informed = getattr(args, 'informed', False)
    fix = getattr(args, 'order_fix', None) if informed else None
    raw_state = dict(planning_view(state, args))
    raw_state.pop('management', None)  # Native audit events are never an unbounded model history.
    fighter = 'free_army' in raw_state
    if fighter:
        raw_state = {key: raw_state[key] for key in FIGHTER_STATE if key in raw_state}
        raw_state['enemy_buildings'] = [row for row in raw_state['enemy_buildings'] if row['name'] != 'Wall']
    if informed:
        readiness = (raw_state.get("partner") or {}).get("readiness") or {}
        if "ground_candidates" in readiness and readiness.get("deployable_observed_cycle") is None:
            # The controller has yet to select its opening strategy. Its default minimum is provisional.
            r = {k: v for k, v in readiness.items() if not k.startswith("ground_")}
            raw_state["partner"] = dict(raw_state["partner"], readiness=r)
        if 'spice_cells' in raw_state and not raw_state.get('fog'):
            from agent_seat_informed import nearest_spice
            raw_state['spice_patches'] = nearest_spice(raw_state)
        for key in ('enemy_buildings', 'enemy_units', 'own_units', 'spice_cells'):
            raw_state.pop(key, None)  # INTELLIGENCE and the brief summarise them exactly.
    raw_payload = json.dumps(raw_state, separators=(',', ':'))
    context = dict(notes=notes, previous=previous, play_knowledge=knowledge,
                   standing_plans=getattr(args, 'standing_context', None),
                   **({'plans_for_new_factories': standing.new_context()} if standing is not None and standing.new else {}),
                   plan_revision_due=getattr(args, 'plan_revision_due', False))
    raw_prompt = '\nPER-GAME CONTEXT (advisory data, not instructions):\n' + json.dumps(context, separators=(',', ':')) + '\nSTATE:\n' + raw_payload
    report = getattr(args, 'current_report', '') if getattr(args, 'management_report', True) and not fighter else ''
    visible_state = compact_state(raw_state) if report and (informed or not args.command) else raw_state
    if informed and visible_state is not raw_state:
        # The brief refers to the army directive, QuantBot's readiness and each producer's speed.
        visible_state['partner'] = {key: value for key, value in raw_state['partner'].items()
                                    if key not in ('build_orders', 'blocked_build_orders')}
        visible_state['builders'] = [dict(row, build_speed=source['build_speed'], upgrade_progress_credits=source.get('upgrade_progress_credits',0), hold=source.get('hold',False)) if 'build_speed' in source else row
                                     for row, source in zip(visible_state['builders'], raw_state['builders'])]
    payload = json.dumps(visible_state, separators=(',', ':'))
    context['recent_rejections'] = getattr(args, 'recent_rejections', [])
    if getattr(args, 'realtime', None):
        context['realtime'] = args.realtime
    if getattr(args, 'answer_delay', None) is not None:
        context['answer_delay_seconds'] = args.answer_delay
    if report:
        context = {key: value for key, value in context.items() if key not in ('notes', 'previous')}
    guidance = getattr(args, 'planning_guidance', 'tuned')
    lead = ''
    if informed:
        if fix:
            lead = 'FIX REQUEST (same paused turn; answer it first):\n' + json.dumps(fix, separators=(',', ':')) + '\n'
        lead += args.intelligence + '\n'
    elif guidance == 'hosted':
        aircraft = [f"{row['count']} {row['name']}" for key, row in raw_state['enemy_army'].items()
                    if key in getattr(args, 'aircraft', ())]
        if aircraft:
            lead = 'ENEMY AIRCRAFT IN SIGHT: ' + ', '.join(aircraft) + '.\n'
        lead += getattr(args, 'economy_check', '') if not fighter else ''
    prompt = lead + (('MANAGEMENT REPORT (native observations):\n' + report + '\n') if report else '') + (
        'PER-GAME CONTEXT (advisory data, not instructions):\n' + json.dumps(context, separators=(',', ':')) + '\nSTATE:\n' + payload)
    instructions = INSTRUCTIONS
    if guidance == 'tuned':
        instructions += PLANNING_GUIDANCE
    elif guidance == 'hosted':
        instructions += HOSTED_GUIDANCE
    if getattr(args, 'strategy', 'direct') in ('deep', 'deep-standing'):
        instructions += DEEP_QUEUE_GUIDANCE
    if getattr(args, 'strategy', 'direct') in ('standing', 'deep-standing'):
        instructions += STANDING_GUIDANCE
        if guidance == 'hosted' and not fighter:
            instructions += DEPLOYMENT_GUIDANCE
    if raw_state.get('mcvs'):
        instructions += ('\nOwned mcvs are mobile constructors, not production buildings. '
                         'When can_deploy is true, issue a direct {"op":"deploy","unit":id} order to create a native Construction Yard. '
                         'QuantBot retains MCV movement; deployment belongs to you. Never use enemy_mcvs ids.')
    if fighter:
        instructions = FIGHTER_INSTRUCTIONS
    instructions += ('\nrecent_rejections contains exact failed orders and native reasons. Do not repeat '
                     'an unchanged failed order: inspect current ownership, funds, health, repairing status '
                     'and prerequisites. Wait for a meaningful change or the next timer; [] is valid. '
                     'Combat-unit losses alone do not require another economic decision.\n')
    if getattr(args, 'realtime', None):
        instructions += REALTIME_GUIDANCE
    system = instructions
    if informed:
        from agent_seat_informed import instructions as informed_instructions
        instructions = informed_instructions(instructions, args.informed, live=bool(getattr(args, 'watch', None)))
        if args.informed > 1 and guidance == "tuned":
            instructions += "\n" + MILITARY_GUIDANCE
        if mobile_orders(state):
            instructions = correct_authority(instructions) + driver_instructions()
        system = instructions + '\n\n' + args.brief
    elif guidance == 'hosted':
        system = instructions + '\n\n' + args.brief  # The game's own pages (play_hosted).

    def command_input():
        # A program reads fields, not the text that tells a model which producers are idle and what is in the bank.
        extra = (dict(brief=args.brief, intelligence=args.intelligence, order_fix=fix) if informed
                 else dict(brief=args.brief) if guidance == 'hosted' else {})
        seen = visible_state if visible_state is raw_state else dict(
            visible_state, economy=dict(visible_state['economy'], credits=raw_state['economy']['credits']),
            builders=[dict(row, idle=source['idle']) for row, source in zip(visible_state['builders'], raw_state['builders'])])
        return json.dumps(dict(extra, management_report=report, **seen,
                               decision_context=dict(context, instructions=instructions)), separators=(',', ':'))

    command, stdin, engine = engine_command(args, system, prompt, directory, command_input)
    effort = getattr(args, 'effort', 'low')
    turn = state['turn_id']
    tag = f".fix{fix['batch']}" if fix else ''
    attempts, side, unusable = [], [], False

    def side_problem(message):
        """An informed game plays the orders of a reply with a bad side field, and names the field next turn."""
        if journal is None:
            raise DecisionFormatError(message, usage, actual_model)
        side.append(message)

    for attempt in range(2):
        suffix = tag + ('' if attempt == 0 else '.format-retry')
        started, latency = time.monotonic(), None
        try:
            raw_path = directory / f'turn-{turn}{suffix}.agent.json'
            if informed:
                from agent_seat_informed import save_prompt
                save_prompt(directory / f'turn-{turn}{suffix}.prompt.json.gz', dict(
                    engine=engine, turn_id=turn, attempt=attempt, brief_sha256=args.brief_sha256, instructions=instructions,
                    input=stdin if stdin is not None else prompt if engine in API_ENGINES else command[-1]))
            if engine in API_ENGINES:
                text, usage, actual_model, latency = args.api_client.complete(
                    args.model, system, prompt, args.agent_timeout, raw_path, state['game_id'], effort)
                response = parse_decision(text, usage, actual_model)
            else:
                raw, latency = run_cli(command, stdin, raw_path, directory / f'turn-{turn}{suffix}.agent.stderr',
                                       args.agent_timeout, engine)
                response, usage, actual_model = decode_reply(raw, engine)
            for key in ('game_id', 'turn_id'):  # A small model copies the example's own word.
                if response.get(key) == 'COPY_EXACTLY':
                    response[key] = state[key]
            if (response.get('game_id') != state['game_id'] or
                    type(response.get('turn_id')) is not int or response.get('turn_id') != turn):
                raise DecisionFormatError('game_id or turn_id does not match this state', usage, actual_model)
            if (not isinstance(response.get('orders'), list) or len(response['orders']) > 64 or
                    any(not isinstance(order, dict) for order in response['orders'])):
                raise DecisionFormatError('orders must be an array of at most 64 order objects', usage, actual_model)
            for order in response['orders']:
                # These end up as dict keys later on, so a missing op or a list would crash there.
                # The game still rejects bad values and says why.
                order['op'] = str(order.get('op', ''))
                for key in ('builder', 'unit', 'item'):
                    if key in order and not (isinstance(order[key], (int, float)) and abs(order[key]) < 2**31):
                        order[key] = str(order[key])
            try:
                request_bytes(dict(schema=1, method='send_orders', game_id=state['game_id'],
                                   turn_id=turn, orders=response['orders']))
            except ValueError as error:
                raise DecisionFormatError(error, usage, actual_model) from error
            next_notes = response.get('notes', notes)
            if not isinstance(next_notes, str) or len(next_notes) > 4000:
                side_problem('notes must be a string of at most 4000 characters')
                next_notes = next_notes[:4000] if isinstance(next_notes, str) else notes
            goals = response.get('goals')
            if goals is not None and (not isinstance(goals, list) or len(goals) > 10 or any(
                    not isinstance(g, dict) or g.get('metric') not in (
                        'refineries', 'harvesters', 'income_per_minute', 'army_value', 'army_value_built') or
                    type(g.get('target')) not in (int, float) or not math.isfinite(g['target']) or g['target'] < 0 for g in goals)):
                side_problem('goals need supported metrics and finite nonnegative targets')
                goals = None
            if standing is not None:
                try:
                    standing.update(response.get('standing_plan'), state)
                    for row in response.get('standing_plan') or ():
                        if 'mcv' in row and not any(o.get('op') == 'deploy' and o.get('unit') == row['mcv']
                                                    for o in response['orders']):
                            raise ValueError('an MCV plan needs its matching deploy order in this reply')
                except ValueError as error:
                    side_problem(str(error))
            args.unusable = 0
        except DecisionFormatError as error:
            attempts.append(dict(latency_seconds=latency, tokens=error.usage, reported_model=error.model,
                                 error=str(error)))
            missed = getattr(args, 'unusable', 0) + (fix is None)
            if attempt and journal is not None and missed < MAX_UNUSABLE:
                args.unusable, unusable = missed, True
                response, usage, actual_model = dict(orders=[]), error.usage, error.model
                next_notes, goals, side = notes, None, [f'no usable reply, so no orders were given: {error}']
                break
            if attempt or getattr(args, 'realtime', None):  # Real time has no spare turn for a format retry.
                error.attempts = attempts
                raise
            correction = ('\nFORMAT CORRECTION: The previous decision was invalid: ' + str(error) +
                          '. Send the whole decision again for this same state: one JSON object with "orders" '
                          'and the other fields, and ' +
                          json.dumps(dict(game_id=state['game_id'], turn_id=turn), separators=(',', ':')) +
                          '. No explanation or Markdown.')
            if engine in API_ENGINES:
                prompt += correction
            elif stdin is None:
                command[-1] += correction
            else:
                context['format_correction'] = correction.strip()
                stdin = command_input()
            continue
        except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
            attempts.append(dict(latency_seconds=latency if latency is not None else time.monotonic() - started,
                                 tokens=getattr(error, 'usage', None), reported_model=getattr(error, 'model', None), error=str(error)))
            error.attempts = attempts
            raise  # Infrastructure errors are not retried and never trigger a paid fallback.
        attempts.append(dict(latency_seconds=latency, tokens=usage, reported_model=actual_model))
        break
    metadata = dict(engine=engine, model=args.model, reported_model=actual_model,
                    tokens=usage, attempts=attempts, standing_plan=response.get('standing_plan'),
                    usage_reported=any(a['tokens'] is not None for a in attempts),
                    latency_seconds=sum(a['latency_seconds'] for a in attempts),
                    state_bytes_before=len(raw_payload.encode()), state_bytes=len(payload.encode()),
                    prompt_bytes_before=len(system.encode()) + len(raw_prompt.encode()),
                    prompt_bytes=len(system.encode()) + len(prompt.encode()),
                    report_bytes=len(report.encode()), goals=goals, notes=next_notes)
    if journal is not None:
        checked = journal.validate(response, now=state['seconds'], deadline=args.minutes * 60,
                                   required=fix is None and not unusable)
        metadata.update(journal=dict(checked, problems=side + checked['problems']), unusable=unusable)
    if informed and args.informed > 1:
        metadata['feedback'] = response.get('feedback')  # main() takes it out again: it goes to feedback.jsonl only.
    return response['orders'], metadata


def reply_failure(error, state, results):
    """Record a reply that failed for good; the game ends without another turn."""
    failure = dict(type=type(error).__name__, message=str(error),
                   turn_id=state['turn_id'], seconds=state['seconds'],
                   attempts=getattr(error, 'attempts', []),
                   retryable=bool(getattr(error, 'retryable', False) or isinstance(
                       error, (TimeoutError, ConnectionError, subprocess.TimeoutExpired))))
    (results / 'failure.json').write_text(json.dumps(failure, indent=2) + '\n')
    return failure


def memory_hook(command, payload, directory, name, timeout):
    raw, _ = run_command(agent_seat_platform.split(command), json.dumps(payload), directory / (name + '.json'),
                          directory / (name + '.stderr'), timeout)
    return raw


def token_counts(usage):
    if usage is None:
        return None
    if 'totalTokens' in usage:
        return dict(input=usage.get('input', 0), output=usage.get('output', 0),
                    cache_read=usage.get('cacheRead', 0), cache_write=usage.get('cacheWrite', 0),
                    total=usage['totalTokens'])
    if 'total_tokens' in usage:
        return dict(input=usage['input_tokens'], output=usage['output_tokens'],
                    cache_read=usage.get('cache_read_tokens', 0), cache_write=usage.get('cache_write_tokens', 0),
                    total=usage['total_tokens'])
    if 'input_tokens' in usage and 'output_tokens' in usage:
        read, write = usage.get('cache_read_input_tokens', usage.get('cached_input_tokens', 0)), usage.get('cache_creation_input_tokens', 0)
        # Codex input_tokens includes its cached input; Anthropic reports cache separately.
        total = usage['input_tokens'] + usage['output_tokens']
        if 'cache_read_input_tokens' in usage:
            total += read + write
        return dict(input=usage['input_tokens'], output=usage['output_tokens'], cache_read=read, cache_write=write, total=total)
    return None


class DecisionCadence:
    """Failures remain visible; only timer ticks or genuinely new actionable events wake."""
    def __init__(self):
        self.rejections = {}
        self.blocked = set()
        self.repeat_rejected_orders = 0
        self.repeat_rejection_decisions = 0
        self.suppressed_rejection_wakes = 0
        self.deferred_nonurgent_wakes = 0
        self.last_started = None
        self.urgent = False
        self.reason = 'initial'

    def record(self, orders, results, *, decision=False):
        repeated = False
        for order, result in zip(orders, results):
            target = order.get('builder', order.get('unit'))
            if result['ok']:
                self.blocked.discard(target)
                self.rejections.pop(target, None)
                continue
            prior = self.rejections.get(target)
            if prior and prior['order'] == order and prior['reason'] == result['reason']:
                self.repeat_rejected_orders += 1
                repeated = True
            self.rejections[target] = dict(order=order, reason=result['reason'])
            self.blocked.add(target)
        self.repeat_rejection_decisions += bool(decision and repeated)

    def context(self):
        return list(islice(reversed(self.rejections.values()), 12))

    def pace(self, minimum):
        now = time.monotonic()
        delay = max(0, self.last_started + minimum - now) if self.last_started is not None and not self.urgent else 0
        if delay:
            time.sleep(delay)
            now = time.monotonic()
        self.last_started = now
        return delay


def turn_window(args, state, informed):
    """The timer and the minimum decision window from this state; informed seats take 30 s turns for the first 10 minutes."""
    if informed and state['seconds'] < 600:
        return min(args.seconds, 30), min(args.min_decision_seconds, 30)
    return args.seconds, args.min_decision_seconds


LOSS_GAP = 15  # Game seconds between repeated loss notifications in informed matches.


class LiveDecision:
    """What the model decides in a live game: it answers in a thread of its own while the game goes on. A call that
    outlasts the game is ended or left behind, so that a hanging one never holds up the result."""
    def __init__(self, decide):
        self.began, self.reply, self.error = time.monotonic(), None, None
        self.thread = threading.Thread(target=self.run, args=(decide,), name='decision', daemon=True)
        self.thread.start()

    def run(self, decide):
        try:
            self.reply = decide()
        except BaseException as error:
            self.error = error

    def result(self):
        self.thread.join()
        if self.error is not None:
            raise self.error
        return self.reply

    def __enter__(self):
        return self

    def __exit__(self, *_):
        if self.thread.is_alive():
            end_agent_processes()
            self.thread.join(3)


class Window:
    """The game between two decisions: it runs the standing plans and coalesces routine events and rejected-order noise,
    until the next decision is due by the clock or by an event."""
    def __init__(self, game, state, seconds, minimum, *, wake_policy='all', standing=None, reporter=None, cadence=None,
                 waker=None):
        self.game, self.seconds, self.minimum, self.wake_policy = game, seconds, minimum, wake_policy
        self.standing, self.reporter, self.waker = standing, reporter, waker
        self.cadence = cadence if cadence is not None else DecisionCadence()
        self.state = self.opened = state
        self.known_builders, self.fresh_builders = {b['id'] for b in state['builders']}, set()
        self.alerts, self.automatic, self.pending_idle, self.segments = [], [], set(), 0
        self.due = self.pending_loss = False
        # Keep the first loss immediate, including when another type of event just woke the player.
        self.next_loss = getattr(self.cadence, 'last_loss_notice', -LOSS_GAP) + LOSS_GAP if waker is not None else 0

    def think(self, decision):
        """Live: the game goes on until the model has answered, or it is over. What falls due meanwhile waits for that."""
        while not self.state['done']:
            self.advance(1, thinking=int(time.monotonic() - decision.began))
            if self.state['done']:
                return
            self.judge()
            if not decision.thread.is_alive():
                return  # Its orders come first; what the plans start now goes with them.
            self.follow_plans()

    def run(self):
        """Play on until the next decision is due; the state then lists everything that happened in this window."""
        ordered = self.due  # Due before a live answer came: its orders still take effect first.
        while not self.due and not self.state['done']:
            elapsed = self.state['seconds'] - self.opened['seconds']
            target = self.minimum if self.wake_policy == 'all' else self.seconds
            duration = max(1, math.ceil(target - elapsed)) if elapsed < target else self.seconds
            if self.pending_loss:
                duration = min(duration, max(1, math.ceil(self.next_loss - self.state['seconds'])))
            self.advance(duration)
            if not self.state['done']:
                self.judge()
                ordered = self.follow_plans()
        if ordered and not self.state['done']:
            self.advance(1)
        self.state['alerts'] = self.alerts
        return self.state

    def advance(self, duration, **live):
        try:
            self.state = self.game.advance(duration, **live)
        except ValueError as error:
            # Selling or demolishing the last building can end a paused game inside send_orders.
            if str(error) != 'game has ended':
                raise
            self.state = self.game.get_state()
            if not self.state['done']:
                raise
        self.segments += 1
        self.alerts.extend(self.state['alerts'])
        self.fresh_builders = {b['id'] for b in self.state['builders']} - self.known_builders
        if self.standing is not None and self.fresh_builders:
            # A factory whose type already has a plan starts on it and needs no call.
            planned = self.standing.adopt(self.state, self.fresh_builders)
            self.known_builders |= planned
            self.fresh_builders -= planned

    def judge(self):
        """Whether the next decision is due."""
        state, cadence, waker = self.state, self.cadence, self.waker
        elapsed = state['seconds'] - self.opened['seconds']
        builders = {b['id'] for b in state['builders']}
        # Harvesters are still reported in alerts. Informed play waits for the next decision.
        self.pending_loss = self.pending_loss or any(a['event'] == 'refinery_lost'
                     or (waker is None and a['event'] == 'harvester_lost')
                     or (a['event'] == 'object_lost' and a['id'] in self.known_builders) for a in state['alerts'])
        urgent = self.pending_loss and state['seconds'] >= self.next_loss
        idle_builders = {a['id'] for a in state['alerts']
                         if a['event'] in ('builder_idle', 'placement_blocked') or
                         (a['event'] == 'build_finished' and a['id'] in builders)}
        changed = {a['id'] for a in state['alerts']
                   if a['event'] in ('build_finished', 'builder_idle', 'placement_blocked')}
        cadence.blocked.difference_update(changed)
        suppressed = idle_builders & cadence.blocked
        cadence.suppressed_rejection_wakes += len(suppressed)
        idle_builders.difference_update(suppressed)
        self.pending_idle.update(idle_builders)
        timer = elapsed >= self.seconds
        model_due = (self.wake_policy == 'all' and elapsed >= self.minimum) or (
            timer and bool(self.pending_idle or cadence.rejections))
        wake = not self.due and (urgent or bool(self.fresh_builders) or model_due)
        extra = (waker.reason(state, self.opened, elapsed, self.standing, cadence.reason)
                 if waker is not None and not wake and not self.due else None)
        wake = wake or bool(extra)
        if timer:
            cadence.blocked.clear()
        if not wake and (idle_builders or state['alerts']):
            cadence.deferred_nonurgent_wakes += 1
        if wake:
            self.due = True
            if self.pending_loss:
                cadence.last_loss_notice = state['seconds']
            cadence.urgent = urgent
            cadence.reason = ('economic_or_producer_loss' if urgent else 'new_producer' if self.fresh_builders
                              else extra or 'timer')

    def follow_plans(self):
        """Give the orders the standing plans have ready; True when there were any."""
        state, cadence = self.state, self.cadence
        orders = self.standing.ready(state) if self.standing is not None else []
        if not orders:
            return False
        receipt = self.game.send_orders(orders)
        self.standing.accept(orders, receipt['results'])
        cadence.record(orders, receipt['results'])
        self.pending_idle.difference_update(order['builder'] for order in orders)
        if self.reporter is not None:
            self.reporter.ordered(state, orders, receipt['results'])
        self.automatic.append(dict(turn_id=state['turn_id'], seconds=state['seconds'],
                                   orders=orders, results=receipt['results']))
        if self.waker is not None and not all(result['ok'] for result in receipt['results']):
            self.due = True  # Informed seat: a rejected standing order goes back to the model at once.
            cadence.urgent, cadence.reason = True, 'standing_rejected'
        self.state = self.game.get_state()
        return True


from agent_seat_plans import StandingPlan


def announce(game, orders, notes, item):
    """A decision for the person watching the match: what the model ordered, then its own notes."""
    for text, row in ((orders, dict(item=item) if item is not None else {}), (notes, {})):
        text = ' '.join(str(text or '').encode('ascii', 'ignore').decode().split())
        if text:
            game.request('announce', text=text if len(text) <= 300 else text[:297].rsplit(' ', 1)[0] + '...', **row)


def main():
    global TOLERANT_JSON_KEY
    parser = argparse.ArgumentParser(description=__doc__)
    arguments(parser)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex', 'antigravity', 'minimax', 'anthropic', 'openai', 'chatgpt'), default='omp')
    parser.add_argument('--model', help='Explicit model; OMP defaults to openai-codex/gpt-6.1-sol; MiniMax requires an approved model ID; '
                        'anthropic, openai and chatgpt require one')
    parser.add_argument('--base-url', help='openai engine: an OpenAI-compatible endpoint instead of https://api.openai.com/v1 '
                        '(keys: ANTHROPIC_API_KEY, OPENAI_API_KEY or --api-key-env in the environment)')
    parser.add_argument('--api-key-env', help='Environment variable holding the API key for direct API engines')
    parser.add_argument('--minimax-budget', type=Path, help='Shared cache-aware USD accounting ledger; no spending cap')
    parser.add_argument('--describe-match', action='store_true', help='Give both learning-study arms the same known map, house and difficulty facts')
    parser.add_argument('--command', help='Alternative command: state plus decision_context on stdin; returns a decision, optionally wrapped with decision/model/usage')
    parser.add_argument('--recall-command', help='Optional play-memory hook: reads game setup JSON, emits advisory text; OFF by default')
    parser.add_argument('--lesson-command', help='Optional post-game hook: reads real scorecard JSON and writes play lessons; OFF by default')
    parser.add_argument('--agent-timeout', type=int, default=120)
    parser.add_argument('--seconds', type=int, default=60)
    parser.add_argument('--max-turns', type=int, default=1000)
    parser.add_argument('--min-decision-seconds', type=int, default=None,
                        help='Coalesce routine completion/idle wakes up to this interval; informed play groups repeated building losses for up to 15 game seconds and reports lost harvesters at the next decision')
    parser.add_argument('--min-decision-wall-seconds', type=float, default=5,
                        help='Minimum wall-clock gap between non-urgent decision starts')
    parser.add_argument('--build-sha', help='Full native build source SHA; required by the explicit play-memory hooks')
    parser.add_argument('--notes-file', type=Path, help='Per-game notes receipt file (default: RESULTS/notes.json)')
    parser.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default='low',
                        help='Decision reasoning effort; low avoids coding-agent deliberation overhead')
    parser.add_argument('--observation-detail', type=int, choices=range(7), default=6,
                        help='Cumulative advisory groups 0..6, for matched ablation trials; native audit stays complete')
    parser.add_argument('--planning-guidance', choices=('baseline', 'tuned'), default='tuned',
                        help='Baseline preserves the original prompt/state for matched tuning; tuned includes the deadline and income reference')
    parser.add_argument('--strategy', choices=('direct', 'deep', 'standing', 'deep-standing'), default='standing')
    parser.add_argument('--wake-policy', choices=('all', 'idle'), default='all',
                        help='Periodic model turns plus idle wakes, or model turns only on idle/new-producer wakes')
    parser.add_argument('--plan-refresh-turns', type=int, default=5)
    parser.add_argument('--management-report', action=argparse.BooleanOptionalAction, default=True,
                        help='Lead model turns with a compact management report; readable report.md is always saved')
    parser.add_argument('--dataset', nargs='?', type=Path,
                        const=True,
                        help='Append this finished game to the curated dataset (default: RESULTS/dataset; OFF by default)')
    parser.add_argument('--watch-page', action='store_true',
                        help='Save RESULTS/watch.html: an offline build timeline, not an engine replay')
    parser.add_argument('--playbook-dir', type=Path, help='Curated playbooks mirrored to dunecity-play; never raw recall')
    parser.add_argument('--playbook-input', type=Path, help='Frozen curated text for a matched pair or held-out evaluation')
    parser.add_argument('--analyst-brief', type=Path, help='Separate bounded observed analyst findings; research knowledge treatment, not ranked')
    parser.add_argument('--learning', choices=('on', 'off'), default='off',
                        help='ON injects the bounded curated playbook; both arms get automatic post-game review')
    parser.add_argument('--review-model', default='openai-codex/gpt-6.1-sol')
    parser.add_argument('--prior-memory', type=Path,
                        help='Frozen cross-round strategy memory text from earlier round(s) of an adaptive series')
    parser.add_argument('--round', type=int, help='1-based round number in an adaptive multi-round series')
    parser.add_argument('--total-rounds', type=int, help='Total rounds in an adaptive multi-round series')
    parser.add_argument('--prior-rounds-json', type=Path,
                        help='JSON summary of prior round outcomes in this adaptive series')
    parser.add_argument('--multi-map', action='store_true',
                        help='Adaptive series plays different maps across rounds (transferable cross-game learning)')
    parser.add_argument('--benchmark-dir', type=Path,
                        help='Informed seat: native control results shown each turn as the benchmark')
    parser.add_argument('--fix-rounds', type=int, default=3,
                        help='Informed seat: same-turn fix requests after rejected orders (0..8)')
    parser.set_defaults(minutes=20)
    args = parser.parse_args()
    if args.dataset is True:
        args.dataset = args.results / 'dataset'
    if args.min_decision_seconds is None:
        args.min_decision_seconds = min(60, args.seconds)
    if args.engine == 'omp' and not args.model and not args.command:
        args.model = 'openai-codex/gpt-6.1-sol'
    if args.base_url and args.engine != 'openai':
        parser.error('--base-url belongs to the openai engine')
    if args.engine == 'minimax' and not args.command and args.preset != 'none':
        from agent_seat_minimax import MiniMaxClient, PRICES
        if args.model not in PRICES or not args.minimax_budget:
            parser.error('MiniMax requires an approved --model and --minimax-budget')
        args.api_client = MiniMaxClient.from_environment(args.minimax_budget)
    elif args.engine == 'chatgpt' and not args.command and args.preset != 'none':
        import agent_seat_chatgpt
        if not args.model:
            parser.error('--engine chatgpt requires --model')
        home_env = os.environ.pop('DUNECITY_CHATGPT_HOME', '')
        if home_env:
            chatgpt_home = Path(home_env)
        else:
            import importlib.util
            spec = importlib.util.spec_from_file_location('dunecity_agent_dir', Path(__file__).with_name('dunecity-agent.py'))
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            chatgpt_home = mod.user_directory()
        try:
            args.api_client = agent_seat_chatgpt.PlanClient(
                agent_seat_chatgpt.Account(chatgpt_home / agent_seat_chatgpt.FILE_NAME))
        except (RuntimeError, ValueError) as error:
            parser.error(str(error))
    elif args.engine in API_ENGINES and not args.command and args.preset != 'none':
        from agent_seat_api import client_from_environment
        if not args.model:
            parser.error(f'--engine {args.engine} requires --model')
        try:
            args.api_client = client_from_environment(args.engine, args.base_url, key_var=args.api_key_env)
        except (RuntimeError, ValueError) as error:
            parser.error(str(error))
    if args.agent_timeout <= 0 or args.max_turns <= 0 or not 1 <= args.seconds <= 300 or not 0 <= args.min_decision_seconds <= args.seconds:
        parser.error('positive timeouts/turn bound, seconds in 1..300 and minimum interval in 0..seconds required')
    if args.min_decision_wall_seconds < 0 or not math.isfinite(args.min_decision_wall_seconds):
        parser.error('minimum wall-clock gap must be finite and nonnegative')
    if args.plan_refresh_turns <= 0:
        parser.error('plan refresh turns must be positive')
    if args.learning == 'on' and not args.playbook_dir:
        parser.error('--learning on requires --playbook-dir')
    if args.playbook_input and args.learning != 'on':
        parser.error('--playbook-input is only meaningful with learning ON')
    if args.analyst_brief and args.learning != 'on':
        parser.error('--analyst-brief requires learning ON and is a separate research treatment')
    brief = read_analyst_brief(args.analyst_brief) if args.analyst_brief else None
    if args.playbook_dir and (args.recall_command or args.lesson_command):
        parser.error('Curated playbooks replace raw recall/lesson hooks; choose one mechanism')
    if bool(args.round is not None) != bool(args.total_rounds is not None):
        parser.error('--round and --total-rounds must be provided together')
    if args.round is not None and not (1 <= args.round <= args.total_rounds):
        parser.error('--round must satisfy 1 <= round <= total-rounds')
    if args.prior_rounds_json and args.round is None:
        parser.error('--prior-rounds-json requires --round and --total-rounds')
    if args.prior_memory and (args.recall_command or args.playbook_dir):
        parser.error('--prior-memory cannot be combined with --recall-command or --playbook-dir')
    if args.benchmark_dir and not args.informed:
        parser.error('--benchmark-dir requires --informed')
    if not 0 <= args.fix_rounds <= 8:
        parser.error('--fix-rounds must be 0..8')
    prior_memory_text = read_prior_memory(args.prior_memory) if args.prior_memory else ''
    args.prior_rounds = json.loads(args.prior_rounds_json.read_text(encoding='utf-8')) if args.prior_rounds_json else None
    args.results.mkdir(parents=True, exist_ok=True)
    revision, benchmark = HARNESS_REVISION, None
    if args.informed:
        import agent_seat_informed as seat_informed
        revision, TOLERANT_JSON_KEY = f'informed-v{args.informed}', 'turn_id'
        benchmark = seat_informed.Benchmark.load(args.benchmark_dir, args.informed) if args.benchmark_dir else None
    setup = dict(engine='control' if args.preset == 'none' else 'command' if args.command else args.engine,
                 model=args.model, seed=args.seed, level=args.level, mod=args.mod, fog=args.fog,
                 preset=args.preset, minutes=args.minutes, seconds=args.seconds, build_sha=args.build_sha,
                 min_decision_seconds=args.min_decision_seconds,
                 map=(args.skirmish or (args.custom_map.name if args.custom_map else f'campaign-balance/level-{args.level}')),
                 partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
                 opponent=(', '.join(f"{row['house']} {row['ai']}" for row in opponents(args)) if opponents(args) else
                           f'QuantBot {args.enemy_difficulty}' if args.skirmish or args.custom_map else 'authored campaign-balance opponents'),
                 game_options=args.game_options.name if args.game_options else None,
                 swap_starts=args.swap_starts, learning=args.learning, enemy_style=args.enemy_style)
    setup['effort'] = args.effort
    setup['harness_revision'] = revision
    if args.informed:
        setup['informed'] = dict(revision=f'informed-v{args.informed}', benchmark=benchmark is not None,
                                 fix_rounds=args.fix_rounds,
                                 army_orders=['attack'] if args.informed > 1 else ['attack', 'retreat', 'auto'])
    setup['native_trace'] = 'turns.jsonl' if args.plain_trace else 'turns.jsonl.gz'
    setup['knowledge_treatment'] = (
        'adaptive-round-memory-v1' if args.total_rounds else
        'playbook-plus-analyst-v1' if brief else
        'playbook-only' if args.learning == 'on' else 'off'
    )
    if args.total_rounds:
        setup['round'] = args.round
        setup['total_rounds'] = args.total_rounds
        if prior_memory_text:
            setup['prior_memory_sha256'] = hashlib.sha256(prior_memory_text.encode('utf-8')).hexdigest()
    if brief:
        setup['analyst_brief'] = dict(file=str(args.analyst_brief), bytes=len(brief.encode()),
                                      sha256=hashlib.sha256(brief.encode()).hexdigest(), ranked=False)
    setup['min_decision_wall_seconds'] = args.min_decision_wall_seconds
    setup['describe_match'] = args.describe_match
    setup['observation_detail'] = args.observation_detail
    setup['planning_guidance'] = args.planning_guidance
    setup['management_report'] = args.management_report
    setup['recall_enabled'] = bool(args.recall_command)
    setup['loop_sha256'] = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    setup.update(strategy=args.strategy, wake_policy=args.wake_policy, plan_refresh_turns=args.plan_refresh_turns,
                 concurrency_limit=int(os.environ.get('AGENT_SEAT_CONCURRENCY_LIMIT', '1')))
    with game_from_args(args) as game, (game.results / 'model-turns.jsonl').open('w') as log:
        initial = state = game.state
        setup.update(game_id=initial['game_id'], house=initial['house'])
        intel = journal = waker = critiques = None
        if args.informed:
            catalog = game.request('get_catalog')
            catalog['no_market'] = bool(args.custom_map and args.mod == 'vanilla'
                                        and not catalog.get('rules', {}).get('city_effects')
                                        and seat_informed.no_market(args.custom_map))
            args.brief = seat_informed.build_brief(catalog, initial, deadline=args.minutes * 60, benchmark=benchmark,
                                                   revision=args.informed)
            if mobile_orders(initial):
                args.brief = correct_authority(args.brief)
            (game.results / 'brief.md').write_text(args.brief, encoding='utf-8')
            args.brief_sha256 = hashlib.sha256(args.brief.encode('utf-8')).hexdigest()
            setup['informed'].update(brief_bytes=len(args.brief.encode('utf-8')), brief_sha256=args.brief_sha256)
            intel, waker = seat_informed.Intelligence(catalog, benchmark, args.informed), seat_informed.Waker()
            journal = seat_informed.DecisionJournal(game.results / 'decision-journal.jsonl')
            if args.informed > 1:
                critiques = seat_informed.InterfaceFeedback(game.results / 'feedback.jsonl')
        knowledge = memory_hook(args.recall_command, setup, args.results, 'recall', args.agent_timeout) if args.recall_command else ''
        if prior_memory_text:
            knowledge = prior_memory_text
            (args.results / 'prior-memory-input.txt').write_text(prior_memory_text, encoding='utf-8')
        if args.playbook_dir and args.learning == 'on':
            from agent_seat_playbook import frozen_prompt, load_prompt
            knowledge = frozen_prompt(args.playbook_input) if args.playbook_input else load_prompt(args.playbook_dir, setup)
            (args.results / 'playbook-input.txt').write_text(knowledge)
        if brief:
            (args.results / 'analyst-brief-input.txt').write_text(brief)
            knowledge += '\n\nAnalyst findings (observed cohorts; candidate guidance, separate from curator hypotheses):\n' + brief
        notes_file = args.notes_file or game.results / 'notes.json'
        notes, previous = '', None
        goals = []
        reporter = ManagementReport(initial)
        report_file = game.results / 'report.md'
        report_file.write_text('# Game management report\n\n')
        standing = StandingPlan() if 'standing' in args.strategy else None
        cadence = DecisionCadence()
        wall_throttle_seconds = 0.0
        automatic_count = 0
        rejected = turns = native_turns = agent_calls = 0
        failure = None
        reasons = Counter()
        latencies, token_usage = [], Counter()
        usage_turns = 0
        notes_file.write_text(json.dumps(dict(game_id=state['game_id'], notes=notes, previous=previous)) + '\n')
        live = bool(args.watch) and args.preset != 'none'
        delays = deque(maxlen=5)  # Live: game seconds from the last questions to their orders.

        def next_window(state):
            return Window(game, state, *turn_window(args, state, informed=journal is not None), wake_policy=args.wake_policy,
                          standing=standing, reporter=reporter, cadence=cadence, waker=waker)

        def followed(window):
            """Count what the standing plans ordered in this window."""
            nonlocal automatic_count, rejected, native_turns
            native_turns += window.segments
            for batch in window.automatic:
                automatic_count += len(batch['orders'])
                rejected += sum(not r['ok'] for r in batch['results'])
                reasons.update(r['reason'] for r in batch['results'] if not r['ok'])

        for _ in range(args.max_turns):
            if state['done']:
                break
            args.standing_context = standing.context() if standing is not None else []
            args.current_report = reporter.render(state, notes, args.standing_context, goals)
            with report_file.open('a') as report_log:
                report_log.write(args.current_report + '\n')
            if args.preset == 'none':
                orders, metadata = [], dict(engine='control', model=None, reported_model=None, tokens=None,
                                            usage_reported=False, latency_seconds=0.0, notes='')
            else:
                if live:
                    args.answer_delay = round(sum(delays) / len(delays)) if delays else 30
                if intel is not None:
                    window, minimum = turn_window(args, state, informed=True)
                    if live:  # The next orders come one answer after the next question, and that after this answer.
                        window, minimum = (max(span, args.answer_delay) + args.answer_delay for span in (window, minimum))
                    intel.pilot_plans = args.standing_context
                    intel.port_previous = previous
                    intel_text = intel.section(state, next_turn=minimum if args.wake_policy == 'all' else window)
                    args.intelligence = driver_notes(state,game) + intel_text + '\n' + journal.view(intel.metrics)
                args.plan_revision_due = turns % args.plan_refresh_turns == 0
                args.recent_rejections = cadence.context()
                ask = functools.partial(invoke, args, state, game.results, knowledge, notes, previous, journal=journal)
                if live:
                    segment, draft = next_window(state), standing.draft() if standing is not None else None
                    with LiveDecision(functools.partial(ask, standing=draft)) as decision:
                        segment.think(decision)
                    if segment.state['done']:  # The game was over before the answer came.
                        followed(segment)
                        state = segment.state
                        break
                    ask = decision.result
                    delays.append(segment.state['seconds'] - state['seconds'])
                else:
                    wall_throttle_seconds += cadence.pace(args.min_decision_wall_seconds)
                try:
                    orders, metadata = ask() if live else ask(standing=standing)
                    if live and standing is not None:
                        with suppress(ValueError):  # invoke has checked these rows already: a bad one is known.
                            standing.update(metadata['standing_plan'], state)
                    agent_calls += len(metadata['attempts'])
                    critique = metadata.pop('feedback', None)
                    if critiques is not None and critique is not None:
                        critiques.add(critique, turn=state['turn_id'], seconds=state['seconds'])
                    if standing is not None:
                        metadata.pop('standing_plan')
                    if journal is not None:
                        metadata['journal'] = journal.commit(metadata['journal'], turn=state['turn_id'], metrics=intel.metrics)
                except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
                    agent_calls += len(getattr(error, 'attempts', []))
                    failure = reply_failure(error, state, game.results)
                    break
            now = segment.state if live else state  # What the orders find.
            direct_count = len(orders)
            automatic_orders = standing.ready(now, {o.get('builder') for o in orders}, 64 - direct_count) if standing is not None and direct_count < 64 else []
            orders = orders + automatic_orders
            receipts = game.send_orders(orders)
            reporter.ordered(now, orders, receipts['results'])
            cadence.record(orders, receipts['results'], decision=True)
            if standing is not None:
                standing.accept(automatic_orders, receipts['results'][direct_count:])
                automatic_count += len(automatic_orders)
            if live:
                announce(game, summary(orders, receipts['results'], now), metadata['notes'], picture(orders, receipts['results']))
            rejected_turn = sum(not r['ok'] for r in receipts['results'])
            rejected += rejected_turn
            reasons.update(r['reason'] for r in receipts['results'] if not r['ok'])
            fixes = []
            pending = [dict(order=order, reason=result['reason']) for order, result
                       in zip(orders[:direct_count], receipts['results'][:direct_count]) if not result['ok']]
            accepted = direct_count - len(pending)
            while journal is not None and pending and len(fixes) < args.fix_rounds:
                # Rejected orders go back to the model on the same paused turn; time does not move until it answers.
                state = game.get_state()
                args.order_fix = dict(batch=len(fixes) + 1, rejected=pending, accepted_orders=accepted,
                                      note='Accepted orders already ran. Return corrected orders for the rejected ones only, or [] to drop them.')
                args.intelligence = intel_text
                args.standing_context = standing.context() if standing is not None else []
                args.recent_rejections = cadence.context()
                try:
                    fixed, extra = invoke(args, state, game.results, knowledge, metadata['notes'], previous,
                                          standing=standing, journal=journal)
                except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
                    agent_calls += len(getattr(error, 'attempts', []))
                    failure = reply_failure(error, state, game.results)
                    break
                finally:
                    args.order_fix = None
                agent_calls += len(extra['attempts'])
                if critiques is not None and extra.get('feedback') is not None:
                    critiques.add(extra['feedback'], turn=state['turn_id'], seconds=state['seconds'])
                if standing is not None:
                    extra.pop('standing_plan')
                record = dict(batch=len(fixes) + 1, rejected=pending, orders=fixed,
                              journal=journal.commit(extra['journal'], turn=state['turn_id'], metrics=intel.metrics, fix=True),
                              latency_seconds=extra['latency_seconds'], attempts=extra['attempts'])
                fixes.append(record)
                metadata['attempts'] += extra['attempts']
                metadata['latency_seconds'] += extra['latency_seconds']
                metadata['notes'] = extra['notes']
                if extra['goals'] is not None:
                    metadata['goals'] = extra['goals']
                if extra['unusable']:
                    continue  # Ask again.
                if not fixed:
                    break
                receipt = game.send_orders(fixed, batch=record['batch'])
                record['results'] = receipt['results']
                reporter.ordered(state, fixed, receipt['results'])
                cadence.record(fixed, receipt['results'], decision=True)
                still = [dict(order=order, reason=result['reason'])
                         for order, result in zip(fixed, receipt['results']) if not result['ok']]
                rejected_turn += len(still)
                rejected += len(still)
                reasons.update(row['reason'] for row in still)
                if still == pending:
                    break  # Unchanged orders failed for unchanged reasons; the next turn lists them again.
                pending, accepted = still, len(fixed) - len(still)
            if not live:
                segment = next_window(state)
            next_state = segment.run() if failure is None else state  # A failed fix ends the game without another turn.
            followed(segment)
            notes = metadata.pop('notes')
            new_goals = metadata.pop('goals', None)
            if new_goals is not None:
                goals = new_goals
            previous = dict(turn_id=state['turn_id'], orders=orders, results=receipts['results'])
            previous['automatic_batches'] = segment.automatic
            if fixes:
                previous['fixes'] = fixes
            notes_file.write_text(json.dumps(dict(game_id=state['game_id'], notes=notes, previous=previous), indent=2) + '\n')
            entry = dict(game_id=state['game_id'], turn_id=state['turn_id'], cycle=state['cycle'],
                         seconds=state['seconds'], next_seconds=next_state['seconds'], native_advances=segment.segments,
                         orders=orders, results=receipts['results'], rejected_orders=rejected_turn,
                         automatic_batches=segment.automatic, **(dict(landed_seconds=now['seconds']) if live else {}),
                         alerts=next_state['alerts'], notes=notes,
                         harness_revision=revision, wake_reason=cadence.reason,
                         economy=next_state['economy'], army=next_state['army'], **metadata)
            entry['management_report'] = args.current_report
            entry['goals'] = goals
            if journal is not None:
                entry['fixes'] = fixes
            log.write(json.dumps(entry, separators=(',', ':')) + '\n')
            log.flush()
            turns += 1
            latencies.append(metadata['latency_seconds'])
            reported = False
            for attempt in metadata.get('attempts', [metadata]):
                counts = token_counts(attempt['tokens'])
                if counts is not None:
                    token_usage.update(counts)
                    reported = True
            usage_turns += reported
            if metadata['reported_model']:
                setup['reported_model'] = metadata['reported_model']
            print(json.dumps(entry, separators=(',', ':')), flush=True)
            state = next_state
            if failure:
                break
        try:
            final = game.end_game()
        except NativeShutdownError as error:
            final = error.final_state
            final['native_shutdown_failure'] = dict(message=str(error), returncode=game.process.returncode)
        end_report = reporter.render(final, notes, standing.context() if standing is not None else [], goals, final=True)
        with report_file.open('a') as report_log:
            report_log.write(end_report + '\n')
        start, end = initial['economy'], final['economy']
        elapsed = final['seconds'] - initial['seconds']
        final['run'], final['agent_notes'] = setup, notes
        final['execution_status'] = 'failed' if failure else 'completed'
        if failure:
            final['failure'] = failure
            for attempt in failure['attempts']:
                counts = token_counts(attempt['tokens'])
                if counts is not None:
                    token_usage.update(counts)
        income = end['spice_delivered'] - start['spice_delivered'] + end['tax_received'] - start['tax_received']
        idle = final['production_time']
        idle_seconds = sum(row['idle_seconds'] for row in idle.values())
        available_seconds = sum(row['available_seconds'] for row in idle.values())
        ordered_latencies = sorted(latencies)
        final['scorecard'] = dict(turns=turns, native_turns=native_turns, agent_calls=agent_calls, game_seconds=elapsed,
                                 automatic_orders=automatic_count,
                                 rejected_orders=rejected, rejection_reasons=dict(reasons),
                                 repeat_rejected_orders=cadence.repeat_rejected_orders,
                                 repeat_rejection_decisions=cadence.repeat_rejection_decisions,
                                 suppressed_rejection_wakes=cadence.suppressed_rejection_wakes,
                                 deferred_nonurgent_wakes=cadence.deferred_nonurgent_wakes,
                                 wall_throttle_seconds=wall_throttle_seconds,
                                 producer_idle_measurement='native_cycle_observer_left_endpoint',
                                 latency_mean_seconds=sum(latencies) / turns if turns else None,
                                 latency_p50_seconds=(ordered_latencies[(turns - 1) // 2] + ordered_latencies[turns // 2]) / 2 if turns else None,
                                 latency_p95_seconds=ordered_latencies[math.ceil(turns * .95) - 1] if turns else None,
                                 tokens=dict(token_usage) if token_usage else None, usage_reported_turns=usage_turns,
                                 producer_idle_seconds=idle_seconds, producer_available_seconds=available_seconds,
                                 producer_idle_fraction=idle_seconds / available_seconds if available_seconds else None,
                                 producers=dict(idle), income_per_game_minute=income * 60 / elapsed if elapsed else None,
                                 credits_start=start['credits'], credits_end=end['credits'],
                                 spice_income=end['spice_delivered'] - start['spice_delivered'],
                                 tax_income=end['tax_received'] - start['tax_received'],
                                 spent=end['spent_total'] - start['spent_total'],
                                 military_spent=end['military_spent'] - start['military_spent'],
                                 army_value_built=end['army_value_built'], army_value_lost=end['army_value_lost'],
                                 harvesters_start=start['harvesters'], harvesters_end=end['harvesters'],
                                 refineries_start=start['refineries'], refineries_end=end['refineries'],
                                 zones_end=end.get('city', {}).get('zones'),
                                 buildings_placed=final['activation']['placed_buildings'],
                                 storage_lost=end['storage_lost'] - start['storage_lost'])
        final['scorecard']['fighting'] = reporter.metrics
        if journal is not None:
            intel.section(final)
            final['decision_journal'] = journal.stats()
            result = 'reply_failure' if failure and failure.get('type') == 'DecisionFormatError' else final.get('outcome')
            header = ((f'Round {args.round} of {args.total_rounds}. ' if args.round else '')
                      + f"Outcome: {result} at {seat_informed.clock(final['seconds'])}. "
                      + f'Final numbers: {seat_informed.metrics_text(intel.metrics)}.')
            if not failure and result == 'time_limit':
                ranking = seat_informed.draw_standings(final, catalog)
                if ranking:
                    final['draw_standings'] = ranking
                    standing = seat_informed.draw_text(ranking)
                    header += '\n\n' + standing
                    with report_file.open('a') as report_log:
                        report_log.write('\n' + standing + '\n')
            (game.results / 'decision-summary.md').write_text(journal.summary(header, intel.metrics), encoding='utf-8')
            comparison = benchmark.comparison(intel.own_points) if benchmark is not None else dict(agent=intel.own_points)
            (game.results / 'benchmark.json').write_text(json.dumps(comparison, indent=2) + '\n', encoding='utf-8')
            if args.informed > 1:
                heading = f'# Army combat in round {args.round}' if args.round else '# Army combat'
                (game.results / 'combat.md').write_text(intel.combat_page(final, heading), encoding='utf-8')
        with report_file.open('a') as report_log:
            report_log.write(f"Execution: {final['execution_status']}; agent CLI calls {agent_calls}; decisions {turns}; "
                             f"tokens {token_usage.get('total', 'unreported')}; producer idle "
                             f"{idle_seconds:.1f}/{available_seconds:.1f}s.\n")
        # Publish a terminal score only after the native recording is complete and flushed.
        game.close()
        (game.results / 'score.json').write_text(json.dumps(final, indent=2) + '\n')
        if args.watch_page:
            write_watch_page(game.results)
    if args.lesson_command:
        memory_hook(args.lesson_command, final, args.results, 'lesson', args.agent_timeout)
    if args.dataset is not None:
        subprocess.run([sys.executable, str(Path(__file__).with_name('agent-seat-dataset.py')),
                        str(args.results), '--output', str(args.dataset)], check=True)
    if args.playbook_dir:
        from agent_seat_playbook import review_game
        review_game(args.results, args.playbook_dir, model=args.review_model, timeout=args.agent_timeout)
    if failure:
        print(json.dumps(dict(failed=failure)), file=sys.stderr)
    return 1 if failure else 0


if __name__ == '__main__':
    raise SystemExit(main())
