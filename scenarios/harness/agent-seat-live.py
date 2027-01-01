#!/usr/bin/env python3
"""Play one builder-seat game in real time: the game keeps running while the model thinks.

Decision modes (--mode):
  timebox  one model call at a time, each capped at --think-seconds of wall time (30 or 60);
           the next call starts on a fresh snapshot once the opening yard needs a refill.
  relay    a new call starts every --relay-interval seconds on a fresh snapshot, with up to
           --max-agents deciding at once; each may think for interval x max-agents seconds.
Orders apply at whatever cycle it is when the reply arrives. The native trace keeps each batch's
snapshot and applied cycle, so a lockstep game can replay the run exactly.

Every landed decision appears in the game's chat panel. With --spectate (the default) the game
renders at 960x640 and http://HOST:PORT/ streams it next to the decision feed.

dunecity-agent play runs the same seat in a game a player started (play_hosted): the game spawns it
for a house whose AI is an LLM agent profile and talks to it over two inherited descriptors.

Example, from the staging checkout:
  python3 scenarios/harness/agent-seat-live.py --results /tmp/live-relay --mode relay
"""
import argparse
from contextlib import suppress
from copy import deepcopy
from collections import Counter, deque
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import importlib.util
import io
import json
import math
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import threading
import time

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
# A private module instance, like the versus runner: its agent-process registry belongs to this game.
_spec = importlib.util.spec_from_file_location('_agent_seat_live_loop', HERE / 'agent-seat-loop.py')
loop = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(loop)

from agent_seat import FRAME_HEIGHT, FRAME_WIDTH, GameClosed  # noqa: E402  (after the harness path is set)
from agent_seat_report import picture, summary  # noqa: E402

CYCLES_PER_SECOND = 62.5  # GAMESPEED_DEFAULT: 16 ms per game cycle at normal speed.
ERRORS = (ValueError, RuntimeError, OSError, subprocess.TimeoutExpired)
RESULTS = dict(won='win', lost='loss', time_limit='draw', draw='draw')
COUNTS = ('decisions', 'timeouts', 'errors', 'discarded', 'skipped_starts', 'agent_calls',
          'accepted_orders', 'rejected_orders', 'automatic_orders')
PLAN_REFRESH_DECISIONS = 5
FAILURE_STREAK = 3
FIGHTER_SECONDS = 30  # Game seconds between a Fighter's decisions: about what a fast model takes at 8x speed.
STOP_GRACE_SECONDS = 1.5  # A model call still running when play stops gets this long; then it is abandoned.
CHAT_CHARACTERS = 96  # One chat line across the 960-pixel view; the spectator feed keeps the full text.

PAGE = """<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>DuneCity live agent</title>
<style>
body{margin:0;padding:12px;background:#16130f;color:#e8dfcc;font:14px/1.45 -apple-system,BlinkMacSystemFont,system-ui,sans-serif;
display:flex;flex-wrap:wrap;gap:16px;align-items:flex-start}
#view{flex:1 1 600px;min-width:320px;max-width:960px}
#frame{display:block;width:100%;aspect-ratio:3/2;background:#000;border-radius:4px}
#side{flex:0 1 340px;min-width:260px}
h1{font-size:16px;margin:0 0 6px}
#status div{margin:2px 0}
.meta{color:#a99c85;font-size:12px}
.row{border-top:1px solid #3b3327;padding:8px 0}
.miss{color:#e6a26a}
.notes{color:#a99c85;font-size:12px;white-space:pre-wrap;margin-top:4px}
</style></head><body>
<div id="view"><img id="frame" alt="The game view appears once the game starts"></div>
<div id="side"><h1>DuneCity live agent</h1><div id="status">Starting the game</div><div id="feed"></div></div>
<script>
const frame=document.getElementById('frame'),statusBox=document.getElementById('status'),feedBox=document.getElementById('feed');
let shown=null,frameMs=125,stopped=false;
const clock=s=>{s=Math.max(0,Math.floor(s));return Math.floor(s/60)+':'+String(s%60).padStart(2,'0')};
function add(parent,text,cls){const d=document.createElement('div');d.textContent=text;if(cls)d.className=cls;parent.appendChild(d);return d}
async function nextFrame(){
  try{const r=await fetch('frame.jpg',{cache:'no-store'});
    if(r.ok){const url=URL.createObjectURL(await r.blob());
      await new Promise(done=>{frame.onload=frame.onerror=done;frame.src=url});
      if(shown)URL.revokeObjectURL(shown);shown=url}}catch(e){}
  if(!stopped)setTimeout(nextFrame,frameMs)}
async function nextFeed(){
  try{const data=await(await fetch('feed.json',{cache:'no-store'})).json(),run=data.setup,s=data.status;
    frameMs=1000/run.fps;
    statusBox.replaceChildren();
    add(statusBox,run.mode+' mode, '+run.speed+'x speed, '+run.think_limit_seconds+'s think limit, '+run.agent,'meta');
    add(statusBox,s.phase==='playing'?'Game time '+clock(s.seconds)+' of '+clock(run.minutes*60)+', '+s.credits+' credits'
      :s.phase==='ended'?'Game over: '+s.result+' ('+s.outcome+') at '+clock(s.seconds):'Starting the game');
    const thinking=(s.thinking||[]).map(t=>'#'+t.agent+' on '+clock(t.saw)+' for '+Math.round(t.elapsed)+'s');
    add(statusBox,'Thinking: '+(thinking.length?thinking.join(', '):'none'));
    add(statusBox,(s.decisions||0)+' decisions, '+(s.timeouts||0)+' out of time, '+(s.errors||0)+' failed; '
      +(s.accepted_orders||0)+' orders accepted ('+(s.automatic_orders||0)+' from standing plans), '+(s.rejected_orders||0)+' rejected','meta');
    feedBox.replaceChildren();
    for(const d of data.decisions){const row=add(feedBox,'','row');add(row,d.text,d.kind==='landed'?'':'miss');if(d.notes)add(row,d.notes,'notes')}
    if(s.phase==='ended')stopped=true;
  }catch(e){if(!stopped){stopped=true;add(statusBox,'The live feed has stopped.','meta')}}
  if(!stopped)setTimeout(nextFeed,1000)}
nextFrame();nextFeed();
</script></body></html>
"""


