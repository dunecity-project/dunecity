#!/usr/bin/env python3
"""Self-contained post-round debrief and strategy-memory update for adaptive Dune Bench series."""
import argparse
from collections import Counter
from decimal import Decimal
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from agent_seat import open_trace
import agent_seat_platform

MAX_DIAGNOSIS_CHARS = 3000
MAX_STRATEGY_MEMORY_CHARS = 12000
MAX_MEMORY_FILE_BYTES = 14000
MAX_REPORT_BYTES = 36000
MAX_DECISIONS_BYTES = 28000

REFLECTION_TASK = """You just finished a round of a multi-round DuneCity builder-seat series.
Analyze ONLY your own observed game logs from the rounds you played (no invented facts).

Your full visible game logs for every round played so far are available in your current working
directory under `round-1/`, `round-2/`, etc.:
- `round-N/summary.json`: scorecard, unit build/loss/kill breakdown, own buildings built & lost
  timestamps, enemy army peak counts, and 1-minute economy/army curve.
- `round-N/decisions.txt`: complete turn-by-turn log of every order you issued, accepted/rejected
  receipts, credits, income, refineries/harvesters, and your own turn notes.
- `round-N/report.md`: full management report from every turn of that round.

If you have read-only file tools (`read`, `grep`, `glob` / `Read`, `Grep`, `Glob`), you may
inspect ONLY files inside these `round-N/` folders in the current directory to dig deeper into
what happened across rounds (for example, comparing Round 1 vs Round 2 economy, refineries,
harvesters, tech tree, base defenses, unit mix, and why your base collapsed). A structured log
bundle is also included directly in the prompt below.

Your task:
1. Diagnose WHY the latest round ended as it did and what changed compared to earlier round(s)
   (did fixing one mistake create a new mistake, such as starving refineries/harvesters, missing
   defenses or tech prerequisites, over-spending before income scaled, or bad unit trades?).
2. Design a genuinely improved, complete `strategy_memory` that REPLACES your previous memory for
   the next round: concrete opening sequence, refinery/harvester economy plan, tech/defense/factory
   timings, unit mix, spending discipline, and specific mistakes from Rounds 1..N to avoid.
   Do not cite transient map object IDs or invent rules not supported by the logs.
3. Winning on an earlier round achieves a better benchmark score; surviving longer up to the draw
   deadline improves your score if you cannot win yet.

Target 2,500–6,000 characters for `strategy_memory` (hard maximum 12,000 characters) and <=3,000
characters for `diagnosis`.

"""
REFLECTION_TASK_MULTI_MAP = """You just finished a game in a multi-map DuneCity builder-seat learning series.
Analyze ONLY your own observed game logs from the games you played (no invented facts).

Your full visible game logs for every game played so far are available in your current working
directory under `round-1/`, `round-2/`, etc.:
- `round-N/summary.json`: map, house, difficulty, scorecard, unit build/loss/kill breakdown, own
  buildings built & lost timestamps, enemy army peak counts, and 1-minute economy/army curve.
- `round-N/decisions.txt`: complete turn-by-turn log of every order you issued, accepted/rejected
  receipts, credits, income, refineries/harvesters, and your own turn notes.
- `round-N/report.md`: full management report from every turn of that game.

If you have read-only file tools (`read`, `grep`, `glob` / `Read`, `Grep`, `Glob`), you may
inspect ONLY files inside these `round-N/` folders in the current directory to dig deeper into
what happened across games (comparing economy, refineries, harvesters, tech tree, base defenses,
unit mix, and why you won or lost). A structured log bundle is also included directly below.

Your task:
1. Diagnose WHY the latest game ended as it did and what changed compared to earlier game(s)
   (such as MCV deploy timing, refinery/harvester scaling, power/tech/defense timings, factory
   count, unit mix, spending discipline, or order rejections).
2. Design a genuinely improved, complete, MAP-TRANSFERABLE `strategy_memory` that REPLACES your
   previous memory for the next game — which will be on a DIFFERENT map (possibly different house,
   difficulty, or MCV vs Construction Yard start). Keep concrete, reusable opening rules,
   economy/harvester targets, defense/tech/factory timings, unit mix, and specific mistakes to
   avoid. Never hardcode map-specific coordinates, transient object IDs, or rules not supported by
   the logs.
3. Score: wins count first. Only destroying every enemy house before the time limit is a win; a
   draw is not. Runs with equal wins are ranked by how long you survive, so a later loss is better
   than an early one and a draw is better than a loss. The plan must therefore both keep the base
   alive and build an army that finishes the enemy in time: say when to have which army.
4. Give every lesson with its evidence and number (what happened, at which time, what to do
   instead), keep the lessons that worked in earlier games, and drop those the logs disprove.

Target 2,500–6,000 characters for `strategy_memory` (hard maximum 12,000 characters) and <=3,000
characters for `diagnosis`.

"""
REFLECTION_REPLY = """Reply ONLY with a valid JSON object (no markdown fences or surrounding prose):
{"round": COPY_ROUND_INT, "diagnosis": "concise evidence-based root-cause analysis (<=3000 chars)", "strategy_memory": "complete updated strategy plan for the next round (target 2500-6000 chars, <=12000 chars)"}
"""
REFLECTION_INSTRUCTIONS = REFLECTION_TASK + REFLECTION_REPLY


