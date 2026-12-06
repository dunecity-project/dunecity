#!/usr/bin/env python3
"""Explicit player-run Hindsight hooks; never the coding-session memory bank."""
import argparse
import json
import re
import sys
import urllib.request

ENDPOINT = 'http://127.0.0.1:8888/mcp/dunecity-play/'


class PlayMemory:
    def __init__(self, timeout):
        self.timeout = timeout
        self.session = None
        self.request('initialize', dict(protocolVersion='2024-11-05', capabilities={},
                                       clientInfo=dict(name='dunecity-agent-seat', version='1')))

    def request(self, method, params):
        headers = {'Content-Type': 'application/json', 'Accept': 'application/json, text/event-stream'}
        if self.session:
            headers['Mcp-Session-Id'] = self.session
        payload = json.dumps(dict(jsonrpc='2.0', id=1, method=method, params=params)).encode()
        with urllib.request.urlopen(urllib.request.Request(ENDPOINT, payload, headers), timeout=self.timeout) as reply:
            self.session = reply.headers.get('Mcp-Session-Id', self.session)
            raw = reply.read(2 * 1024 * 1024 + 1)
            if len(raw) > 2 * 1024 * 1024:
                raise ValueError('Play-memory response exceeds 2 MiB')
            text = raw.decode()
            if reply.headers.get_content_type() == 'text/event-stream':
                messages = [json.loads(line[6:]) for line in text.splitlines() if line.startswith('data: ')]
                response = next(message for message in messages if message.get('id') == 1)
            else:
                response = json.loads(text)
        if 'error' in response:
            raise RuntimeError('Play-memory MCP error: ' + json.dumps(response['error']))
        result = response['result']
        if result.get('isError'):
            raise RuntimeError('Play-memory tool failed: ' + json.dumps(result))
        return result

    def call(self, name, arguments):
        result = self.request('tools/call', dict(name=name, arguments=arguments))
        if 'structuredContent' in result:
            return result['structuredContent']
        return json.loads(''.join(row['text'] for row in result.get('content', []) if row.get('type') == 'text'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('recall', 'lesson'))
    parser.add_argument('--timeout', type=int, default=90)
    parser.add_argument('--hypothesis', default='This observed build order is a candidate for another matched game, not proof of superiority.')
    parser.add_argument('--snapshot-file', help='Freeze recall for matched arms; the file is created once and validated against the setup')
    args = parser.parse_args()
    payload = json.load(sys.stdin)
    setup = payload if args.mode == 'recall' else payload['run']
    build = setup.get('build_sha', '')
    if not re.fullmatch('[0-9a-f]{40}', build):
        parser.error('A full --build-sha is required for play-memory provenance')
    if args.mode == 'recall':
        identity = {key: setup.get(key) for key in ('build_sha', 'seed', 'level', 'mod', 'fog')}
        cached = None
        if args.snapshot_file:
            try:
                with open(args.snapshot_file) as saved:
                    cached = json.load(saved)
            except FileNotFoundError:
                pass  # The first matched arm creates this explicitly requested snapshot.
        if cached is not None:
            if cached['setup'] != identity:
                raise ValueError('Recall snapshot belongs to a different game setup')
            reply = cached['reply']
        else:
            memory = PlayMemory(args.timeout)
            result = memory.call('recall', dict(query=f"Stefan standing placement rules; measured reference opening build timeline by minute; early refinery and harvester expansion, delivered income versus empty refinery bays; economy build-order hypotheses: mod={setup['mod']} level={setup['level']} seed={setup['seed']}",
                                              tags=['kind:standing-rule', 'kind:play-hypothesis', 'kind:reference-opening'], tags_match='any',
                                              max_tokens=1200, budget='low'))
            reply = dict(bank='dunecity-play', advisory=True,
                         memories=[dict(text=row['text'], document_id=row.get('document_id')) for row in result.get('results', [])])
            if args.snapshot_file:
                with open(args.snapshot_file, 'x') as saved:
                    json.dump(dict(setup=identity, reply=reply), saved, indent=2)
                    saved.write('\n')
        print(json.dumps(reply))
    else:
        if args.snapshot_file:
            parser.error('--snapshot-file is only for recall')
        memory = PlayMemory(args.timeout)
        game = payload['game_id']
        model = setup.get('reported_model') or setup.get('model') or setup.get('engine')
        metadata = {key: str(setup.get(key)) for key in ('seed', 'level', 'mod', 'fog', 'preset', 'engine', 'build_sha', 'map', 'opponent', 'house', 'observation_detail', 'planning_guidance', 'recall_enabled', 'loop_sha256')}
        metadata.update(game_id=game, model=str(model), outcome=payload['outcome'],
                        execution_status=payload.get('execution_status', 'completed'), verification='single-game-hypothesis')
        evidence = dict(game_id=game, setup=setup, seconds=payload['seconds'], outcome=payload['outcome'],
                        scorecard=payload['scorecard'], notes=payload.get('agent_notes', ''),
                        unit_stats=payload['unit_stats'], fleet=payload['fleet'],
                        execution_status=payload.get('execution_status', 'completed'), failure=payload.get('failure'))
        content = ('Observed game evidence, not a strategic conclusion:\n' + json.dumps(evidence, separators=(',', ':'))
                   + '\nHypothesis (unconfirmed; requires more distinct matched games): ' + args.hypothesis)
        result = memory.call('sync_retain', dict(content=content, context='DuneCity external builder/economy player trial',
                             tags=['kind:play-hypothesis', 'game:' + game, 'build:' + build], metadata=metadata,
                             document_id='agent-seat-game:' + game))
        print(json.dumps(dict(bank='dunecity-play', game_id=game, receipt=result)))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
