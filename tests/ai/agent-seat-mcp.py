#!/usr/bin/env python3
"""Dependency-free stdio MCP server for the real DuneCity test-side builder seat."""
import argparse
import json
from pathlib import Path
import sys
import uuid
from agent_seat import Game


def schema(properties, required=()):
    return dict(type='object', properties=properties, required=list(required), additionalProperties=False)


SEAT = {'game_id': {'type': 'string'}, 'turn_id': {'type': 'integer', 'minimum': 0}}
TOOLS = [
    dict(name='new_game', description='Start a real paused DuneCity game. Agent chooses every build item; QuantBot commands existing units. request_id makes creation retry-safe.',
         inputSchema=schema({'request_id': {'type': 'string'}, 'preset': {'enum': ['builder', 'none']},
                             'seed': {'type': 'integer'}, 'minutes': {'type': 'integer', 'minimum': 1, 'maximum': 120},
                             'mod': {'enum': ['vanilla', 'dunecity', 'Dune2R']}, 'fog': {'type': 'boolean'},
                             'level': {'type': 'integer', 'minimum': 1, 'maximum': 9}}, ['request_id'])),
    dict(name='get_state', description='Observe the paused builder/economy state; this never advances time.', inputSchema=schema(SEAT, SEAT)),
    dict(name='send_orders', description='Submit ONE batch per turn. Exact retries return the same receipts. Orders use builder IDs: plan/build/place (item, at), queue (item), repeat (item, boolean enabled), cancel (item or plan_id), move_plan (plan_id, at), reorder_plans (plan_ids), upgrade, dispatch, research, repair, sell. Up to 64 orders, including several per producer. All yard items use native plan mode, never manual instant placement. Repeat is native sustained production; disabling it does not cancel already queued work.',
         inputSchema=schema(dict(SEAT, orders={'type': 'array', 'maxItems': 64, 'items': {'type': 'object'}}), [*SEAT, 'orders'])),
    dict(name='advance', description='Advance up to seconds (default 30), stopping early on construction, idle, combat or economy alerts. Exact old-turn retries do not tick twice.',
         inputSchema=schema(dict(SEAT, seconds={'type': 'integer', 'minimum': 1, 'maximum': 300}), SEAT)),
    dict(name='end_game', description='End/reap the named real game, retaining its turn log.', inputSchema=schema(SEAT, SEAT)),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--results', type=Path, required=True)
    args = parser.parse_args()
    probe_args = ['--prebuilt-probe', str(args.prebuilt_probe)] if args.prebuilt_probe else []
    games, creations, ended = {}, {}, {}
    try:
        for line in sys.stdin:
            message = None
            try:
                message = json.loads(line)
                method = message['method']
                if 'id' not in message:
                    continue
                if method == 'initialize':
                    result = dict(protocolVersion='2024-11-05', capabilities={'tools': {}},
                                  serverInfo={'name': 'dunecity-builder-seat', 'version': '1'})
                elif method == 'ping':
                    result = {}
                elif method == 'tools/list':
                    result = {'tools': TOOLS}
                elif method == 'tools/call':
                    call = message['params']
                    name, values = call['name'], dict(call.get('arguments', {}))
                    if name not in {tool['name'] for tool in TOOLS}:
                        raise ValueError('unknown tool')
                    if name == 'new_game':
                        key = values.pop('request_id')
                        if not isinstance(key, str) or not key:
                            raise ValueError('nonempty request_id required')
                        encoded = json.dumps(values, sort_keys=True)
                        if key in creations:
                            old, value = creations[key]
                            if old != encoded:
                                raise ValueError('request_id already used with different options')
                        else:
                            if len(games) >= 4:
                                raise ValueError('at most four live games per server')
                            if set(values) - {'preset', 'seed', 'minutes', 'mod', 'fog', 'level'}:
                                raise ValueError('unsupported game option')
                            if not 1 <= values.get('minutes', 5) <= 120 or not 1 <= values.get('level', 4) <= 9:
                                raise ValueError('minutes or level out of range')
                            game = Game(args.build_dir, args.results / ('game-' + uuid.uuid4().hex),
                                        extra_args=probe_args, **values)
                            games[game.game_id] = game
                            value = game.state
                            creations[key] = (encoded, value)
                    else:
                        game_id = values.pop('game_id')
                        turn_id = values.pop('turn_id')
                        if name == 'end_game' and game_id in ended:
                            ended_turn, value = ended[game_id]
                            if turn_id != ended_turn:
                                raise ValueError('end_game retry has different turn_id')
                        else:
                            game = games[game_id]
                            if name == 'end_game':
                                if turn_id != game.turn_id:
                                    raise ValueError('stale or future turn_id')
                                value = game.end_game()
                                ended[game_id] = (turn_id, value)
                                del games[game_id]
                            else:
                                value = game.request(name, turn_id=turn_id, **values)
                    result = {'content': [{'type': 'text', 'text': json.dumps(value, separators=(',', ':'))}]}
                else:
                    raise ValueError('unsupported JSON-RPC method')
                response = dict(jsonrpc='2.0', id=message['id'], result=result)
            except (ValueError, TypeError, KeyError, RuntimeError, TimeoutError, OSError) as error:
                if message is not None and 'id' in message:
                    response = dict(jsonrpc='2.0', id=message['id'], error={'code': -32602, 'message': str(error)})
                else:
                    continue
            print(json.dumps(response, separators=(',', ':')), flush=True)
    finally:
        for game in games.values():
            game.close()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
