#!/usr/bin/env python3
"""Outside-the-LLM turn loop, with explicit CLI or direct-API model calls.

One loop for every game a model plays: Dune Bench, paused while the model thinks or live, and a game somebody plays
with an AI of their own (play_hosted, for dunecity-agent play)."""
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
import signal
import subprocess
import sys
import threading
import time
from agent_seat import GameClosed, HostedGame, NativeShutdownError, arguments, game_from_args, request_bytes
from agent_seat_chat import Chat, new_session
import agent_seat_notes as game_notes
import agent_seat_platform
from agent_seat_report import ManagementReport, compact_state, picture, summary
from agent_seat_plans import StandingPlan, editable_plan_ids, reconcile_yard_edits
from agent_seat_watch import write_watch_page

HARNESS_REVISION = 'cadence-v2'
CHAT_REVISION = 'informed-v3'  # The informed seat, asked in one chat for the whole game.
MAX_ANALYST_BYTES = 4000
# The informed seat reads the last complete JSON object holding this key, so prose around a reply is tolerated.
TOLERANT_JSON_KEY = None
# Engines called over HTTP inside the planner thread: no model process to start or kill. chatgpt (a
# ChatGPT plan's) needs a sign-in, so only dunecity-agent's play starts it.
API_ENGINES = ('minimax', 'anthropic', 'openai', 'chatgpt')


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
reorder_plans: {"op":"reorder_plans","builder":ID,"plan_ids":[REMAINING_EDITABLE_IDS_IN_ORDER]}
Each yard lists editable_plan_ids. Use plan_id from that yard, never a sequence number.
Concrete marked concrete_for follows its building automatically. Cancel only the building.
Reorder every remaining editable ID exactly once. Plans that stay first keep their IDs and the work done on them. The others
are planned again under new IDs: read those.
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

DEPLOYMENT_GUIDANCE = """
A deploy order {"op":"deploy","unit":U} can include a conditional plan in the same reply:
"standing_plan":[{"mcv":U,"orders":[{"op":"plan","item":ITEM,"at":[X,Y]},...]}].
mcvs[].future_sites previews sites around that MCV's future yard. builders[].future_sites previews
locked buildings for an existing yard (use builder ID). Different items' sites can overlap. Check size
and use distinct footprints. Use previews only in standing_plan. Include prerequisite steps yourself.
The yard waits for each upgrade to finish and each item to unlock, then rechecks the exact site.
It queues legal buildings behind the one being built. Only locked steps stay in the harness.
Keep enough work for the game speed. At 8x, ten seconds spent thinking cost 80 game seconds.
If using a yard upgrade for 2x2 concrete, put it BEFORE the building in the plan. Ordering both
directly can reserve four single slabs. Do not repeat work in queues or outstanding standing plans.
"""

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
    if state.get('match', {}).get('hosted'):
        return view  # The hosting game's own match block names the opponents and has no deadline.
    view = dict(view)
    deadline = args.minutes * 60
    skirmish = bool(getattr(args, 'skirmish', None) or getattr(args, 'custom_map', None))
    roster = opponents(args)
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
    env = None
    clock = os.environ.get('AGENT_SEAT_MODEL_CLOCK')
    if command[0] == 'omp' and clock:
        pace_model_start(clock, float(os.environ.get('AGENT_SEAT_MODEL_START_SPACING', '10')))
    cwd = None
    if command and command[0] == 'agy':
        # Keep Antigravity out of the game install folder or user workspace so it loads no project context.
        agy_cwd = Path(stdout_path).parent / 'agy-cwd'
        agy_cwd.mkdir(parents=True, exist_ok=True)
        cwd = str(agy_cwd)
    elif command[:3] == ['codex', 'exec', 'resume']:
        cwd = str(Path(stdout_path).parent)  # It takes no --cd.
    elif command[0] == 'claude':
        env = dict(os.environ, DISABLE_AUTO_COMPACT='1')  # A chat ends long before its model is full: see agent_seat_chat.
    with stdout_path.open('wb') as stdout, stderr_path.open('wb') as stderr:
        with AGENT_REGISTRY:
            if AGENTS_ENDED.is_set():
                raise RuntimeError('The game ended before the agent started')
            process = subprocess.Popen(agent_seat_platform.command(command), cwd=cwd, env=env,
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
    response, usage, model, last_error, said = None, None, None, None, None
    for line in raw.splitlines():
        event = parse_decision(line, usage, model)
        if engine == 'codex':
            if event.get('type') == 'item.completed' and event.get('item', {}).get('type') == 'agent_message':
                said = event['item']['text']  # A remark, until the last one: that is the answer.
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
    if said is not None:
        response = parse_decision(said, usage, model)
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
                                                if key not in ('blocked_reason', 'blocked_by', 'blocked_since_cycle', 'blocked_seconds')}
                                               for order in builder['queue']]) for builder in state['builders']]
    return view


AGY_EFFORT_SUFFIXES = ('-none', '-low', '-medium', '-high', '-xhigh', '-max')
# A plan stays a plan: Google's paid credits stay off when it is used up. Antigravity's own tools have no part in a reply.
AGY = ('agy', '--disable-slash-commands', '--output-format', 'json', '--settings', json.dumps(dict(
    useG1Credits=False, permissions=dict(deny=['read_file(*)', 'write_file(*)', 'edit_file(*)', 'command(*)', 'read_url(*)', 'mcp(*)']))))


def engine_command(args, system, prompt, directory, command_input, chat=None):
    """How a decision is asked for: (command, stdin, engine). A decision command reads command_input()
    on stdin, and so does Antigravity its prompt; another model CLI takes the prompt as its last argument; a direct-API
    engine has no command. Without a chat each question stands alone and leaves nothing behind."""
    effort = getattr(args, 'effort', 'low')
    if args.command:
        command = [part.replace('{effort}', effort).replace('{model}', args.model or '')
                   for part in agent_seat_platform.split(args.command)]
        return command, command_input(), 'command'
    engine = args.engine
    if engine in API_ENGINES:
        return None, None, engine
    session = chat and chat.session
    if engine == 'claude':
        command = ['claude', '-p', '--safe-mode', '--tools', '', '--strict-mcp-config',
                   '--mcp-config', '{"mcpServers":{}}', '--output-format', 'json', '--system-prompt', system]
        command += (['--no-session-persistence'] if chat is None else ['--resume', session] if session
                    else ['--session-id', chat.name(new_session())])
    elif engine == 'codex' and session:
        command = ['codex', 'exec', 'resume', '--ignore-user-config', '--ignore-rules', '--skip-git-repo-check', '--json',
                   '-c', 'sandbox_mode="read-only"']
    elif engine == 'codex':
        command = ['codex', 'exec', '--ignore-user-config', '--ignore-rules', *(('--ephemeral',) if chat is None else ()),
                   '--sandbox', 'read-only', '--skip-git-repo-check', '--cd', str(directory), '--json']
    elif engine == 'antigravity':
        command = [*AGY, *(('--conversation', session) if session else ())]
    else:
        command = ['omp', '-p', '--mode', 'json', '--no-extensions', '--no-tools', '--tools', '', '--no-context-files',
                   '--no-rules', '--no-skills', '--cwd', str(directory), '--system-prompt', system]
        command += ['--no-session'] if chat is None else ['--session-dir', str(chat.directory)]
        command += ['--continue'] if chat is not None and not chat.opening else []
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
    opening = chat is None or chat.opening
    if engine == 'antigravity':
        # Windows allows a command line of 32,767 characters, and a prompt is longer.
        return command, ((system + '\n\n' if opening else '') + prompt + '\n\nReply with ONLY the raw JSON object. No prose, no '
                         'markdown fences, and do not call any tools.'), engine
    if session and engine == 'codex':
        command.append(session)
    command.append(system + prompt if engine == 'codex' and opening else prompt)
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