class Feed:
    """What the spectator page shows: written by the game thread, read by page requests."""
    def __init__(self, setup, spectate):
        self.lock, self.encoding = threading.Lock(), threading.Lock()
        self.setup, self.status, self.decisions = setup, dict(phase='starting'), deque(maxlen=40)
        self.frames, self.cached = None, (0, None)
        self.image = None
        if spectate:
            from PIL import Image  # Only the spectator page needs it; fail before the game starts.
            self.image = Image

    def update(self, **status):
        with self.lock:
            self.status = dict(self.status, **status)  # Replaced, never mutated: readers hold a stable dict.

    def decided(self, row):
        with self.lock:
            self.decisions.appendleft(row)

    def view(self):
        with self.lock:
            return dict(setup=self.setup, status=self.status, decisions=list(self.decisions))

    def jpeg(self):
        """The newest game frame, encoded once however many viewers ask for it."""
        if self.frames is None:
            return None
        with self.encoding:
            count, frame = self.frames.latest()
            if frame is None:
                return None
            if self.cached[0] != count:
                picture = io.BytesIO()
                self.image.frombuffer('RGBA', (FRAME_WIDTH, FRAME_HEIGHT), frame, 'raw', 'RGBA', 0, 1) \
                    .convert('RGB').save(picture, 'JPEG', quality=80)
                self.cached = count, picture.getvalue()
            return self.cached[1]


def serve(feed, port):
    class Spectator(BaseHTTPRequestHandler):
        def do_GET(self):
            path = self.path.split('?', 1)[0]
            if path == '/':
                body, kind = PAGE.encode(), 'text/html; charset=utf-8'
            elif path == '/feed.json':
                body, kind = json.dumps(feed.view(), separators=(',', ':')).encode(), 'application/json'
            elif path == '/frame.jpg':
                body, kind = feed.jpeg(), 'image/jpeg'
            else:
                body, kind = None, None
            try:
                if body is None:
                    self.send_error(404 if kind is None else 503)
                    return
                self.send_response(200)
                self.send_header('Content-Type', kind)
                self.send_header('Content-Length', str(len(body)))
                self.send_header('Cache-Control', 'no-store')
                self.end_headers()
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass  # The viewer left mid-response.

        def log_message(self, *_):
            pass  # One request per frame; the console carries the decisions.

    server = ThreadingHTTPServer(('0.0.0.0', port), Spectator)
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, name='spectator', daemon=True).start()
    return server


def clock(seconds):
    seconds = max(0, int(seconds))
    return f'{seconds // 60}:{seconds % 60:02d}'


def mean(values):
    return sum(values) / len(values) if values else None


def percentile(values, share):
    ordered = sorted(values)
    return ordered[math.ceil(len(ordered) * share) - 1] if ordered else None


def builds(state):
    """False while the AI button is on None or Fight."""
    return state['partner'].get('role') not in ('Off', 'Fighter')


def plots(state):
    """Exact owned buildings and reservations. A foundation is distinct from its building."""
    return {(entry['item'], *entry['at']) for rows in [state['buildings'], *(b['queue'] for b in state['builders'])]
            for entry in rows if entry.get('at')}


