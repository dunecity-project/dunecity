#!/usr/bin/env python3
"""Run a real headless game using the production build's objects and assets."""
import argparse
import atexit
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from native_probe import ROOT, build_probe, profile_env
from probe_profile import discard_profile_assets, headless_mod_reader, shared_headless_mods
from source_provenance import source_fingerprint

HOUSES = ('harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar', 'mercenary',
          'neutral', 'rebels', 'custom', 'wildspade', 'kleshmersh', 'tharpique')


def lock_exclusive(handle):
    fcntl.flock(handle, fcntl.LOCK_EX)


def binary_hash(path):
    digest = hashlib.sha256()
    with path.open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def viewport(text):
    size = re.fullmatch(r'(\d+)x(\d+)', text)
    if not size:
        raise argparse.ArgumentTypeError('viewport must be WIDTHxHEIGHT')
    return int(size[1]), int(size[2])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-int')
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--repeatable', action='store_true')
    parser.add_argument('--headless-assets', action='store_true')
    parser.add_argument('--build-only', action='store_true')
    parser.add_argument('--prebuilt-probe', type=Path)
    parser.add_argument('--agent-seat', choices=('builder', 'none', 'scripted-rusher'))
    parser.add_argument('--mod', default='vanilla')
    parser.add_argument('--house', choices=HOUSES, default='harkonnen')
    parser.add_argument('--level', type=int, default=4)
    parser.add_argument('--seed', type=int, default=42)
    parser.add_argument('--minutes', type=int, default=5)
    parser.add_argument('--partner-difficulty', choices=('easy', 'medium', 'hard', 'brutal'), default='hard')
    parser.add_argument('--enemy-difficulty', choices=('easiest', 'easy', 'normal', 'medium', 'hard', 'brutal'), default='easy')
    parser.add_argument('--enemy-ai', choices=('quantbot', 'ai-player', 'campaign', 'razor'), default='quantbot')
    parser.add_argument('--scenario', action='store_true')
    parser.add_argument('--custom-map', type=Path)
    parser.add_argument('--scenario-sides')
    parser.add_argument('--roster')
    parser.add_argument('--skirmish')
    parser.add_argument('--local-spectator', action='store_true')
    parser.add_argument('--dunecity-campaign', nargs='?', const='D', choices=('D', 'U', 'S'),
                        help='Play mission --level (1..9) as Atreides: D DuneCity (default), U Urban Terror, S City Sprawl')
    parser.add_argument('--razor-campaign', nargs='?', const='0', choices=tuple('01234'),
                        help='Play mission --level (1..9) as --house: 0 Razor Missions (default), 1 Missions 2, 2 Origins, '
                             '3 Dynasty, 4 Remix')
    parser.add_argument('--no-ai-telemetry', action='store_true')
    parser.add_argument('--path-workers', type=int, default=1)
    parser.add_argument('--wall-timeout', type=float, default=300)
    parser.add_argument('--game-options', type=Path)
    parser.add_argument('--concrete-required', action=argparse.BooleanOptionalAction, default=None)
    parser.add_argument('--rocket-turrets-need-power', action=argparse.BooleanOptionalAction, default=None)
    parser.add_argument('--viewport', type=viewport, default=(640, 480),
                        help='Window size; the agent seat spectator capture needs 960x640')
    args = parser.parse_args()
    build = args.build_dir.resolve()
    out = args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if args.repeatable:
        out = Path(tempfile.mkdtemp(prefix='run-', dir=out))
    binary = args.prebuilt_probe.resolve() if args.prebuilt_probe else build_probe(
        build, 'campaign-balance-probe.inc', 'runCampaignBalanceProbe')
    (out / 'balance-probe-path.txt').write_text(str(binary) + '\n')
    # Preserve the public bench's historical probe_binary(out) interface on macOS.
    bundle = out / 'balance-probe.app'
    if binary.suffix != '.exe' and '.app' in str(binary) and not bundle.exists():
        bundle.symlink_to(binary.parents[2], target_is_directory=True)
    fingerprint = source_fingerprint(ROOT, build, out)
    env = profile_env(out, args.mod, headless=args.headless_assets, size=args.viewport)
    env.update(BALANCE_MOD=args.mod, BALANCE_LEVEL=str(args.level), BALANCE_SEED=str(args.seed),
               BALANCE_MINUTES=str(args.minutes), BALANCE_PARTNER=args.partner_difficulty,
               BALANCE_ENEMY=args.enemy_difficulty, BALANCE_ENEMY_AI=args.enemy_ai,
               BALANCE_HOUSE=str(HOUSES.index(args.house)), BALANCE_ATTACK_PERCENT='25',
               DUNECITY_AI_TELEMETRY='0' if args.no_ai_telemetry else '1',
               DUNECITY_PATH_WORKERS=str(args.path_workers))
    env.pop('DUNECITY_SHARED_MODS', None)
    env.pop('BALANCE_ARMY_DEPLOYS_REGRESSION_OBSERVER', None)
    if args.scenario_sides:
        # Sides may name houses ("atreides:2:qBotBrutal"); the game reads house numbers.
        sides = [side.split(':', 1) for side in args.scenario_sides.split(',')]
        args.scenario_sides = ','.join(f'{HOUSES.index(house) if house in HOUSES else house}:{rest}'
                                       for house, rest in sides)
    for option in ('custom_map', 'scenario_sides', 'roster', 'skirmish', 'game_options', 'dunecity_campaign', 'razor_campaign'):
        value = getattr(args, option)
        if value is not None:
            env['BALANCE_' + option.upper()] = str(value.resolve() if isinstance(value, Path) else value)
    for option in ('scenario', 'local_spectator'):
        if getattr(args, option):
            env['BALANCE_' + option.upper()] = '1'
    for option in ('concrete_required', 'rocket_turrets_need_power'):
        if getattr(args, option) is not None:
            env['BALANCE_' + option.upper()] = str(int(getattr(args, option)))
    descriptors = []
    if args.headless_assets and args.mod in ('vanilla', 'dunecity') and not (args.custom_map or args.game_options):
        if env.get('DUNECITY_HEADLESS_MOD_CACHE'):
            reader = headless_mod_reader(Path(env['DUNECITY_HEADLESS_MOD_CACHE']))
            atexit.register(reader.close)
            descriptors.append(reader.fileno())
        mods = shared_headless_mods(binary, build, env, fingerprint, lock_exclusive,
                                   cache_root=env.get('DUNECITY_HEADLESS_MOD_CACHE'), pass_fds=tuple(descriptors))
        if mods is None:
            raise RuntimeError('Could not prepare shared headless game assets')
        env['DUNECITY_SHARED_MODS'] = str(mods)
    if args.build_only:
        print(binary)
        return
    if args.agent_seat:
        env['AGENT_SEAT_PRESET'] = args.agent_seat
        for key in ('AGENT_SEAT_READ_FD', 'AGENT_SEAT_WRITE_FD', 'AGENT_SEAT_LOG_FD', 'AGENT_SEAT_VIDEO_FD'):
            if key in env:
                descriptors.append(int(env[key]))
    with (out / 'run.log').open('w') as log:
        result = subprocess.run([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT,
                                timeout=args.wall_timeout or None, pass_fds=tuple(descriptors))
    if result.returncode:
        raise RuntimeError(f'Game exited {result.returncode}; see {out / "run.log"}')
    text = (out / 'run.log').read_text(errors='replace')
    results = [line for line in text.splitlines() if 'CAMPAIGN_BALANCE_RESULT:' in line]
    if len(results) != 1:
        raise RuntimeError(f'Missing completed game result; see {out / "run.log"}')
    attacks, final, metadata = [], [], None
    events = next((out / 'profile').rglob('events.jsonl'), None)
    if events:
        for line in events.open():
            row = json.loads(line)
            if row['event'] == 'ground_hunt':
                attacks.append(row)
            elif row['event'] == 'game_summary':
                final.append(row)
            elif row['event'] == 'session_start':
                metadata = row['data']
    summary = dict(result=results[0], sourceCommit=subprocess.check_output(
        ['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
        workingTreeModified=bool(subprocess.check_output(['git', 'status', '--porcelain'], cwd=ROOT)),
        sourceFingerprint=fingerprint, sourceFingerprintError='',
        probeBinaryHash=binary_hash(binary),
        metadata=metadata, attacks=attacks, final=final)
    (out / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    discard_profile_assets(out / 'profile')
    print(results[0])
    print('Output:', out)


if __name__ == '__main__':
    main()
