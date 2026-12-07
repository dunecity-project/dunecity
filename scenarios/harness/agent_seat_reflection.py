#!/usr/bin/env python3
"""Self-contained post-round debrief and strategy-memory update for adaptive Dune Bench series."""
import argparse
from collections import Counter
from decimal import Decimal
import hashlib
import importlib.util
import json
from pathlib import Path
import shlex
import sys
import time

from agent_seat import open_trace

MAX_DIAGNOSIS_CHARS = 1500
MAX_STRATEGY_MEMORY_CHARS = 5000
MAX_MEMORY_FILE_BYTES = 6000
MAX_REPORT_BYTES = 22000

REFLECTION_INSTRUCTIONS = """You just finished a round of a multi-round DuneCity builder-seat series.
No tools, no invented facts. Analyze ONLY the supplied game scorecard, timeline, management report
excerpt, and your own previous notes/memory.

Your task is to assess WHY the round ended the way it did (loss or draw) and produce a concrete,
improved strategy for the next round on this exact same scenario:
- Diagnose the real bottlenecks from the observed numbers (spending pace, credits exhaustion,
  economy vs military split, unit mix and exchange ratio, base defense/buildings lost, idle
  producers, order rejections, or why the collapse happened in the final minutes).
- Write a complete, self-contained `strategy_memory` that REPLACES your previous memory for the
  next round: concrete opening priorities, building/defense layout principles, unit mix, timing
  triggers, and mistakes to avoid. Do not cite map-specific object IDs that could differ or invent
  rules not supported by the observed game.
- Winning on an earlier round achieves a better benchmark score; surviving longer up to the draw
  deadline improves your score if you cannot win yet.

Reply ONLY with a valid JSON object (no markdown fences or prose):
{"round": COPY_ROUND_INT, "diagnosis": "concise root-cause analysis (<=1500 chars)", "strategy_memory": "complete updated strategy plan for the next round (<=5000 chars)"}
"""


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