def prepare_builder(args, game, benchmark=None):
    """One game brief, analytical history, journal and feedback stream per informed builder."""
    global TOLERANT_JSON_KEY
    import agent_seat_informed as info
    TOLERANT_JSON_KEY = 'turn_id'
    initial = game.state
    catalog = game.request('get_catalog')
    catalog['no_market'] = bool(getattr(args, 'custom_map', None) and args.mod == 'vanilla'
                                and not catalog.get('rules', {}).get('city_effects')
                                and info.no_market(args.custom_map))
    deadline = None if initial.get('match', {}).get('hosted') else args.minutes * 60
    args.brief = info.build_brief(catalog, initial, deadline=deadline, benchmark=benchmark, revision=args.informed)
    if mobile_orders(initial):
        args.brief = correct_authority(args.brief)
    (game.results / 'brief.md').write_text(args.brief, encoding='utf-8')
    args.brief_sha256 = hashlib.sha256(args.brief.encode('utf-8')).hexdigest()
    args.intel = info.Intelligence(catalog, benchmark, args.informed)
    args.journal = info.DecisionJournal(game.results / 'decision-journal.jsonl')
    args.critiques = info.InterfaceFeedback(game.results / 'feedback.jsonl') if args.informed > 1 else None


def prepare_turn(args, game, state, previous, next_turn):
    intel, journal, chat = args.intel, args.journal, getattr(args, 'chat', None)
    intel.pilot_plans, intel.port_previous = args.standing_context, previous
    text = intel.section(state, next_turn=next_turn)
    args.reading = driver_notes(state, game) + text
    judged = journal.falling_due(intel.metrics)
    args.intelligence = args.reading + '\n' + journal.page(intel.metrics, *judged)
    args.news = journal.news(intel.metrics, *judged, chat.opened) if chat is not None else ''
    return text


def exchange(args, chat, system, prompt, command_input, directory, name, state, timeout, **record):
    """Send the model one message and read its answer: (the answer, its tokens, the model's own name, seconds). A chat goes
    on from the two."""
    command, stdin, engine = engine_command(args, system, prompt, directory, command_input,
                                            None if chat is None or chat.single else chat)
    path, answered = directory / f'{name}.agent.json', False
    if getattr(args, 'informed', False) or chat is not None:
        from agent_seat_informed import save_prompt
        save_prompt(directory / f'{name}.prompt.json.gz', dict(
            engine=engine, turn_id=state['turn_id'], **record,
            **({} if chat is None else dict(chat=chat.number, message=chat.messages + 1)),
            input=stdin if stdin is not None else prompt if engine in API_ENGINES else command[-1]))

    def receipt(usage, reply):
        """The tokens of this answer."""
        nonlocal answered
        answered = True
        if chat is None:
            return usage
        usage = chat.spent(usage)
        counts = token_counts(usage)
        chat.answered(prompt, reply, counts and counts['total'])
        return usage

    try:
        if engine in API_ENGINES:
            text, usage, model, latency = args.api_client.complete(
                args.model, system, prompt, timeout, path, state['game_id'], getattr(args, 'effort', 'low'),
                **({} if chat is None or chat.single else dict(history=chat.history)))
            usage = receipt(usage, text)
            return parse_decision(text, usage, model), usage, model, latency
        raw, latency = run_cli(command, stdin, path, directory / f'{name}.agent.stderr', timeout, engine)
        if chat is not None:
            chat.received(raw)
        try:
            response, usage, model = decode_reply(raw, engine)
        except DecisionFormatError as error:
            error.usage = receipt(error.usage, raw)
            raise
        return response, receipt(usage, raw), model, latency
    except DecisionFormatError:
        if chat is not None and not answered:
            chat.end()
        raise


