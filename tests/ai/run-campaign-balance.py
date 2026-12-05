#!/usr/bin/env python3
"""Run real campaign AI with a fixed seed, isolated profile and no human commands by default.

Uses the existing Ninja build (macOS: clang; Windows: MSVC objects, with the probe's
main compiled by clang-cl). Access-control relaxation is restricted to
this diagnostic executable; no test hooks are compiled into the shipped game.
--attack-percent sets the legacy Easy fraction (zero disables dispatch); campaign
Easy/Medium use the half-army policy plus per-house wave caps. Results
and structured AI decision logs remain in --output-dir; when the run ends
(passed or failed) the profile's regenerated bulk (bundled mods, captured
workshop revisions) is deleted unless --keep-profile-assets. This is a simulation
comparison, not a substitute for the browser playtest or human playtesting.

--campaign-mode full/single selects the native Full campaign or Single mission setup
for authored --scenario missions; their own win/lose conditions and quotas remain active.
The default player house has an idle human plus QuantBot support. --campaign-ai-only
removes only that human seat; --enemy-ai and --enemy-difficulty still select its enemies.

--civ-wars uses the real Civilization Wars generator and spectator initialization;
--partner-difficulty/--enemy-difficulty select its left/right QuantBots. Its strategy
defaults off; explicit --civ-strategy off/on also supplies ordinary-game digest controls.

--civ-air-probe lab/yard injects one real early enemy aircraft into a canonical start,
bounded by two covering starter rocket turrets. A registered enemy HumanPlayer
issues its attack via normal shared-house authority; the defended bot is unmodified.
tests/ai/civ-wars-gates.py schedules repeat/off-on air and ordinary digest controls.
"""
import argparse
import atexit
import ctypes
import gzip
import configparser
from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
WINDOWS = sys.platform == 'win32'
MACOS = sys.platform == 'darwin'
if not WINDOWS:
    import fcntl

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/performance'))
from probe_profile import copy_revisions, discard_profile_assets, headless_mod_reader, native_performance_lease, prune_runs, remove_tree, restore_fixture_revisions, shared_headless_mods  # noqa: E402


def run_strategy_processes(command, runs, workers, timeout, *, pass_fds=()):
    """Independent native processes; every run owns its profile, cwd and log.

    The canonical CTest reserves three scheduler slots. Failed or timed-out
    children stop and reap their siblings before the exception reaches CTest.
    """
    import concurrent.futures
    import threading
    lock = threading.Lock()
    active = set()
    stopping = False

    def run(case):
        case['cwd'].mkdir(parents=True, exist_ok=True)
        with case['log'].open('w') as log:
            with lock:
                if stopping:
                    raise RuntimeError('Strategy batch cancelled after another seed failed')
                process = subprocess.Popen(command, cwd=case['cwd'], env=case['env'],
                                           stdout=log, stderr=subprocess.STDOUT, pass_fds=pass_fds)
                active.add(process)
            try:
                try:
                    code = process.wait(timeout=timeout)
                except BaseException:
                    process.kill()
                    process.wait()
                    raise
                if code:
                    raise subprocess.CalledProcessError(code, command)
            finally:
                with lock:
                    active.discard(process)

    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        futures = []
        try:
            for case in runs:
                futures.append(pool.submit(run, case))
            for future in concurrent.futures.as_completed(futures):
                future.result()
        except BaseException:
            with lock:
                stopping = True
                siblings = list(active)
            for process in siblings:
                try:
                    process.terminate()
                except ProcessLookupError:
                    pass
            for process in siblings:
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            for future in futures:
                future.cancel()
            raise