def extract_timeline(attempt_dir):
    """Extract strictly visible/owned timeline facts from the finished round's native trace."""
    own_seen = {}
    own_alive = {}
    own_built = []
    own_lost = []
    enemy_peaks = {}
    curve = []
    last_bucket = -1
    try:
        stream_ctx = open_trace(attempt_dir)
    except FileNotFoundError:
        return dict(own_building_first_seen=[], own_building_lost=[],
                    enemy_army_peak_counts={}, economy_army_curve=[])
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
            bucket = int(seconds // 120)
            if bucket != last_bucket:
                e = state['economy']
                curve.append(dict(
                    seconds=round(seconds, 1),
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
        own_building_first_seen=own_built[:120],
        own_building_lost=own_lost[:120],
        enemy_army_peak_counts=enemy_peaks,
        economy_army_curve=curve,
    )


def bounded_report(report_path):
    """Keep the final collapse sections in full and stride earlier sections within MAX_REPORT_BYTES."""
    if not report_path.is_file():
        return ''
    text = report_path.read_text(encoding='utf-8', errors='replace')
    sections = text.split('\n## ')
    if len(sections) <= 1:
        return text[-MAX_REPORT_BYTES:]
    tail_count = min(6, len(sections) - 1)
    head = sections[:-tail_count]
    tail = sections[-tail_count:]
    tail_text = '\n## '.join(tail)
    budget = MAX_REPORT_BYTES - len(tail_text.encode('utf-8')) - 64
    if budget <= 0 or not head:
        # Preserve the very end of the game even if individual sections are unusually large.
        encoded = ('## ' + tail_text).encode('utf-8')
        return encoded[-MAX_REPORT_BYTES:].decode('utf-8', errors='ignore')
    selected = []
    # Stride head sections so opening + mid-game fit comfortably ahead of the full final tail.
    stride = max(1, (sum(len(s.encode('utf-8')) for s in head) + budget - 1) // budget)
    used = 0
    for idx in range(0, len(head), stride):
        chunk = head[idx]
        size = len(chunk.encode('utf-8')) + 4
        if used + size > budget:
            break
        selected.append(chunk)
        used += size
    return '\n## '.join(selected + tail)


def build_debrief(attempt_dir, round_num, total_rounds, deadline_seconds, prior_rounds, prior_memory):
    score = json.loads((attempt_dir / 'score.json').read_text(encoding='utf-8'))
    sc = score.get('scorecard', {})
    failure = score.get('failure') if score.get('execution_status') == 'failed' else None
    outcome = ('reply_failure' if failure and failure.get('type') == 'DecisionFormatError'
               else score.get('outcome') or 'failed')
    digest = {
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
        'refineries_end': sc.get('refineries_end'),
        'harvesters_start': sc.get('harvesters_start'),
        'harvesters_end': sc.get('harvesters_end'),
        'producer_idle_fraction': sc.get('producer_idle_fraction'),
        'rejected_orders': sc.get('rejected_orders'),
        'rejection_reasons': sc.get('rejection_reasons'),
        'fighting': sc.get('fighting'),
    }
    timeline = extract_timeline(attempt_dir)
    return dict(
        round=round_num,
        total_rounds=total_rounds,
        next_round=round_num + 1,
        game_id=score.get('game_id'),
        setup={k: score.get('run', {}).get(k) for k in ('map', 'house', 'partner_difficulty', 'opponent', 'minutes')},
        prior_rounds=prior_rounds,
        scorecard=digest,
        timeline=timeline,
        final_notes=score.get('agent_notes', ''),
        prior_strategy_memory=prior_memory,
        management_report_excerpt=bounded_report(attempt_dir / 'report.md'),
    )


def format_memory_file(prior_rounds, next_round, total_rounds, deadline_seconds, strategy_memory):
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


def invoke_reflection(loop, args, debrief, output_dir):
    instructions = REFLECTION_INSTRUCTIONS
    prompt = json.dumps(debrief, separators=(',', ':'))
    engine = 'command' if args.command else args.engine
    minimax_client = None
    command = None
    stdin = None

    if engine == 'command':
        command = [part.replace('{model}', args.model or '') for part in shlex.split(args.command)]
        stdin = json.dumps(dict(
            phase='post_game_review',
            round=debrief['round'],
            total_rounds=debrief['total_rounds'],
            instructions=instructions,
            debrief=debrief,
        ), separators=(',', ':'))
    elif engine == 'minimax':
        from agent_seat_minimax import MiniMaxClient, PRICES
        if args.model not in PRICES or not args.minimax_budget:
            raise ValueError('MiniMax reflection requires an approved --model and --minimax-budget')
        minimax_client = MiniMaxClient.from_environment(args.minimax_budget)
    elif engine == 'claude':
        command = ['claude', '-p', '--safe-mode', '--tools', '', '--strict-mcp-config',
                   '--mcp-config', '{"mcpServers":{}}', '--no-session-persistence', '--output-format', 'json',
                   '--system-prompt', instructions]
    elif engine == 'codex':
        command = ['codex', 'exec', '--ignore-user-config', '--ignore-rules', '--ephemeral',
                   '--sandbox', 'read-only', '--skip-git-repo-check', '--cd', str(output_dir), '--json']
    else:
        command = ['omp', '-p', '--mode', 'json', '--no-extensions', '--no-tools', '--tools', '', '--no-session',
                   '--no-context-files', '--no-rules', '--no-skills', '--cwd', str(output_dir),
                   '--system-prompt', instructions]

    if engine not in ('command', 'minimax'):
        if args.effort != 'auto':
            if engine == 'omp':
                command += ['--thinking', args.effort]
            elif engine == 'claude':
                command += ['--effort', args.effort]
            elif engine == 'codex':
                command += ['-c', 'model_reasoning_effort="' + args.effort + '"']
        if args.model:
            command += ['--model', args.model]
        command.append((instructions + '\n' + prompt) if engine == 'codex' else prompt)

    attempts = []
    parsed = None
    for attempt in range(2):
        suffix = '' if attempt == 0 else '.format-retry'
        raw_path = output_dir / f'reflection{suffix}.agent.json'
        stderr_path = output_dir / f'reflection{suffix}.agent.stderr'
        started, latency = time.monotonic(), None
        try:
            if engine == 'minimax':
                text, usage, actual_model, latency = minimax_client.complete(
                    args.model, instructions, prompt, args.agent_timeout, raw_path,
                    f"{debrief.get('game_id') or 'round'}:reflection", args.effort)
                response = loop.parse_decision(text, usage, actual_model)
            else:
                raw, latency = loop.run_command(command, stdin, raw_path, stderr_path, args.agent_timeout)
                response, usage, actual_model = loop.decode_reply(raw, engine)
            if type(response.get('round')) is not int or response.get('round') != debrief['round']:
                raise loop.DecisionFormatError(
                    f'round must be exact integer {debrief["round"]}', usage, actual_model)
            diagnosis = response.get('diagnosis')
            strategy_memory = response.get('strategy_memory')
            if not isinstance(diagnosis, str) or not diagnosis.strip() or len(diagnosis) > MAX_DIAGNOSIS_CHARS:
                raise loop.DecisionFormatError(
                    f'diagnosis must be a nonempty string <= {MAX_DIAGNOSIS_CHARS} chars', usage, actual_model)
            if (not isinstance(strategy_memory, str) or not strategy_memory.strip() or
                    len(strategy_memory) > MAX_STRATEGY_MEMORY_CHARS):
                raise loop.DecisionFormatError(
                    f'strategy_memory must be a nonempty string <= {MAX_STRATEGY_MEMORY_CHARS} chars',
                    usage, actual_model)
            parsed = (diagnosis.strip(), strategy_memory.strip())
            attempts.append(dict(latency_seconds=latency, tokens=usage, reported_model=actual_model))
            break
        except loop.DecisionFormatError as error:
            attempts.append(dict(latency_seconds=latency, tokens=error.usage,
                                 reported_model=error.model, error=str(error)))
            if attempt == 1:
                break
            correction = (
                f'\nFORMAT CORRECTION: Previous reply was invalid: {error}. '
                f'Return ONLY JSON with integer "round":{debrief["round"]}, '
                f'nonempty "diagnosis" (<={MAX_DIAGNOSIS_CHARS} chars), and nonempty '
                f'"strategy_memory" (<={MAX_STRATEGY_MEMORY_CHARS} chars). No markdown or prose.'
            )
            if engine == 'minimax':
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--attempt-dir', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--round', type=int, required=True)
    parser.add_argument('--total-rounds', type=int, required=True)
    parser.add_argument('--deadline-seconds', type=int, required=True)
    parser.add_argument('--prior-memory', type=Path)
    parser.add_argument('--prior-rounds-json', type=Path, required=True)
    parser.add_argument('--engine', choices=('omp', 'claude', 'codex', 'minimax', 'command'), required=True)
    parser.add_argument('--model', required=True)
    parser.add_argument('--effort', choices=('auto', 'low', 'medium', 'high'), default='low')
    parser.add_argument('--command')
    parser.add_argument('--minimax-budget', type=Path)
    parser.add_argument('--billing', choices=('subscription', 'pay_per_use', 'unreported'), default='unreported')
    parser.add_argument('--agent-timeout', type=int, default=600)
    args = parser.parse_args()

    args.output_dir.mkdir(parents=True, exist_ok=True)
    prior_rounds = json.loads(args.prior_rounds_json.read_text(encoding='utf-8'))
    prior_memory = args.prior_memory.read_text(encoding='utf-8').strip() if args.prior_memory and args.prior_memory.is_file() else ''
    debrief = build_debrief(args.attempt_dir, args.round, args.total_rounds,
                            args.deadline_seconds, prior_rounds, prior_memory)
    (args.output_dir / 'reflection-input.json').write_text(
        json.dumps(debrief, indent=2) + '\n', encoding='utf-8')

    loop = load_loop_module()
    parsed, attempts = invoke_reflection(loop, args, debrief, args.output_dir)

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
                                     args.deadline_seconds, strategy_memory)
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
