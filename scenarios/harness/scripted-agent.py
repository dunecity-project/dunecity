#!/usr/bin/env python3
"""The hosted scenario's Claude and Codex program: a model that knows only what its chat has told it. It answers with a single
deployment plan, or with the scripted builds and, as Fighter, an attack on the first enemy building, plus a few broken
orders the seat has to survive. What it believes about the game goes to believed.jsonl, for the scenario to check. Asked
after the game, it adds a line to its notes."""
import json
import os
from pathlib import Path
import sys
import uuid

from agent_seat_chat import row_name
from builder_policy import scripted_orders

CODEX_READS = 40_000  # Tokens in one reading of a chat.
KNOWN, LEARNED = 'Spice first.', 'Then an army,\nin two lines.'  # Its notes from an earlier game, and from this one.


def decision(state):
    orders, plans = [], []
    if 'free_army' in state:
        orders = [dict(op='attack_move', at=row['at']) for row in state['enemy_buildings'][:1]]
    elif 'SCENARIO_OPENING' not in os.environ:
        # A report tells in words how much money there is and which producer is idle.
        orders = scripted_orders(dict(state, economy=dict(credits=state['economy']['starting']),
                                      builders=[dict(row, idle=not row['queue']) for row in state['builders']]))
    elif state.get('mcvs'):
        assert 'army_directive' in state['partner'] and 'unit_results' in state
        assert state['attack_status']['repair_yard']['owned'] == 0
        mcv = state['mcvs'][0]
        sites = {row['item']: row['sites'] for row in mcv['future_sites']}
        refinery = sites[10][0]
        winds = [w for w in sites[18] if w[0] + 2 <= refinery[0] or refinery[0] + 3 <= w[0]
                 or abs(w[1] - refinery[1]) >= 2]
        orders = [dict(op='deploy', unit=mcv['id']), dict(op='army', command='attack')]
        plans = [dict(mcv=mcv['id'], orders=[dict(op='upgrade', to=1), dict(op='plan', item=18, at=winds[0]),
                                             dict(op='plan', item=18, at=winds[1]),
                                             dict(op='plan', item=10, at=refinery)])]
    malformed = [dict(builder=1), dict(op='repair', builder=[1, 2]), dict(op='deploy', unit=[3])]
    return dict(game_id=state['game_id'], turn_id=state['turn_id'], orders=orders + malformed, standing_plan=plans)


def looking_back(message, state):
    """The answer to the last question, with the first try broken: the game has to ask again."""
    if 'FORMAT CORRECTION' not in message:
        return 'Good game!'
    return json.dumps(dict(game_id=state['game_id'], turn_id=state['turn_id'], notes=state['remembered'] + LEARNED,
                           improvements=[dict(category='orders', severity='significant', intent='Hold the army back',
                                              obstacle='No order does that', suggestion='Add one')])).replace('\\n', '\n')


def changed(state, news):
    """The state after a later message of its chat: see JSON in agent_seat_chat.RULES."""
    state = dict(state)
    for key, value in news.items():
        name = key.rpartition('_')[0]
        if key.endswith('_gone'):
            field = row_name(state[name])
            state[name] = [row for row in state[name] if row[field] not in value]
        elif key.endswith('_changed'):
            for row in value:
                field = next(iter(row))
                for ident in row[field] if isinstance(row[field], list) and field != 'at' else [row[field]]:
                    known = next((old for old in state.get(name, ()) if old[field] == ident), None)
                    now = changed(known or {field: ident}, {part: row[part] for part in row if part != field})
                    state[name] = [now if old is known else old for old in state.get(name, ())] + ([] if known else [now])
        else:
            state[key] = changed(state[key], value) if isinstance(value, dict) and isinstance(state.get(key), dict) else value
    return state


def main():
    """claude -p or codex exec, with one file per chat. The first chat as Fighter gets lost."""
    given, home = dict(zip(sys.argv, sys.argv[1:])), Path(os.environ['CLAUDE_CONFIG_DIR'])
    codex, resumed = sys.argv[1] in ('exec', 'delete'), '--resume' in given or sys.argv[1:3] == ['exec', 'resume']
    if codex:
        session = sys.argv[-2] if resumed else sys.argv[-1] if sys.argv[1] == 'delete' else str(uuid.uuid4())
    else:
        session = given.get('--resume') or given['--session-id']
    chat, lost = home / 'projects' / ('' if codex else 'scenario') / f'{session}.jsonl', home / 'lost'
    if sys.argv[1] == 'delete':
        return chat.unlink()
    if given.get('--effort') != 'high' and 'model_reasoning_effort="high"' not in sys.argv:
        raise SystemExit('The menu-selected reasoning level never reached the model')
    message = sys.stdin.read() if '--system-prompt-file' in given or sys.argv[-1] == '-' else sys.argv[-1]
    readings = 0
    if resumed:
        state, readings = json.loads(chat.read_text())
        if 'free_army' in state and not lost.exists():
            lost.touch()
            raise SystemExit(f'No conversation found with session ID: {session}')
        assert '\nSTATE:\n' not in message, 'A later message of a chat holds the whole state'
        if 'THE GAME IS OVER' in message:
            state['remembered'] = (message.partition('\n<<<\n')[2].partition('\n>>>')[0] + '\n').lstrip()
        elif 'FORMAT CORRECTION' not in message:
            state = changed(state, json.loads(message.partition('\nSTATE, changes:\n')[2]))
    else:
        state = json.loads(message.partition('\nSTATE:\n')[2])
        assert 'free_army' in state or 'INTELLIGENCE' in message and 'FULL MAP' in message
        assert 'SCENARIO_OPENING' in os.environ or KNOWN in message, 'It does not know its notes'
        chat.parent.mkdir(parents=True, exist_ok=True)
    readings += 1 if resumed else 3
    chat.write_text(json.dumps([state, readings]))
    answer = looking_back(message, state) if 'remembered' in state else json.dumps(decision(state))
    with (home / 'believed.jsonl').open('a') as out:
        out.write(json.dumps(dict(state, resumed=resumed)) + '\n')
    if codex:
        # It calls a tool twice before the first answer of a chat, and says so. Each time it reads the chat again. Codex
        # counts all of that, for the whole chat.
        said = [*(() if resumed else ('I look at my tools first.',)), answer]
        for event in (dict(type='thread.started', thread_id=session),
                      *(dict(type='item.completed', item=dict(type='agent_message', text=text)) for text in said),
                      dict(type='turn.completed', usage=dict(input_tokens=CODEX_READS * readings, output_tokens=100 * readings))):
            print(json.dumps(event))
        return
    print(json.dumps(dict(type='result', is_error=False, session_id=session, result=answer,
                          usage=dict(input_tokens=1000, output_tokens=100))))


main()