def reconcile_sites(orders, plan, snapshot, current):
    """While the planner was thinking, a standing order or another planner may have taken its exact site."""
    started = plots(current) - plots(snapshot)
    if not started:
        return 0

    def keep(order):
        if not isinstance(order, dict):
            return True
        at = order.get('at')
        return not (order.get('op') in ('plan', 'place', 'build') and type(order.get('item')) is int
                    and isinstance(at, list) and len(at) == 2 and all(type(i) is int for i in at)
                    and (order['item'], *at) in started)

    removed = 0
    plans = plan if isinstance(plan, list) else []
    for batch in [orders, *(p['orders'] for p in plans if isinstance(p, dict) and isinstance(p.get('orders'), list))]:
        length = len(batch)
        batch[:] = [order for order in batch if keep(order)]
        removed += length - len(batch)
    return removed


class Seat:
    """One real-time game. Planners think on snapshots in worker threads; only this thread talks to the game."""
    def __init__(self, args, game, feed, pool, log, think):
        self.args, self.game, self.feed, self.pool, self.log, self.think = args, game, feed, pool, log, think
        self.initial = game.state
        self.reporter = loop.ManagementReport(self.initial)
        self.standing = loop.StandingPlan() if args.strategy == 'standing' else None
        self.builders = None  # The producers of the last poll; a later one is new.
        self.cadence = loop.DecisionCadence()
        self.notes, self.previous, self.goals = '', None, []
        self.running, self.started = {}, 0
        self.next_attack = 0  # The game second of a Fighter's next decision.
        self.last_request = None
        self.count = Counter(dict.fromkeys(COUNTS, 0))
        self.reasons, self.tokens = Counter(), Counter()
        self.thinks, self.lags = [], []
        self.failed_in_row, self.failure = 0, None
        # A hosted game (AttachedGame.idle) is watched while the seat waits; a finished call wakes the wait.
        self.wake = socket.socketpair() if hasattr(game, 'idle') else None
        if self.wake is not None:
            self.wake[1].setblocking(False)  # A full buffer already wakes the wait: a byte more may go.
        self.report_file = game.results / 'report.md'
        self.report_file.write_text('# Game management report (real time)\n\n')

    def play(self):
        relay = self.args.mode == 'relay'
        next_poll = next_start = time.monotonic()
        while True:
            for future in [future for future in self.running if future.done()]:
                self.land(future)
                next_poll = 0  # Standing orders and the feed see a landed decision at once.
            if self.failure is not None:
                return
            now = time.monotonic()
            if now >= next_poll:
                state = self.poll()
                if state['done']:
                    return
                next_poll = now + self.args.poll_seconds
                # One wall second at top speed costs eight game seconds. Check pending yard
                # work more often at fast speeds, without starting a planner for each check.
                if (self.standing is not None and self.args.informed and builds(state)
                        and any(b['item'] == 2 and self.standing.pending.get(b['id'])
                                and b['id'] not in self.standing.blocked for b in state['builders'])):
                    next_poll = min(next_poll, now + max(.2, 1 / self.args.speed))
            if relay and now >= next_start:
                if len(self.running) < self.args.max_agents:
                    self.start()
                else:
                    self.count['skipped_starts'] += 1
                while next_start <= now:
                    next_start += self.args.relay_interval
            elif not relay and not self.running:
                self.start()
            left = max(0.0, (min(next_poll, next_start) if relay else next_poll) - time.monotonic())
            self.idle(left)

    def idle(self, seconds):
        """Until the next poll or start, or until a model call lands. A hosted game that closes the agent
        connection meanwhile ends the wait at once with GameClosed."""
        if self.wake is not None:
            if self.game.idle(seconds, self.wake[0] if self.running else None):
                self.wake[0].recv(1 << 12)  # One byte per finished call: a read drains them all.
        elif self.running:
            wait(list(self.running), timeout=seconds, return_when=FIRST_COMPLETED)
        else:
            time.sleep(seconds)

    def woken(self, _future):
        try:
            self.wake[1].send(b'.')  # Never closed: an abandoned call may finish after play.
        except BlockingIOError:
            pass

    def opening_covered(self, state):
        """Only pace a Timebox opening with one busy yard. Polling never sleeps through a plan."""
        if (self.args.mode != 'timebox' or self.standing is None or not self.args.informed
                or self.last_request is None or state['seconds'] >= 120 or state['seconds'] - self.last_request >= 30
                or len(state['builders']) != 1 or state.get('mcvs') or not builds(state)
                or any(a['event'] in ('placement_blocked', 'object_lost', 'refinery_lost', 'harvester_lost')
                       for a in state.get('alerts', ()))):
            return False
        yard = state['builders'][0]
        if (yard['item'] != 2 or yard['idle'] or yard.get('hold') or yard['id'] in self.standing.blocked
                or any(job.get('blocked') for job in yard['queue'])):
            return False
        plan = self.standing.rows(self.standing.pending.get(yard['id'], ()))
        lead = max(15, (percentile(self.lags[-10:], .95) or 0) + 2 * self.args.speed * self.args.poll_seconds)
        return self.args.intel.work_seconds(yard, plan) > lead

    def start(self):
        seen = self.game.state  # poll() has just refreshed it.
        if self.opening_covered(seen):
            return
        if 'free_army' in seen and (not seen['free_army']['units'] or seen['seconds'] < self.next_attack):
            return  # A Fighter has nothing to decide without a free unit, and its army changes slowly.
        snapshot = self.game.get_state()
        if snapshot['done'] or snapshot['partner'].get('role') == 'Off':
            return
        self.next_attack = snapshot['seconds'] + FIGHTER_SECONDS
        self.last_request = snapshot['seconds']
        self.started += 1
        call = argparse.Namespace(**vars(self.args))
        call.agent_timeout = self.think
        call.realtime = dict(speed=self.args.speed, mode=self.args.mode, snapshot_seconds=snapshot['seconds'],
                             think_limit_seconds=self.think, planners_deciding=len(self.running) + 1)
        call.standing_context = self.standing.context() if self.standing is not None else []
        call.current_report = self.reporter.render(snapshot, self.notes, call.standing_context, self.goals)
        if 'free_army' in snapshot:
            call.informed = 0
        if call.informed:
            call.answer_delay = round(mean(self.lags[-5:]) or 10 * call.speed, 1)
            gap = call.relay_interval * call.speed if call.mode == 'relay' else call.answer_delay
            loop.prepare_turn(call, self.game, snapshot, self.previous, round(call.answer_delay + gap))
        with self.report_file.open('a') as report:
            report.write(getattr(call, 'intelligence', '') + call.current_report + '\n')
        call.recent_rejections = self.cadence.context()
        call.plan_revision_due = (self.started - 1) % PLAN_REFRESH_DECISIONS == 0
        # The worker validates the reply's standing plan on a scratch plan; the real one changes on landing.
        scratch = self.standing.draft() if self.standing is not None else None
        future = self.pool.submit(loop.invoke, call, snapshot, self.game.results, '', self.notes, self.previous,
                                  standing=scratch, journal=deepcopy(call.journal) if call.informed else None)
        self.running[future] = dict(agent=self.started, state=snapshot, began=time.monotonic(),
                                    metrics=call.intel.metrics if call.informed else None,
                                    deciding=len(self.running) + 1)
        if self.wake is not None:
            future.add_done_callback(self.woken)

    def land(self, future):
        job = self.running.pop(future)
        agent, snapshot = job['agent'], job['state']
        thought = time.monotonic() - job['began']
        row = dict(agent=agent, mode=self.args.mode, snapshot_turn=snapshot['turn_id'], snapshot_cycle=snapshot['cycle'],
                   snapshot_seconds=snapshot['seconds'], think_seconds=round(thought, 3), deciding=job['deciding'])
        saw = f"Agent #{agent} (saw {clock(snapshot['seconds'])}"
        try:
            orders, metadata = future.result()
        except ERRORS as error:
            self.spent(getattr(error, 'attempts', []))
            late = isinstance(error, subprocess.TimeoutExpired)
            kind = 'timeout' if late else 'error'
            self.count['timeouts' if late else 'errors'] += 1
            self.failed_in_row = 0 if late else self.failed_in_row + 1
            text = saw + (f'): out of time after {self.think}s, no orders' if late else '): reply failed, no orders')
            self.write(row, kind=kind, error=f'{type(error).__name__}: {error}',
                       attempts=getattr(error, 'attempts', []), text=text)
            self.announce(text, kind=kind, notes=None if late else str(error)[:300])
            if self.failed_in_row >= FAILURE_STREAK:
                self.failure = dict(type=type(error).__name__, message=str(error), agent=agent,
                                    attempts=getattr(error, 'attempts', []))
            return
        self.spent(metadata['attempts'])
        plan, notes, goals = metadata.pop('standing_plan'), metadata.pop('notes'), metadata.pop('goals')
        critique = metadata.pop('feedback', None)
        if critique is not None:
            self.args.critiques.add(critique, turn=snapshot['turn_id'], seconds=snapshot['seconds'])
        if 'journal' in metadata:
            metadata['journal'] = self.args.journal.commit(metadata['journal'], turn=snapshot['turn_id'],
                                                           metrics=job['metrics'])
        before = self.game.peek()  # The game as the orders find it, for the management report.
        if self.args.informed and builds(snapshot) and builds(before):
            row['sites_already_started'] = reconcile_sites(orders, plan, snapshot, before)
            skipped = loop.reconcile_yard_edits(orders, snapshot, before)
            if skipped:
                row['skipped_yard_edits'] = skipped
        try:
            receipt = self.game.send_orders(orders, turn_id=snapshot['turn_id'])
        except ValueError as error:
            if 'game has ended' not in str(error):
                raise
            self.count['discarded'] += 1
            self.write(row, kind='discarded', orders=orders, text='the game ended first')
            return
        results = receipt['results']
        self.failed_in_row = 0
        if self.standing is not None:
            with suppress(ValueError):  # invoke recorded invalid rows in the journal.
                self.standing.update(plan, snapshot)
            self.standing.bind_deployments(plan, snapshot, orders, results)
        self.reporter.ordered(before, orders, results)
        self.cadence.record(orders, results, decision=True)
        self.tally(results)
        self.count['decisions'] += 1
        self.notes = notes
        if goals is not None:
            self.goals = goals
        self.previous = dict(turn_id=snapshot['turn_id'], orders=orders, results=results)
        if 'skipped_yard_edits' in row:
            self.previous['skipped_yard_edits'] = row['skipped_yard_edits']
        lag = receipt['lag_cycles'] / CYCLES_PER_SECOND
        self.thinks.append(thought)
        self.lags.append(lag)
        said = summary(orders, results, snapshot) or 'no new orders'
        for edit in row.get('skipped_yard_edits', ()):
            if edit['reason'] != 'concrete follows building':
                said = f"plan #{edit['plan_id']} {edit['reason']}; {said}"
                break
        if plan:
            said += f"; standing plan for {len(plan)} producer{'s' if len(plan) > 1 else ''}"
        text = f'{saw}, {lag:.0f}s late): {said}'
        self.write(row, kind='landed', applied_cycle=receipt['applied_cycle'], lag_cycles=receipt['lag_cycles'],
                   orders=orders, results=results, standing_plan=plan, notes=notes, goals=goals, text=text, **metadata)
        if orders or 'free_army' not in snapshot:  # A Fighter that waits says nothing.
            self.announce(text, picture(orders, results), kind='landed', notes=notes[:300] or None)

    def poll(self):
        """Feed eligible sites to the native yard queue, start idle factories and refresh the spectator."""
        state = self.game.peek()
        self.args.speed = state.get('match', {}).get('realtime_speed', self.args.speed)
        if self.standing is not None and not state['done'] and builds(state):
            builders = {builder['id'] for builder in state['builders']}
            self.standing.adopt(state, builders - self.builders if self.builders is not None else ())
            self.builders = builders
            orders = self.standing.ready(state)
            if orders:
                try:
                    receipt = self.game.send_orders(orders, turn_id=state['turn_id'])
                except ValueError as error:
                    if 'game has ended' not in str(error):
                        raise
                else:
                    results = receipt['results']
                    self.standing.accept(orders, results)
                    self.reporter.ordered(state, orders, results)
                    self.cadence.record(orders, results)
                    self.tally(results)
                    self.count['automatic_orders'] += len(orders)
                    self.write(dict(kind='standing', cycle=receipt['applied_cycle'], seconds=state['seconds'],
                                    orders=orders, results=results))
                    if not self.running and self.args.mode == 'timebox' and state['seconds'] < 120:
                        state = self.game.peek()  # Measure coverage after this order, not on the idle yard.
        now = time.monotonic()
        self.feed.update(phase='playing', seconds=state['seconds'], credits=state['economy']['credits'],
                         thinking=[dict(agent=job['agent'], saw=job['state']['seconds'], elapsed=now - job['began'])
                                   for job in self.running.values()], **self.count)
        return state

    def stop(self):
        """End the model calls still running: their replies could no longer land. Model processes get
        SIGTERM, then SIGKILL after the grace; a direct API call cannot be stopped, so it is abandoned
        after the grace and its thread ends at its own timeout."""
        loop.end_agent_processes()
        done, abandoned = wait(list(self.running), timeout=STOP_GRACE_SECONDS)
        now = time.monotonic()
        for future in [*done, *abandoned]:
            job = self.running.pop(future)
            self.count['discarded'] += 1
            self.write(dict(agent=job['agent'], kind='discarded', snapshot_turn=job['state']['turn_id'],
                            snapshot_cycle=job['state']['cycle'], think_seconds=round(now - job['began'], 3),
                            text='the game ended first'))
        loop.end_agent_processes(force=True)

    def finish(self, interrupted):
        self.stop()
        if not interrupted:
            try:
                final = self.game.end_game()
            except loop.NativeShutdownError as error:
                final = error.final_state
                final['native_shutdown_failure'] = dict(message=str(error), returncode=self.game.process.returncode)
            except GameClosed:
                interrupted = True  # The game went away first.
        if interrupted:
            final = self.game.state  # A request cut short leaves the transport unusable: the last state seen.
        standing = self.standing.context() if self.standing is not None else []
        with self.report_file.open('a') as report:
            report.write(self.reporter.render(final, self.notes, standing, self.goals, final=True) + '\n')
        start, end = self.initial['economy'], final['economy']
        elapsed = final['seconds'] - self.initial['seconds']
        idle = final['production_time']
        idle_seconds = sum(row['idle_seconds'] for row in idle.values())
        available = sum(row['available_seconds'] for row in idle.values())
        income = end['spice_delivered'] - start['spice_delivered'] + end['tax_received'] - start['tax_received']
        final['run'], final['agent_notes'] = self.feed.setup, self.notes
        final['execution_status'] = 'interrupted' if interrupted else 'failed' if self.failure else 'completed'
        final['result'] = RESULTS.get(final['outcome'], final['outcome'])
        if self.failure:
            final['failure'] = self.failure
        final['scorecard'] = dict(
            self.count, game_seconds=elapsed, rejection_reasons=dict(self.reasons),
            think_mean_seconds=mean(self.thinks), think_p50_seconds=percentile(self.thinks, .5),
            think_p95_seconds=percentile(self.thinks, .95),
            lag_mean_game_seconds=mean(self.lags), lag_max_game_seconds=max(self.lags, default=None),
            tokens=dict(self.tokens) if self.tokens else None,
            producer_idle_seconds=idle_seconds, producer_available_seconds=available,
            producer_idle_fraction=idle_seconds / available if available else None,
            income_per_game_minute=income * 60 / elapsed if elapsed else None,
            credits_start=start['credits'], credits_end=end['credits'],
            army_value_built=end['army_value_built'], army_value_lost=end['army_value_lost'],
            harvesters_start=start['harvesters'], harvesters_end=end['harvesters'],
            refineries_start=start['refineries'], refineries_end=end['refineries'],
            buildings_placed=final['activation']['placed_buildings'], fighting=self.reporter.metrics)
        self.game.close()  # The score follows the flushed native recording.
        # Whole or absent: the hosted scenario polls for this file.
        score = self.game.results / 'score.json'
        score.with_name('.score.json.tmp').write_text(json.dumps(final, indent=2) + '\n')
        os.replace(score.with_name('.score.json.tmp'), score)
        self.feed.update(phase='ended', seconds=final['seconds'], outcome=final['outcome'], result=final['result'],
                         thinking=[], **self.count)
        return final

    def spent(self, attempts):
        self.count['agent_calls'] += len(attempts)
        for attempt in attempts:
            counts = loop.token_counts(attempt.get('tokens'))
            if counts is not None:
                self.tokens.update(counts)

    def tally(self, results):
        accepted = sum(result['ok'] for result in results)
        self.count['accepted_orders'] += accepted
        self.count['rejected_orders'] += len(results) - accepted
        self.reasons.update(result['reason'] for result in results if not result['ok'])

    def announce(self, text, item=None, **row):
        print(text, flush=True)
        self.feed.decided(dict(row, text=text))
        if self.args.announce:
            self.game.announce(text if len(text) <= CHAT_CHARACTERS else text[:CHAT_CHARACTERS - 3] + '...', item)

    def write(self, row, **fields):
        self.log.write(json.dumps(dict(row, **fields), separators=(',', ':')) + '\n')
        self.log.flush()


