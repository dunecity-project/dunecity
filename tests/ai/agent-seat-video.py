#!/usr/bin/env python3
"""Render a recorded agent-seat skirmish as MP4, verifying every native checkpoint.

Uses captured orders, not new model calls. Requires a seat probe built with the
optional AGENT_SEAT_VIDEO recorder, ffmpeg, and the original game's build/data.
The native renderer runs off screen; it never opens or controls a user's game.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

from agent_seat import Game


def render_recorded_game(source, results, build_dir, probe, *, speed=8):
    source, results = Path(source), Path(results)
    score = json.loads((source / 'score.json').read_text())
    native_setup = json.loads((source / 'game/setup.json').read_text())
    run = score['run']
    if not run['map'].startswith('size='):
        raise ValueError('This renderer takes a recorded generated skirmish, not a campaign or custom map')
    results.mkdir(parents=True, exist_ok=False)
    fifo = results / 'frames.rgba'
    os.mkfifo(fifo)
    output = results / 'game.mp4'
    command = ['ffmpeg', '-hide_banner', '-nostdin', '-loglevel', 'warning', '-f', 'rawvideo',
               '-pixel_format', 'rgba', '-video_size', '960x640', '-framerate', '125/32',
               '-i', str(fifo), '-vf', f'setpts=PTS/{speed},fps=30,tpad=stop_mode=clone:stop_duration=2',
               '-an', '-c:v', 'libx264', '-threads', '2', '-preset', 'veryfast', '-crf', '20',
               '-pix_fmt', 'yuv420p', '-movflags', '+faststart',
               '-metadata', f'title={run.get("reported_model", run["model"])}: {run["opponent"]} — {score["outcome"]} ({speed}x)',
               str(output)]
    proof = dict(source=str(source), original_game_id=score['game_id'],
                 original_outcome=score['outcome'], original_digest=score['digest'],
                 original_seconds=score['seconds'], model_calls=0, speed=speed,
                 native_checkpoints=0, order_batches=0, encoder_command=command,
                 build_sha=run.get('build_sha'), probe_sha256=hashlib.sha256(Path(probe).read_bytes()).hexdigest())
    old_video = os.environ.get('AGENT_SEAT_VIDEO')
    os.environ['AGENT_SEAT_VIDEO'] = str(fifo)
    with (results / 'encoder.log').open('w') as log:
        encoder = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        try:
            with Game(build_dir, results / 'native', preset=run['preset'], seed=run['seed'],
                      minutes=run['minutes'], mod=run['mod'], level=run['level'], fog=run['fog'],
                      extra_args=['--prebuilt-probe', str(Path(probe).resolve()), '--viewport', '960x640',
                                  '--scenario', '--scenario-sides', native_setup['scenario_sides'],
                                  '--skirmish', native_setup['skirmish'], '--house', native_setup['house'],
                                  '--partner-difficulty', native_setup['partner_difficulty'],
                                  '--enemy-difficulty', native_setup['enemy_difficulty']]) as game:
                receipt = None
                for line in (source / 'turns.jsonl').open():
                    row = json.loads(line)
                    kind, expected = row['kind'], row['data']
                    if kind == 'orders':
                        receipt = game.send_orders(expected['orders'])
                        proof['order_batches'] += 1
                    elif kind == 'results':
                        if receipt['results'] != expected['results']:
                            raise RuntimeError(f'Order receipts differ at turn {row["turn_id"]}')
                    elif kind in ('state', 'observed', 'end'):
                        if kind == 'end':
                            state = game.end_game()
                        elif row['turn_id'] > game.turn_id:
                            cycles = expected['cycle'] - game.state['cycle']
                            state = game.advance(max(1, (cycles * 16 + 999) // 1000))
                        else:
                            state = game.get_state()
                        for key in ('cycle', 'digest', 'outcome', 'turn_id'):
                            if state[key] != expected[key]:
                                raise RuntimeError(f'Native {key} differs at turn {row["turn_id"]}: '
                                                   f'{state[key]} != {expected[key]}')
                        proof['native_checkpoints'] += 1
                proof.update(outcome=state['outcome'], digest=state['digest'], seconds=state['seconds'])
            code = encoder.wait(timeout=60)
            if code:
                raise RuntimeError(f'Encoder exited {code}; see {results / "encoder.log"}')
            proof.update(status='passed', video=str(output), video_sha256=hashlib.sha256(output.read_bytes()).hexdigest())
        except BaseException as error:
            proof.update(status='failed', error=str(error))
            raise
        finally:
            if encoder.poll() is None:
                encoder.terminate()
                try:
                    encoder.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    encoder.kill()
                    encoder.wait()
            fifo.unlink()
            if old_video is None:
                os.environ.pop('AGENT_SEAT_VIDEO', None)
            else:
                os.environ['AGENT_SEAT_VIDEO'] = old_video
            (results / 'replay-proof.json').write_text(json.dumps(proof, indent=2) + '\n')
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path, help='Recorded game with score.json and turns.jsonl')
    parser.add_argument('--results', type=Path, required=True, help='New output directory')
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--prebuilt-probe', type=Path, required=True)
    parser.add_argument('--speed', type=int, choices=range(1, 33), default=8)
    args = parser.parse_args()
    print(render_recorded_game(args.game, args.results, args.build_dir, args.prebuilt_probe, speed=args.speed))


if __name__ == '__main__':
    main()