def load_loop_module():
    path = Path(__file__).with_name('agent-seat-loop.py')
    spec = importlib.util.spec_from_file_location('agent_seat_loop_shared', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def clock(seconds):
    total = max(0, int(round(seconds)))
    return f'{total // 60}:{total % 60:02d}'


def money(values):
    return float(sum((Decimal(str(v)) for v in values), Decimal(0)))


def trim_text(text, max_chars):
    """Trim cleanly on a paragraph or line boundary when over max_chars."""
    text = text.strip()
    if len(text) <= max_chars:
        return text
    cut = text[:max_chars]
    for sep in ('\n\n', '\n', '. ', ' '):
        pos = cut.rfind(sep)
        if pos >= int(max_chars * 0.7):
            return cut[:pos + (1 if sep == '. ' else 0)].rstrip()
    return cut.rstrip()


def extract_timeline(attempt_dir):
    """Extract strictly visible/owned timeline facts from a finished round's native trace."""
    own_seen = {}
    own_alive = {}
    own_built = []
    own_lost = []
    enemy_peaks = {}
    curve = []
    peak_refineries = 0
    peak_harvesters = 0
    last_bucket = -1
    try:
        stream_ctx = open_trace(attempt_dir)
    except FileNotFoundError:
        return dict(own_building_first_seen=[], own_building_lost=[],
                    enemy_army_peak_counts={}, economy_army_curve=[],
                    peak_refineries=0, peak_harvesters=0)
    with stream_ctx as stream:
        for line in stream:
            state = json.loads(line)['data']
            if 'economy' not in state or 'seconds' not in state:
                continue
            seconds = state['seconds']
            current_ids = {}
            for b in state.get('buildings', []):
                bid = b['id']
                current_ids[bid] = (b['name'], b['at'])
                if bid not in own_seen:
                    own_seen[bid] = (b['name'], b['at'])
                    own_built.append(dict(seconds=round(seconds, 1), name=b['name'], at=b['at']))
            for bid, (name, at) in list(own_alive.items()):
                if bid not in current_ids:
                    own_lost.append(dict(seconds=round(seconds, 1), name=name, at=at))
            own_alive = current_ids
            for row in state.get('enemy_army', {}).values():
                enemy_peaks[row['name']] = max(enemy_peaks.get(row['name'], 0), row['count'])
            e = state['economy']
            peak_refineries = max(peak_refineries, e.get('refineries', 0))
            peak_harvesters = max(peak_harvesters, e.get('harvesters', 0))
            bucket = int(seconds // 60)
            if bucket != last_bucket:
                curve.append(dict(
                    seconds=round(seconds, 1),
                    clock=clock(seconds),
                    credits=round(e.get('credits') or 0),
                    income_per_minute=round(e.get('mean_income_per_minute') or 0, 1),
                    refineries=e.get('refineries', 0),
                    harvesters=e.get('harvesters', 0),
                    own_buildings=len(current_ids),
                    army_built=e.get('army_value_built', 0),
                    army_lost=e.get('army_value_lost', 0),
                ))
                last_bucket = bucket
    return dict(
        own_building_first_seen=own_built[:160],
        own_building_lost=own_lost[:160],
        enemy_army_peak_counts=enemy_peaks,
        economy_army_curve=curve,
        peak_refineries=peak_refineries,
        peak_harvesters=peak_harvesters,
    )


def extract_decisions_log(attempt_dir):
    """Build a complete, readable turn-by-turn log of every decision from model-turns.jsonl."""
    path = attempt_dir / 'model-turns.jsonl'
    if not path.is_file():
        return ''
    lines = []
    for raw in path.read_text(encoding='utf-8', errors='replace').splitlines():
        if not raw.strip():
            continue
        try:
            row = json.loads(raw)
        except json.JSONDecodeError:
            continue
        sec = row.get('seconds', 0)
        e = row.get('economy', {})
        ords = []
        attempts = [(order, res, '') for order, res in zip(row.get('orders', []), row.get('results', []))]
        for fix in row.get('fixes', []):
            attempts += [(order, res, f"fix{fix.get('batch', '?')}:")
                         for order, res in zip(fix.get('orders', []), fix.get('results', []))]
        for order, res, prefix in attempts:
            op = order.get('op', '?')
            target = order.get('item', order.get('builder', order.get('unit', order.get('command', ''))))
            at = f"@{order['at']}" if 'at' in order else ''
            tag = 'OK' if res.get('ok') else f"ERR({res.get('reason', '')[:40]})"
            ords.append(f"{prefix}{op}:{target}{at}[{tag}]")
        auto_ok = sum(1 for b in row.get('automatic_batches', []) for r in b.get('results', []) if r.get('ok'))
        auto_err = sum(1 for b in row.get('automatic_batches', []) for r in b.get('results', []) if not r.get('ok'))
        auto_str = f" auto={auto_ok}ok/{auto_err}err" if (auto_ok or auto_err) else ''
        notes = ' '.join(str(row.get('notes', '')).split())
        lines.append(
            f"{clock(sec)} cr={int(e.get('credits') or 0)} inc={int(e.get('mean_income_per_minute') or 0)}/m "
            f"ref={e.get('refineries', 0)} harv={e.get('harvesters', 0)}{auto_str} "
            f"orders=[{', '.join(ords)}] notes={notes[:200]}"
        )
    return '\n'.join(lines) + ('\n' if lines else '')


def bounded_decisions(text):
    encoded = text.encode('utf-8')
    if len(encoded) <= MAX_DECISIONS_BYTES:
        return text
    lines = text.splitlines()
    head, tail = [], []
    budget = MAX_DECISIONS_BYTES - 80
    head_budget = budget // 2
    used = 0
    for line in lines:
        sz = len(line.encode('utf-8')) + 1
        if used + sz > head_budget:
            break
        head.append(line)
        used += sz
    tail_budget = budget - used
    used_tail = 0
    for line in reversed(lines[len(head):]):
        sz = len(line.encode('utf-8')) + 1
        if used_tail + sz > tail_budget:
            break
        tail.append(line)
        used_tail += sz
    tail.reverse()
    omitted = len(lines) - len(head) - len(tail)
    return '\n'.join(head + [f'... ({omitted} middle turns omitted; full log in round-N/decisions.txt) ...'] + tail) + '\n'


def bounded_report(report_path):
    """Keep opening, building-loss turns, and final collapse tail within MAX_REPORT_BYTES."""
    if not report_path.is_file():
        return ''
    text = report_path.read_text(encoding='utf-8', errors='replace')
    sections = text.split('\n## ')
    if len(sections) <= 1:
        return text[-MAX_REPORT_BYTES:]
    n = len(sections)
    tail_start = max(1, n - 6)
    must_keep = set(range(min(4, n))) | set(range(tail_start, n))
    # Also prioritize turns where buildings were lost so the model sees every structural setback.
    for idx in range(4, tail_start):
        if 'Buildings lost ' in sections[idx] and 'Buildings lost 0 ' not in sections[idx]:
            must_keep.add(idx)
    kept_indices = sorted(must_keep)
    used = sum(len(sections[i].encode('utf-8')) + 4 for i in kept_indices)
    if used > MAX_REPORT_BYTES:
        # Fall back to opening + final collapse tail if too many loss turns occurred.
        tail_text = '\n## '.join(sections[tail_start:])
        budget = MAX_REPORT_BYTES - len(tail_text.encode('utf-8')) - 64
        if budget <= 0:
            return ('## ' + tail_text).encode('utf-8')[-MAX_REPORT_BYTES:].decode('utf-8', errors='ignore')
        head = sections[:tail_start]
        stride = max(1, (sum(len(s.encode('utf-8')) for s in head) + budget - 1) // budget)
        selected = []
        used = 0
        for idx in range(0, len(head), stride):
            sz = len(head[idx].encode('utf-8')) + 4
            if used + sz > budget:
                break
            selected.append(head[idx])
            used += sz
        return '\n## '.join(selected + sections[tail_start:])
    # Fill remaining budget with evenly spaced mid-game snapshots.
    remaining = [i for i in range(n) if i not in must_keep]
    if remaining:
        budget_left = MAX_REPORT_BYTES - used
        stride = max(1, (sum(len(sections[i].encode('utf-8')) + 4 for i in remaining) + budget_left - 1) // max(1, budget_left))
        for i in remaining[::stride]:
            sz = len(sections[i].encode('utf-8')) + 4
            if sz <= budget_left:
                must_keep.add(i)
                budget_left -= sz
    return '\n## '.join(sections[i] for i in sorted(must_keep))


def round_summary_record(round_num, attempt_dir, deadline_seconds):
    score = json.loads((attempt_dir / 'score.json').read_text(encoding='utf-8'))
    sc = score.get('scorecard', {})
    failure = score.get('failure') if score.get('execution_status') == 'failed' else None
    outcome = ('reply_failure' if failure and failure.get('type') == 'DecisionFormatError'
               else score.get('outcome') or 'failed')
    timeline = extract_timeline(attempt_dir)
    digest = {
        'round': round_num,
        'outcome': outcome,
        'execution_status': score.get('execution_status'),
        'simulated_seconds': round(sc.get('game_seconds', 0), 1),
        'simulated_clock': clock(sc.get('game_seconds', 0)),
        'deadline_seconds': deadline_seconds,
        'deadline_clock': clock(deadline_seconds),
        'turns': sc.get('turns'),
        'credits_start': sc.get('credits_start'),
        'credits_end': sc.get('credits_end'),
        'spice_income': sc.get('spice_income'),
        'income_per_game_minute': sc.get('income_per_game_minute'),
        'spent': sc.get('spent'),
        'military_spent': sc.get('military_spent'),
        'buildings_placed': sc.get('buildings_placed'),
        'refineries_start': sc.get('refineries_start'),
        'refineries_peak': timeline['peak_refineries'],
        'refineries_end': sc.get('refineries_end'),
        'harvesters_start': sc.get('harvesters_start'),
        'harvesters_peak': timeline['peak_harvesters'],
        'harvesters_end': sc.get('harvesters_end'),
        'producer_idle_fraction': sc.get('producer_idle_fraction'),
        'rejected_orders': sc.get('rejected_orders'),
        'rejection_reasons': sc.get('rejection_reasons'),
        'fighting': sc.get('fighting'),
    }
    decisions_text = extract_decisions_log(attempt_dir)
    return score, digest, timeline, decisions_text


def materialize_game_logs(output_dir, round_dirs, deadline_seconds, informed=False):
    """Write strictly visible per-round game logs into output_dir/game-logs/round-N/."""
    logs_root = output_dir / 'game-logs'
    logs_root.mkdir(parents=True, exist_ok=True)
    comparison = []
    files = []
    latest_bundle = None
    for rnum, attempt_dir in sorted(round_dirs.items()):
        score, digest, timeline, decisions_text = round_summary_record(rnum, attempt_dir, deadline_seconds)
        rdir = logs_root / f'round-{rnum}'
        rdir.mkdir(parents=True, exist_ok=True)
        summary_doc = dict(
            round=rnum,
            game_id=score.get('game_id'),
            setup={k: score.get('run', {}).get(k) for k in ('map', 'house', 'partner_difficulty', 'opponent', 'minutes')},
            scorecard=digest,
            timeline=timeline,
            final_notes=score.get('agent_notes', ''),
        )
        (rdir / 'summary.json').write_text(json.dumps(summary_doc, indent=2) + '\n', encoding='utf-8')
        (rdir / 'decisions.txt').write_text(decisions_text, encoding='utf-8')
        files.extend([f'round-{rnum}/summary.json', f'round-{rnum}/decisions.txt'])
        report_src = attempt_dir / 'report.md'
        if report_src.is_file():
            shutil.copyfile(report_src, rdir / 'report.md')
            files.append(f'round-{rnum}/report.md')
        if informed:
            from agent_seat_informed import round_pages
            files.extend(f'round-{rnum}/{name}' for name in round_pages(attempt_dir, rdir, rnum, score, timeline, informed))
        comparison.append(digest)
        latest_bundle = (rnum, score, digest, timeline, decisions_text, report_src)
    return logs_root, files, comparison, latest_bundle


def build_debrief(output_dir, round_dirs, round_num, total_rounds, deadline_seconds, prior_rounds, prior_memory,
                  informed=False):
    logs_root, files, comparison, latest = materialize_game_logs(output_dir, round_dirs, deadline_seconds, informed)
    latest_round, score, digest, timeline, decisions_text, report_src = latest
    debrief = dict(
        round=round_num,
        total_rounds=total_rounds,
        next_round=round_num + 1,
        game_id=score.get('game_id'),
        setup={k: score.get('run', {}).get(k) for k in ('map', 'house', 'partner_difficulty', 'opponent', 'minutes')},
        prior_rounds=prior_rounds,
        round_comparison=comparison,
        game_logs_files=files,
        scorecard=digest,
        timeline=timeline,
        decisions_log=bounded_decisions(decisions_text),
        final_notes=score.get('agent_notes', ''),
        prior_strategy_memory=prior_memory,
        management_report_excerpt=bounded_report(report_src),
    )
    if informed:
        from agent_seat_informed import latest_pages
        debrief.update(latest_pages(logs_root / f'round-{latest_round}', informed))
    return debrief, logs_root


def format_memory_file(prior_rounds, next_round, total_rounds, deadline_seconds, strategy_memory, *, multi_map=False):
    if multi_map:
        lines = [
            f'PRIOR GAMES IN THIS MULTI-MAP SERIES ({clock(deadline_seconds)} draw limit; wins count first, then how long you survive):'
        ]
        for row in prior_rounds:
            outcome = 'draw (time_limit)' if row['outcome'] == 'time_limit' else row['outcome']
            context = ''
            if row.get('map'):
                parts = [row['map']]
                if row.get('house') and row.get('difficulty'):
                    parts.append(f"{row['house']} vs {row['difficulty']}")
                context = f" ({', '.join(parts)})"
            lines.append(f"- Game {row['round']}{context}: {outcome} at {clock(row['simulated_seconds'])} ({row['simulated_seconds']:.0f}s)")
        lines.append('')
        lines.append(f'YOUR TRANSFERABLE STRATEGY MEMORY FOR GAME {next_round} OF {total_rounds}:')
    else:
        lines = [
            f'PRIOR ROUNDS ON THIS SCENARIO ({clock(deadline_seconds)} draw limit; win earlier = better score):'
        ]
        for row in prior_rounds:
            outcome = 'draw (time_limit)' if row['outcome'] == 'time_limit' else row['outcome']
            lines.append(f"- Round {row['round']}: {outcome} at {clock(row['simulated_seconds'])} ({row['simulated_seconds']:.0f}s)")
        lines.append('')
        lines.append(f'YOUR STRATEGY MEMORY FOR ROUND {next_round} OF {total_rounds}:')
    header = '\n'.join(lines) + '\n'
    header_bytes = header.encode('utf-8')
    body = strategy_memory.strip()
    max_body_bytes = MAX_MEMORY_FILE_BYTES - len(header_bytes) - 1
    encoded_body = body.encode('utf-8')
    if len(encoded_body) > max_body_bytes:
        encoded_body = encoded_body[:max_body_bytes]
        body = encoded_body.decode('utf-8', errors='ignore').rstrip()
    return header + body + '\n'


def run_reflection_command(loop, command, payload, stdout_path, stderr_path, timeout, cwd):
    """Run a CLI reflection command with cwd pinned to the visible game-logs directory."""
    if command[0] == 'omp':
        command = [command[0], '--config', str(Path(__file__).with_name('agent-seat-omp.yml')), *command[1:]]
    start = time.monotonic()
    clock_path = os.environ.get('AGENT_SEAT_MODEL_CLOCK')

    def _exec():
        if command[0] == 'omp' and clock_path:
            loop.pace_model_start(clock_path, float(os.environ.get('AGENT_SEAT_MODEL_START_SPACING', '10')))
        with stdout_path.open('wb') as stdout, stderr_path.open('wb') as stderr:
            process = subprocess.Popen(
                agent_seat_platform.command(command),
                stdin=subprocess.PIPE if payload is not None else subprocess.DEVNULL,
                stdout=stdout, stderr=stderr, cwd=str(cwd), **agent_seat_platform.NEW_GROUP,
            )
            try:
                process.communicate(None if payload is None else payload.encode(), timeout=timeout)
                if process.returncode:
                    raise RuntimeError(f'Reflection command exited {process.returncode}; see {stderr_path}')
            finally:
                for force in (False, True):
                    agent_seat_platform.end(process, force)
                    try:
                        process.wait(timeout=None if force else 2)
                        break
                    except subprocess.TimeoutExpired:
                        pass
        if stdout_path.stat().st_size > 8 * 1024 * 1024:
            raise loop.DecisionFormatError('Reflection response exceeds 8 MiB', None, None)
        try:
            return stdout_path.read_text(encoding='utf-8')
        except UnicodeDecodeError as error:
            raise loop.DecisionFormatError('Reflection response is not UTF-8 text', None, None) from error

    if command[0] == 'omp' and clock_path:
        lock_file = Path(clock_path).with_name(Path(clock_path).name + '.active')
        lock_file.parent.mkdir(parents=True, exist_ok=True)
        with lock_file.open('a') as active:
            agent_seat_platform.lock(active)
            raw = _exec()
    else:
        raw = _exec()
    return raw, time.monotonic() - start


def sum_omp_usage(usages):
    if not usages:
        return None
    totals = Counter()
    for u in usages:
        for key in ('input', 'output', 'cacheRead', 'cacheWrite', 'totalTokens'):
            if isinstance(u.get(key), (int, float)):
                totals[key] += u[key]
    return dict(totals) if totals else None


def decode_reflection_reply(loop, raw, engine):
    """Decode reflection JSON even when tool-capable CLI engines take multiple read-only turns."""
    if engine in ('command', 'claude', 'antigravity'):
        return loop.decode_reply(raw, engine)
    if engine == 'codex':
        last_text, usage, model = None, None, None
        for line in raw.splitlines():
            if not line.strip():
                continue
            event = loop.parse_decision(line, usage, model)
            if event.get('type') == 'item.completed' and event.get('item', {}).get('type') == 'agent_message':
                last_text = event['item'].get('text', '')
            if event.get('type') == 'turn.completed':
                usage = event.get('usage')
            if event.get('type') in ('turn.failed', 'error'):
                raise RuntimeError('Codex reported an error: ' + json.dumps(event))
        if last_text is None:
            raise loop.DecisionFormatError('Codex reflection did not emit an assistant message', usage, model)
        return loop.parse_decision(last_text, usage, model), usage, model
    # OMP JSON event stream: accumulate usage across tool turns and parse ONLY the final answer.
    last_text, model, last_error = None, None, None
    usages = []
    for line in raw.splitlines():
        if not line.strip():
            continue
        event = loop.parse_decision(line, sum_omp_usage(usages), model)
        message = event.get('message', {})
        if event.get('type') == 'message_end' and message.get('role') == 'assistant':
            if message.get('stopReason') in ('error', 'aborted'):
                last_error = message.get('errorMessage') or message.get('stopReason')
                continue
            if isinstance(message.get('usage'), dict):
                usages.append(message['usage'])
            if message.get('model'):
                model = message['model']
            if message.get('stopReason') == 'toolUse':
                continue
            text = ''.join(part['text'] for part in message.get('content', []) if part.get('type') == 'text').strip()
            if text:
                last_text = text
    total_usage = sum_omp_usage(usages)
    if last_text is None:
        if last_error:
            raise RuntimeError('OMP did not recover its provider error: ' + str(last_error))
        raise loop.DecisionFormatError('OMP reflection did not return a final JSON object', total_usage, model)
    return loop.parse_decision(last_text, total_usage, model), total_usage, model


def invoke_reflection(loop, args, debrief, output_dir, logs_root):
    task_text = REFLECTION_TASK_MULTI_MAP if getattr(args, 'multi_map', False) else REFLECTION_TASK
    if args.informed:
        from agent_seat_informed import REFLECTION_RULES, REFLECTION_RULES_V2
        instructions = task_text + (REFLECTION_RULES_V2 if args.informed > 1 else REFLECTION_RULES) + REFLECTION_REPLY
    else:
        instructions = task_text + REFLECTION_REPLY
    prompt = json.dumps(debrief, separators=(',', ':'))
    engine = 'command' if args.command else args.engine
    api_client = None
    command = None
    stdin = None

    if engine == 'command':
        command = [part.replace('{model}', args.model or '') for part in agent_seat_platform.split(args.command)]
        stdin = json.dumps(dict(
            phase='post_game_review',
            round=debrief['round'],
            total_rounds=debrief['total_rounds'],
            game_logs_dir=str(logs_root),
            instructions=instructions,
            debrief=debrief,
        ), separators=(',', ':'))
    elif engine == 'minimax':
        from agent_seat_minimax import MiniMaxClient, PRICES
        if args.model not in PRICES or not args.minimax_budget:
            raise ValueError('MiniMax reflection requires an approved --model and --minimax-budget')
        api_client = MiniMaxClient.from_environment(args.minimax_budget)
    elif engine == 'chatgpt':
        import agent_seat_chatgpt
        home_env = os.environ.pop('DUNECITY_CHATGPT_HOME', '')
        if home_env:
            chatgpt_home = Path(home_env)
        else:
            spec = importlib.util.spec_from_file_location('dunecity_agent_dir', Path(__file__).with_name('dunecity-agent.py'))
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            chatgpt_home = mod.user_directory()
        api_client = agent_seat_chatgpt.PlanClient(
                agent_seat_chatgpt.Account(chatgpt_home / agent_seat_chatgpt.FILE_NAME))
    elif engine in ('anthropic', 'openai'):
        from agent_seat_api import client_from_environment
        api_client = client_from_environment(engine, getattr(args, 'base_url', None),
                                             key_var=getattr(args, 'api_key_env', None))
    elif engine == 'claude':
        command = ['claude', '-p', '--safe-mode', '--tools', 'Read,Grep,Glob',
                   '--allowed-tools', 'Read,Grep,Glob', '--permission-mode', 'dontAsk',
                   '--strict-mcp-config', '--mcp-config', '{"mcpServers":{}}',
                   '--no-session-persistence', '--output-format', 'json',
                   '--system-prompt', instructions]
    elif engine == 'codex':
        command = ['codex', 'exec', '--ignore-user-config', '--ignore-rules', '--ephemeral',
                   '--sandbox', 'read-only', '--skip-git-repo-check', '--cd', str(logs_root), '--json']
    elif engine == 'antigravity':
        command = ['agy', '--disable-slash-commands', '--output-format', 'json', '--settings', '{"useG1Credits":false}']
    else:
        command = ['omp', '-p', '--mode', 'json', '--no-extensions', '--no-tools',
                   '--tools', 'read,grep,glob', '--no-session', '--no-context-files',
                   '--no-rules', '--no-skills', '--cwd', str(logs_root),
                   '--system-prompt', instructions]

    if engine not in ('command', 'minimax', 'anthropic', 'openai', 'chatgpt'):
        if args.effort != 'auto':
            if engine == 'omp':
                command += ['--thinking', args.effort]
            elif engine == 'claude':
                command += ['--effort', args.effort]
            elif engine == 'codex':
                command += ['-c', 'model_reasoning_effort="' + args.effort + '"']
            elif engine == 'antigravity':
                model_lower = (args.model or '').lower()
                if not model_lower.endswith(loop.AGY_EFFORT_SUFFIXES) and 'orchestrator' not in model_lower:
                    command += ['--effort', args.effort]
        if args.model:
            command += ['--model', args.model]
        if engine == 'antigravity':
            command += ['-p', instructions + '\n' + prompt]
        else:
            command.append((instructions + '\n' + prompt) if engine == 'codex' else prompt)

    attempts = []
    parsed = None
    for attempt in range(2):
        suffix = '' if attempt == 0 else '.format-retry'
        raw_path = output_dir / f'reflection{suffix}.agent.json'
        stderr_path = output_dir / f'reflection{suffix}.agent.stderr'
        latency = None
        try:
            if api_client is not None:
                text, usage, actual_model, latency = api_client.complete(
                    args.model, instructions, prompt, args.agent_timeout, raw_path,
                    f"{debrief.get('game_id') or 'round'}:reflection", args.effort)
                response = loop.parse_decision(text, usage, actual_model)
            else:
                with agent_seat_platform.long_arguments(
                        engine, command, stdin, raw_path.with_suffix('.system-prompt.txt')) as (call, call_stdin):
                    try:
                        raw, latency = run_reflection_command(
                            loop, call, call_stdin, raw_path, stderr_path, args.agent_timeout, logs_root)
                    except RuntimeError as failure:
                        if engine != 'command':
                            raise
                        # Someone's own program may only know how to play: the next game goes on without a review.
                        raise loop.DecisionFormatError(failure, None, None) from failure
                response, usage, actual_model = decode_reflection_reply(loop, raw, engine)
            if type(response.get('round')) is not int or response.get('round') != debrief['round']:
                raise loop.DecisionFormatError(
                    f'round must be exact integer {debrief["round"]}', usage, actual_model)
            diagnosis = response.get('diagnosis')
            strategy_memory = response.get('strategy_memory')
            if not isinstance(diagnosis, str) or not diagnosis.strip():
                raise loop.DecisionFormatError('diagnosis must be a nonempty string', usage, actual_model)
            if not isinstance(strategy_memory, str) or not strategy_memory.strip():
                raise loop.DecisionFormatError('strategy_memory must be a nonempty string', usage, actual_model)
            diagnosis = diagnosis.strip()
            strategy_memory = strategy_memory.strip()
            if attempt == 0:
                if len(diagnosis) > MAX_DIAGNOSIS_CHARS:
                    raise loop.DecisionFormatError(
                        f'diagnosis was {len(diagnosis)} chars; condense to <= {MAX_DIAGNOSIS_CHARS} chars',
                        usage, actual_model)
                if len(strategy_memory) > MAX_STRATEGY_MEMORY_CHARS:
                    raise loop.DecisionFormatError(
                        f'strategy_memory was {len(strategy_memory)} chars; condense to <= {MAX_STRATEGY_MEMORY_CHARS} chars',
                        usage, actual_model)
            else:
                # Never throw away a valid reflection on retry over a minor length overshoot.
                diagnosis = trim_text(diagnosis, MAX_DIAGNOSIS_CHARS)
                strategy_memory = trim_text(strategy_memory, MAX_STRATEGY_MEMORY_CHARS)
            parsed = (diagnosis, strategy_memory)
            attempts.append(dict(latency_seconds=latency, tokens=usage, reported_model=actual_model))
            break
        except loop.DecisionFormatError as error:
            attempts.append(dict(latency_seconds=latency, tokens=error.usage,
                                 reported_model=error.model, error=str(error)))
            if attempt == 1:
                break
            correction = (
                f'\nFORMAT CORRECTION: Previous reply was invalid: {error}. '
                f'Return ONLY a single JSON object with integer "round":{debrief["round"]}, '
                f'nonempty "diagnosis" (<={MAX_DIAGNOSIS_CHARS} chars), and nonempty '
                f'"strategy_memory" (target 2500-6000 chars, max {MAX_STRATEGY_MEMORY_CHARS} chars). '
                'No markdown fences or prose.'
            )
            if api_client is not None:
                prompt += correction
            elif stdin is None:
                command[-1] += correction
            else:
                payload = json.loads(stdin)
                payload['format_correction'] = correction.strip()
                stdin = json.dumps(payload, separators=(',', ':'))
        except (ValueError, RuntimeError, OSError):
            raise  # Infrastructure/provider/process error propagates for resumable retry.
    return parsed, attempts


def parse_prior_attempt(value):
    if '=' not in value:
        raise argparse.ArgumentTypeError('Expected ROUND=PATH')
    rtext, path = value.split('=', 1)
    return int(rtext), Path(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--attempt-dir', type=Path, required=True)
    parser.add_argument('--prior-attempt-dir', action='append', default=[], type=parse_prior_attempt,
                        help='Earlier round attempt directory as ROUND=PATH (repeatable)')
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--round', type=int, required=True)
    parser.add_argument('--total-rounds', type=int, required=True)
    parser.add_argument('--deadline-seconds', type=int, required=True)
    parser.add_argument('--prior-memory', type=Path)
    parser.add_argument('--prior-rounds-json', type=Path, required=True)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex', 'minimax', 'anthropic', 'openai', 'chatgpt', 'command'), required=True)
    parser.add_argument('--model', required=True)
    parser.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default='low')
    parser.add_argument('--base-url', help='OpenAI-compatible endpoint URL for --engine openai')
    parser.add_argument('--api-key-env', help='Environment variable holding the API key')
    parser.add_argument('--command')
    parser.add_argument('--minimax-budget', type=Path)
    parser.add_argument('--billing', choices=('subscription', 'pay_per_use', 'unreported'), default='unreported')
    parser.add_argument('--agent-timeout', type=int, default=600)
    parser.add_argument('--informed', nargs='?', type=int, choices=(1, 2), const=1, default=0,
                        help='Informed series revision (1: informed-v1, 2: informed-v2): add the decision, QuantBot, '
                             'loss and benchmark pages and the memory rules')
    parser.add_argument('--multi-map', action='store_true',
                        help='Series plays different maps across rounds; prompt for transferable cross-map lessons')
    args = parser.parse_args()

    args.output_dir.mkdir(parents=True, exist_ok=True)
    prior_rounds = json.loads(args.prior_rounds_json.read_text(encoding='utf-8'))
    prior_memory = args.prior_memory.read_text(encoding='utf-8').strip() if args.prior_memory and args.prior_memory.is_file() else ''
    round_dirs = {r: p for r, p in args.prior_attempt_dir}
    round_dirs[args.round] = args.attempt_dir

    debrief, logs_root = build_debrief(args.output_dir, round_dirs, args.round, args.total_rounds,
                                       args.deadline_seconds, prior_rounds, prior_memory, args.informed)
    (args.output_dir / 'reflection-input.json').write_text(
        json.dumps(debrief, indent=2) + '\n', encoding='utf-8')

    loop = load_loop_module()
    if args.informed:
        loop.TOLERANT_JSON_KEY = 'strategy_memory'  # a reply may open with prose before its JSON object
    parsed, attempts = invoke_reflection(loop, args, debrief, args.output_dir, logs_root)

    if parsed is not None:
        status = 'completed'
        diagnosis, strategy_memory = parsed
    else:
        status = 'failed'
        diagnosis = 'Post-round reflection reply remained malformed after format correction.'
        strategy_memory = prior_memory or (
            f"Round {args.round} ended in {debrief['scorecard']['outcome']} at "
            f"{debrief['scorecard']['simulated_clock']}. Adapt your build order, defense, and unit mix."
        )

    memory_text = format_memory_file(prior_rounds, args.round + 1, args.total_rounds,
                                     args.deadline_seconds, strategy_memory, multi_map=args.multi_map)
    memory_path = args.output_dir / 'memory-after.txt'
    memory_path.write_text(memory_text, encoding='utf-8')
    memory_sha256 = hashlib.sha256(memory_text.encode('utf-8')).hexdigest()

    token_totals = Counter()
    prices = []
    reported_models = set()
    reply_failures = 0
    for row in attempts:
        if 'error' in row:
            reply_failures += 1
        if row.get('reported_model'):
            reported_models.add(row['reported_model'])
        counts = loop.token_counts(row.get('tokens'))
        if counts:
            token_totals.update(counts)
        usage = row.get('tokens')
        prices.append(usage.get('cost_usd') if isinstance(usage, dict) else None)

    cost_usd = None
    if args.billing == 'pay_per_use' and prices and all(p is not None for p in prices):
        cost_usd = money(prices)

    result = dict(
        status=status,
        round=args.round,
        total_rounds=args.total_rounds,
        game_id=debrief.get('game_id'),
        outcome=debrief['scorecard']['outcome'],
        simulated_seconds=debrief['scorecard']['simulated_seconds'],
        diagnosis=diagnosis,
        strategy_memory=strategy_memory,
        memory_sha256=memory_sha256,
        engine=args.engine,
        model=args.model,
        reported_model_ids=sorted(reported_models),
        model_calls=len(attempts),
        reply_failures=reply_failures,
        cost_usd=cost_usd,
        tokens=dict(token_totals) if token_totals else None,
        latency_seconds=sum(a['latency_seconds'] for a in attempts if a.get('latency_seconds') is not None),
        attempts=attempts,
    )
    (args.output_dir / 'reflection.json').write_text(
        json.dumps(result, indent=2) + '\n', encoding='utf-8')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
