#!/usr/bin/env python3
"""The built game plays Dune Bench as it does for a player: the short check to its end, then one of the games in the
background and the same game live, each stopped again. The example program of docs/dune-bench/AGENTS.md stands in for
the AI.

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
sys.path.insert(0, str(HERE.parents[1] / 'tools/dune-bench'))
from common import BENCHMARKS_DIR, load, suite_versions  # noqa: E402


def check(packaged, out):
    launcher = Path(packaged).resolve() / ('dunecity-agent.cmd' if os.name == 'nt' else 'dunecity-agent')
    suite = load(BENCHMARKS_DIR / f'{suite_versions(BENCHMARKS_DIR)[-1]}.json')
    config = Path(out) / 'Dune City Agents.ini'
    guide = (HERE.parents[1] / 'docs/dune-bench/AGENTS.md').read_text(encoding='utf-8')
    player = Path(out) / 'player.py'
    player.write_text(re.search(r'```python\n(.*?)```', guide, re.S)[1], encoding='utf-8')
    subprocess.run([str(launcher), 'add', '--config', str(config), '--provider', 'command', '--id', 'scenario', '--label',
                    'Scenario Agent', '--command', f"'{sys.executable}' -B '{player}'"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(launcher), 'add', '--config', str(config), '--provider', 'command', '--id', 'second', '--label',
                    'Second Agent', '--no-test', '--command', f"'{sys.executable}' -B '{player}'"], check=True,
                   stdout=subprocess.DEVNULL)

    def bench(*arguments, agent='scenario', env=None):
        cmd = [str(launcher), 'bench', '--config', str(config), *(['--agent', agent] if agent else []), *arguments]
        done = subprocess.run(cmd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=150, text=True, encoding='utf-8')
        print(done.stdout, flush=True)
        if done.returncode:
            raise AssertionError(f'bench {arguments} failed with {done.returncode}: {done.stdout[-2000:]}')
        return done.stdout

    # The Dune Bench screen reads --status without --agent: every AI with every test played either way, in full even
    # before a first game.
    expected_none = dict(state='none', played=0, total=0, wins=0, losses=0, draws=0, submitted=False, message='',
                         games=[], playing=[], window=0)
    fresh = json.loads(bench('--json', '--status'))
    if fresh != expected_none:
        raise AssertionError(f'Fresh bench --status returned incomplete fields: {fresh}')
    all_before = json.loads(bench('--json', '--status', agent=None))
    if {a['id'] for a in all_before.get('agents', ())} != {'scenario', 'second'}:
        raise AssertionError(f'All-agent bench --status missed configured models: {all_before}')
    tests = [test['id'] + pace for test in all_before['tests'] for pace in ('', '-live')]
    if len(tests) < 6 or all_before['statuses'] != {agent: dict.fromkeys(tests, expected_none) for agent in ('scenario', 'second')}:
        raise AssertionError(f'All-agent bench --status had unexpected tests or initial statuses: {all_before}')

    started = time.monotonic()
    bench('--tier', 'smoke')
    result = json.loads((config.parent / 'bench/scenario-smoke/result.json').read_text(encoding='utf-8'))
    if result['status'] != 'completed' or not all(cell['model_calls'] and cell['control']['digest'] for cell in result['cells']):
        raise AssertionError(f"The game did not complete the benchmark's check: {result['summary']}")
    if not all(cell['setup_passed'] for cell in result['cells']):
        raise AssertionError('The example program built nothing')
    if str(out) in json.dumps(result) or out.as_posix() in json.dumps(result):
        raise AssertionError('The public result names a folder of this computer')
    # QuantBot plays a game first, for comparison: take its shortest.
    lengths = {cell['id']: cell['expected_control']['simulated_seconds'] for cell in suite['cells'] if cell['id'] in suite['player_tests']}
    background = min(lengths, key=lengths.get)

    def play(*live, seconds, env=None):
        """Starts the test and returns its status once the AI has given its first orders."""
        kind = 'live' if live else 'background'
        run = config.parent / f'bench/scenario-{background}{"-live" if live else ""}'
        until = time.monotonic() + seconds

        def status(*option, env=None):
            now = json.loads(bench('--tier', background, *live, *option, env=env))
            if now['state'] != 'running':
                for path in (run / 'bench.log', *run.glob('cells/*/attempt-*/stdout.log'), *run.glob('cells/*/attempt-*/game/run.log')):
                    print(f'---- {path.name}\n' + path.read_text(encoding='utf-8', errors='replace')[-4000:], flush=True)
                raise AssertionError(f'The {kind} benchmark ended by itself: {now}')
            return now

        status('--name', '', '--background', env=env)
        while not list(run.glob('cells/*/attempt-0001/model-turns.jsonl')):
            if time.monotonic() > until:
                raise AssertionError(f"The {kind} benchmark never started its first game: {status('--status')}")
            time.sleep(1)
            status('--status')
        return status('--status')

    play(seconds=180)
    statuses = json.loads(bench('--json', '--status', agent=None))['statuses']
    running = [(agent, test) for agent in statuses for test in statuses[agent] if statuses[agent][test]['state'] == 'running']
    if running != [('scenario', background)] or [now['id'] for now in statuses['scenario'][background]['playing']] != [background]:
        raise AssertionError(f'All-agent status did not single out the running test: {statuses}')
    stopped = json.loads(bench('--tier', background, '--stop'))
    if stopped['state'] != 'stopped' or stopped.get('message'):
        raise AssertionError(f'Stop did not end the background benchmark cleanly: {stopped}')

    # Live, in a window at normal speed; the comparison game is there already. A computer without a screen, and the
    # Mac of the scenarios, where nothing should pop up, play it unseen.
    unseen = sys.platform == 'darwin' or os.name != 'nt' and not os.environ.get('DISPLAY')
    status = play('--live', seconds=90, env=dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy') if unseen else None)
    if not status['window']:
        raise AssertionError(f'The live benchmark has no window: {status}')
    stopped = json.loads(bench('--tier', background, '--live', '--stop'))
    if stopped['state'] != 'stopped' or stopped['window'] or stopped.get('message'):
        raise AssertionError(f'Stop did not end the live benchmark cleanly: {stopped}')
    # Finish a real game quickly. A broken optional critique must not cost the initial deploy.
    # The final turn's report must stay out of the public result when the last building falls.
    player.write_text('''import json, sys
s = json.load(sys.stdin)
orders = [dict(op="deploy", unit=m["id"]) for m in s.get("mcvs", []) if m["can_deploy"]]
orders += [dict(op="demolish", builder=b["id"]) for b in s.get("builders", [])]
feedback = dict(category="orders", severity="minor", intent="Select a target",
                obstacle="private scenario marker", suggestion="Offer a target")
if "INTERFACE FEEDBACK" not in s.get("decision_context", {}).get("instructions", ""):
    feedback = None
print(json.dumps(dict(game_id=s.get("game_id"), turn_id=s.get("turn_id"), orders=orders,
                      feedback=[] if not s.get("builders") else feedback)))
''', encoding='utf-8')
    bench('--tier', background, '--name', '', '--again')
    private = json.loads(subprocess.check_output([str(launcher), 'feedback', '--config', str(config), '--json']))
    public = (config.parent / f'bench/scenario-{background}/result.json').read_text(encoding='utf-8')
    if (private['categories'] != {'orders': 1} or private['reports'][0]['outcome'] != 'lost'
            or private['reports'][0]['feedback'][0]['obstacle'] != 'private scenario marker'
            or 'private scenario marker' in public or 'feedback.jsonl' in public):
        raise AssertionError(f'Wrong private feedback or public result: {private}')
    digests = {cell['cell_id']: cell['control']['digest'] for cell in result['cells']}
    print(f'Dune Bench works on {result["game"]["platform"]} in {time.monotonic() - started:.0f} s: {digests}')


if __name__ == '__main__':
    folder = Path(tempfile.mkdtemp(prefix='dune bench '))  # With a space, as in "Program Files".
    check(sys.argv[1], folder)
    shutil.rmtree(folder, ignore_errors=True)
