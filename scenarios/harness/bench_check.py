#!/usr/bin/env python3
"""The built game plays Dune Bench as it does for a player who presses Run: the short check to its end, then
the benchmark itself in the background, stopped again. The example program of docs/dune-bench/AGENTS.md stands in
for the AI.

    python3 scenarios/harness/bench_check.py build/bin/agent

CI runs this on Windows and Linux; the agent_seat scenario runs it on the Mac."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent


def check(packaged, out):
    launcher = Path(packaged).resolve() / ('dunecity-agent.cmd' if os.name == 'nt' else 'dunecity-agent')
    config = Path(out) / 'Dune City Agents.ini'
    guide = (HERE.parents[1] / 'docs/dune-bench/AGENTS.md').read_text(encoding='utf-8')
    player = Path(out) / 'player.py'
    player.write_text(re.search(r'```python\n(.*?)```', guide, re.S)[1], encoding='utf-8')
    subprocess.run([str(launcher), 'add', '--config', str(config), '--provider', 'command', '--id', 'scenario', '--label',
                    'Scenario Agent', '--command', f"'{sys.executable}' -B '{player}'"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(launcher), 'add', '--config', str(config), '--provider', 'command', '--id', 'second', '--label',
                    'Second Agent', '--no-test', '--command', f"'{sys.executable}' -B '{player}'"], check=True,
                   stdout=subprocess.DEVNULL)

    def bench(*arguments, agent='scenario'):
        cmd = [str(launcher), 'bench', '--config', str(config), *(['--agent', agent] if agent else []), *arguments]
        done = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=150, text=True, encoding='utf-8')
        print(done.stdout, flush=True)
        if done.returncode:
            raise AssertionError(f'bench {arguments} failed with {done.returncode}: {done.stdout[-2000:]}')
        return done.stdout

    # Guard rail: fresh (never benchmarked) models must return the full status schema, and --status
    # without --agent must return every configured model's status for the Dune Bench selection screen.
    expected_none = dict(state='none', played=0, total=0, wins=0, losses=0, draws=0, submitted=False, message='')
    fresh = json.loads(bench('--json', '--status'))
    if fresh != expected_none:
        raise AssertionError(f'Fresh bench --status returned incomplete fields: {fresh}')
    all_before = json.loads(bench('--json', '--status', agent=None))
    if {a['id'] for a in all_before.get('agents', ())} != {'scenario', 'second'}:
        raise AssertionError(f'All-agent bench --status missed configured models: {all_before}')
    if all_before.get('statuses', {}).get('scenario') != expected_none or all_before.get('statuses', {}).get('second') != expected_none:
        raise AssertionError(f'All-agent bench --status had unexpected initial statuses: {all_before}')

    started = time.monotonic()
    bench('--tier', 'smoke')
    result = json.loads((config.parent / 'bench/scenario-smoke/result.json').read_text(encoding='utf-8'))
    if result['status'] != 'completed' or not all(cell['model_calls'] and cell['control']['digest'] for cell in result['cells']):
        raise AssertionError(f"The game did not complete the benchmark's check: {result['summary']}")
    if not all(cell['setup_passed'] for cell in result['cells']):
        raise AssertionError('The example program built nothing')
    if str(out) in json.dumps(result) or out.as_posix() in json.dumps(result):
        raise AssertionError('The public result names a folder of this computer')
    game = config.parent / 'bench/scenario-lite/cells'
    status = json.loads(bench('--name', '', '--background'))
    while status['state'] == 'running' and not list(game.glob('*/attempt-0001/model-turns.jsonl')):
        if time.monotonic() - started > 200:
            raise AssertionError('The background benchmark never started its first game')
        time.sleep(1)
        status = json.loads(bench('--status'))
    if status['state'] != 'running':
        log = config.parent / 'bench/scenario-lite/bench.log'
        for path in (log, *game.glob('*/attempt-*/stdout.log'), *game.glob('*/attempt-*/game/run.log')):
            print(f'---- {path.name}\n' + path.read_text(encoding='utf-8', errors='replace')[-4000:], flush=True)
        raise AssertionError(f'The background benchmark ended by itself: {status}')
    all_running = json.loads(bench('--json', '--status', agent=None))
    if all_running['statuses']['scenario']['state'] != 'running' or all_running['statuses']['second']['state'] != 'none':
        raise AssertionError(f'All-agent status did not distinguish running vs idle models: {all_running["statuses"]}')
    stopped = json.loads(bench('--stop'))
    if stopped['state'] != 'stopped' or stopped.get('message'):
        raise AssertionError(f'Stop did not end the background benchmark cleanly: {stopped}')
    digests = {cell['cell_id']: cell['control']['digest'] for cell in result['cells']}
    print(f'Dune Bench works on {result["game"]["platform"]} in {time.monotonic() - started:.0f} s: {digests}')


if __name__ == '__main__':
    folder = Path(tempfile.mkdtemp(prefix='dune bench '))  # With a space, as in "Program Files".
    check(sys.argv[1], folder)
    shutil.rmtree(folder, ignore_errors=True)