def run_controls_process(command, cwd, env, log_path, timeout, *, pass_fds=()):
    """Bound the native input fixture well inside CTest's 600-second deadline.

    A timed-out child is sampled before killing only its private process group.
    Keep the original nonzero exit/TimeoutExpired and all logs; never retry.
    """
    from collections import deque
    import signal

    timeout = min(timeout, 120)
    diagnostic_path = log_path.with_name(log_path.stem + '-timeout.log')
    sample_path = log_path.with_name(log_path.stem + '-sample.txt')

    def report(message):
        print(f'mouse_controls_probe: {message}; log retained at {log_path}', file=sys.stderr)
        try:
            with log_path.open(errors='replace') as saved:
                print('Last probe log lines:\n' + ''.join(deque(saved, maxlen=40)), file=sys.stderr)
        except OSError as error:
            print(f'Unable to read probe log: {error}', file=sys.stderr)

    with log_path.open('w') as log:
        options = (dict(creationflags=subprocess.CREATE_NEW_PROCESS_GROUP) if WINDOWS
                   else dict(start_new_session=True))
        process = subprocess.Popen(command, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                                   stdout=log, stderr=subprocess.STDOUT, pass_fds=pass_fds, **options)
        try:
            code = process.wait(timeout=timeout)
        except BaseException as error:
            try:
                if isinstance(error, subprocess.TimeoutExpired):
                    with diagnostic_path.open('w') as diagnostic:
                        diagnostic.write(f'mouse_controls_probe exceeded {timeout:g}s child wall deadline\n'
                                         f'pid={process.pid}\ncwd={cwd}\ncommand={command!r}\n'
                                         f'probe_log={log_path}\n')
                        sampler = shutil.which('sample') if sys.platform == 'darwin' else None
                        debugger = shutil.which('gdb') if sys.platform.startswith('linux') else None
                        if sampler:
                            capture = [sampler, str(process.pid), '1', '1', '-file', str(sample_path)]
                        elif debugger:
                            capture = [debugger, '--batch', '-ex', 'set pagination off',
                                       '-ex', 'thread apply all bt', '-p', str(process.pid)]
                        else:
                            capture = None
                        if capture:
                            diagnostic.write(f'Stack capture (5s maximum): {capture!r}\n')
                            diagnostic.flush()
                            try:
                                result = subprocess.run(capture, stdout=diagnostic, stderr=subprocess.STDOUT,
                                                        check=False, timeout=5)
                                diagnostic.write(f'Stack capture exit code: {result.returncode}\n')
                            except (OSError, subprocess.TimeoutExpired) as capture_error:
                                diagnostic.write(f'Stack capture failed: {capture_error}\n')
                        else:
                            diagnostic.write('No supported stack sampler found (macOS sample / Linux gdb).\n')
                    report(f'deadline exceeded ({timeout:g}s); diagnostics at {diagnostic_path}; '
                           f'native sample, if captured, at {sample_path}')
            except OSError as diagnostic_error:
                report(f'unable to save timeout diagnostics: {diagnostic_error}')
            finally:
                # start_new_session gives this child a private POSIX group. Do
                # not signal the runner, CTest, or unrelated game sessions.
                if WINDOWS:
                    try:
                        subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'],
                                       stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
                                       check=False, timeout=5)
                    except (OSError, subprocess.TimeoutExpired) as cleanup_error:
                        print(f'Probe tree cleanup failed: {cleanup_error}', file=sys.stderr)
                    if process.poll() is None:
                        process.kill()
                else:
                    try:
                        os.killpg(process.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    print(f'Probe pid {process.pid} did not reap within 5s after kill', file=sys.stderr)
            raise
        if code:
            report(f'exited with status {code}')
            raise subprocess.CalledProcessError(code, command)
        return code


def windows_argv(command):
    """Split a Windows command line exactly as the MSVC runtime does."""
    from ctypes import wintypes
    split = ctypes.WinDLL('shell32').CommandLineToArgvW
    split.restype = ctypes.POINTER(wintypes.LPWSTR)
    split.argtypes = (wintypes.LPCWSTR, ctypes.POINTER(ctypes.c_int))
    count = ctypes.c_int()
    argv = split(command, ctypes.byref(count))
    try:
        return [argv[i] for i in range(count.value)]
    finally:
        ctypes.WinDLL('kernel32').LocalFree(argv)


def windows_probe_commands(build):
    """main.cpp's compile command, retargeted to clang-cl (MSVC has no -fno-access-control;
    clang-cl objects are ABI-compatible with the MSVC ones), the game's link command and its
    output directory. Placeholders as for macOS; @STAGING@ takes the link's side outputs."""
    database = json.loads(subprocess.check_output(['ninja', '-C', str(build), '-t', 'compdb', '-x'], text=True))
    def output(entry):
        return entry.get('output', '').replace('\\', '/')
    main_object = '/dunecity.dir/main.cpp.obj'   # src/CMakeFiles/dunecity.dir/main.cpp.obj
    compile_entry = next(e for e in database if ('/' + output(e)).endswith(main_object))
    link_entry = next(e for e in database if output(e).endswith('/dunecity.exe') and 'vs_link_exe' in e['command'])
    compile_command = windows_argv(compile_entry['command'])
    if Path(compile_command[0]).name.lower().startswith(('sccache', 'ccache')):
        compile_command = compile_command[1:]
    clang = os.environ.get('DUNECITY_CLANG_CL') or shutil.which('clang-cl')
    if not clang:
        # Visual Studio's "C++ Clang tools": VC/Tools/Llvm beside VC/Tools/MSVC/<version>/bin/Hostx64/x64/cl.exe.
        clang = str(Path(compile_command[0]).parents[5] / 'Llvm/x64/bin/clang-cl.exe')
    if not Path(clang).is_file():
        raise RuntimeError('clang-cl not found; install the Visual Studio C++ Clang tools or set DUNECITY_CLANG_CL.')
    command = [clang]
    for arg in compile_command[1:]:
        if arg == '/showIncludes' or arg.startswith('/Fd'):
            continue
        command.append('/Fo@OBJECT@' if arg.startswith('/Fo') else arg)
    command[command.index(next(a for a in command if a in ('-c', '/c'))) + 1] = '@SOURCE@'
    command += ['-Xclang', '-fno-access-control']
    # cmd.exe /C "cd . && cmake -E vs_link_exe ... -- link.exe ... && <post-build steps>": only the link.
    text = link_entry['command']
    if '/C "' in text:
        text = text[text.index('/C "') + 4:text.rindex('"')]
    segment = next(s for s in text.split(' && ') if 'vs_link_exe' in s or 'link.exe' in s.lower())
    link = []
    for arg in windows_argv(segment):
        lower = arg.lower()
        if arg.startswith('--intdir='):
            arg = '--intdir=@STAGING@'
        elif lower.startswith('/out:'):
            arg = '/out:@BINARY@'
        elif lower.startswith('/implib:'):
            arg = '/implib:@STAGING@\\balance-probe.lib'
        elif lower.startswith('/pdb:'):
            arg = '/pdb:@STAGING@\\balance-probe.pdb'
        elif arg.replace('\\', '/').endswith(main_object):
            arg = '@OBJECT@'
        link.append(arg)
    if '@OBJECT@' not in link or '/out:@BINARY@' not in link:
        raise RuntimeError('Unexpected Windows link command for dunecity.exe.')
    return command, link, (build / output(link_entry)).parent


def lock_exclusive(handle):
    if WINDOWS:
        import msvcrt
        while True:
            try:
                msvcrt.locking(handle.fileno(), msvcrt.LK_LOCK, 1)
                return
            except OSError:
                continue   # LK_LOCK gives up after ten seconds; keep waiting
    fcntl.flock(handle, fcntl.LOCK_EX)


house_names = ('harkonnen','atreides','ordos','fremen','sardaukar','mercenary','neutral','rebels','custom','wildspade','kleshmersh','tharpique')
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--build-dir', type=Path, default=root / 'build')
parser.add_argument('--quantbot-object', type=Path, nargs='+',
                    help='Diagnostic-only policy comparison: link preserved QuantBot object(s) in place of '
                         'QuantBot.cpp and its subsystem files')
parser.add_argument('--output-dir', type=Path, required=True)
parser.add_argument('--repeatable', action='store_true', help='Keep each CTest run in a fresh subdirectory')
parser.add_argument('--keep-runs', type=int, default=3,
                    help='With --repeatable: how many earlier run-* directories to keep (oldest removed first)')
parser.add_argument('--keep-profile-assets', action='store_true',
                    help="Keep the profile's bundled mods and workshop revisions after a successful run")
parser.add_argument('--vanilla-quantbot-config', type=Path,
                    help='Seed vanilla profile QuantBot rules before native startup and immutable save capture')
parser.add_argument('--custom-map', type=Path, help='Run all occupied slots of a custom map instead of the campaign')
parser.add_argument('--free-for-all', action='store_true', help='Give each custom-map house its own team')
parser.add_argument('--capture-mib', type=int, default=1024, help='Diagnostic capture allowance; shipped default is unchanged')
parser.add_argument('--wall-timeout', type=int, default=1800, help='Maximum wall seconds for the simulation')
parser.add_argument('--level', type=int, choices=range(1,10), default=4)
parser.add_argument('--agent-seat', choices=('builder', 'none', 'scripted-rusher'),
                    help='Private external-agent seat; scripted-rusher is research-only, never canonical builder/none evidence')
parser.add_argument('--mod', default='vanilla', help='Installed mod folder (validated by the real ModManager)')
parser.add_argument('--house', choices=house_names, default='harkonnen')
parser.add_argument('--roster', help='Explicit custom-map house:team slots in lobby order, comma-separated')
parser.add_argument('--local-spectator', action='store_true',
                    help='Run an all-AI map or generated Civilization Wars match through the real detached spectator setup')
parser.add_argument('--harvester-limit', type=int, choices=range(-1,101), default=-1)
parser.add_argument('--rocket-turrets-need-power', action=argparse.BooleanOptionalAction, default=None)
parser.add_argument('--concrete-required', action=argparse.BooleanOptionalAction, default=None)
parser.add_argument('--require-win', action='store_true', help='Fail a full-match run on defeat or time limit')
parser.add_argument('--expect-digest', help='Require this exact final PROBE_DIGEST (cross-platform regression pin)')
parser.add_argument('--game-options', type=Path,
                    help='Apply this INI file\'s [Game Options] section (a player\'s Dune City.ini format) last')
parser.add_argument('--elimination-match', action='store_true',
                    help='Play until one team is left (also as a local spectator) and log per-minute house samples')
parser.add_argument('--army-deploys-regression-observer', action='store_true',
                    help='Only for the mandatory army-deploys regression: retain historical non-pure role '
                         'evaluation; never use this mode for A/B or digest comparisons')
parser.add_argument('--ffa-screenshot', type=Path,
                    help='With --elimination-match or --match-sides: save a rendered PNG of --house\'s army (centred '
                         'between its assembly point and its forward bundle) at the first sample, at --viewport')
parser.add_argument('--ffa-screenshot-minute', type=int, help='--ffa-screenshot: at the first sample from this game minute')
parser.add_argument('--scenario-screenshot', type=Path,
                    help='--scenario: save the rendered game screen, centred on --house\'s Construction Yard, '
                         'at --scenario-screenshot-minute (default 1), at --viewport (default 1440x900)')
parser.add_argument('--scenario-screenshot-minute', type=int, help='--scenario-screenshot: the game minute')
parser.add_argument('--scenario-watch-object', type=int,
                    help='--scenario: log each change of this object\'s active/alive/visible state')
parser.add_argument('--scenario-screenshot-focus', choices=house_names,
                    help='--scenario-screenshot: centre on this house\'s first living unit and log all its units')
parser.add_argument('--load-save', type=Path, help='Continue this savegame instead of starting a new match')
parser.add_argument('--save-profile', type=Path,
                    help='With --load-save: a player profile whose workshop/ holds the revisions the save pins')
parser.add_argument('--partner-difficulty', choices=('easy','medium','hard','brutal'), default='easy')
parser.add_argument('--enemy-ai', choices=('quantbot','ai-player','campaign'), default='quantbot',
                    help='Enemy controller family; AI Player has Easy/Medium/Hard; campaign = CampaignAIPlayer '
                         '(the campaign menu\'s "scenario settings" enemy, any --enemy-difficulty)')
parser.add_argument('--enemy-difficulty', choices=('easiest','easy','medium','hard','brutal'), default='easy')
parser.add_argument('--civ-wars', type=int, choices=range(1, 4), metavar='TEAMSIZE',
                    help='Real generated Civilization Wars 1v1/2v2/3v3; needs --mod CivWars --local-spectator')
parser.add_argument('--civ-size', type=int, choices=range(4), default=0, metavar='INDEX',
                    help='Civilization Wars map-size index, 0–3 (default 0)')
parser.add_argument('--civ-worms', type=int, choices=range(11), default=1, metavar='COUNT',
                    help='Civilization Wars worms per lane, 0–10 (default 1)')
parser.add_argument('--civ-spice', type=int, choices=range(5), default=2, metavar='INDEX',
                    help='Civilization Wars spice index, 0–4 (default 2)')
parser.add_argument('--civ-strategy', choices=('off', 'on', 'left', 'right'),
                    help='Civ Wars strategy (default off for --civ-wars); off/on is a hashed global switch '
                         'before game init, also on ordinary games; left/right is a test-only unhashed team override')
parser.add_argument('--civ-air-probe', choices=('lab', 'yard'),
                    help='Canonical Civ Wars: single ornithopter, real human attack authority, 30-second core strike')
parser.add_argument('--civ-air-team', type=int, choices=(1, 2), default=1,
                    help='--civ-air-probe: defended generated team (default 1); the attacker must be Hard/Brutal')
parser.add_argument('--civ-ordinary-gate', choices=('no-research', 'research'),
                    help='Observe an ordinary DuneCity scenario init for civ-wars-gates.py (requires off/on)')
parser.add_argument('--shared-spending-probe', action='store_true')
parser.add_argument('--controls-probe', action='store_true')
parser.add_argument('--achievements-probe', action='store_true',
                    help='Verify local achievement event hooks, family isolation, profile checkpoints and simulation neutrality')
parser.add_argument('--stats-ui-probe', action='store_true',
                    help='Exercise the Stats window, observer house browsing and the sidebar layout')
parser.add_argument('--viewport', default=None, metavar='WIDTHxHEIGHT',
                    help='Render the UI probe at this window size (default 640x480)')
parser.add_argument('--real-video', action='store_true',
                    help='Open a real window with the platform renderer instead of the dummy video driver '
                         '(game-perf.py --rendered: the interactive main loop at --viewport, default 1440x900)')
parser.add_argument('--sourceforge-probe', action='store_true')
parser.add_argument('--preplace-probe', action='store_true',
                    help='Construction Yard pre-placement queue: reservations, chain, fallback, cancel, save/load, 9854 load')
parser.add_argument('--sidebar-grid-probe', action='store_true',
                    help='Sidebar build grid: yard, factory and Starport lists rendered at --viewport (PNG screenshots)')
parser.add_argument('--harvester-safety-probe', action='store_true')
parser.add_argument('--human-harvester-stop-probe', action='store_true')
parser.add_argument('--city-placement-probe', action='store_true')
parser.add_argument('--opening-economy-probe', action='store_true')
parser.add_argument('--starport-probe', action='store_true', help='Exercise reserved cash with above-normal Starport prices')
parser.add_argument('--helper-economy-probe', action='store_true', help='Verify advanced campaign helper worker investment and paid imports')
parser.add_argument('--city-campaign-probe', action='store_true', help='Verify campaign city limits, permissions, depletion and save/load')
parser.add_argument('--no-population-victory-probe', action='store_true',
                    help='Verify a WinFlags=19/23 campaign mission is not won by city population')
parser.add_argument('--spice-income-probe', action='store_true',
                    help='Verify the per-house spice delivery income factor against real refinery unloading')
parser.add_argument('--credit-storage-probe', action='store_true',
                    help='Verify the shared spice/tax storage limit, exempt starting cash and refunds')
parser.add_argument('--silo-recovery-probe', action='store_true',
                    help='Verify the shared-house AI builds a Silo at 80%% storage until it is below 60%%')
parser.add_argument('--stats-probe', action='store_true', help='Verify campaign results with a shared human/AI house')
parser.add_argument('--growth-installment-probe', action='store_true',
                    help='Verify that a demanded Stadium/Airport and a planned reactor enter production '
                         'on a start budget and are charged in installments from arriving income')
parser.add_argument('--civic-priority-probe', action='store_true',
                    help='Isolate required civic priority against active optional investment rules')
parser.add_argument('--nuclear-probe', action='store_true')
parser.add_argument('--reactor-safety-probe', action='store_true')
parser.add_argument('--held-site-threat-probe', action='store_true',
                    help='Verify that a finished building held a minute with no safe site goes to the '
                         'least threatened legal site instead of blocking its yard')
parser.add_argument('--stuck-build-probe', action='store_true',
                    help='AiCancelStuckBuild: a finished building with no legal site is held for good with the '
                         'switch off, cancelled and refunded after its timeout with it on (the yard goes on)')
parser.add_argument('--human-stuck-build-probe', action='store_true',
                    help='Stuck builds for people: a human-only house\'s finished building is cancelled and refunded '
                         'only after three times the AI timeout; ones placed in time never are; AI yards untouched')
parser.add_argument('--parallel-yards-probe', action='store_true',
                    help='AiParallelYards: the yard target follows net income and build backlog with the switch '
                         'on (MCVs deployed at home, none beyond the target); off, the same city buys none')
parser.add_argument('--rock-expansion-probe', action='store_true',
                    help='AiRockExpansion: a city with zone demand and no zone site (or five minutes without a '
                         'new zone) sends an escorted MCV to free rock and zones the colony; off or without '
                         'demand, nothing moves')
parser.add_argument('--plan-building-probe', action='store_true',
                    help='AiPlanBuilding: the AI plans its building on the site it chose (off: an ordinary order), '
                         'zones and roads keep off the plot, a load adopts the plan and the yard builds it')
parser.add_argument('--plan-services-probe', action='store_true',
                    help='AiPlanBuilding: a planned police station or turret counts as standing for every yard '
                         '(one station per district) and gives the same coverage answers as an ordered one')
parser.add_argument('--enemy-border-site-probe', action='store_true',
                    help='Verify that QuantBot may build right up to enemy buildings (protocol 141): an '
                         'enemy building on the border costs nothing, light fire is a fallback site')
parser.add_argument('--enemy-proximity-probe', action='store_true',
                    help='Verify EnemyProximitySoftPenalty: ON a zone may touch an enemy building inside enemy '
                         'turrets that cannot fire on buildings, at a small penalty; OFF refuses that site')
parser.add_argument('--degradation-probe', action='store_true',
                    help='Verify Dynasty-aligned power damage, foundation decay and their save state')
parser.add_argument('--radar-probe', action='store_true')
parser.add_argument('--army-probe', action='store_true')
parser.add_argument('--path-workers', type=int, default=0,
                    help='Pin the pathfinding worker count (0 leaves the engine default). '
                         'Used to show that a probe reaches the same result under one and '
                         'four workers.')
parser.add_argument('--recovery-probe', action='store_true',
                    help='Verify Custom Hard/Brutal army recovery, wave cohesion, the outnumbered '
                         'dispatch gate, enemy-facing batteries and the special-unit allocator')
parser.add_argument('--battery-clearance-probe', action='store_true',
                    help='Verify crowded-city rocket batteries replace eligible R/I/C lots through real production')
parser.add_argument('--air-defense-probe', action='store_true')
parser.add_argument('--anti-rush-probe', action='store_true',
                    help='Assert Medium+ opening switch activation, paid completions and inert boundaries')
parser.add_argument('--rush-wave-defence-probe', metavar='MODE:DIFFICULTY',
                    help='Measure first-wave native mirrors and assert visible-defence gating')
parser.add_argument('--fog-honest-probe', metavar='MODE',
                    help='Observe native team vision and QuantBot army sighting consumers')
parser.add_argument('--team-knowledge-probe', action='store_true',
                    help='Assert native team-ledger visibility, memory expiry and sharing/isolation')
parser.add_argument('--quantbot-mission-knowledge-probe', choices=('assert', 'scope', 'starting'),
                    help='Assert native accepted mission/queued origins, lawful targeting/recon and save/scope isolation')
parser.add_argument('--harvester-knowledge-probe', action='store_true',
                    help='Assert knowledge-bound harvester and airlift raid choices through native dispatch')
parser.add_argument('--air-knowledge-probe', action='store_true',
                    help='Assert knowledge-bound air coverage and choices through native dispatch')
parser.add_argument('--palace-placement-knowledge-probe', action='store_true',
                    help='Assert origin-aware Palace goals and knowledge-only colony placement planning')
parser.add_argument('--damage-knowledge-probe', action='store_true',
                    help='Assert contact-bound damage and defence through native dispatch')
parser.add_argument('--build-knowledge-probe', action='store_true',
                    help='Assert knowledge-only counter production, placement and park sources')
parser.add_argument('--city-knowledge-probe', action='store_true',
                    help='Assert knowledge-bound captures, bloom decisions and Palace worm orders')
parser.add_argument('--support-knowledge-probe', action='store_true',
                    help='Assert earned city fields, safe native worker control and unseen-threat equality')
parser.add_argument('--objective-knowledge-probe', action='store_true',
                    help='Assert observed offensive objectives, bounded recon and grouped no-enemy scouting')
parser.add_argument('--research-lab-ai-probe', action='store_true',
                    help='Verify tech-1 QuantBot lab legality, paid placement and Normal research '
                         'completion with hashed progression off/on, Builder and Defend controls')
parser.add_argument('--police-placement-probe', action='store_true')
parser.add_argument('--police-budget-probe', action='store_true')
parser.add_argument('--police-reinforcement-probe', action='store_true',
                    help='Verify police reinforcements follow the selected unit limit, not a police-local ceiling')
parser.add_argument('--city-growth-probe', action='store_true',
                    help='Verify continuous city growth while proactive defence/supplier goals are unmet')
parser.add_argument('--zone-power-probe', action='store_true',
                    help='Verify city zone vacancy, power restoration, status and legacy-rule compatibility')
parser.add_argument('--zone-power-continuation', choices=('saved','off','on'),
                    help='Observe every zone while continuing --load-save for --minutes additional minutes')
parser.add_argument('--zone-power-save', type=Path,
                    help='With --zone-power-continuation on: write a current-version opted-in save before continuing')
parser.add_argument('--no-spice-city-probe', action='store_true',
                    help='Verify a city map with no usable spice seeds demanded R/C/I out of its '
                         'starting grant instead of refinery/port/transport capital, across power '
                         'starvation, bankruptcy, parallel yards, depletion and save/load')
parser.add_argument('--mcv-deployment-probe', action='store_true',
                    help='Verify MCVs deploy on the rock the base already holds instead of driving around it')
parser.add_argument('--custom-attack-probe', action='store_true')
parser.add_argument('--whole-army-probe', action='store_true',
                    help='Verify the Custom Hard/Brutal whole-army dispatch and asset emergency defence')
parser.add_argument('--launcher-kiting-probe', action='store_true',
                    help='Verify hunting launchers escape a too-close enemy while keeping Hunt')
parser.add_argument('--formation-measure', action='store_true',
                    help='Measure attack-wave arrival spread and first-contact shots over the match')
parser.add_argument('--wave-formation',
                    help='QuantBot attack-wave formation for this run, by its INI name (default: the QuantBot Config.ini value)')
parser.add_argument('--wave-formation-probe', action='store_true',
                    help='Verify QuantBot attack waves launch and march as hunting formations in the configured shape')
parser.add_argument('--blob-wave-probe', action='store_true',
                    help='Verify QuantBot hunt parties (WaveFormation Blob) gather, march, release, reform and fall back')
parser.add_argument('--force-probe', action='store_true',
                    help='Verify the QuantBot force-concentration defaults: focus fire, converging on a fight, 60%% waves')
parser.add_argument('--city-lessons-probe', action='store_true',
                    help='Verify CityLauncherArmy and LowValuePalaces act when on, not when off, and reach their effect')
parser.add_argument('--wind-trap-probe', action='store_true',
                    help='Verify QuantBot retires Wind Traps for a reactor only when its base is low on building room')
parser.add_argument('--spice-bloom-probe', action='store_true',
                    help='Verify SpiceBloomHarvest: the cheapest idle ranged unit bursts an open bloom, a wasteful one is skipped')
parser.add_argument('--strategy-probe', action='store_true',
                    help='Verify QuantBot strategies: peers and reloads agree on the pick, mixes follow their priors '
                         '(needs --custom-map, a multi-house map, for the lockstep and save/load checks)')
parser.add_argument('--strategy-margin-seeds', default='11,22',
                    help='Strategy probe: further seeds whose mix-production section (3) is played too; each fixed '
                         'mix\'s lead-slot margin over the Learned game must be positive on the mean over --seed and these')
parser.add_argument('--strategy-trike-margin-seeds', default='',
                    help='Further predeclared TrikeSwarm calibration seeds; play its unchanged TankMass opponent '
                         'and Learned reference only, extending that mix mean without repeating unrelated games')
parser.add_argument('--strategy-workers', type=int, choices=range(1, 4), default=1,
                    help='Independent strategy seed processes (CTest uses 3 and reserves 3 cluster slots)')
parser.add_argument('--duel-map-size', type=int, choices=(64, 96, 128, 160, 192, 256),
                    help='Formation duel: a generated mirrored Random Skirmish 1v1 of this size, Fortress bases and '
                         '20,000-credit armies, two QuantBots (--enemy-difficulty) until one is eliminated')
parser.add_argument('--duel-map-seed', type=int, default=1, help='Formation duel: the Random Skirmish map seed')
parser.add_argument('--duel-sides', help='Formation duel: house:shape,house:shape (e.g. atreides:box,harkonnen:wedge)')
parser.add_argument('--match-sides',
                    help='Vanilla match on --custom-map or --skirmish-ffa-size (vanilla-match.py): house:label per map '
                         'slot in slot order, each house its own team; label = a duel label (none, none+BWFCQ, ...) for '
                         'a QuantBot of --enemy-difficulty, or ai for the AI Player of it')
parser.add_argument('--skirmish-ffa-size', type=int, choices=(64, 96, 128, 160, 192, 256),
                    help='Free-for-all on a generated multiplayer Random Skirmish map of this size (vanilla-match.py '
                         '--skirmish): one start per --match-sides house, each a Fortress with a 20,000-credit army and, '
                         'with --mod dunecity, a 40,000 city; Rock High, Spice Medium, not mirrored - the settings of '
                         "Stefan's 4P DuneCity free-for-all")
parser.add_argument('--skirmish-map-seed', type=int, default=1, help='--skirmish-ffa-size: the Random Skirmish map seed')
parser.add_argument('--prebuilt-probe', type=Path,
                    help='Run this balance-probe binary (from an earlier run of this tree) instead of building one')
parser.add_argument('--build-only', action='store_true',
                    help='Prepare the shared probe binary and eligible headless mods without playing a game')
parser.add_argument('--genome-phase-dir', type=Path,
                    help='Internal genome-match inputs: per-house resolved phase INIs and schedule.ini (probe only)')
parser.add_argument('--no-ai-telemetry', action='store_true',
                    help='Batch measurement: no AI decision log (DUNECITY_AI_TELEMETRY=0), so no events.jsonl, no '
                         'telemetry in summary.json and no telemetry-based wave-budget check. The simulation is the '
                         'same; formation-duel.py and headless-bench.py use it (docs/headless-performance.md). '
                         'Otherwise DUNECITY_AI_TELEMETRY=1 turns the log on: games default to [General] AI Decision '
                         'Log = false')
parser.add_argument('--headless-assets', action=argparse.BooleanOptionalAction,
                    default=os.environ.get('DUNECITY_HEADLESS_ASSETS') == '1',
                    help='Simulation-only graphics/audio assets; rendered and UI probes keep full assets')
parser.add_argument('--factory-recovery-probe', action='store_true')
parser.add_argument('--strategic-site-probe', action='store_true',
                    help='Continue the stalled-city fixture with its overdue Palace timer restored')
parser.add_argument('--pressure-probe', action='store_true', help='Verify campaign wave readiness, survivor independence and save state')
parser.add_argument('--defence-probe', action='store_true', help='Verify retaliation and base/harvester reinforcements')
parser.add_argument('--repair-probe', action='store_true', help='Verify experienced campaign bots replace missing repair yards')
parser.add_argument('--original-campaign-probe', action='store_true', help='Verify original Campaign AI rules and saved state')
parser.add_argument('--original-campaign-rules', choices=('on', 'off'),
                    help='Capture original or legacy rules for newly created Campaign AI controllers')
parser.add_argument('--repair-capacity-probe', action='store_true',
                    help='Verify demand-driven repair capacity, shared pending orders and saved pressure')
parser.add_argument('--infantry-lanes-probe', action='store_true',
                    help='Verify real infantry backlog, added Barracks/WOR and higher delivered output in ON/OFF controls')
parser.add_argument('--strict-squads-probe', action='store_true',
                    help='Assert zero ordinary singles, counted air exceptions, full-quote savings and squad throughput')
parser.add_argument('--garrison-military-cap-probe', action='store_true',
                    help='Assert garrisoned Troopers do not count toward the AI military value production limit')
parser.add_argument('--plane-spam-probe', action='store_true',
                    help='Assert PlaneSpam buys city airplanes up to ten in the air from excess money with a capped army')
parser.add_argument('--pacing-probe', action='store_true', help='Verify enemy worker caps and small-wave readiness')
parser.add_argument('--scenario', action='store_true',
                    help='AI scenario matrix game (tests/ai/scenario-matrix.py, scenario-match.inc): a campaign mission '
                         'to its own end, or with --scenario-sides a match on --custom-map/--skirmish until one team is left')
parser.add_argument('--campaign-mode', choices=('full', 'single'), default='full',
                    help='Authored campaign --scenario: Full campaign (default) or Single mission initialization')
parser.add_argument('--reworked', action='store_true',
                    help='Authored campaign --scenario: play the reworked RWRK_ map of the mission '
                         '(the campaign menu\'s Maps: Reworked; docs/reworked-campaign.md)')
parser.add_argument('--city-campaign', action='store_true',
                    help='Authored campaign --scenario: play DuneCity campaign mission --mission (DCITY_M??, '
                         'Atreides; the campaign menu\'s Maps: DuneCity; docs/city-campaign.md)')
parser.add_argument('--city-campaign-map', type=Path,
                    help='--city-campaign: play this generated variant of the mission map (scenario-matrix --city-strength)')
parser.add_argument('--campaign-ai-only', action='store_true',
                    help='Authored campaign scenario: sole QuantBot on the player house, selected enemy controllers, '
                         'no registered human; retain native mission victory including quotas')
parser.add_argument('--scenario-sides',
                    help='Scenario match: house:team:class per house (class as PlayerFactory names it, e.g. '
                         'atreides:2:qBotBrutal,harkonnen:1:AIPlayerHard); on --custom-map one per map slot')
parser.add_argument('--skirmish',
                    help='Scenario match on a generated Random Skirmish multiplayer map, one start per side: '
                         'key=value,... (size, base none|cy|outpost|small|medium|large|fortress, army, city, seed, '
                         'tech, rock, spice, credits, symmetric; scenario-match.inc)')
parser.add_argument('--scenario-style',
                    help='Scenario game, strategic-site probe, --load-save or --custom-map run: a play style '
                         '(tests/ai/play-styles/<style>.ini) every QuantBot plays by, '
                         'e.g. a candidate config switch (test-only: not saved or hashed)')
parser.add_argument('--helper-style', help='Authored campaign only: apply this style to player-side QuantBot support only')
parser.add_argument('--mission', type=int, choices=range(1, 23),
                    help='Campaign mission number instead of the --level\'s first (all real IDs 1–22)')
parser.add_argument('--seed', type=int, default=486409243)
parser.add_argument('--minutes', type=int, default=20,
                    help='Game minute the run ends at (absolute; a --load-save continues from its own minute)')
parser.add_argument('--minutes-after-load', action='store_true',
                    help='With --load-save, --minutes counts from the save\'s own game minute')
parser.add_argument('--attack-percent', type=int, choices=range(101), default=25)
args = parser.parse_args()
if args.helper_style and (not args.scenario or args.scenario_sides or args.skirmish or args.custom_map
                         or args.load_save or args.campaign_ai_only or args.scenario_style):
    parser.error('--helper-style requires authored campaign human/support, without global style or alternate setup')
if args.repair_capacity_probe and args.no_ai_telemetry:
    parser.error('--repair-capacity-probe requires structured production/placement receipts.')
if args.army_deploys_regression_observer and args.scenario:
    parser.error('--army-deploys-regression-observer is forbidden for scenario/A/B/AAA games.')
if args.civ_wars:
    if args.mod != 'CivWars' or not args.local_spectator:
        parser.error('--civ-wars needs --mod CivWars and --local-spectator.')
    if (args.scenario or args.custom_map or args.roster or args.skirmish or args.duel_map_size
            or args.skirmish_ffa_size or args.match_sides or args.load_save or args.free_for_all
            or args.elimination_match or args.formation_measure or args.strategy_probe or args.scenario_style):
        parser.error('--civ-wars supplies its own generated map, named-house roster and elimination loop.')
    if args.enemy_ai != 'quantbot':
        parser.error('--civ-wars uses QuantBots on both teams.')
    args.civ_strategy = args.civ_strategy or 'off'
if args.civ_strategy in ('left', 'right') and not args.civ_wars:
    parser.error('--civ-strategy left/right needs --civ-wars; ordinary games accept off/on.')
if args.civ_air_probe:
    attacker_difficulty = args.enemy_difficulty if args.civ_air_team == 1 else args.partner_difficulty
    if not args.civ_wars or args.minutes < 2 or attacker_difficulty not in ('hard', 'brutal'):
        parser.error('--civ-air-probe needs --civ-wars, at least two minutes and a Hard/Brutal attacker.')
    if args.civ_strategy not in ('off', 'on'):
        parser.error('--civ-air-probe requires the hashed --civ-strategy off/on comparison.')
if args.civ_ordinary_gate and (args.civ_wars or args.mod != 'dunecity' or not args.scenario
                              or not args.local_spectator or args.civ_strategy not in ('off', 'on')):
    parser.error('--civ-ordinary-gate needs an ordinary --mod dunecity --scenario observer and --civ-strategy off/on.')
# A long city game is still undecided at minute 120 (Stefan's no-spice lobby: minute 319 with three
# houses alive), and a continued save ends at an absolute game minute beyond its own.
if not 1 <= args.minutes <= (1440 if args.load_save else 480) or not 0 <= args.seed <= 0xffffffff:
    parser.error('Use 1–480 minutes (1–1440 with --load-save) and a 32-bit unsigned seed.')
if not 256 <= args.capture_mib <= 4096:
    parser.error('Use 256–4096 MiB of capture space.')
if args.wall_timeout < 0 or (args.wall_timeout == 0 and not args.agent_seat):
    parser.error('Use a positive wall timeout; 0 is allowed only for an external agent seat.')
if args.free_for_all and not args.custom_map:
    parser.error('--free-for-all requires --custom-map.')
if args.local_spectator and not (args.custom_map or args.duel_map_size or args.skirmish_ffa_size or args.skirmish or args.civ_wars):
    parser.error('--local-spectator requires --custom-map, --duel-map-size, --skirmish-ffa-size, --skirmish or --civ-wars.')
if args.load_save and (args.custom_map or args.duel_map_size or args.skirmish_ffa_size or not args.load_save.is_file()):
    parser.error('--load-save needs an existing savegame and no --custom-map, --duel-map-size or --skirmish-ffa-size.')
if args.game_options and not args.game_options.is_file():
    parser.error('--game-options must name an existing INI file.')
if bool(args.duel_map_size) != bool(args.duel_sides) or (args.duel_map_size and args.custom_map):
    parser.error('A formation duel needs --duel-map-size and --duel-sides and no --custom-map.')
if args.skirmish_ffa_size and (args.custom_map or args.duel_map_size or not args.match_sides):
    parser.error('--skirmish-ffa-size needs --match-sides and no --custom-map or --duel-map-size.')
if args.match_sides and (not (args.custom_map or args.skirmish_ffa_size) or args.roster or args.free_for_all):
    parser.error('--match-sides needs --custom-map or --skirmish-ffa-size and replaces --roster/--free-for-all.')
if args.genome_phase_dir and (not (args.match_sides or args.load_save or (args.scenario and args.scenario_sides))
                              or not (args.genome_phase_dir / 'schedule.ini').is_file()):
    parser.error('--genome-phase-dir needs --match-sides, --load-save or --scenario-sides and an existing schedule.ini.')
if args.quantbot_object and not all(path.is_file() for path in args.quantbot_object):
    parser.error('--quantbot-object must name existing object files.')
if args.enemy_ai == 'ai-player' and args.enemy_difficulty == 'brutal':
    parser.error('AI Player has no Brutal controller.')
if args.strategy_probe and (not args.custom_map or args.prebuilt_probe):
    parser.error('--strategy-probe needs --custom-map and builds its own probe binary.')
if not (args.custom_map or args.skirmish_ffa_size or args.skirmish) and args.roster:
    parser.error('Explicit rosters require --custom-map, --skirmish-ffa-size or --skirmish.')
def parse_match_sides(slots):
    """--match-sides as [(house index, label)], one distinct house per slot (any 2-8 if slots is None)."""
    try:
        parsed = [(house_names.index(house.lower()), label) for house, label in
                  (side.split(':', 1) for side in args.match_sides.split(','))]
    except ValueError:
        parser.error('--match-sides must be house:label,house:label with known houses.')
    if (slots is not None and len(parsed) != slots) or not 2 <= len(parsed) <= 8 or len({h for h, _ in parsed}) != len(parsed):
        parser.error(f'--match-sides needs one distinct house per map slot ({slots or "2-8"}).')
    if any(label == 'ai' for _, label in parsed) and args.enemy_difficulty == 'brutal':
        parser.error('AI Player has no Brutal controller.')
    if house_names.index(args.house) not in {h for h, _ in parsed}:
        parser.error('--house must be one of the --match-sides houses.')
    return parsed
scenario_sides = []
if args.scenario_sides:
    try:
        scenario_sides = [(house_names.index(house.lower()), int(team), player_class) for house, team, player_class in
                          (side.split(':') for side in args.scenario_sides.split(','))]
    except ValueError:
        parser.error('--scenario-sides must be house:team:class,... with known houses.')
    if (len({h for h, _, _ in scenario_sides}) != len(scenario_sides) or any(t < 1 for _, t, _ in scenario_sides)
            or len({t for _, t, _ in scenario_sides}) < 2):
        parser.error('--scenario-sides needs distinct houses, teams from 1 and at least two teams.')
    if house_names.index(args.house) not in {h for h, _, _ in scenario_sides}:
        parser.error('--house must be one of the --scenario-sides houses.')
if (args.scenario_sides or args.skirmish or args.mission) and not args.scenario:
    parser.error('--scenario-sides, --skirmish and --mission need --scenario.')
if args.scenario:
    if args.duel_map_size or args.match_sides or args.elimination_match or args.roster or args.free_for_all or args.load_save:
        parser.error('--scenario replaces --duel-map-size, --match-sides, --elimination-match, --roster, '
                     '--free-for-all and --load-save.')
    if bool(args.custom_map or args.skirmish) != bool(args.scenario_sides) or (args.custom_map and args.skirmish):
        parser.error('A scenario match needs --scenario-sides and exactly one of --custom-map and --skirmish; '
                     'a campaign scenario neither.')
    if args.mission and args.scenario_sides:
        parser.error('--mission is for campaign scenarios.')
authored_campaign = args.scenario and not (
    args.custom_map or args.skirmish or args.scenario_sides or args.load_save or args.civ_wars)
if args.campaign_mode == 'single' and not authored_campaign:
    parser.error('--campaign-mode single needs an authored campaign --scenario, not custom maps, skirmishes, sides or loads.')
if args.reworked and not authored_campaign:
    parser.error('--reworked needs an authored campaign --scenario.')
if args.city_campaign and (not authored_campaign or args.reworked or not args.mission or args.mission > 10
                          or args.house != 'atreides'):
    parser.error('--city-campaign needs an authored Atreides campaign --scenario with --mission 1-10, without --reworked.')
if args.campaign_ai_only and (not authored_campaign or args.local_spectator):
    parser.error('--campaign-ai-only needs an authored campaign --scenario, without --local-spectator.')


def team_number(brain, default):
    """Brain=TeamN -> N (trailing junk ignored), else default."""
    digits = brain[4:].split()[0] if brain.startswith('team') and brain[4:].split() else ''
    return int(digits) if digits.isdigit() else default


roster = []
sides = []
if args.custom_map:
    scenario = configparser.ConfigParser(strict=False, interpolation=None)
    # Map files are bytes to the game; a few bundled ones (6P Full Wormage) carry binary junk
    # between their sections, which the game's INI reader skips. Read only the INI lines.
    lines = args.custom_map.read_text(encoding='utf-8', errors='replace').splitlines()
    scenario.read_string('\n'.join(line for line in lines if line.replace('\t', ' ').isprintable()
                                   and (line.strip().startswith(('[', ';', '#')) or '=' in line or not line.strip())))
    sections = {s.lower(): s for s in scenario.sections()}
    names = house_names
    assigned = set()
    for name in names:
        if name in sections:
            brain = scenario[sections[name]].get('brain', 'Team2').lower()
            team = team_number(brain, 1 if name == args.house else 2)
            roster.append((names.index(name), team))
            assigned.add(name)
    # Generic slots use the chosen player house first, then distinct opponents.
    # The engine still chooses their spawn slots using the supplied match seed.
    # Keep the existing six-house assignment order, then include the additional
    # factions supported by the lobby. Large user maps have Player7/Player8.
    candidates = [args.house] + [n for n in ('harkonnen', 'atreides', 'ordos', 'sardaukar', 'fremen', 'mercenary',
                                           'neutral', 'rebels', 'custom', 'wildspade', 'kleshmersh', 'tharpique')
                                     if n != args.house]
    for slot in range(1, len(house_names) + 1):
        section = sections.get(f'player{slot}')
        if not section:
            continue
        name = next((n for n in candidates if n not in assigned), None)
        if name is None:
            parser.error('Map has more occupied slots than supported houses.')
        brain = scenario[section].get('brain', f'Team{slot}').lower()
        team = team_number(brain, slot)
        roster.append((names.index(name), team))
        assigned.add(name)
    if args.house not in assigned:
        parser.error('Chosen player house has no slot on this map.')
    if args.roster:
        try:
            requested = [(names.index(name), int(team)) for name,team in
                         (slot.split(':') for slot in args.roster.lower().split(','))]
        except ValueError:
            parser.error('Roster must contain known house:team entries.')
        if (len(requested)!=len(roster) or len({h for h,_ in requested})!=len(requested)
                or any(t<1 for h,t in requested)
                or names.index(args.house) not in {h for h,_ in requested}):
            parser.error('Roster must match map slot count, use distinct playable houses and include --house.')
        roster=requested
    if args.free_for_all:
        roster = [(house, i + 1) for i, (house, _) in enumerate(roster)]
    if args.match_sides:
        sides = parse_match_sides(len(roster))
        roster = [(house, i + 1) for i, (house, _) in enumerate(sides)]
    if scenario_sides:
        # The map's own house sections (e.g. All against Atreides) must be played by those houses.
        named = {names.index(name) for name in names if name in sections}
        if len(scenario_sides) != len(roster) or not named <= {h for h, _, _ in scenario_sides}:
            parser.error(f'--scenario-sides needs one distinct house per map slot ({len(roster)}), '
                         'including every house the map names.')
        roster = [(house, team) for house, team, _ in scenario_sides]
elif scenario_sides:
    roster = [(house, team) for house, team, _ in scenario_sides]
if args.skirmish_ffa_size:
    sides = parse_match_sides(None)
    roster = [(house, i + 1) for i, (house, _) in enumerate(sides)]
build, out = args.build_dir.resolve(), args.output_dir.resolve()
# Provenance only (summary.json): a worktree whose git directory cannot be read still runs.
try:
    source_commit = subprocess.check_output(['git','rev-parse','HEAD'],cwd=root,text=True,stderr=subprocess.DEVNULL).strip()
    source_modified = bool(subprocess.check_output(['git','status','--porcelain'],cwd=root,text=True,
                                                   stderr=subprocess.DEVNULL).strip())
except subprocess.CalledProcessError:
    source_commit, source_modified = 'unavailable', None
try:
    from source_provenance import source_fingerprint
    source_fingerprint_value = source_fingerprint(root, build, out)
    source_fingerprint_error = ''
except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
    source_fingerprint_value, source_fingerprint_error = None, str(error)
if args.repeatable:
    out.mkdir(parents=True, exist_ok=True)
    # CTest reruns used to accumulate every run (~80 MB each) forever.
    prune_runs(out, 'run-', max(0, args.keep_runs - 1))
    out = Path(tempfile.mkdtemp(prefix='run-', dir=out))
else:
    out.mkdir(parents=True, exist_ok=False)
if args.vanilla_quantbot_config:
    if args.mod != 'vanilla':
        parser.error('--vanilla-quantbot-config requires --mod vanilla.')
    profile_config = out / 'profile/config'
    profile_config.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(args.vanilla_quantbot_config, profile_config / 'QuantBot Config.ini')
if args.quantbot_mission_knowledge_probe == 'starting':
    profile_config = out / 'profile/config'
    profile_config.mkdir(parents=True, exist_ok=True)
    path = profile_config / 'QuantBot Config.ini'
    rules = configparser.ConfigParser(strict=False, interpolation=None)
    rules.optionxform = str
    rules.read(path if path.exists() else root / 'config/QuantBot Config.ini.default')
    rules['Force Concentration']['FogHonestSightings'] = '1'
    with path.open('w', encoding='utf-8') as stream:
        rules.write(stream)
if not args.keep_profile_assets:
    # Success or failure, the profile's regenerated bulk is never evidence; logs, saves,
    # replays and the AI decision log stay.
    atexit.register(discard_profile_assets, out/'profile')
policy_comparison = None
if args.prebuilt_probe:
    # A probe binary built by an earlier run of this script from the same tree (formation-duel.py
    # builds one and runs hundreds of matches with it).
    binary = args.prebuilt_probe.resolve()
    if not binary.is_file():
        parser.error('--prebuilt-probe must name an existing balance-probe binary.')
else:
    subprocess.run([sys.executable,str(root/'scripts/check-build-deps.py'),str(build)],check=True,cwd=root)
    main = (root/'src/main.cpp').read_text(encoding='utf-8')
    needle = 'int menuResult = MainMenu().showMenu();'
    if main.count(needle) != 1:
        raise RuntimeError('Main-menu injection point changed.')
    main = main.replace(needle,'int menuResult = runQuantBotStrategyProbe();' if args.strategy_probe
                        else 'int menuResult = runCampaignBalanceProbe();')
    main = main.replace('if(shouldPlayIntro && (bFirstInit==true))','if(false && shouldPlayIntro && (bFirstInit==true))')
    if args.stats_ui_probe or args.sidebar_grid_probe or args.controls_probe:
        # Exercise the requested logical viewport even on a smaller/headless host.
        # Only this private probe bypasses the ordinary desktop-fit clamp; the
        # shipped application retains it. SDL still supplies the real renderer.
        fit_call = 'clampWindowedSizeToDisplay(displayIndex, windowWidth, windowHeight);'
        if main.count(fit_call) != 1:
            raise RuntimeError('Window-size fixture hook changed.')
        main = main.replace(fit_call, '/* Stats renderer fixture keeps its requested viewport. */')
        main = main.replace('                              videoFlags);',
                            '                              videoFlags | SDL_WINDOW_HIDDEN);')
    position = main.index('int main(')
    # Windows' shim includes robustlist-iterator-traits.inc itself; Linux (libstdc++) needs only that.
    probe_includes = (['tests/ai/windows-probe-compat.inc'] if WINDOWS else
                      [] if MACOS else ['tests/ai/robustlist-iterator-traits.inc'])
    probe_includes.append('tests/ai/campaign-balance-probe.inc')
    native_trackpad_probe = sys.platform == 'darwin' and args.controls_probe and args.real_video
    if native_trackpad_probe:
        focus_hint = '    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");'
        if main.count(focus_hint) != 1:
            raise RuntimeError('Native input probe background-window hook changed.')
        main = main.replace(focus_hint, '    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");\n' + focus_hint)
    if args.strategy_probe: probe_includes.append('tests/ai/strategy-probe.inc')
    main = main[:position] + ''.join('#include "'+(root/name).as_posix()+'"\n' for name in probe_includes) + main[position:]
    # Placeholders keep the commands, and so the cache key below, independent of --output-dir.
    native_compile_command = None
    if WINDOWS:
        compile_command, link, game_dir = windows_probe_commands(build)
        object_suffix, link_inputs = '.obj', ('.obj', '.lib')
    else:
        # macOS links an app bundle; Linux links bin/dunecity beside its copied game data.
        target = 'bin/dunecity.app/Contents/MacOS/dunecity' if MACOS else 'bin/dunecity'
        game_dir = build/'bin'
        commands = subprocess.check_output(['ninja','-C',str(build),'-t','commands',target],text=True).splitlines()
        compile_command = shlex.split(next(line for line in commands if ' -c ' in line and '/src/main.cpp' in line))
        for option in ('-include','-MT','-MF'):
            if option in compile_command:
                position = compile_command.index(option)
                del compile_command[position:position+2]
        for option in ('-MD','-MMD'):
            if option in compile_command: compile_command.remove(option)
        compile_command[compile_command.index('-o')+1] = '@OBJECT@'
        compile_command[compile_command.index('-c')+1] = '@SOURCE@'
        compile_command.append('-fno-access-control')
        if not MACOS:
            # ccache can rewrite the generated source to a build-relative path.
            # Map both spellings: random publication directories must not enter
            # __FILE__/debug strings or change an otherwise identical probe hash.
            compile_command.extend(
                f'{flag}={prefix}=tests/ai/generated'
                for flag in ('-ffile-prefix-map', '-fmacro-prefix-map')
                for prefix in ('@STAGING@', '@RELATIVE_STAGING@'))
        if native_trackpad_probe:
            compile_command.append('-DMAC_TRACKPAD_PROBE=1')
            # Keep Cocoa's global Point/FileInfo types out of the game's C++ TU.
            native_compile_command = [arg.replace('@SOURCE@', str(root/'tests/ai/mac-trackpad-events.mm'))
                                      .replace('@OBJECT@', '@NATIVE_OBJECT@') for arg in compile_command]
            position = native_compile_command.index('-c')
            native_compile_command[position:position] = ['-x', 'objective-c++', '-fobjc-arc']
        if not MACOS:
            # Linux links through a response file (@CMakeFiles/dunecity.rsp) that ninja deletes after
            # the build; its compilation database expands it (-x) into the full link command.
            commands = [entry['command'] for entry in json.loads(subprocess.check_output(
                ['ninja','-C',str(build),'-t','compdb','-x'],text=True))]
        link = shlex.split(next(line for line in commands if ' -o '+target+' ' in line))
        link = link[link.index('&&')+1:]
        link = link[:link.index('&&')]
        link[link.index('-o')+1] = '@BINARY@'
        link = ['@OBJECT@' if arg.endswith('/main.cpp.o') else arg for arg in link]
        object_suffix, link_inputs = '.o', ('.o', '.a', '.so', '.dylib', '.tbd')
        if native_compile_command:
            link.insert(link.index('@OBJECT@') + 1, '@NATIVE_OBJECT@')
    # Every runtime arm uses this same probe-only Game object. Apply after fresh data load,
    # before INIMapLoader creates objects; the shipped Game object is never modified.
    game_source = (root/'src/Game.cpp').read_text(encoding='utf-8')
    infantry_load = 'objectData.loadFromINIFile(ModManager::instance().getActiveObjectDataPath(), false);'
    if game_source.count(infantry_load) != 1:
        raise RuntimeError('Pre-spawn infantry balance injection point changed.')
    game_source = ('class ObjectData;\nnamespace VanillaMatch { void applyInfantryVariants(ObjectData&); }\n'
                   + game_source.replace(infantry_load, infantry_load
                                         + '\n            VanillaMatch::applyInfantryVariants(objectData);'))
    # Derive AFTER the shared Linux absolute/ccache-relative maps so both TUs inherit them.
    game_compile_command = [arg.replace('@SOURCE@', '@GAME_SOURCE@').replace('@OBJECT@', '@GAME_OBJECT@')
                            for arg in compile_command]
    game_objects = [arg for arg in link if arg.replace('\\', '/').endswith('/Game.cpp' + object_suffix)]
    if len(game_objects) != 1:
        raise RuntimeError('Expected exactly one Game.cpp object in the diagnostic link.')
    link = ['@GAME_OBJECT@' if arg == game_objects[0] else arg for arg in link]
    agent_sources = {}
    agent_compile_commands = {}
    if args.agent_seat:
        if WINDOWS:
            parser.error('The external-agent pipe transport currently requires POSIX.')
        from agent_seat import probe_hook_sources
        agent_sources = probe_hook_sources(root)
        for name in agent_sources:
            marker = '@AGENT_' + name.upper()
            agent_compile_commands[name] = [arg.replace('@SOURCE@', marker + '_SOURCE@')
                                            .replace('@OBJECT@', marker + '_OBJECT@')
                                            for arg in compile_command]
            # Generated replacements no longer have the original .cpp's local include directory.
            source_directory = {'BuilderBase': 'structures', 'StructureBase': 'structures',
                                'StarPort': 'structures', 'ObjectBase': ''}.get(name, 'players')
            agent_compile_commands[name] += ['-I', str(root / 'src' / source_directory)]
            matches = [arg for arg in link if arg.replace('\\', '/').endswith('/' + name + '.cpp' + object_suffix)]
            if len(matches) != 1:
                raise RuntimeError('Expected one agent-hook object: ' + name)
            link = [marker + '_OBJECT@' if arg == matches[0] else arg for arg in link]
    if args.quantbot_object:
        # QuantBot.cpp and its subsystem files implement one class. The preserved
        # object(s), from a build before or after that split, replace all of them.
        split = [f'/players/QuantBot{part}.cpp{object_suffix}' for part in
                 ('', 'SaveLoad', 'Colonisation', 'Build', 'BuildProducers', 'BuildYard', 'Placement', 'Army', 'Blob',
                  'Air', 'Harvesters')]
        present = [arg for arg in link if any(arg.replace('\\', '/').endswith(name) for name in split)]
        if len(present) != len(split):
            raise RuntimeError('Expected the QuantBot subsystem objects in the diagnostic link.')
        preserved = [path.resolve() for path in args.quantbot_object]
        position = link.index(present[0])
        link = [arg for arg in link if arg not in present]
        link[position:position] = [str(path) for path in preserved]
        policy_comparison = [{'object': str(path), 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
                             for path in preserved]

    # Every probe of a build tree compiles the same balance-main.cpp and links it with the
    # same objects, so the binary is cached in the build tree (balance-probe-cache/) and
    # reused while nothing it was made from has changed: the generated source and both
    # commands (the key), and the size and modification time of every file the compiler
    # read (its depfile) and every object and library on the link line (the manifest).
    def stamp(path):
        info = os.stat(path)
        return [info.st_mtime_ns, info.st_size]
    def current(manifest):
        try:
            return all(stamp(path) == value for path, value in json.loads(manifest.read_text()).items())
        except (OSError, ValueError):
            return False
    cache = build/'balance-probe-cache'
    cache.mkdir(exist_ok=True)
    entry = cache/hashlib.sha256(json.dumps(
        [main, game_source, compile_command, game_compile_command, link, native_compile_command,
         agent_sources, agent_compile_commands]).encode()).hexdigest()[:24]
    executable = 'balance-probe.exe' if WINDOWS else 'balance-probe'
    with open(cache/'.lock', 'w') as lock:
        lock_exclusive(lock)   # concurrent probes build one binary, once
        rebuilt = False
        if not current(entry/'manifest.json'):
            remove_tree(entry)
            staging = Path(tempfile.mkdtemp(prefix='staging-', dir=cache))
            names = {'@SOURCE@': str(staging/'balance-main.cpp'), '@OBJECT@': str(staging/('balance-main'+object_suffix)),
                     '@RELATIVE_STAGING@': os.path.relpath(staging, build),
                     '@BINARY@': str(staging/executable), '@STAGING@': str(staging),
                     '@NATIVE_OBJECT@': str(staging/'mac-trackpad-events.o'),
                     '@GAME_SOURCE@': str(staging/'balance-game.cpp'),
                     '@GAME_OBJECT@': str(staging/('balance-game'+object_suffix))}
            for name in agent_sources:
                marker = '@AGENT_' + name.upper()
                names[marker + '_SOURCE@'] = str(staging / ('agent-' + name + '.cpp'))
                names[marker + '_OBJECT@'] = str(staging / ('agent-' + name + object_suffix))
            def fill(arg):
                for placeholder, value in names.items():
                    arg = arg.replace(placeholder, value)
                return arg
            try:
                (staging/'balance-main.cpp').write_text(main, encoding='utf-8')
                (staging/'balance-game.cpp').write_text(game_source, encoding='utf-8')
                for name, source in agent_sources.items():
                    (staging / ('agent-' + name + '.cpp')).write_text(source, encoding='utf-8')
                with (out/'build.log').open('w') as log:
                    if WINDOWS:
                        # clang-cl reports the headers it read like cl.exe: "Note: including file: <path>".
                        done = subprocess.run([fill(arg) for arg in compile_command] + ['/showIncludes'],
                                              cwd=build,capture_output=True,text=True,errors='replace')
                        log.write(done.stdout + done.stderr)
                        log.flush()
                        if done.returncode:
                            raise subprocess.CalledProcessError(done.returncode, compile_command)
                        game_done = subprocess.run([fill(arg) for arg in game_compile_command] + ['/showIncludes'],
                                                   cwd=build, capture_output=True, text=True, errors='replace')
                        log.write(game_done.stdout + game_done.stderr)
                        log.flush()
                        if game_done.returncode:
                            raise subprocess.CalledProcessError(game_done.returncode, game_compile_command)
                        prefix = 'Note: including file:'
                        headers = [line[len(prefix):].strip()
                                   for line in (done.stdout + done.stderr + game_done.stdout + game_done.stderr).splitlines()
                                   if line.startswith(prefix)]
                    else:
                        subprocess.run([fill(arg) for arg in compile_command] + ['-MD', '-MF', str(staging/'deps.d')],
                                       cwd=build,stdout=log,stderr=subprocess.STDOUT,check=True)
                        subprocess.run([fill(arg) for arg in game_compile_command]
                                       + ['-MD', '-MF', str(staging/'game-deps.d')],
                                       cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
                        if native_compile_command:
                            subprocess.run([fill(arg) for arg in native_compile_command]
                                           + ['-MD', '-MF', str(staging/'native-deps.d')],
                                           cwd=build,stdout=log,stderr=subprocess.STDOUT,check=True)
                        for name, command in agent_compile_commands.items():
                            subprocess.run([fill(arg) for arg in command]
                                           + ['-MD', '-MF', str(staging / ('agent-' + name + '-deps.d'))],
                                           cwd=build, stdout=log, stderr=subprocess.STDOUT, check=True)
                    subprocess.run([fill(arg) for arg in link],
                                   cwd=build,stdout=log,stderr=subprocess.STDOUT,check=True)
                if not WINDOWS:
                    depfile = (staging/'deps.d').read_text().replace('\\\n', ' ').split(':', 1)[1]
                    game_depfile = (staging/'game-deps.d').read_text().replace('\\\n', ' ').split(':', 1)[1]
                    headers = [path for path in shlex.split(depfile + ' ' + game_depfile)
                               if Path(path).name not in ('balance-main.cpp', 'balance-game.cpp')]
                    if native_compile_command:
                        native_deps = (staging/'native-deps.d').read_text().replace('\\\n', ' ').split(':', 1)[1]
                        headers += shlex.split(native_deps)
                    for name in agent_sources:
                        extra_deps = (staging / ('agent-' + name + '-deps.d')).read_text().replace('\\\n', ' ').split(':', 1)[1]
                        headers += [path for path in shlex.split(extra_deps)
                                    if Path(path).name != 'agent-' + name + '.cpp']
                inputs = [Path(build, path).resolve() for path in headers]
                inputs += [Path(build, arg).resolve() for arg in link
                           if arg.lower().endswith(link_inputs) and Path(build, arg).is_file()]
                (staging/'manifest.json').write_text(json.dumps({str(path): stamp(path) for path in inputs}))
                os.rename(staging, entry)
                rebuilt = True
            finally:
                remove_tree(staging)
        else:
            (out/'build.log').write_text(f'Reused {entry}\n')
        os.utime(entry)
        # Keep the four most recently used binaries (other configurations, e.g. --stats-ui-probe).
        stale_entries = sorted((p for p in cache.iterdir() if p.is_dir()), key=lambda p: p.stat().st_mtime)[:-4]
        for stale in stale_entries:
            remove_tree(stale)
        if not MACOS:
            # Windows and Linux find the game data beside the executable (SDL_GetBasePath), so the
            # probe runs from the game's own output directory rather than a per-run copy.
            suffix = '.exe' if WINDOWS else ''
            for stale in stale_entries:
                (game_dir/f'balance-probe-{stale.name}{suffix}').unlink(missing_ok=True)
            binary = game_dir/f'balance-probe-{entry.name}{suffix}'
            if rebuilt or not binary.is_file():
                shutil.copy2(entry/executable, binary)
    if not MACOS:
        (out/'balance-probe-path.txt').write_text(str(binary) + '\n')
    else:
        app = out/'balance-probe.app/Contents'
        (app/'MacOS').mkdir(parents=True)
        (app/'Resources').symlink_to(build/'bin/dunecity.app/Contents/Resources')
        binary = app/'MacOS/balance-probe'
        shutil.copy2(entry/'balance-probe', binary)
    (out/'balance-main.cpp').write_text(main, encoding='utf-8')
# A batch's inherited asset mode must never turn a renderer/UI assertion into
# a null-texture test. The repair-capacity and city-lessons fixtures check
# simulation, not rendering; their headless CTests explicitly opt in to this mode.
# True legacy saves resolve their original pinned package; simulator stub artwork is a different revision.
headless_assets = args.headless_assets and not (
    args.real_video or args.ffa_screenshot or args.scenario_screenshot or os.environ.get('AGENT_SEAT_VIDEO')
    or args.quantbot_mission_knowledge_probe == 'assert'
    or any(value is True for name, value in vars(args).items()
           if name.endswith('_probe') and name not in (
               'repair_capacity_probe', 'original_campaign_probe', 'city_lessons_probe', 'anti_rush_probe')))
if args.build_only and not headless_assets:
    print(binary)
    sys.exit(0)
env = dict(os.environ,DUNECITY_USERDIR=str(out/'profile'),SDL_AUDIODRIVER='dummy',
           BALANCE_MOD=args.mod,BALANCE_LEVEL=str(args.level),BALANCE_PARTNER=args.partner_difficulty,BALANCE_SEED=str(args.seed),BALANCE_MINUTES=str(args.minutes),
           BALANCE_ATTACK_PERCENT=str(args.attack_percent),BALANCE_ENEMY=args.enemy_difficulty,BALANCE_ENEMY_AI=args.enemy_ai,
           BALANCE_HOUSE=str(house_names.index(args.house)),BALANCE_HARVESTER_LIMIT=str(args.harvester_limit),
           BALANCE_CAMPAIGN_MODE=args.campaign_mode)
# Never inherit the regression's non-pure observer into an ordinary probe.
env.pop('BALANCE_ARMY_DEPLOYS_REGRESSION_OBSERVER', None)
if args.army_deploys_regression_observer:
    env['BALANCE_ARMY_DEPLOYS_REGRESSION_OBSERVER'] = '1'
assert args.army_deploys_regression_observer or 'BALANCE_ARMY_DEPLOYS_REGRESSION_OBSERVER' not in env
env['DUNECITY_HEADLESS_ASSETS'] = '1' if headless_assets else '0'
env.pop('DUNECITY_SHARED_MODS', None)
if args.civ_wars:
    env['BALANCE_CIV_WARS'] = str(args.civ_wars)
    env['BALANCE_CIV_SIZE'] = str(args.civ_size)
    env['BALANCE_CIV_WORMS'] = str(args.civ_worms)
    env['BALANCE_CIV_SPICE'] = str(args.civ_spice)
if args.civ_strategy is not None:
    env['BALANCE_CIV_STRATEGY'] = args.civ_strategy
if args.civ_air_probe:
    env['BALANCE_CIV_AIR_PROBE'] = args.civ_air_probe
    env['BALANCE_CIV_AIR_TEAM'] = str(args.civ_air_team)
if args.civ_ordinary_gate:
    env['BALANCE_CIV_ORDINARY_GATE'] = args.civ_ordinary_gate
if not args.real_video:
    env['SDL_VIDEODRIVER'] = 'dummy'
env['BALANCE_CAPTURE_MIB'] = str(args.capture_mib)
if not args.real_video:
    # The game asks for an accelerated renderer (Direct3D 11 on Windows), which the dummy video
    # driver cannot provide in SDL2. Pin it on the SDL2 Mac release runner too;
    # SDL3 compatibility falling back implicitly is not portable. Real windows
    # retain their native renderer for meaningful rendered performance checks.
    # The environment outranks the game's SDL_SetHint, and a hinted driver is used whatever the flags.
    env['SDL_RENDER_DRIVER'] = 'software'
if args.rocket_turrets_need_power is not None:
    env['BALANCE_ROCKET_TURRETS_NEED_POWER'] = str(int(args.rocket_turrets_need_power))
if args.concrete_required is not None:
    env['BALANCE_CONCRETE_REQUIRED'] = str(int(args.concrete_required))
if args.local_spectator:
    env['BALANCE_LOCAL_SPECTATOR'] = '1'
if args.custom_map:
    env['BALANCE_CUSTOM_MAP'] = str(args.custom_map.resolve())
    env['BALANCE_ROSTER'] = ','.join(f'{house}:{team}' for house, team in roster)
if args.game_options: env['BALANCE_GAME_OPTIONS'] = str(args.game_options.resolve())
if args.elimination_match: env['BALANCE_ELIMINATION_MATCH'] = '1'
if args.load_save:
    env['BALANCE_LOAD_SAVE'] = str(args.load_save.resolve())
    # A player's save pins the Workshop revisions of its mod and map; his profile's
    # workshop/revisions supply them without a metaserver download. Only those
    # revisions are cloned, never the whole store or the publisher's owner token.
    if args.save_profile:
        copy_revisions(args.save_profile, out/'profile', [args.load_save])
(out/'setup.json').write_text(json.dumps({**vars(args), 'resolved_roster': roster,
                                       'policy_comparison': policy_comparison}, default=str, indent=2)+'\n')
if args.shared_spending_probe: env['BALANCE_SHARED_SPENDING_PROBE'] = '1'
if args.achievements_probe: env['BALANCE_ACHIEVEMENTS_PROBE'] = '1'
if args.harvester_safety_probe: env['BALANCE_HARVESTER_SAFETY_PROBE'] = '1'
if args.human_harvester_stop_probe: env['BALANCE_HUMAN_HARVESTER_STOP_PROBE'] = '1'
if args.sourceforge_probe: env['BALANCE_SOURCEFORGE_PROBE'] = '1'
if args.preplace_probe:
    env['BALANCE_PREPLACE_PROBE'] = '1'
    # A save written by the last 9854 build (origin/main 40f4e7a8): it must still load.
    fixture = out/'preplace-9854.sav'
    fixture.write_bytes(gzip.decompress((root/'tests/ai/preplace-9854.sav.gz').read_bytes()))
    env['BALANCE_PREPLACE_9854_SAVE'] = str(fixture)
    # This checksum-only save predates immutable pins. Its legacy subcase restores
    # these exact historical rules, then reinstates today's fixture files.
    env['BALANCE_PREPLACE_LEGACY_MOD'] = str(root / 'tests/saves/data/workshop/revisions' /
        '778e1475a215b4a7c0d74695aca55e23b4d6a8f717199acdfaa200266d977c57/files')
if args.sidebar_grid_probe: env['BALANCE_SIDEBAR_GRID_PROBE'] = '1'
if args.ffa_screenshot:
    # A rendered game view (dummy video driver, software renderer) of one house's army at the
    # first per-minute sample of an elimination match (tests/ai/ffa-army.inc).
    env['BALANCE_FFA_SCREENSHOT'] = str(args.ffa_screenshot.resolve())
    if args.ffa_screenshot_minute is not None:
        env['BALANCE_FFA_SCREENSHOT_MINUTE'] = str(args.ffa_screenshot_minute)
    env['BALANCE_FFA_SCREENSHOT_HOUSE'] = str(house_names.index(args.house))
    args.viewport = args.viewport or '1440x900'
if args.scenario_watch_object is not None:
    env['BALANCE_SCENARIO_WATCH_OBJECT'] = str(args.scenario_watch_object)
if args.scenario_screenshot:
    if not args.scenario:
        parser.error('--scenario-screenshot needs --scenario.')
    env['BALANCE_SCENARIO_SCREENSHOT'] = str(args.scenario_screenshot.resolve())
    if args.scenario_screenshot_minute is not None:
        env['BALANCE_SCENARIO_SCREENSHOT_MINUTE'] = str(args.scenario_screenshot_minute)
    if args.scenario_screenshot_focus is not None:
        env['BALANCE_SCENARIO_SCREENSHOT_FOCUS'] = str(house_names.index(args.scenario_screenshot_focus))
    args.viewport = args.viewport or '1440x900'
if args.real_video and not args.viewport:
    args.viewport = '1440x900'
if (args.controls_probe or args.sourceforge_probe or args.stats_ui_probe or args.preplace_probe or args.sidebar_grid_probe
        or args.achievements_probe or args.zone_power_probe or args.real_video or args.ffa_screenshot
        or args.scenario_screenshot or os.environ.get('AGENT_SEAT_VIDEO')):
    if args.controls_probe: env['BALANCE_CONTROLS_PROBE'] = '1'
    if args.stats_ui_probe: env['BALANCE_STATS_UI_PROBE'] = '1'
    width, height = 640, 480
    if args.viewport:
        width, height = (int(value) for value in args.viewport.lower().split('x'))
    profile = out/'profile'
    profile.mkdir(exist_ok=True)
    # Native 1:1 so a 1920x1080 window really lays the sidebar out at 1080 lines.
    interface_height = -1 if (args.stats_ui_probe or args.sidebar_grid_probe) else height
    if args.stats_ui_probe:
        env['BALANCE_STATS_EXPECTED_WIDTH'] = str(width)
        env['BALANCE_STATS_EXPECTED_HEIGHT'] = str(height)
    (profile/'Dune City.ini').write_text(f'[Video]\nPhysical Width = {width}\nPhysical Height = {height}\nWidth = {width}\nHeight = {height}\nInterface Height = {interface_height}\nFullscreen = false\n[General]\nPlay Intro = false\n')
if args.city_placement_probe: env['BALANCE_CITY_PLACEMENT_PROBE'] = '1'
if args.opening_economy_probe: env['BALANCE_OPENING_ECONOMY_PROBE'] = '1'
if args.research_lab_ai_probe: env['BALANCE_RESEARCH_LAB_AI_PROBE'] = '1'
if args.growth_installment_probe or args.civic_priority_probe:
    env['BALANCE_GROWTH_INSTALLMENT_PROBE'] = '1'
if args.civic_priority_probe: env['BALANCE_CIVIC_PRIORITY_ONLY'] = '1'
if args.nuclear_probe or args.reactor_safety_probe: env['BALANCE_NUCLEAR_PROBE'] = '1'
if args.reactor_safety_probe: env['BALANCE_REACTOR_SAFETY_PROBE'] = '1'
if args.held_site_threat_probe: env['BALANCE_HELD_SITE_THREAT_PROBE'] = '1'
if args.stuck_build_probe: env['BALANCE_STUCK_BUILD_PROBE'] = '1'
if args.human_stuck_build_probe: env['BALANCE_HUMAN_STUCK_BUILD_PROBE'] = '1'
if args.parallel_yards_probe: env['BALANCE_PARALLEL_YARDS_PROBE'] = '1'
if args.rock_expansion_probe: env['BALANCE_ROCK_EXPANSION_PROBE'] = '1'
if args.plan_building_probe: env['BALANCE_PLAN_BUILDING_PROBE'] = '1'
if args.plan_services_probe: env['BALANCE_PLAN_SERVICES_PROBE'] = '1'
if args.enemy_border_site_probe: env['BALANCE_ENEMY_BORDER_SITE_PROBE'] = '1'
if args.enemy_proximity_probe: env['BALANCE_ENEMY_PROXIMITY_PROBE'] = '1'
if args.degradation_probe: env['BALANCE_DEGRADATION_PROBE'] = '1'
if args.radar_probe: env['BALANCE_RADAR_PROBE'] = '1'
if args.army_probe: env['BALANCE_ARMY_PROBE'] = '1'
if args.recovery_probe: env['BALANCE_RECOVERY_PROBE'] = '1'
if args.battery_clearance_probe:
    env['BALANCE_RECOVERY_PROBE'] = '1'
    env['BALANCE_BATTERY_CLEARANCE_ONLY'] = '1'
if args.path_workers > 0: env['DUNECITY_PATH_WORKERS'] = str(args.path_workers)
if args.air_defense_probe: env['BALANCE_AIR_DEFENSE_PROBE'] = '1'
if args.police_placement_probe: env['BALANCE_POLICE_PLACEMENT_PROBE'] = '1'
if args.police_budget_probe: env['BALANCE_POLICE_BUDGET_PROBE'] = '1'
if args.police_reinforcement_probe: env['BALANCE_POLICE_REINFORCEMENT_PROBE'] = '1'
if args.city_growth_probe: env['BALANCE_CITY_GROWTH_PROBE'] = '1'
if args.zone_power_probe: env['BALANCE_ZONE_POWER_PROBE'] = '1'
if args.zone_power_continuation: env['BALANCE_ZONE_POWER_CONTINUATION'] = args.zone_power_continuation
if args.zone_power_save: env['BALANCE_ZONE_POWER_SAVE'] = str(args.zone_power_save.resolve())
if args.no_spice_city_probe: env['BALANCE_NO_SPICE_CITY_PROBE'] = '1'
if args.mcv_deployment_probe: env['BALANCE_MCV_DEPLOYMENT_PROBE'] = '1'
if args.custom_attack_probe: env['BALANCE_CUSTOM_ATTACK_PROBE'] = '1'
if args.whole_army_probe: env['BALANCE_WHOLE_ARMY_PROBE'] = '1'
if args.formation_measure: env['BALANCE_FORMATION_MEASURE'] = '1'
if args.wave_formation: env['BALANCE_WAVE_FORMATION'] = args.wave_formation
if args.wave_formation_probe: env['BALANCE_WAVE_FORMATION_PROBE'] = '1'
if args.blob_wave_probe: env['BALANCE_BLOB_WAVE_PROBE'] = '1'
if args.force_probe: env['BALANCE_FORCE_PROBE'] = '1'
if args.wind_trap_probe: env['BALANCE_WIND_TRAP_PROBE'] = '1'
if args.city_lessons_probe: env['BALANCE_CITY_LESSONS_PROBE'] = '1'
if args.spice_bloom_probe: env['BALANCE_SPICE_BLOOM_PROBE'] = '1'
# Play styles (label suffix @style, docs/ai-play-styles.md) are read from here by the probe.
env['BALANCE_STYLE_DIR'] = str(root / 'tests/ai/play-styles')
if args.genome_phase_dir:
    env['BALANCE_GENOME_PHASE_DIR'] = str(args.genome_phase_dir.resolve())
if args.match_sides:
    env['BALANCE_MATCH_SIDES'] = ','.join(f'{house}:{label}' for house, label in sides)
if args.skirmish_ffa_size:
    env['BALANCE_SKIRMISH_FFA_SIZE'] = str(args.skirmish_ffa_size)
    env['BALANCE_SKIRMISH_MAP_SEED'] = str(args.skirmish_map_seed)
if args.duel_map_size:
    env['BALANCE_DUEL_MAP_SIZE'] = str(args.duel_map_size)
    env['BALANCE_DUEL_MAP_SEED'] = str(args.duel_map_seed)
    try:
        env['BALANCE_DUEL_SIDES'] = ','.join(f'{house_names.index(house.strip().lower())}:{shape.strip()}'
                                             for house, shape in (side.split(':') for side in args.duel_sides.split(',')))
    except ValueError:
        parser.error('--duel-sides must be house:shape,house:shape with known houses.')
if args.launcher_kiting_probe: env['BALANCE_LAUNCHER_KITING_PROBE'] = '1'
if args.factory_recovery_probe: env['BALANCE_FACTORY_RECOVERY_PROBE'] = '1'
if args.strategic_site_probe: env['BALANCE_STRATEGIC_SITE_PROBE'] = '1'
if args.starport_probe: env['BALANCE_STARPORT_PROBE'] = '1'
if args.helper_economy_probe: env['BALANCE_HELPER_ECONOMY_PROBE'] = '1'
if args.city_campaign_probe: env['BALANCE_CITY_CAMPAIGN_PROBE'] = '1'
if args.no_population_victory_probe: env['BALANCE_NO_POPULATION_VICTORY_PROBE'] = '1'
if args.spice_income_probe: env['BALANCE_SPICE_INCOME_PROBE'] = '1'
if args.credit_storage_probe: env['BALANCE_CREDIT_STORAGE_PROBE'] = '1'
if args.silo_recovery_probe: env['BALANCE_SILO_RECOVERY_PROBE'] = '1'
if args.stats_probe: env['BALANCE_STATS_PROBE'] = '1'
if args.pressure_probe: env['BALANCE_PRESSURE_PROBE'] = '1'
if args.defence_probe: env['BALANCE_DEFENCE_PROBE'] = '1'
if args.pacing_probe: env['BALANCE_PACING_PROBE'] = '1'
if args.repair_probe: env['BALANCE_REPAIR_PROBE'] = '1'
if args.original_campaign_probe: env['BALANCE_ORIGINAL_CAMPAIGN_PROBE'] = '1'
env.pop('BALANCE_ORIGINAL_CAMPAIGN_RULES', None)
if args.original_campaign_rules is not None: env['BALANCE_ORIGINAL_CAMPAIGN_RULES'] = args.original_campaign_rules
if args.repair_capacity_probe: env['BALANCE_REPAIR_CAPACITY_PROBE'] = '1'
if args.anti_rush_probe: env['BALANCE_ANTI_RUSH_PROBE'] = '1'
if args.rush_wave_defence_probe: env['BALANCE_RUSH_WAVE_DEFENCE_PROBE'] = args.rush_wave_defence_probe
if args.fog_honest_probe: env['BALANCE_FOG_HONEST_PROBE'] = args.fog_honest_probe
if args.team_knowledge_probe: env['BALANCE_TEAM_KNOWLEDGE_PROBE'] = '1'
if args.quantbot_mission_knowledge_probe:
    env['BALANCE_MISSION_KNOWLEDGE_PROBE'] = args.quantbot_mission_knowledge_probe
    env['BALANCE_MISSION_KNOWLEDGE_OLD_SAVE'] = str(root / 'tests/units/fixtures/save-9854-orders.dls')
    if args.quantbot_mission_knowledge_probe == 'assert':
        earlier = root / 'tests/units/fixtures/save-9925-schema2-orders.dls'
        restore_fixture_revisions(out/'profile', [earlier])
        env['BALANCE_MISSION_KNOWLEDGE_SCHEMA2_SAVE'] = str(earlier)
if args.harvester_knowledge_probe: env['BALANCE_HARVESTER_KNOWLEDGE_PROBE'] = '1'
if args.air_knowledge_probe: env['BALANCE_AIR_KNOWLEDGE_PROBE'] = '1'
if args.palace_placement_knowledge_probe: env['BALANCE_PALACE_PLACEMENT_KNOWLEDGE_PROBE'] = '1'
if args.damage_knowledge_probe: env['BALANCE_DAMAGE_KNOWLEDGE_PROBE'] = '1'
if args.build_knowledge_probe: env['BALANCE_BUILD_KNOWLEDGE_PROBE'] = '1'
if args.city_knowledge_probe: env['BALANCE_CITY_KNOWLEDGE_PROBE'] = '1'
if args.support_knowledge_probe: env['BALANCE_SUPPORT_KNOWLEDGE_PROBE'] = '1'
if args.objective_knowledge_probe: env['BALANCE_OBJECTIVE_KNOWLEDGE_PROBE'] = '1'
if args.infantry_lanes_probe: env['BALANCE_INFANTRY_LANES_PROBE'] = '1'
if args.strict_squads_probe: env['BALANCE_STRICT_SQUADS_PROBE'] = '1'
if args.garrison_military_cap_probe: env['BALANCE_GARRISON_MILITARY_CAP_PROBE'] = '1'
if args.plane_spam_probe: env['BALANCE_PLANE_SPAM_PROBE'] = '1'
if args.minutes_after_load: env['BALANCE_MINUTES_AFTER_LOAD'] = '1'
if args.scenario:
    env['BALANCE_SCENARIO'] = '1'
    if scenario_sides:
        env['BALANCE_SCENARIO_SIDES'] = ','.join(f'{house}:{team}:{player_class}'
                                                 for house, team, player_class in scenario_sides)
    if args.skirmish: env['BALANCE_SKIRMISH'] = args.skirmish
    if args.mission: env['BALANCE_MISSION'] = str(args.mission)
    if args.campaign_ai_only: env['BALANCE_CAMPAIGN_AI_ONLY'] = '1'
    if args.reworked: env['BALANCE_REWORKED'] = '1'
    if args.city_campaign: env['BALANCE_CITY_CAMPAIGN'] = '1'
    if args.city_campaign_map:
        if not args.city_campaign: parser.error('--city-campaign-map needs --city-campaign.')
        env['BALANCE_CITY_CAMPAIGN_MAP'] = str(args.city_campaign_map.resolve())
if args.scenario_style: env['BALANCE_SCENARIO_STYLE'] = args.scenario_style
if args.helper_style: env['BALANCE_HELPER_STYLE'] = args.helper_style
# Explicit either way: the game's own default ([General] AI Decision Log) is off.
env['DUNECITY_AI_TELEMETRY'] = '0' if args.no_ai_telemetry else '1'
cache_reader = None
cache_fds = ()
if (headless_assets and args.mod in ('vanilla', 'dunecity')
        and not (args.custom_map or args.load_save or args.save_profile or args.game_options or args.genome_phase_dir)):
    if env.get('DUNECITY_HEADLESS_MOD_CACHE'):
        cache_reader = headless_mod_reader(Path(env['DUNECITY_HEADLESS_MOD_CACHE']))
        # Close only: LOCK_UN would also unpin inherited native readers.
        atexit.register(cache_reader.close)
        cache_fds = (cache_reader.fileno(),)
    shared_mods = shared_headless_mods(binary, build, env, source_fingerprint_value, lock_exclusive,
                                     cache_root=env.get('DUNECITY_HEADLESS_MOD_CACHE'), pass_fds=cache_fds)
    if shared_mods is not None:
        env['DUNECITY_SHARED_MODS'] = str(shared_mods)
    elif args.build_only:
        raise RuntimeError('Headless preparation did not publish a validated shared mod cache.')
# Publish the same sealed rules during headless preparation, before timed cases.
# No game/fixture dispatch is reached by --build-only.
if args.build_only:
    print(binary)
    sys.exit(0)
if args.agent_seat:
    env['AGENT_SEAT_PRESET'] = args.agent_seat
if args.strategy_probe:
    extra_seeds = [int(seed) for seed in args.strategy_margin_seeds.split(',') if seed.strip()]
    trike_seeds = [int(seed) for seed in args.strategy_trike_margin_seeds.split(',') if seed.strip()]
    all_seeds = [args.seed] + extra_seeds + trike_seeds
    if len(set(all_seeds)) != len(all_seeds):
        raise ValueError('Strategy seeds must be distinct for independent samples and isolated profiles')
    strategy_runs = [dict(cwd=out, env=env, log=out/'run.log')]
    for extra, trikes_only in [(seed, False) for seed in extra_seeds] + [(seed, True) for seed in trike_seeds]:
        profile = out/f'profile-seed{extra}'
        atexit.register(discard_profile_assets, profile)
        strategy_runs.append(dict(cwd=out/f'strategy-seed{extra}', log=out/f'run-seed{extra}.log',
            env=dict(env, DUNECITY_USERDIR=str(profile), BALANCE_SEED=str(extra), BALANCE_STRATEGY_SECTIONS='3',
                     BALANCE_STRATEGY_MARGIN_ONLY='1', BALANCE_STRATEGY_TRIKES_ONLY=str(int(trikes_only)))))
    run_strategy_processes([str(binary), '--window', '--showlog', '--non-interactive'], strategy_runs,
                           args.strategy_workers, args.wall_timeout, pass_fds=cache_fds)
elif args.agent_seat:
    descriptors = tuple(int(env[key]) for key in ('AGENT_SEAT_READ_FD', 'AGENT_SEAT_WRITE_FD', 'AGENT_SEAT_LOG_FD') if key in env)
    with (out/'run.log').open('w') as log:
        subprocess.run([str(binary), '--window', '--showlog', '--non-interactive'],
                       cwd=out, env=env, stdout=log, stderr=subprocess.STDOUT,
                       stdin=subprocess.DEVNULL, check=True,
                       timeout=args.wall_timeout if args.wall_timeout > 0 else None,
                       pass_fds=(*cache_fds, *descriptors))
elif args.controls_probe:
    run_controls_process([str(binary), '--window', '--showlog', '--non-interactive'],
                         out, env, out/'run.log', args.wall_timeout, pass_fds=cache_fds)
elif env.get('DUNECITY_SIM_MEASURE'):
    from simulation_measure import measure_process
    measure_process([str(binary), '--window', '--showlog', '--non-interactive'], cwd=out, env=env,
                    log=out/'run.log', timeout=args.wall_timeout,
                    output=Path(env['DUNECITY_SIM_MEASURE']),
                    sample_seconds=float(env.get('DUNECITY_SIM_SAMPLE_SECONDS', '0')), pass_fds=cache_fds)
else:
    try:
        # DUNECITY_MINI_PERF_LOCK guards native execution, never probe compilation.
        with native_performance_lease() as performance_fds, (out/'run.log').open('w') as log:
            subprocess.run([str(binary),'--window','--showlog','--non-interactive'],cwd=out,env=env,
                           stdout=log,stderr=subprocess.STDOUT,check=True,timeout=args.wall_timeout,
                           pass_fds=(*cache_fds, *performance_fds))
    except subprocess.CalledProcessError:
        # Put the probe's own reason where CTest captures it: the run directory stays on the worker.
        failed = [line for line in (out/'run.log').read_text(errors='replace').splitlines()
                  if '_FAIL' in line or 'FAIL:' in line or 'Assertion' in line]
        if not failed:
            failed = (out/'run.log').read_text(errors='replace').splitlines()[-15:]
        print('PROBE FAILURE (from run.log):', *failed[-20:], sep='\n', file=sys.stderr)
        raise
if cache_reader is not None:
    cache_reader.close()
run_lines = (out/'run.log').read_text(errors='replace').splitlines()
if args.human_harvester_stop_probe:
    passed = [line for line in run_lines if 'HUMAN_HARVESTER_STOP_PASS:' in line]
    if len(passed) != 1:
        raise RuntimeError('Missing or repeated native Human Stop result')
    print(*[line for line in run_lines if 'HUMAN_HARVESTER_STOP_' in line], sep='\n')
    sys.exit(0)
if env.get('BALANCE_FIRST_OPENING_REPLAY'):
    passed = [line for line in run_lines if 'FIRST_OPENING_REPLAY_RESULT:' in line
              and line.endswith('result=pass')]
    if len(passed) != 1:
        raise RuntimeError('Opening checkpoint continuation assertions did not finish exactly once')
    print(*[line for line in run_lines if 'FIRST_OPENING_REPLAY_' in line
            and 'FIRST_OPENING_REPLAY_DIGEST:' not in line], sep='\n')
    sys.exit(0)
if args.fog_honest_probe:
    passed = [line for line in run_lines if 'FOG_HONEST_PASS:' in line]
    if len(passed) != 1:
        raise RuntimeError('Fog-honesty native observations did not finish exactly once')
    print(*[line for line in run_lines if any(marker in line for marker in
        ('FOG_HONEST_CASE:', 'FOG_HONEST_PASS:'))], sep='\n')
    sys.exit(0)
if args.team_knowledge_probe:
    passed = [line for line in run_lines if 'TEAM_KNOWLEDGE_PASS:' in line]
    if len(passed) != 1 or any('TEAM_KNOWLEDGE_FAIL:' in line for line in run_lines):
        raise RuntimeError('Stage 1 native team-knowledge assertions did not finish exactly once')
    print(*[line for line in run_lines if any(marker in line for marker in
        ('TEAM_KNOWLEDGE_CASE:', 'TEAM_KNOWLEDGE_PASS:'))], sep='\n')
    sys.exit(0)
if args.quantbot_mission_knowledge_probe:
    passed = [line for line in run_lines if 'MISSION_KNOWLEDGE_PASS:' in line]
    if (len(passed) != 1 or f'mode={args.quantbot_mission_knowledge_probe}' not in passed[0]
            or any('MISSION_KNOWLEDGE_FAIL:' in line for line in run_lines)):
        raise RuntimeError('Native mission-knowledge assertions did not finish exactly once in the requested mode')
    print(*[line for line in run_lines if any(marker in line for marker in
        ('MISSION_KNOWLEDGE_CASE:', 'MISSION_KNOWLEDGE_PASS:'))], sep='\n')
    sys.exit(0)
for enabled, prefix in ((args.harvester_knowledge_probe, 'HARVESTER_KNOWLEDGE'),
                        (args.air_knowledge_probe, 'AIR_KNOWLEDGE'),
                        (args.palace_placement_knowledge_probe, 'PALACE_PLACEMENT_KNOWLEDGE'),
                        (args.damage_knowledge_probe, 'DAMAGE_KNOWLEDGE'),
                        (args.build_knowledge_probe, 'BUILD_KNOWLEDGE'),
                        (args.city_knowledge_probe, 'CITY_KNOWLEDGE'),
                        (args.support_knowledge_probe, 'SUPPORT_KNOWLEDGE'),
                        (args.objective_knowledge_probe, 'OBJECTIVE_KNOWLEDGE')):
    if not enabled:
        continue
    passed = [line for line in run_lines if prefix + '_PASS:' in line]
    if len(passed) != 1 or any(prefix + '_FAIL:' in line for line in run_lines):
        raise RuntimeError(prefix + ' native assertions did not finish exactly once')
    print(*[line for line in run_lines if prefix + '_CASE:' in line or prefix + '_PASS:' in line], sep='\n')
    sys.exit(0)
if args.rush_wave_defence_probe:
    passed = [line for line in run_lines if 'RUSH_WAVE_PASS:' in line]
    if len(passed) != 1:
        raise RuntimeError('Wave-defence native assertions did not finish exactly once')
    print(*[line for line in run_lines if any(marker in line for marker in
        ('RUSH_WAVE_CASE:', 'RUSH_WAVE_PASS:'))], sep='\n')
    sys.exit(0)
if args.anti_rush_probe:
    mcv_group = os.environ.get('BALANCE_MCV_RUSH_PROBE')
    if mcv_group:
        marker = 'MCV_RUSH_NATIVE_PASS: group=' + mcv_group
        passed = [line for line in run_lines if line.strip().endswith(marker)]
        if len(passed) != 1:
            raise RuntimeError('Native MCV ' + mcv_group + ' assertions did not finish exactly once')
        for line in run_lines:
            if 'MCV_RUSH_CASE:' in line or line.strip().endswith(marker):
                print(line)
        sys.exit(0)
    passed = [line for line in run_lines if 'ANTI_RUSH_PASS:' in line]
    if len(passed) != 1:
        raise RuntimeError('Anti-rush real-path activation/completion assertions did not finish exactly once')
    print(*[line for line in run_lines if any(marker in line for marker in
        ('ANTI_RUSH_CASE:', 'FIRST_WAVE_CASE:', 'ANTI_RUSH_PASS:'))], sep='\n')
    sys.exit(0)
if args.city_lessons_probe:
    for line in run_lines:
        marker = line.find('CITY_LESSONS_PROBE:')
        if marker >= 0:
            print(line[marker:])
results = [line for line in run_lines if 'CAMPAIGN_BALANCE_RESULT:' in line]
if len(results) != 1: raise RuntimeError('Missing campaign result.')
if args.stuck_build_probe:
    # The probe house's AI_STUCK_BUILD lines: the off arm counted the hold, the on arm cancelled it once.
    passed = [line for line in run_lines if 'STUCK_BUILD_PASS:' in line]
    house = passed[0].split('house=', 1)[1].split()[0] if len(passed) == 1 else None
    stuck = [line[line.find('AI_STUCK_BUILD:'):] for line in run_lines
             if 'AI_STUCK_BUILD:' in line and f' house={house} ' in line]
    print(*stuck, sep='\n')
    held_off = [line for line in stuck if 'event=held' in line and 'switch=0' in line]
    cancelled = [line for line in stuck if 'event=cancelled' in line and 'freed=1' in line]
    if house is None or len(held_off) != 1 or len(cancelled) != 1:
        raise RuntimeError(f'Expected one counted off-arm hold and one cancel, got {stuck}')
if args.human_stuck_build_probe:
    # One cancel, of the probe house's Silo, after the human timeout, refunded in full.
    print(*[line[line.find('HUMAN_STUCK_BUILD'):] for line in run_lines if 'HUMAN_STUCK_BUILD' in line], sep='\n')
    passed = [line for line in run_lines if 'HUMAN_STUCK_BUILD_PASS:' in line]
    stuck = [line for line in run_lines if 'HUMAN_STUCK_BUILD_STUCK:' in line]
    cancelled = [dict(part.split('=', 1) for part in line.split('HUMAN_STUCK_BUILD:', 1)[1].split() if '=' in part)
                 for line in run_lines if 'HUMAN_STUCK_BUILD:' in line]
    if len(passed) != 1 or len(stuck) != 1 or len(cancelled) != 1:
        raise RuntimeError(f'Expected one pass and exactly one human cancel, got {len(passed)} and {cancelled}')
    pass_fields = dict(part.split('=', 1) for part in passed[0].split('HUMAN_STUCK_BUILD_PASS:', 1)[1].split())
    stuck_fields = dict(part.split('=', 1) for part in stuck[0].split('HUMAN_STUCK_BUILD_STUCK:', 1)[1].split()
                        if '=' in part and not part.startswith('message'))
    cancel = cancelled[0]
    refund = int(cancel['refund'])
    if (cancel['event'] != 'cancelled' or cancel['house'] != pass_fields['house'] or cancel['item'] != stuck_fields['cancelled']
            or cancel['wait_s'] != pass_fields['timeout_s'] or int(pass_fields['timeout_s']) != 3 * int(pass_fields['ai_timeout_s'])
            or refund <= 0 or refund != int(stuck_fields['price'])
            # Credits are whole-credit roundings of fixed-point pools.
            or abs(int(cancel['credits_after']) - int(cancel['credits_before']) - refund) > 1
            or cancel['next_item'] != stuck_fields['next']):
        raise RuntimeError(f'The human cancel is wrong: {cancel} (pass {pass_fields}, stuck {stuck_fields})')
def probe_house_lines(marker, pass_marker):
    """The probe house's `marker` lines, the house read from its single `pass_marker` line."""
    passed = [line for line in run_lines if pass_marker in line]
    house = passed[0].split('house=', 1)[1].split()[0] if len(passed) == 1 else None
    lines = [line[line.find(marker):] for line in run_lines if marker in line and f' house={house} ' in line]
    print(*[line for line in run_lines if pass_marker in line or marker.rstrip(':') + '_CASE:' in line], sep='\n')
    print(*lines, sep='\n')
    return house, lines
if args.parallel_yards_probe:
    # Three yards ordered for income and one for the backlog; the three income yards deployed at home, all
    # beyond the base rules' target.
    house, lines = probe_house_lines('PARALLEL_YARDS:', 'PARALLEL_YARDS_PASS:')
    ordered = [line for line in lines if 'event=ordered' in line]
    deployed = [line for line in lines if 'event=deployed' in line]
    if (house is None or len(ordered) != 4 or len(deployed) != 3
            or any(' home=1 ' not in line or ' beyond=1 ' not in line for line in deployed)):
        raise RuntimeError(f'Expected four ordered and three home, beyond-target deployments, got {lines}')
if args.rock_expansion_probe:
    # Each trigger fired once. Two colonists went for zone room alone, each founding a colony of its own: one on
    # the far end of the city's own formation (case own_formation), then one to the free formation (case D),
    # whose colony took the city's zones.
    house, lines = probe_house_lines('ROCK_EXPANSION:', 'ROCK_EXPANSION_PASS:')
    events = {name: [line for line in lines if f'event={name} ' in line]
              for name in ('due', 'sent', 'deployed', 'placed')}
    reasons = sorted(line.split('reason=', 1)[1].split()[0] for line in events['due'])
    def field(line, name):
        found = re.search(rf'(?:^|\s){name}=(\S+)', line)
        return found.group(1) if found else None
    own_site = [field(line, 'site') for line in run_lines if 'ROCK_EXPANSION_CASE: case=own_formation ' in line]
    colony = [field(line, 'colony') for line in run_lines if 'ROCK_EXPANSION_PASS:' in line]
    deployed_at = [f"{field(line, 'x')},{field(line, 'y')}" for line in events['deployed']]
    if (house is None or reasons != ['no_zone_site', 'zone_stall']
            or len(events['sent']) != 2 or any(' own=1 ' not in line for line in events['sent'])
            or len(events['deployed']) != 2 or any(' own=1 ' not in line for line in events['deployed'])
            or len(own_site) != 1 or len(colony) != 1 or deployed_at != [own_site[0], colony[0]]
            or not any(' zone=1 ' in line and ' own=1 ' in line
                       and f"{field(line, 'colony_x')},{field(line, 'colony_y')}" == colony[0]
                       for line in events['placed'])):
        raise RuntimeError(f'Expected both triggers, two own colonists (own formation, then the free formation) '
                           f'and a zoned colony, got {lines}')
if args.plan_building_probe:
    # The probe house's AI_PLAN lines: none in the off arm; the plan made on the plot, adopted after the
    # disk load and built there (AI_PLACED plan=1); a look-ahead plan, if the AI made one, made behind it.
    passed = [line[line.find('PLAN_BUILDING_PASS:'):] for line in run_lines if 'PLAN_BUILDING_PASS:' in line]
    off = [index for index, line in enumerate(run_lines) if 'PLAN_BUILDING_OFF:' in line]
    if len(passed) != 1 or len(off) != 1: raise RuntimeError('Expected one PLAN_BUILDING_OFF and one PLAN_BUILDING_PASS line')
    fields = dict(part.split('=', 1) for part in passed[0].split()[1:] if '=' in part)
    house, plot, ahead = fields['house'], f" x={fields['x']} y={fields['y']} ", f" x={fields['ahead_x']} y={fields['ahead_y']} "
    plans = [(index, line[line.find('AI_PLAN:'):]) for index, line in enumerate(run_lines)
             if 'AI_PLAN:' in line and f' house={house} ' in line]
    print(run_lines[off[0]][run_lines[off[0]].find('PLAN_BUILDING_OFF:'):], passed[0], *[line for _, line in plans], sep='\n')
    def events(event, where): return [line for _, line in plans if f' event={event} ' in line and where in line]
    placed = [line for line in run_lines if 'AI_PLACED:' in line and f' house={house} ' in line and plot in line
              and ' plan=1 ' in line]
    if any(index < off[0] for index, _ in plans):
        raise RuntimeError('The off arm planned')
    if not events('planned', plot) or not events('adopted', plot) or not events('built', plot) or not placed \
            or (fields['ahead_item'] != '0' and not events('planned', ahead + 'queue=1 ')):
        raise RuntimeError(f'Expected the plan made, adopted and built (and any look-ahead plan), got {plans} {placed}')
if args.infantry_lanes_probe:
    print(*[line for line in run_lines if any(marker in line for marker in
           ('INFANTRY_LANES_FIXTURE:', 'INFANTRY_LANES_ARM:', 'INFANTRY_LANES_CASE:'))], sep='\n')
if args.garrison_military_cap_probe:
    print(*[line for line in run_lines if any(marker in line for marker in
           ('GARRISON_MILITARY_CAP_ARM:', 'GARRISON_MILITARY_CAP_CASE:'))], sep='\n')
if args.plan_services_probe:
    print(*[line[line.find('PLAN_SERVICES'):] for line in run_lines if 'PLAN_SERVICES' in line], sep='\n')
    if sum('PLAN_SERVICES_PASS:' in line for line in run_lines) != 1 or any('PLAN_SERVICES_FAIL:' in line for line in run_lines):
        raise RuntimeError('Expected one PLAN_SERVICES_PASS line and no failure')
if args.silo_recovery_probe:
    print(*[line for line in run_lines if 'SILO_RECOVERY_' in line or 'STORAGE_RECOVERY:' in line], sep='\n')
if args.plane_spam_probe:
    print(*[line for line in run_lines if any(marker in line for marker in
           ('PLANE_SPAM_PROBE_', 'CITY_PLANE_SPAM:', 'CITY_PLANE_SPAM_HELD:'))], sep='\n')
if args.strict_squads_probe:
    def squad_fields(line, marker):
        return dict(part.split('=', 1) for part in line.split(marker, 1)[1].split() if '=' in part)
    active = None
    cases = {}
    singles = []
    exceptions = []
    squad_orders = 0
    deliveries = {}
    rate_cycles = {}
    for line in run_lines:
        if 'STRICT_SQUADS_BEGIN:' in line:
            active = squad_fields(line, 'STRICT_SQUADS_BEGIN:')
            if active['case'] in cases:
                raise RuntimeError('Repeated strict-squad case')
            cases[active['case']] = active
        elif 'STRICT_SQUADS_END:' in line:
            active = None
        elif 'INFANTRY_DELIVERY:' in line and active is not None:
            fields = squad_fields(line, 'INFANTRY_DELIVERY:')
            if fields.get('house') == active['house']:
                if int(fields['men']) <= 0 or fields['men'] != fields['expected']:
                    raise RuntimeError('Strict squad output contains a short actual factory delivery')
                name = active['case']
                deliveries[name] = deliveries.get(name, 0) + int(fields['men'])
        elif 'STRICT_SQUADS_RATE:' in line:
            fields = squad_fields(line, 'STRICT_SQUADS_RATE:')
            rate_cycles[fields['case']] = int(fields['cycles'])
        elif 'INFANTRY_ORDER:' in line and active is not None and active['strict'] == '1':
            fields = squad_fields(line, 'INFANTRY_ORDER:')
            if fields.get('ai') == '1' and fields.get('squad_offered') == '1':
                key = (active['case'], *(fields[k] for k in ('house', 'builder', 'item', 'cycle')))
                if fields['item'] in ('32', '44'):
                    singles.append(key)
                elif fields['item'] in ('46', '47'):
                    squad_orders += 1
        elif 'INFANTRY_SQUAD_POLICY:' in line:
            fields = squad_fields(line, 'INFANTRY_SQUAD_POLICY:')
            if fields.get('event') != 'emergency_single':
                continue
            if active is None or active['case'] != 'real_air_emergency' or fields.get('item') != '44':
                raise RuntimeError('A non-emergency strict-squad case used a single exception')
            if (int(fields['hostile_aircraft']) <= 0 or fields.get('air_engaged') != '1' or fields['wait_seconds'] != '3'
                    or int(fields['credits']) < int(fields['price'])
                    or int(fields['credits']) + int(fields['forecast_credits']) >= int(fields['squad_price'])):
                raise RuntimeError('Single exception has no genuine air/cash/three-second forecast evidence')
            exceptions.append((active['case'], *(fields[k] for k in ('house', 'builder', 'item', 'cycle'))))
    violations = [key for key in singles if key not in exceptions]
    if len(cases) != 9 or not squad_orders or violations or len(exceptions) != 1 or any(key not in singles for key in exceptions):
        raise RuntimeError(f'Strict squad assertions failed: cases={len(cases)}, squads={squad_orders}, '
                           f'ordinary singles={violations}, exceptions={exceptions}')
    for family in ('soldier', 'trooper'):
        off, on = family + '_rate_off', family + '_rate_on'
        if (rate_cycles.get(off, 0) <= 0 or rate_cycles.get(on) != rate_cycles[off]
                or deliveries.get(off, 0) <= 0 or deliveries.get(on, 0) < deliveries[off]):
            raise RuntimeError(f'{family} actual delivered men/minute fell: OFF={deliveries.get(off)}, ON={deliveries.get(on)}')
        minutes = rate_cycles[off] * 0.016 / 60
        print(f'STRICT_SQUADS_DELIVERED_RATE: family={family} off_men={deliveries[off]} on_men={deliveries[on]} '
              f'minutes={minutes:.3f} off_per_min={deliveries[off]/minutes:.3f} on_per_min={deliveries[on]/minutes:.3f}')
    if (deliveries.get('soldier_save_and_premium') != 6 or deliveries.get('trooper_save_and_premium') != 6
            or deliveries.get('real_air_emergency') != 1 or deliveries.get('permitted_capture_squads', 0) < 3
            or deliveries.get('producer_tech_boundary') != 4):
        raise RuntimeError(f'Strict squad boundary cases did not deliver their real purchased men: {deliveries}')
    print(*[line for line in run_lines if any(marker in line for marker in
           ('STRICT_SQUADS_RATE:', 'STRICT_SQUADS_CASE:'))], sep='\n')
    print(f'STRICT_SQUADS_ASSERT: cases={len(cases)} squad_orders={squad_orders} ordinary_singles=0 '
          f'counted_emergency_singles={len(exceptions)} passed=1')
if args.repair_capacity_probe:
    placements = [dict(part.split('=', 1) for part in line.split('REPAIR_CAPACITY_PLACEMENT:', 1)[1].split()
                       if '=' in part)
                  for line in run_lines if 'REPAIR_CAPACITY_PLACEMENT:' in line]
    if len(placements) != 1:
        raise RuntimeError('Repair capacity needs exactly one real expansion placement.')
    placement = {key: int(value) for key, value in placements[0].items()}
    receipts = []
    for trace in (out/'profile').rglob('events.jsonl'):
        with trace.open() as lines:
            for line in lines:
                row = json.loads(line)
                if row['event'] in ('production_order', 'placement_request', 'placement_result'):
                    receipts.append(row)
    orders = [row for row in receipts if row['event'] == 'production_order'
              and row['data'].get('rule') == 'probe_backlog' and row['data'].get('accepted') == 1]
    if (len(orders) != 1 or orders[0]['data'].get('builder') != placement['builder']
            or orders[0]['data'].get('item') != placement['item']
            or orders[0]['data'].get('queue_before') != 0 or orders[0]['data'].get('queue_after') != 1
            or orders[0]['data'].get('quoted_price', 0) <= 0):
        raise RuntimeError('Repair expansion has no unique paid order from its accepted construction yard.')
    order = orders[0]
    placement_receipts = [row for row in receipts if row['event'] == 'placement_result' and row['data'].get('success') == 1
               and row['player'] == order['player'] and row['house'] == order['house']
               and order['cycle'] <= row['cycle'] <= placement['cycle']
               and all(row['data'].get(key) == placement[key] for key in ('builder', 'item', 'x', 'y'))]
    if len(placement_receipts) != 1:
        raise RuntimeError("Repair expansion site does not match its accepted builder's successful placement receipt.")
    requests = [row for row in receipts if row['event'] == 'placement_request'
                and row['player'] == order['player'] and row['house'] == order['house']
                and row['cycle'] == placement_receipts[0]['cycle']
                and all(row['data'].get(key) == placement[key] for key in ('builder', 'item', 'x', 'y'))]
    if len(requests) != 1:
        raise RuntimeError('Repair expansion has no matching real placement command.')
if args.expect_digest:
    digests = [dict(part.split('=', 1) for part in line.split('PROBE_DIGEST:', 1)[1].split() if '=' in part)
               for line in run_lines if 'PROBE_DIGEST:' in line and 'final=1' in line]
    if len(digests) != 1 or digests[0].get('digest') != args.expect_digest:
        raise RuntimeError(f'Final simulation digest differs: expected {args.expect_digest}, got {digests}')
events = None if args.no_ai_telemetry else next((out/'profile').rglob('events.jsonl'))
metadata, attacks, final = None, [], []
for line in events.open() if events else ():
    row = json.loads(line)
    if row['event'] == 'session_start': metadata = row['data']
    if row['event'] == 'ground_hunt': attacks.append(row)
    if row['event'] == 'game_summary': final.append(row)
    # The pressure fixture switches difficulty in-engine and checks each tier itself.
    # Otherwise use the sending controller's recorded bounds, not the CLI enemy
    # difficulty: an AI-only campaign also has a player-side QuantBot. Negative
    # bounds mean unlimited (Brutal), not a cap already exceeded by every wave.
    if not args.pressure_probe and row['event']=='ground_hunt' and row['data'].get('campaign_limited'):
        d=row['data']
        unit_cap, value_cap, budget = d['alliance_unit_cap'], d['alliance_value_cap'], d['attack_budget']
        # Caps apply to this dispatch. Surviving units from older waves are
        # deliberately allowed alongside it after the repeat timer expires.
        if ((unit_cap >= 0 and max(d['members'], d['alliance_units']) > unit_cap)
                or (value_cap >= 0 and max(d['value'], d['alliance_value']) > value_cap)
                or (budget >= 0 and d['alliance_value'] > budget)):
            raise RuntimeError('Automatic campaign force exceeded its wave budget')
with binary.open('rb') as probe_stream:
    probe_hash = hashlib.sha256()
    for block in iter(lambda: probe_stream.read(1024 * 1024), b''):
        probe_hash.update(block)
summary = {'result':results[0],'sourceCommit':source_commit,
           'workingTreeModified':source_modified, 'probeBinaryHash':probe_hash.hexdigest(),
           'sourceFingerprint':source_fingerprint_value,
           'sourceFingerprintError':source_fingerprint_error,
           'metadata':metadata,'attacks':attacks,'final':final,'resolved_roster':roster,
           'enemy_controller':args.enemy_ai,'enemy_difficulty':args.enemy_difficulty,
           'campaign_mode':args.campaign_mode,'reworked':args.reworked,'city_campaign':args.city_campaign,'harvester_limit':args.harvester_limit}
(out/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
print(results[0])
print('Telemetry:',events or 'off (--no-ai-telemetry)')
if args.civ_air_probe:
    air_results = [line for line in (out/'run.log').read_text(errors='replace').splitlines()
                   if 'CIV_AIR_RESULT:' in line]
    if len(air_results) != 1 or 'pass=1 ' not in air_results[0]:
        raise RuntimeError('Early Civ Wars aircraft strike was not defeated with the original core surviving.')
if args.civ_ordinary_gate:
    ordinary_setups = [dict(part.split('=', 1) for part in line.split('CIV_ORDINARY_SETUP:', 1)[1].split()
                           if '=' in part)
                       for line in (out/'run.log').read_text(errors='replace').splitlines()
                       if 'CIV_ORDINARY_SETUP:' in line]
    if (len(ordinary_setups) != 1 or ordinary_setups[0].get('civ_wars') != '0'
            or ordinary_setups[0].get('city_sim') != '1'
            or ordinary_setups[0].get('research_lab') != str(int(args.civ_ordinary_gate == 'research'))):
        raise RuntimeError('Ordinary DuneCity digest control did not execute its configured research option.')

if args.strategy_probe:
    # Mix production (section 3) on further seeds: one 12-minute game per mix is one trajectory, so a
    # fixed mix's lead-slot margin over the Learned game is required on the mean over the seeds
    # (tests/ai/strategy-probe.inc, the note above checkMix).
    margins = defaultdict(list)
    def read_margins(log_path, only_mix=None):
        for line in log_path.read_text(errors='replace').splitlines():
            if 'STRATEGY_PROBE: check=lead_margin' in line:
                fields = dict(part.split('=', 1) for part in line.split('check=lead_margin', 1)[1].split() if '=' in part)
                if only_mix is None or fields['mix'] == only_mix:
                    margins[fields['mix']].append(int(fields['margin_bps']))
    read_margins(out/'run.log')
    for extra, trikes_only in [(seed, False) for seed in extra_seeds] + [(seed, True) for seed in trike_seeds]:
        read_margins(out/f'run-seed{extra}.log', 'TrikeSwarm' if trikes_only else None)
    seeds = 1 + len(extra_seeds)
    weak = []
    for mix, values in sorted(margins.items()):
        mean = sum(values) / len(values)
        print(f'STRATEGY_LEAD_MARGIN: mix={mix} seeds={len(values)} mean_bps={mean:+.0f} '
              + ' '.join(f'{v:+d}' for v in values))
        expected = seeds + (len(trike_seeds) if mix == 'TrikeSwarm' else 0)
        if len(values) != expected or mean < 1:
            weak.append(mix)
    if not margins or weak:
        raise RuntimeError('Strategy probe: the lead slots got no larger share of the built value than in the Learned game '
                           'on the mean over the seeds: ' + (', '.join(weak) or 'no margins logged'))

if args.require_win and 'outcome=won' not in results[0]:
    raise RuntimeError('Full-match acceptance requires victory: ' + results[0])
