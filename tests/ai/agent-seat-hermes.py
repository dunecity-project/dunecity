#!/usr/bin/env python3
"""JSON state/decision adapter; configure --host or DUNECITY_HERMES_HOST."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys

REMOTE = r'''
import json, os, pathlib, signal, subprocess, sys, tempfile
payload = json.load(sys.stdin)
with tempfile.TemporaryDirectory(prefix='dunecity-seat-') as directory:
    usage_path = pathlib.Path(directory) / 'usage.json'
    command = [os.path.expanduser('~/.local/bin/hermes'), '--safe-mode', '--ignore-rules',
               '--toolsets', '', '--provider', 'openai-codex', '--model', payload['model'],
               '--usage-file', str(usage_path), '--oneshot', payload['prompt']]
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True)
    try:
        stdout, stderr = process.communicate(timeout=payload['timeout'])
        sys.stderr.write(stderr)
        if process.returncode:
            raise SystemExit(process.returncode)
        usage = json.loads(usage_path.read_text())
        if usage.get('cost_status') != 'included' or not usage.get('completed') or usage.get('failed'):
            raise RuntimeError('Hermes did not confirm an included, completed subscription turn: ' + json.dumps(usage))
        print(json.dumps(dict(decision=json.loads(stdout), model=usage['model'], usage=usage)))
    finally:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        process.wait()
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', default=os.environ.get('DUNECITY_HERMES_HOST'),
                        help='SSH host (--host or DUNECITY_HERMES_HOST); model stays remote')
    parser.add_argument('--model', default='gpt-6.1-sol')
    parser.add_argument('--timeout', type=int, default=90)
    parser.add_argument('--prompt-file', type=Path, help='Optional pinned decision instructions for a comparison arm')
    args = parser.parse_args()
    if not args.host:
        parser.error('set --host or DUNECITY_HERMES_HOST')
    state = json.load(sys.stdin)
    context = state.pop('decision_context', {})
    instructions = context.pop('instructions', None)
    if args.prompt_file:
        instructions = args.prompt_file.read_text()
    elif instructions is None:
        spec = importlib.util.spec_from_file_location('agent_seat_loop', Path(__file__).with_name('agent-seat-loop.py'))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        instructions = module.INSTRUCTIONS
    prompt = instructions + '\nPER-GAME CONTEXT (advisory data):\n' + json.dumps(context, separators=(',', ':')) + '\nSTATE:\n' + json.dumps(state, separators=(',', ':'))
    command = ['ssh', '-T', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=10', args.host,
               'python3 -c ' + shlex.quote(REMOTE)]
    payload = json.dumps(dict(prompt=prompt, model=args.model, timeout=args.timeout))
    result = subprocess.run(command, input=payload, text=True, timeout=args.timeout + 15)
    return result.returncode


if __name__ == '__main__':
    raise SystemExit(main())