def invoke(args, state, directory, knowledge, notes='', previous=None, *, standing=None, journal=None):
    """Ask for one decision: (orders, what else the reply holds). A reply that is no decision is asked for once more.
    With args.chat the question is the next message of that chat, and only a new chat is sent everything."""
    chat = getattr(args, 'chat', None)
    informed = getattr(args, 'informed', False)
    fix = getattr(args, 'order_fix', None) if informed else None
    raw_state = dict(planning_view(state, args))
    raw_state.pop('management', None)  # Native audit events are never an unbounded model history.
    fighter = 'free_army' in raw_state
    if fighter:
        raw_state = {key: raw_state[key] for key in FIGHTER_STATE if key in raw_state}
        raw_state['enemy_buildings'] = [row for row in raw_state['enemy_buildings'] if row['name'] != 'Wall']
    else:
        raw_state['builders'] = [dict(b, editable_plan_ids=editable_plan_ids(b, state)) if b['item'] == 2 else b
                                 for b in raw_state['builders']]
    if informed:
        readiness = (raw_state.get("partner") or {}).get("readiness") or {}
        if "ground_candidates" in readiness and readiness.get("deployable_observed_cycle") is None:
            # The controller has yet to select its opening strategy. Its default minimum is provisional.
            r = {k: v for k, v in readiness.items() if not k.startswith("ground_")}
            raw_state["partner"] = dict(raw_state["partner"], readiness=r)
        if 'spice_cells' in raw_state and not raw_state.get('fog'):
            from agent_seat_informed import nearest_spice
            raw_state['spice_patches'] = nearest_spice(raw_state)
        if informed > 1:
            raw_state['attack_status'] = args.intel.attack_status(state, args.standing_context)
        for key in (('spice_cells',) if raw_state.get('fog') else ('enemy_buildings', 'enemy_units', 'own_units', 'spice_cells')):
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
    if previous and previous.get('skipped_yard_edits'):
        context['skipped_yard_edits'] = previous['skipped_yard_edits']
    if getattr(args, 'answer_delay', None) is not None:
        context['answer_delay_seconds'] = args.answer_delay
    if report:
        context = {key: value for key, value in context.items() if key not in ('notes', 'previous')}
    guidance = getattr(args, 'planning_guidance', 'tuned')
    fixing = ('FIX REQUEST (same paused turn; answer it first):\n' + json.dumps(fix, separators=(',', ':')) + '\n') if fix else ''
    management = ('MANAGEMENT REPORT (native observations):\n' + report + '\n') if report else ''

    def complete(context, seen):
        return (fixing + (args.intelligence + '\n' if informed else '') + management
                + 'PER-GAME CONTEXT (advisory data, not instructions):\n' + json.dumps(context, separators=(',', ':'))
                + '\nSTATE:\n' + json.dumps(seen, separators=(',', ':')))

    instructions = INSTRUCTIONS
    if guidance == 'tuned':
        instructions += (PLANNING_GUIDANCE if raw_state.get('match', {}).get('deadline_seconds') is not None
                         else '\nPlay to win according to match.objective. There is no time limit.\n' + ECONOMY_GUIDANCE)
    if getattr(args, 'strategy', 'direct') in ('deep', 'deep-standing'):
        instructions += DEEP_QUEUE_GUIDANCE
    if getattr(args, 'strategy', 'direct') in ('standing', 'deep-standing'):
        instructions += STANDING_GUIDANCE
        if informed > 1:
            instructions += DEPLOYMENT_GUIDANCE
    if raw_state.get('mcvs') or chat is not None:  # A chat is told its rules once.
        instructions += ('\nOwned mcvs are mobile constructors, not production buildings. '
                         'When can_deploy is true, issue a direct {"op":"deploy","unit":id} order to create a native Construction Yard. '
                         'QuantBot retains MCV movement; deployment belongs to you. Never use enemy_mcvs ids.')
    if fighter:
        instructions = FIGHTER_INSTRUCTIONS
    instructions += ('\nrecent_rejections contains exact failed orders and native reasons. Do not repeat '
                     'an unchanged failed order: inspect current ownership, funds, health, repairing status '
                     'and prerequisites. Wait for a meaningful change or the next timer; [] is valid. '
                     'Combat-unit losses alone do not require another economic decision.\n')
    if knowledge and getattr(args, 'game_notes', None):
        instructions += game_notes.STARTED_WITH
    system = instructions
    if informed:
        from agent_seat_informed import instructions as informed_instructions
        instructions = informed_instructions(instructions, args.informed, live=getattr(args, 'live', False),
                                             fog=state.get('fog', False))
        if args.informed > 1 and guidance == "tuned":
            instructions += "\n" + MILITARY_GUIDANCE
        if mobile_orders(state):
            instructions = correct_authority(instructions) + driver_instructions()
        system = instructions + '\n\n' + args.brief
    if chat is not None:
        system += chat.rules

    def command_input():
        extra = dict(brief=args.brief, intelligence=args.intelligence, order_fix=fix) if informed else {}
        seen = visible_state if visible_state is raw_state else dict(
            visible_state, economy=dict(visible_state['economy'], credits=raw_state['economy']['credits']),
            builders=[dict(row, idle=source['idle']) for row, source in zip(visible_state['builders'], raw_state['builders'])])
        return json.dumps(dict(extra, management_report=report, **seen,
                               decision_context=dict(context, instructions=instructions)), separators=(',', ':'))

    turn = state['turn_id']
    tag = f".fix{fix['batch']}" if fix else ''
    attempts, side, unusable = [], [], False
    correction, suffix = '', tag

    def side_problem(message):
        """An informed game plays the orders of a reply with a bad side field, and names the field next turn."""
        if journal is None:
            raise DecisionFormatError(message, usage, actual_model)
        side.append(message)

    while True:
        if chat is None:
            prompt, opening = complete(context, visible_state) + correction, True
        elif correction and not chat.opening and not chat.single:
            prompt, opening = chat.say(correction.strip()), False
        else:
            text = (args.reading + '\n' if informed else '') + management
            news = fixing or (args.news if informed else '')
            prompt = chat.message(system, text, news, context, visible_state, complete) + correction
            opening = chat.opening
        if args.command and correction:
            context['format_correction'] = correction.strip()
        started, latency = time.monotonic(), None
        try:
            response, usage, actual_model, latency = exchange(
                args, chat, system, prompt, command_input, directory, f'turn-{turn}{suffix}', state, args.agent_timeout,
                attempt=len(attempts), brief_sha256=getattr(args, 'brief_sha256', None),
                **(dict(instructions=instructions + (chat.rules if chat is not None else '')) if opening else {}))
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
        except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
            wrong, late = isinstance(error, DecisionFormatError), isinstance(error, subprocess.TimeoutExpired)
            said = f'no reply within {args.agent_timeout} s' if late else str(error)
            attempts.append(dict(latency_seconds=latency if latency is not None else time.monotonic() - started,
                                 tokens=getattr(error, 'usage', None), reported_model=getattr(error, 'model', None), error=said))
            if wrong:
                if not correction:
                    correction = ('\nFORMAT CORRECTION: The previous decision was invalid: ' + said +
                                  '. Send the whole decision again for this same state: one JSON object with "orders" '
                                  'and the other fields, and ' +
                                  json.dumps(dict(game_id=state['game_id'], turn_id=turn), separators=(',', ':')) +
                                  '. No explanation or Markdown.')
                    suffix = tag + '.format-retry'
                    continue
            elif chat is not None and chat.failed(error):
                suffix += '.new-chat'  # The chat did not go on, so the same question opens a new one.
                continue
            # A benchmark game stops when its model cannot be reached, and nothing is ever paid for instead. A game somebody
            # plays goes on. Too many bad answers in a row end both.
            missed = 0 if late else getattr(args, 'unusable', 0) + (fix is None)
            if missed >= MAX_UNUSABLE or not (getattr(args, 'hosted', False) or wrong and journal is not None):
                error.attempts = attempts
                raise
            args.unusable, unusable = missed, True
            response, usage, actual_model = dict(orders=[]), getattr(error, 'usage', None), getattr(error, 'model', None)
            next_notes, goals, side = notes, None, [f'no usable reply, so no orders were given: {said}']
            break
        attempts.append(dict(latency_seconds=latency, tokens=usage, reported_model=actual_model))
        break
    metadata = dict(engine='command' if args.command else args.engine, model=args.model, reported_model=actual_model,
                    tokens=usage, attempts=attempts, standing_plan=response.get('standing_plan'),
                    usage_reported=any(a['tokens'] is not None for a in attempts),
                    latency_seconds=sum(a['latency_seconds'] for a in attempts),
                    state_bytes_before=len(raw_payload.encode()), state_bytes=len(payload.encode()),
                    prompt_bytes_before=len(system.encode()) + len(raw_prompt.encode()),
                    prompt_bytes=(len(system.encode()) if opening else 0) + len(prompt.encode()),
                    report_bytes=len(report.encode()), goals=goals, notes=next_notes, unusable=unusable)
    if journal is not None:
        checked = journal.validate(response, now=state['seconds'], deadline=state['match'].get('deadline_seconds'),
                                   required=fix is None and not unusable)
        metadata['journal'] = dict(checked, problems=side + checked['problems'])
    if chat is not None:
        metadata.update(chat=chat.number, message=chat.messages)
    if informed and args.informed > 1:
        metadata['feedback'] = response.get('feedback')  # The seat takes it out again: it goes to feedback.jsonl only.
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
    """What the model decides in a live game: it answers in a thread of its own while the game goes on."""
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

    def end(self, patience=0):
        """The game is over: wait so many seconds for the answer, then end the call or leave it behind. Whether it was
        done in time."""
        self.thread.join(patience)
        if not self.thread.is_alive():
            return True
        end_agent_processes()
        self.thread.join(3)
        return False