def build_parser():
    """This script's options; dunecity-agent play starts from the same defaults."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    loop.arguments(parser)
    live = parser.add_argument_group('real time')
    live.add_argument('--mode', choices=('timebox', 'relay'), default='timebox')
    live.add_argument('--think-seconds', type=int, default=30, help='timebox: wall-clock cap on each model call (30 or 60)')
    live.add_argument('--relay-interval', type=int, default=30, help='relay: wall seconds between planner starts')
    live.add_argument('--max-agents', type=int, default=4,
                      help='relay: planners deciding at once; each may think for interval x max-agents seconds')
    live.add_argument('--speed', type=float, default=1.0, help='game speed against the wall clock (0.25..8)')
    live.add_argument('--poll-seconds', type=float, default=1.0,
                      help='wall seconds between standing-plan checks and spectator status updates')
    live.add_argument('--spectate', action=argparse.BooleanOptionalAction, default=True,
                      help='render the game and serve the spectator page')
    live.add_argument('--port', type=int, default=8765, help='spectator page port')
    live.add_argument('--fps', type=int, default=8, help='spectator frames per wall second')
    live.add_argument('--announce', action=argparse.BooleanOptionalAction, default=True,
                      help="show each decision in the game's chat panel")
    agent = parser.add_argument_group('agent')
    agent.add_argument('--engine', choices=('omp', 'claude', 'codex', 'antigravity', 'anthropic', 'openai'), default='omp',
                       help='anthropic and openai call the API with ANTHROPIC_API_KEY or OPENAI_API_KEY')
    agent.add_argument('--model', help='OMP defaults to openai-codex/gpt-6.1-sol; anthropic and openai need one')
    agent.add_argument('--base-url', help='openai: an OpenAI-compatible endpoint instead of https://api.openai.com/v1')
    agent.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default='low')
    agent.add_argument('--command', help="Decision command instead of an engine, as in agent-seat-loop.py; '{model}' expands")
    agent.add_argument('--strategy', choices=('direct', 'standing'), default='standing')
    parser.set_defaults(minutes=20)
    return parser


class Hangup:
    """dunecity-agent play: the game sends SIGTERM when it goes away. While the seat plays, the signal
    raises GameClosed in this thread, as end of file would; once play stops it is ignored, so the score
    is always written."""
    def __init__(self):
        self.armed = True
        signal.signal(signal.SIGTERM, self.received)

    def received(self, *_):
        if self.armed:
            self.armed = False
            raise GameClosed('the game stopped the agent')

    def disarm(self):
        self.armed = False


def run(args, game, feed, think, settle=None):
    """Play the seat until the game ends, end it and write score.json beside live-turns.jsonl and report.md.
    Ctrl-C, or the game going away, ends play as interrupted, from the last state seen; settle(seat) runs
    as soon as play stops. Returns the seat and the final state."""
    relay = args.mode == 'relay'
    # No with block: leaving one would wait for a direct API call, which cannot be stopped.
    pool = ThreadPoolExecutor(max_workers=args.max_agents if relay else 1, thread_name_prefix='planner')
    try:
        with (game.results / 'live-turns.jsonl').open('w') as log:
            seat = Seat(args, game, feed, pool, log, think)
            interrupted = False
            try:
                try:
                    seat.play()
                finally:
                    if settle is not None:
                        settle(seat)
            except KeyboardInterrupt:
                interrupted = True
                print('Interrupted: ending the game.', flush=True)
            except GameClosed as error:
                interrupted = True
                print(f'Stopping: {error}.', flush=True)
            finally:
                seat.stop()
            return seat, seat.finish(interrupted)
    finally:
        pool.shutdown(wait=False)


def play_hosted(args, game):
    """dunecity-agent play: the seat of a game a player started, until that game ends or goes away.

    args come from build_parser() defaults plus the profile (engine, model, effort, mode, think_seconds,
    poll_seconds, command, api_client) and house, profile and label; game is an agent_seat.AttachedGame.
    The game names the opponents and has no deadline; nothing is rendered or served. Returns the final
    state; score.json, live-turns.jsonl and report.md land in game.results."""
    args.spectate, args.announce, args.management_report = False, True, True
    args.observation_detail, args.planning_guidance, args.informed = 6, 'tuned', 2
    args.speed = float(game.capabilities['realtime_speed'])
    loop.prepare_builder(args, game)
    os.environ.pop('AGENT_SEAT_MODEL_CLOCK', None)
    relay = args.mode == 'relay'
    think = args.relay_interval * args.max_agents if relay else args.think_seconds
    setup = dict(harness='dunecity-agent', hosted=True, game_id=game.game_id, house=args.house,
                 profile=getattr(args, 'profile', None), label=getattr(args, 'label', None), mode=args.mode,
                 speed=args.speed, game_speed_ms=game.capabilities.get('game_speed_ms'), think_limit_seconds=think,
                 relay_interval_seconds=args.relay_interval if relay else None, max_agents=args.max_agents if relay else 1,
                 agent='command' if args.command else f'{args.engine} {args.model or "default model"}',
                 engine='command' if args.command else args.engine, model=args.model, effort=args.effort,
                 strategy=args.strategy, poll_seconds=args.poll_seconds, plan_refresh_decisions=PLAN_REFRESH_DECISIONS,
                 observation_detail=6, planning_guidance='tuned', informed='informed-v2', management_report=True,
                 brief_sha256=args.brief_sha256,
                 live_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                 loop_sha256=hashlib.sha256((HERE / 'agent-seat-loop.py').read_bytes()).hexdigest())
    hangup = Hangup()

    def settle(seat):
        hangup.disarm()
        if seat.failure is not None:
            print(f"Stopped after {FAILURE_STREAK} failed replies; the last: {seat.failure['type']}: "
                  f"{seat.failure['message']}", flush=True)
            try:
                game.announce(f'stopped after {FAILURE_STREAK} failed replies; QuantBot plays on')
            except (ValueError, GameClosed):
                pass  # Only the chat line is lost.

    try:
        return run(args, game, Feed(setup, False), think, settle)[1]
    finally:
        hangup.disarm()


def main():
    parser = build_parser()
    args = parser.parse_args()
    if args.preset != 'builder' or args.informed == 1:
        parser.error('real time uses the informed-v2 builder seat')
    args.informed, args.observer = 2, True
    if not 5 <= args.think_seconds <= 300:
        parser.error('--think-seconds must be 5..300')
    if not 5 <= args.relay_interval <= 600:
        parser.error('--relay-interval must be 5..600')
    if not 1 <= args.max_agents <= 8:
        parser.error('--max-agents must be 1..8')
    if not 0.25 <= args.speed <= 8:
        parser.error('--speed must be 0.25..8')
    if not 0.2 <= args.poll_seconds <= 10:
        parser.error('--poll-seconds must be 0.2..10')
    if not 1 <= args.fps <= 30:
        parser.error('--fps must be 1..30')
    if args.base_url and args.engine != 'openai':
        parser.error('--base-url belongs to --engine openai')
    if args.engine == 'omp' and not args.model and not args.command:
        args.model = 'openai-codex/gpt-6.1-sol'
    if args.engine in ('anthropic', 'openai') and not args.command:
        if not args.model:
            parser.error(f'--engine {args.engine} needs --model')
        from agent_seat_api import client_from_environment
        try:
            args.api_client = client_from_environment(args.engine, args.base_url)
        except (RuntimeError, ValueError) as error:
            parser.error(str(error))
    args.management_report, args.observation_detail, args.planning_guidance = True, 6, 'tuned'
    # The shared model clock spaces every call 10 s apart behind one lock; relay planners must overlap.
    os.environ.pop('AGENT_SEAT_MODEL_CLOCK', None)
    relay = args.mode == 'relay'
    think = args.relay_interval * args.max_agents if relay else args.think_seconds
    setup = dict(harness='agent-seat-live', mode=args.mode, speed=args.speed, think_limit_seconds=think,
                 relay_interval_seconds=args.relay_interval if relay else None, max_agents=args.max_agents if relay else 1,
                 agent='command' if args.command else f'{args.engine} {args.model or "default model"}',
                 engine='command' if args.command else args.engine, model=args.model, effort=args.effort,
                 strategy=args.strategy, seed=args.seed, level=args.level, mod=args.mod, house=args.house,
                 minutes=args.minutes, fog=args.fog, poll_seconds=args.poll_seconds, fps=args.fps,
                 map=args.skirmish or (args.custom_map.name if args.custom_map else f'campaign-balance/level-{args.level}'),
                 plan_refresh_decisions=PLAN_REFRESH_DECISIONS, observation_detail=6, planning_guidance='tuned',
                 management_report=True, live_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                 loop_sha256=hashlib.sha256((HERE / 'agent-seat-loop.py').read_bytes()).hexdigest())
    feed = Feed(setup, args.spectate)
    if args.spectate:
        serve(feed, args.port)
        print(f'Spectator page: http://{socket.gethostname()}:{args.port}/ (on this Mac: http://localhost:{args.port}/)',
              flush=True)
    stride = max(1, round(CYCLES_PER_SECOND * args.speed / args.fps))
    with loop.game_from_args(args, realtime=args.speed, spectate=args.spectate,
                             video_stride=stride if args.spectate else None) as game:
        loop.prepare_builder(args, game)
        setup.update(informed='informed-v2', brief_sha256=args.brief_sha256)
        feed.frames = game.frames
        setup.update(game_id=game.state['game_id'], video_stride_cycles=stride if args.spectate else None)
        seat, final = run(args, game, feed, think)
    card = final['scorecard']
    print(json.dumps(dict(result=final['result'], outcome=final['outcome'], seconds=final['seconds'],
                          execution_status=final['execution_status'], decisions=card['decisions'],
                          timeouts=card['timeouts'], errors=card['errors'], lag_mean_game_seconds=card['lag_mean_game_seconds'],
                          score=str(game.results / 'score.json')), separators=(',', ':')), flush=True)
    if args.spectate:
        time.sleep(2)  # Two feed polls: the open page shows the final result before the server stops.
    return 1 if seat.failure else 0


if __name__ == '__main__':
    sys.exit(main())
