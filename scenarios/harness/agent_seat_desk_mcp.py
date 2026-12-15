#!/usr/bin/env python3
"""MCP stdio server for the LLM desk: relays the model's tool calls to the running desk.

Usage: agent_seat_desk_mcp.py SOCKET TOKEN. The model CLI starts it once per turn and speaks newline-delimited
JSON-RPC 2.0 on stdin/stdout; each tools/list or tools/call becomes one JSON line on the desk's Unix socket.
"""
import json
import socket
import sys

TIMEOUT = 120


class UnknownMethod(Exception):
    pass


def desk(path, request):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.settimeout(TIMEOUT)
        connection.connect(path)
        connection.sendall(json.dumps(request).encode() + b'\n')
        reply = connection.makefile('rb').readline()
    if not reply:
        raise ConnectionError('the desk closed the connection')
    return json.loads(reply)


def answer(message, path, token):
    method, params = message.get('method'), message.get('params') or {}
    if method == 'initialize':
        return {'protocolVersion': params.get('protocolVersion', '2025-06-18'), 'capabilities': {'tools': {}},
                'serverInfo': {'name': 'dune-desk', 'version': '1'}}
    if method == 'ping':
        return {}
    if method == 'tools/list':
        return {'tools': desk(path, {'token': token, 'list': True})['tools']}
    if method == 'tools/call':
        try:
            reply = desk(path, {'token': token, 'tool': params.get('name'), 'arguments': params.get('arguments') or {}})
            text, failed = reply['text'], bool(reply.get('error'))
        except (OSError, ValueError, KeyError) as error:
            text, failed = f'The desk is unreachable ({error}). Stop: this turn cannot continue.', True
        return {'content': [{'type': 'text', 'text': text}], 'isError': failed}
    raise UnknownMethod(method)


def main():
    path, token = sys.argv[1], sys.argv[2]
    for line in sys.stdin:
        try:
            message = json.loads(line)
        except ValueError:
            continue
        if not isinstance(message, dict) or 'id' not in message:
            continue  # Notifications need no reply.
        reply = {'jsonrpc': '2.0', 'id': message['id']}
        try:
            reply['result'] = answer(message, path, token)
        except UnknownMethod:
            reply['error'] = {'code': -32601, 'message': 'Method not found'}
        except (OSError, ValueError, KeyError) as error:
            reply['error'] = {'code': -32603, 'message': str(error)}
        sys.stdout.write(json.dumps(reply) + '\n')
        sys.stdout.flush()


if __name__ == '__main__':
    main()