def role(state):
    """What the player lets the AI of a house do: 'Off', 'Fighter', or to build as well. A benchmark game has no such switch."""
    return (state.get('partner') or {}).get('role')


def builds(state):
    return role(state) not in ('Off', 'Fighter')


FIGHTER_SECONDS = 30  # Game seconds between the decisions of an AI that only sends the army: that changes slowly.


class Window:
    """The game between two decisions: it runs the standing plans and coalesces routine events and rejected-order noise,
    until the next decision is due by the clock or by an event."""
    def __init__(self, game, state, seconds, minimum, *, wake_policy='all', standing=None, reporter=None, cadence=None,
                 waker=None):
        self.game, self.seconds, self.minimum, self.wake_policy = game, seconds, minimum, wake_policy
        self.standing, self.reporter, self.waker = standing, reporter, waker
        self.cadence = cadence if cadence is not None else DecisionCadence()
        self.state = self.opened = state
        self.role = role(state)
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
        if isinstance(self.game, HostedGame) and not self.state['done']:
            self.seen(self.game.snapshot())
        self.state['alerts'] = self.alerts
        return self.state

    def advance(self, duration, **live):
        try:
            state = self.game.advance(duration, **live)
        except ValueError as error:
            # Selling or demolishing the last building can end a paused game inside send_orders.
            if str(error) != 'game has ended':
                raise
            state = self.game.get_state()
            if not state['done']:
                raise
        self.segments += 1
        self.seen(state)

    def seen(self, state):
        self.state = state
        self.alerts.extend(state['alerts'])
        self.fresh_builders = {b['id'] for b in state['builders']} - self.known_builders
        if self.standing is not None and self.fresh_builders:
            # A factory whose type already has a plan starts on it and needs no call.
            planned = self.standing.adopt(state, self.fresh_builders)
            self.known_builders |= planned
            self.fresh_builders -= planned

    def judge(self):
        """Whether the next decision is due."""
        state, cadence, waker = self.state, self.cadence, self.waker
        elapsed = state['seconds'] - self.opened['seconds']
        if role(state) != self.role or not builds(state):
            # The player has changed what the AI does, or it only sends the army: then it waits for units to send.
            changed = role(state) != self.role
            units = 'free_army' in state and state['free_army']['units'] and elapsed >= self.minimum
            if not self.due and (changed or units):
                self.due, cadence.urgent, cadence.reason = True, False, 'role' if changed else 'timer'
            return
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
        orders = self.standing.ready(state) if self.standing is not None and builds(state) else []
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


def taken_sites(orders, plan, seen, now):
    """Take out of a live answer what a standing plan has started on the same site while the model was thinking; how many."""
    def plots(state):
        return {(row['item'], *row['at']) for rows in [state['buildings'], *(b['queue'] for b in state['builders'])]
                for row in rows if row.get('at')}

    started = plots(now) - plots(seen)
    taken = 0
    for batch in [orders, *(row['orders'] for row in plan or () if isinstance(row, dict) and isinstance(row.get('orders'), list))]:
        keep = [order for order in batch if not (
            isinstance(order, dict) and order.get('op') in ('plan', 'place', 'build') and isinstance(order.get('at'), list)
            and (order.get('item'), *order['at']) in started)] if started else batch
        taken += len(batch) - len(keep)
        batch[:] = keep
    return taken


def announce(game, orders, notes, item, length=300):
    """A decision for the person watching the match: what the model ordered, then its own notes."""
    for text, row in ((orders, dict(item=item) if item is not None else {}), (notes, {})):
        text = ' '.join(str(text or '').encode('ascii', 'ignore').decode().split())
        if text:
            game.request('announce', text=text if len(text) <= length else text[:length - 3].rsplit(' ', 1)[0] + '...', **row)


RESULTS = dict(won='win', lost='loss', time_limit='draw')  # A hosted game's outcomes in a player's words.
ENDINGS = dict(won='You won', lost='You lost', draw='A draw', time_limit='A draw: nobody had won when the time was up')
CHAT_LINE = 96  # Characters of one line in the chat panel of a game somebody plays.


class Seat:
    """One game: the model decides, its standing plans fill in, and the game goes on to the next decision. The benchmark
    waits for every answer. A live game, which somebody watches or plays, does not."""

    def __init__(self, args, game, setup, *, benchmark=None, knowledge=''):
        self.args, self.game, self.setup, self.benchmark, self.knowledge = args, game, setup, benchmark, knowledge
        self.control, self.hosted = args.preset == 'none', isinstance(game, HostedGame)
        self.live = args.live = not self.control and (self.hosted or bool(args.watch))
        args.hosted = self.hosted
        self.chat = args.chat = (Chat(args.engine, args.model, game.results, client=getattr(args, 'api_client', None))
                                 if args.one_chat and not args.command and not self.control else None)
        self.initial = game.state
        self.state = game.snapshot() if self.hosted else self.initial
        self.informed, self.waker = args.informed, None
        self.intel, self.journal, self.critiques = (getattr(args, name, None) for name in ('intel', 'journal', 'critiques'))
        if self.informed:
            from agent_seat_informed import Waker
            self.waker = Waker()
        self.reporter, self.cadence = ManagementReport(self.initial), DecisionCadence()
        self.standing = StandingPlan() if 'standing' in args.strategy else None
        self.notes, self.goals, self.previous = '', [], None
        self.turns = self.native_turns = self.agent_calls = self.automatic = self.rejected = self.reported_turns = 0
        self.reasons, self.tokens, self.latencies, self.throttled = Counter(), Counter(), [], 0.0
        self.delays = deque(maxlen=5)  # Live: game seconds from the last questions to their orders.
        self.asking = self.failure = None  # The question under way in a live game; why the model is no longer asked.
        self.unusable = 0                  # Turns without one usable answer.
        self.log, self.report_file = game.results / 'model-turns.jsonl', game.results / 'report.md'
        self.log.write_text('')
        self.report_file.write_text('# Game management report\n\n')
        self.notes_file = args.notes_file or game.results / 'notes.json'
        self.save_notes()

    def save_notes(self, **style):
        self.notes_file.write_text(json.dumps(dict(game_id=self.state['game_id'], notes=self.notes, previous=self.previous),
                                              **style) + '\n')

    def report(self, text):
        with self.report_file.open('a') as file:
            file.write(text + '\n')

    def play(self):
        """Until the game is over, or the model no longer answers."""
        while self.turns < self.args.max_turns and not self.state['done'] and self.failure is None:
            if builds(self.state) or self.state.get('free_army', {}).get('units'):
                self.turn()
            else:  # The player has switched the AI off, or it has nothing to send.
                window = self.window(self.state)
                self.state = window.run()
                self.followed(window)

    def window(self, state):
        seconds, minimum = turn_window(self.args, state, informed=self.journal is not None)
        if 'free_army' in state:
            minimum = FIGHTER_SECONDS if state['free_army']['units'] else 0
        return Window(self.game, state, seconds, minimum, wake_policy=self.args.wake_policy, standing=self.standing,
                      reporter=self.reporter, cadence=self.cadence, waker=self.waker)

    def followed(self, window):
        """Count what the standing plans ordered in this window."""
        self.native_turns += window.segments
        for batch in window.automatic:
            self.automatic += len(batch['orders'])
            self.refused(batch['results'])

    def refused(self, results):
        reasons = [result['reason'] for result in results if not result['ok']]
        self.rejected += len(reasons)
        self.reasons.update(reasons)
        return len(reasons)

    def ask(self, state, notes, standing, journal):
        """A question on this state: (orders, what else the answer holds)."""
        try:
            answer = invoke(self.args, state, self.game.results, self.knowledge, notes, self.previous,
                            standing=standing, journal=journal)
        except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
            self.agent_calls += len(getattr(error, 'attempts', []))
            raise
        self.agent_calls += len(answer[1]['attempts'])
        return answer

    def turn(self):
        """One decision, and the game up to the next one."""
        args, game, cadence, state = self.args, self.game, self.cadence, self.state
        fights = 'free_army' in state  # It only sends the army: nothing to build, so no plans and no journal.
        standing, journal = (None, None) if fights else (self.standing, self.journal)
        args.informed = 0 if fights else self.informed
        args.standing_context = standing.context() if standing is not None else []
        args.current_report = self.reporter.render(state, self.notes, args.standing_context, self.goals)
        self.report(args.current_report)
        segment, now, plan = None, state, None  # now is what the orders find.
        if self.control:
            orders, metadata = [], dict(engine='control', model=None, reported_model=None, tokens=None,
                                        usage_reported=False, latency_seconds=0.0, notes='')
        else:
            if self.live:
                args.answer_delay = round(sum(self.delays) / len(self.delays)) if self.delays else 30
            if journal is not None:
                window, minimum = turn_window(args, state, informed=True)
                if self.live:  # The next orders come one answer after the next question, and that after this answer.
                    window, minimum = (max(span, args.answer_delay) + args.answer_delay for span in (window, minimum))
                text = prepare_turn(args, game, state, self.previous, minimum if args.wake_policy == 'all' else window)
            args.plan_revision_due = self.turns % args.plan_refresh_turns == 0
            args.recent_rejections = cadence.context()
            try:
                if self.live:
                    segment, draft = self.window(state), standing.draft() if standing is not None else None
                    self.asking = LiveDecision(functools.partial(self.ask, state, self.notes, draft, journal))
                    segment.think(self.asking)
                    now = segment.state
                    if now['done']:  # The game was over before the answer came.
                        self.followed(segment)
                        self.state = now
                        return
                    orders, metadata = self.asking.result()
                    self.asking = None
                    self.delays.append(now['seconds'] - state['seconds'])
                else:
                    self.throttled += cadence.pace(args.min_decision_wall_seconds)
                    orders, metadata = self.ask(state, self.notes, standing, journal)
            except GameClosed:
                raise
            except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
                self.failure = reply_failure(error, state, game.results)
                return
            plan = metadata.pop('standing_plan')
            if self.live and (self.hosted or self.chat is not None):
                metadata['sites_already_started'] = taken_sites(orders, plan, state, now)
            if self.live and standing is not None:
                with suppress(ValueError):  # invoke has checked these rows already: a bad one is known.
                    standing.update(plan, state)
            self.learned(metadata, state, journal)
        skipped = reconcile_yard_edits(orders, state, now)
        if skipped:
            metadata['skipped_yard_edits'] = skipped
        direct = len(orders)
        automatic = (standing.ready(now, {o.get('builder') for o in orders}, 64 - direct)
                     if standing is not None and direct < 64 and builds(now) else [])
        orders = orders + automatic
        results = game.send_orders(orders)['results']
        self.reporter.ordered(now, orders, results)
        cadence.record(orders, results, decision=True)
        if standing is not None:
            standing.bind_deployments(plan, state, orders, results)
            standing.accept(automatic, results[direct:])
            self.automatic += len(automatic)
        said = summary(orders, results, now) if self.live else ''
        if self.live:
            self.announce(said, metadata, picture(orders, results))
        rejected = self.refused(results)
        fixes = []
        if journal is not None and args.fix_rounds:
            pending = [dict(order=order, reason=result['reason'])
                       for order, result in zip(orders[:direct], results[:direct]) if not result['ok']]
            state, refused = self.fix(state, pending, direct - len(pending), text, metadata, fixes)
            rejected += refused
        if not self.live:
            segment = self.window(state)
        after = segment.run() if self.failure is None else state  # A failed fix ends the game without another turn.
        self.followed(segment)
        self.notes, goals = metadata.pop('notes'), metadata.pop('goals', None)
        self.goals = self.goals if goals is None else goals
        self.previous = dict(turn_id=state['turn_id'], orders=orders, results=results)
        if skipped:
            self.previous['skipped_yard_edits'] = skipped
        self.previous['automatic_batches'] = segment.automatic
        if fixes:
            self.previous['fixes'] = fixes
        self.save_notes(indent=2)
        entry = dict(game_id=state['game_id'], turn_id=state['turn_id'], cycle=state['cycle'],
                     seconds=state['seconds'], next_seconds=after['seconds'], native_advances=segment.segments,
                     orders=orders, results=results, rejected_orders=rejected,
                     automatic_batches=segment.automatic, **(dict(landed_seconds=now['seconds']) if self.live else {}),
                     alerts=after['alerts'], notes=self.notes,
                     harness_revision=self.setup['harness_revision'], wake_reason=cadence.reason,
                     economy=after['economy'], army=after['army'], **metadata)
        entry['management_report'] = args.current_report
        entry['goals'] = self.goals
        if journal is not None:
            entry['fixes'] = fixes
        line = json.dumps(entry, separators=(',', ':'))
        with self.log.open('a') as log:
            log.write(line + '\n')
        self.turns += 1
        self.unusable += metadata.get('unusable', False)
        self.latencies.append(metadata['latency_seconds'])
        self.reported_turns += self.spent(metadata.get('attempts', [metadata]))
        if metadata['reported_model']:
            self.setup['reported_model'] = metadata['reported_model']
        print(line if not self.hosted else
              f"{state['seconds']:.0f} s, answered at {now['seconds']:.0f} s: {said or 'no new orders'}", flush=True)
        self.state = after

    def learned(self, metadata, state, journal, **fix):
        """Keep an answer's journal rows and its remark about the interface."""
        remark = metadata.pop('feedback', None)
        if self.critiques is not None and remark is not None:
            self.critiques.add(remark, turn=state['turn_id'], seconds=state['seconds'])
        if journal is not None:
            metadata['journal'] = journal.commit(metadata['journal'], turn=state['turn_id'], metrics=self.intel.metrics, **fix)

    def fix(self, state, pending, accepted, text, metadata, fixes):
        """Rejected orders go back to the model on the same paused turn: time does not move until it answers. Adds to the
        turn's metadata and fixes; returns the state after them and how many more orders were rejected."""
        args, game, more = self.args, self.game, 0
        while pending and len(fixes) < args.fix_rounds:
            state = game.get_state()
            args.order_fix = dict(batch=len(fixes) + 1, rejected=pending, accepted_orders=accepted,
                                  note='Accepted orders already ran. Return corrected orders for the rejected ones only, or [] to drop them.')
            if self.chat is None:
                args.intelligence = text
            args.standing_context = self.standing.context() if self.standing is not None else []
            args.recent_rejections = self.cadence.context()
            try:
                fixed, extra = self.ask(state, metadata['notes'], self.standing, self.journal)
            except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
                self.failure = reply_failure(error, state, game.results)
                break
            finally:
                args.order_fix = None
            if self.standing is not None:
                extra.pop('standing_plan')
            self.learned(extra, state, self.journal, fix=True)
            record = dict(batch=len(fixes) + 1, rejected=pending, orders=fixed,
                          skipped_yard_edits=reconcile_yard_edits(fixed, state, state), journal=extra['journal'],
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
            record['results'] = results = game.send_orders(fixed, batch=record['batch'])['results']
            self.reporter.ordered(state, fixed, results)
            self.cadence.record(fixed, results, decision=True)
            more += self.refused(results)
            still = [dict(order=order, reason=result['reason'])
                     for order, result in zip(fixed, results) if not result['ok']]
            if still == pending:
                break  # Unchanged orders failed for unchanged reasons; the next turn lists them again.
            pending, accepted = still, len(fixed) - len(still)
        return state, more

    def announce(self, said, metadata, item):
        """Tell the people in a live game what has been decided. Somebody who plays it gets one short line, or none."""
        if not self.hosted:
            announce(self.game, said, metadata['notes'], item)
            return
        if metadata.get('unusable'):
            print(metadata['attempts'][-1]['error'], flush=True)
            said, item = 'no usable answer this time', None
        announce(self.game, said, None, item, CHAT_LINE)

    def spent(self, attempts):
        """Add up the tokens; whether any of these calls reported them."""
        counts = [count for count in (token_counts(attempt['tokens']) for attempt in attempts) if count is not None]
        for count in counts:
            self.tokens.update(count)
        return bool(counts)

    def close(self):
        """Nothing is asked any more, and no program keeps anything of this game's chats."""
        if self.asking is not None:
            self.asking.end()
        if self.chat is not None:
            self.chat.close()

    def finish(self, interrupted=False):
        """End the game and write down how it went: score.json, last and whole. A game that went away ends with the last
        state seen."""
        game, reporter, intel, journal = self.game, self.reporter, self.intel, self.journal
        final = game.state
        if not interrupted:
            try:
                final = game.end_game()
            except NativeShutdownError as error:
                final = error.final_state
                final['native_shutdown_failure'] = dict(message=str(error), returncode=game.process.returncode)
            except GameClosed:
                interrupted = True
        self.last_report = reporter.render(final, self.notes, self.standing.context() if self.standing is not None else [],
                                           self.goals, final=True)
        self.report(self.last_report)
        start, end, failure = self.initial['economy'], final['economy'], self.failure
        elapsed = final['seconds'] - self.initial['seconds']
        final['run'], final['agent_notes'] = self.setup, self.notes
        final['execution_status'] = 'interrupted' if interrupted else 'failed' if failure else 'completed'
        if self.hosted:
            final['result'] = RESULTS.get(final['outcome'], final['outcome'])
        if failure:
            final['failure'] = failure
            self.spent(failure['attempts'])
        income = end['spice_delivered'] - start['spice_delivered'] + end['tax_received'] - start['tax_received']
        idle = final['production_time']
        idle_seconds = sum(row['idle_seconds'] for row in idle.values())
        available_seconds = sum(row['available_seconds'] for row in idle.values())
        turns, latencies, cadence = self.turns, sorted(self.latencies), self.cadence
        final['scorecard'] = dict(turns=turns, native_turns=self.native_turns, agent_calls=self.agent_calls, game_seconds=elapsed,
                                 **({} if self.chat is None else dict(chats=self.chat.number)),
                                 automatic_orders=self.automatic,
                                 rejected_orders=self.rejected, rejection_reasons=dict(self.reasons),
                                 repeat_rejected_orders=cadence.repeat_rejected_orders,
                                 repeat_rejection_decisions=cadence.repeat_rejection_decisions,
                                 suppressed_rejection_wakes=cadence.suppressed_rejection_wakes,
                                 deferred_nonurgent_wakes=cadence.deferred_nonurgent_wakes,
                                 wall_throttle_seconds=self.throttled,
                                 producer_idle_measurement='native_cycle_observer_left_endpoint',
                                 latency_mean_seconds=sum(latencies) / turns if turns else None,
                                 latency_p50_seconds=(latencies[(turns - 1) // 2] + latencies[turns // 2]) / 2 if turns else None,
                                 latency_p95_seconds=latencies[math.ceil(turns * .95) - 1] if turns else None,
                                 tokens=dict(self.tokens) if self.tokens else None, usage_reported_turns=self.reported_turns,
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
                                 storage_lost=end['storage_lost'] - start['storage_lost'], fighting=reporter.metrics)
        if journal is not None:
            import agent_seat_informed as info
            intel.section(final)
            final['decision_journal'] = journal.stats()
            result = 'reply_failure' if failure and failure.get('type') == 'DecisionFormatError' else final.get('outcome')
            header = (f"Outcome: {result} at {info.clock(final['seconds'])}. "
                      f'Final numbers: {info.metrics_text(intel.metrics)}.')
            if not failure and result == 'time_limit':
                ranking = info.draw_standings(final, intel.catalog)
                if ranking:
                    final['draw_standings'] = ranking
                    header += '\n\n' + info.draw_text(ranking)
                    self.report('\n' + info.draw_text(ranking))
            (game.results / 'decision-summary.md').write_text(journal.summary(header, intel.metrics), encoding='utf-8')
            comparison = (self.benchmark.comparison(intel.own_points) if self.benchmark is not None
                          else dict(agent=intel.own_points))
            (game.results / 'benchmark.json').write_text(json.dumps(comparison, indent=2) + '\n', encoding='utf-8')
            if self.informed > 1:
                (game.results / 'combat.md').write_text(intel.combat_page(final, '# Army combat'), encoding='utf-8')
        self.report(f"Execution: {final['execution_status']}; agent CLI calls {self.agent_calls}; decisions {turns}; "
                    f"tokens {self.tokens.get('total', 'unreported')}; producer idle "
                    f"{idle_seconds:.1f}/{available_seconds:.1f}s.")
        # Publish a terminal score only after the native recording is complete and flushed.
        game.close()
        score = game.results / 'score.json'
        score.with_name('.score.json.tmp').write_text(json.dumps(final, indent=2) + '\n')
        os.replace(score.with_name('.score.json.tmp'), score)
        return final

    def debrief(self, final):
        """One last question, once the result is safe: see agent_seat_notes. Nothing that goes wrong with it matters to the
        game. A model that has stopped answering is not asked, nor one that has hardly played."""
        if (self.failure or self.critiques is None or not self.turns or
                final['seconds'] - self.initial['seconds'] < game_notes.SHORTEST_GAME):
            return
        record = dict(status='no answer', late=[], attempts=[])
        try:
            with game_notes.held(self.args.game_notes) as earlier:
                if self.settled(record):
                    self.last_question(final, earlier, record)
        except GameClosed:
            record['status'] = 'stopped'
            raise
        except Exception as error:
            record['error'] = f'{type(error).__name__}: {error}'
        finally:
            with suppress(OSError):
                (self.game.results / 'debrief.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
            if self.hosted:
                print(f"The question after the game: {record['status']}.", flush=True)

    def settled(self, record):
        """Wait for the question that was under way when a live game ended, or give it up. False when its call cannot be
        ended: nothing is asked beside it."""
        asking, self.asking = self.asking, None
        if asking is None:
            return True
        if asking.end(min(self.args.agent_timeout, game_notes.SETTLE_SECONDS)):
            if asking.reply is not None:
                record['late'] = asking.reply[1]['attempts']
            return True
        if asking.thread.is_alive():
            self.asking = asking
            return False
        AGENTS_ENDED.clear()
        if self.chat is not None:
            self.chat.end()  # Nobody knows what it has read.
        return True

    def last_question(self, final, earlier, record):
        """Ask it, and keep the notes and the remarks about the interface. It is asked for again once when the reply cannot
        be read, and once when a chat did not go on. Adds to the record."""
        import agent_seat_informed as info
        args, results = self.args, self.game.results
        if self.chat is None and not args.command:
            self.chat = Chat(args.engine, args.model, results, client=getattr(args, 'api_client', None))
        chat = self.chat
        pages = dict(management_report=self.last_report, **{
            name: (results / file).read_text(encoding='utf-8')
            for name, file in (('decision_summary', 'decision-summary.md'), ('combat', 'combat.md'))})
        question = game_notes.question(
            f"{ENDINGS.get(final['outcome'], 'It was stopped before it was decided')}, at {info.clock(final['seconds'])}.",
            self.facts(final), final['game_id'], final['turn_id'], earlier=earlier,
            reported=[row['obstacle'] for row in self.critiques.records])
        whole = '\n\n'.join([*pages.values(), question])
        wrong, name = '', 'debrief'

        def command_input():
            return json.dumps(dict(
                game_id=final['game_id'], turn_id=final['turn_id'], seconds=final['seconds'], house=final['house'], done=True,
                outcome=final['outcome'], **pages, decision_context=dict(
                    instructions=question, play_knowledge=earlier or '', **(dict(format_correction=wrong) if wrong else {}))),
                              separators=(',', ':'))

        for number in range(3):
            if chat is not None and chat.goes_on:  # One that began in the middle of the game needs the record of all of it.
                system, prompt = chat.known['system'], chat.say(wrong or (question if chat.number == 1 else whole))
            else:
                system, prompt = game_notes.ALONE, whole + ('\n' + wrong if wrong else '')
                if chat is not None:
                    chat.begin(system)
            attempt, started = dict(chat=None if chat is None else chat.number), time.monotonic()
            record['attempts'].append(attempt)
            try:
                reply, attempt['tokens'], attempt['reported_model'], attempt['latency_seconds'] = exchange(
                    args, chat, system, prompt, command_input, results, name, final, game_notes.ANSWER_SECONDS, attempt=number)
                said = game_notes.answer(reply)
                if said is None and not args.command:
                    raise DecisionFormatError('it has neither "notes" nor "improvements"', attempt['tokens'],
                                              attempt['reported_model'])
                break
            except GameClosed:
                raise
            except (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired) as error:
                attempt.update(latency_seconds=time.monotonic() - started, error=str(error),
                               tokens=getattr(error, 'usage', None), reported_model=getattr(error, 'model', None))
                if isinstance(error, DecisionFormatError) and not wrong:
                    wrong, name = game_notes.correction(error, earlier is not None), 'debrief.format-retry'
                elif not isinstance(error, DecisionFormatError) and chat is not None and chat.failed(error):
                    name += '.new-chat'
                else:
                    return
        else:
            return
        notes, improvements = said or ('', [])
        known = len(self.critiques.records)
        for row in improvements:
            self.critiques.add(row, turn=final['turn_id'], seconds=final['seconds'], last=True)
        if notes and args.game_notes:
            game_notes.save(args.game_notes, notes)
        record.update(status='answered', notes=len(notes), improvements=len(self.critiques.records) - known)

    def facts(self, final):
        """What the model is told about the whole game beside its outcome."""
        import agent_seat_informed as info
        rows = [f'Final numbers: {info.metrics_text(self.intel.metrics)}.']
        if self.rejected:
            rows.append(f'The engine refused {self.rejected} of the orders: ' + '; '.join(
                f'{count} x {reason}' for reason, count in self.reasons.most_common(5)) + '.')
        if self.unusable:
            rows.append(f'{self.unusable} of your {self.turns} replies had no usable orders.')
        if self.benchmark is not None:
            rows.append(f'Native QuantBot alone in this seat: {self.benchmark.outcome()}.')
        return rows


def build_parser():
    """This script's options. dunecity-agent play starts from their defaults."""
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
    parser.add_argument('--game-notes', type=Path,
                        help="The model's notes from its earlier games: this one starts with them, and its last answer replaces them")
    parser.add_argument('--benchmark-dir', type=Path,
                        help='Informed seat: native control results shown each turn as the benchmark')
    parser.add_argument('--fix-rounds', type=int, default=3,
                        help='Informed seat: same-turn fix requests after rejected orders (0..8)')
    parser.add_argument('--chat', dest='one_chat', action='store_true',
                        help='Ask in one chat for the whole game: everything once, then only what has changed; '
                             'without it each question stands alone')
    parser.set_defaults(minutes=20)
    return parser


def main():
    global TOLERANT_JSON_KEY
    parser = build_parser()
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
    if args.game_notes and (args.recall_command or args.playbook_dir or args.informed != 2):
        parser.error('--game-notes requires --informed 2 and goes without --recall-command and --playbook-dir')
    if args.benchmark_dir and not args.informed:
        parser.error('--benchmark-dir requires --informed')
    if not 0 <= args.fix_rounds <= 8:
        parser.error('--fix-rounds must be 0..8')
    if args.one_chat and args.informed != 2:
        parser.error('--chat requires --informed 2')
    args.results.mkdir(parents=True, exist_ok=True)
    revision, benchmark = HARNESS_REVISION, None
    if args.informed:
        import agent_seat_informed as seat_informed
        revision, TOLERANT_JSON_KEY = CHAT_REVISION if args.one_chat else f'informed-v{args.informed}', 'turn_id'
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
        'game-notes-v1' if args.game_notes else
        'playbook-plus-analyst-v1' if brief else
        'playbook-only' if args.learning == 'on' else 'off'
    )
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
    with game_from_args(args) as game:
        setup.update(game_id=game.state['game_id'], house=game.state['house'])
        if args.informed:
            prepare_builder(args, game, benchmark)
            setup['informed'].update(brief_bytes=len(args.brief.encode('utf-8')), brief_sha256=args.brief_sha256)
        knowledge = memory_hook(args.recall_command, setup, args.results, 'recall', args.agent_timeout) if args.recall_command else ''
        if args.game_notes:
            knowledge = starting_notes(args)
        if args.playbook_dir and args.learning == 'on':
            from agent_seat_playbook import frozen_prompt, load_prompt
            knowledge = frozen_prompt(args.playbook_input) if args.playbook_input else load_prompt(args.playbook_dir, setup)
            (args.results / 'playbook-input.txt').write_text(knowledge)
        if brief:
            (args.results / 'analyst-brief-input.txt').write_text(brief)
            knowledge += '\n\nAnalyst findings (observed cohorts; candidate guidance, separate from curator hypotheses):\n' + brief
        seat = Seat(args, game, setup, benchmark=benchmark, knowledge=knowledge)
        try:
            seat.play()
            final, failure = seat.finish(), seat.failure
            seat.debrief(final)
        finally:
            seat.close()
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


def starting_notes(args):
    """What the model remembers from its earlier games, also kept with this game's results."""
    notes = game_notes.load(args.game_notes)
    if notes:
        (args.results / 'notes-before.txt').write_text(notes + '\n', encoding='utf-8')
    return notes


class Hangup:
    """The game stops its agent with SIGTERM when it goes away. While the seat plays, and while it asks its last question,
    that raises GameClosed in this thread, as the end of the connection would. In between it is ignored, so that the
    result is always written."""
    def __init__(self):
        self.armed, self.stopped = True, False
        signal.signal(signal.SIGTERM, self.received)

    def received(self, *_):
        self.stopped = True
        if self.armed:
            self.armed = False
            raise GameClosed('the game stopped the agent')


def play_hosted(args, game):
    """dunecity-agent play: one house of a game somebody plays, until that game ends or goes away. args are this script's
    defaults with the profile's engine, model, effort, command, agent_timeout, api_client, game_notes, profile and label; game
    is a HostedGame. It is asked, and keeps its chat, as in the benchmark. Returns the final state."""
    args.informed, args.one_chat, args.fix_rounds, args.max_turns = 2, True, 0, math.inf
    args.min_decision_seconds = args.seconds
    os.environ.pop('AGENT_SEAT_MODEL_CLOCK', None)
    prepare_builder(args, game)
    engine = 'command' if args.command else args.engine
    setup = dict(harness='dunecity-agent', harness_revision=CHAT_REVISION, hosted=True, game_id=game.game_id, house=args.house,
                 profile=args.profile, label=args.label, engine=engine, model=args.model, effort=args.effort,
                 version=game.capabilities.get('version'), map=game.state['match'].get('map'),
                 speed=game.capabilities['realtime_speed'], game_speed_ms=game.capabilities.get('game_speed_ms'),
                 think_limit_seconds=args.agent_timeout, strategy=args.strategy, plan_refresh_turns=args.plan_refresh_turns,
                 brief_sha256=args.brief_sha256, loop_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    seat, hangup, interrupted = Seat(args, game, setup, knowledge=starting_notes(args)), Hangup(), False
    try:
        try:
            seat.play()
        except GameClosed as error:
            interrupted = True
            print(f'Stopping: {error}.', flush=True)
        finally:
            hangup.armed = False
        if seat.failure:
            print(f"Stopped after {MAX_UNUSABLE} failed replies; the last: {seat.failure['type']}: {seat.failure['message']}",
                  flush=True)
            with suppress(ValueError, GameClosed):  # Only the chat line is lost.
                game.announce(f'stopped after {MAX_UNUSABLE} failed replies; QuantBot plays on')
        final = seat.finish(interrupted)
        with suppress(GameClosed):
            hangup.armed = True
            if not hangup.stopped:
                seat.debrief(final)
        return final
    finally:
        hangup.armed = False
        seat.close()


if __name__ == '__main__':
    raise SystemExit(main())
