#!/usr/bin/env python3
"""Thin synchronous client for the real, test-only DuneCity builder seat (schema 1).

No model SDK or MCP dependency. The native game owns the simulation, authority checks,
plans, queues, turn IDs and retry receipts. This module owns its child and transport.
"""
import argparse
from contextlib import contextmanager
import fcntl
import gzip
import json
import os
from pathlib import Path
import selectors
import shutil
import signal
import subprocess
import sys
import threading
import time
import uuid

ROOT = Path(__file__).resolve().parents[2]


def request_bytes(request):
    """Encode the exact bounded native packet; reject non-JSON numeric values."""
    payload = (json.dumps(request, separators=(',', ':'), allow_nan=False) + '\n').encode()
    if len(payload) > 65536:
        raise ValueError('Request exceeds 64 KiB')
    return payload


def probe_hook_sources(root):
    """Generate private replacements, never edit or recompile the shipped game's sources.

    The normal Both role retains its *full* harvester/army/defence controller. Only its
    build pass and city construction are skipped; the common executor gates also stop
    replacement/placement/upgrade orders from callbacks outside that pass.
    """
    header = '#include "' + (root / 'scenarios/harness/agent-seat-hooks.h').as_posix() + '"\n'
    core = (root / 'src/players/QuantBot.cpp').read_text()
    changes = {
        'build(militaryValue);': 'if (AgentSeat::ownsBuild(this)) fighterPass(); else build(militaryValue);',
        'manageCityBuilding();': 'if (!AgentSeat::ownsBuild(this)) manageCityBuilding();',
        'updateRedevelopmentOrders();': 'if (!AgentSeat::ownsBuild(this)) updateRedevelopmentOrders();',
        'keepParkPassages();': 'if (!AgentSeat::ownsBuild(this)) keepParkPassages();',
        'updateArmyPosture();': 'updateArmyPosture();\n    AgentSeat::commandArmy(this);',
    }
    for old, new in changes.items():
        expected = 2 if old == 'build(militaryValue);' else 1
        if core.count(old) != expected:
            raise RuntimeError('Agent seat QuantBot hook changed: ' + old)
        core = core.replace(old, new)
    damage_hook = 'void QuantBot::onDamage(const ObjectBase* pObject, int damage, Uint32 damagerID) {'
    if core.count(damage_hook) != 1:
        raise RuntimeError('Agent seat damage hook changed')
    core = core.replace(damage_hook, damage_hook + '\n    AgentSeat::damage(this, pObject, damage);')
    decision_hook = 'uint64_t QuantBot::traceDecision(const std::string& event, AITelemetry::Record details) const {'
    if core.count(decision_hook) != 1:
        raise RuntimeError('Agent seat commander observation hook changed')
    core = core.replace(decision_hook, decision_hook + '\n    AgentSeat::commanderDecision(this, event, details);')
    player = (root / 'src/players/Player.cpp').read_text()
    import re
    gates = {
        'doProduceItem': False, 'doCancelItem': False, 'doSetOnHold': False,
        'doSetBuildSpeedLimit': False, 'doBuildRandom': False, 'doPlaceOrder': False,
        'doUpgrade': True, 'doUpgradeScoutpost': True, 'doPlaceStructure': True,
        'doReservePlacement': True, 'doCancelReservation': True, 'doBuyCityAirplane': True,
        'doDeploy': True,
    }
    for name, returns_bool in gates.items():
        pattern = r'((?:void|bool) Player::' + name + r'\([^{}]*\)(?: const)? \{)'
        suffix = '\n    if (AgentSeat::blockBuild(this)) return' + (' false;' if returns_bool else ';')
        player, count = re.subn(pattern, lambda match: match[1] + suffix, player)
        if count != 1:
            raise RuntimeError('Agent seat Player hook changed: ' + name)
    builder = (root / 'src/structures/BuilderBase.cpp').read_text()
    paid_hook = '            if(currentProducedItem == Structure_RepairYard && AITelemetry::log().repairActive())'
    if builder.count(paid_hook) != 1:
        raise RuntimeError('Agent seat production payment hook changed')
    builder = builder.replace(paid_hook,
                              '            AgentSeat::productionPaid(this, (productionProgress - oldProgress).toDouble());\n'
                              + paid_hook)
    for old, new in {
        '        FixPoint totalUpgradePrice = getUpgradeCost();':
            '        const auto seatUpgradeBefore = upgradeProgress;\n        FixPoint totalUpgradePrice = getUpgradeCost();',
        '        if(upgradeProgress >= totalUpgradePrice) {':
            '        AgentSeat::buildingPaid(this, (upgradeProgress - seatUpgradeBefore).toDouble());\n'
            '        if(upgradeProgress >= totalUpgradePrice) {',
        '                    newUnit->getOwner()->informWasBuilt(newUnit);':
            '                    newUnit->getOwner()->informWasBuilt(newUnit);\n'
            '                    AgentSeat::produced(this, newUnit, builtItemID);',
    }.items():
        if builder.count(old) != 1:
            raise RuntimeError('Agent seat production report hook changed: ' + old)
        builder = builder.replace(old, new)
    object_base = (root / 'src/ObjectBase.cpp').read_text()
    reward_hook = '            beneficiary->addCombatReward(credit.rewardItemID, reward);'
    if object_base.count(reward_hook) != 1:
        raise RuntimeError('Agent seat visible combat reward hook changed')
    object_base = object_base.replace(reward_hook, reward_hook +
                                     '\n            AgentSeat::combatReward(beneficiary, credit.rewardItemID, reward, this);')
    removal_hook = 'ObjectBase::~ObjectBase() {'
    if object_base.count(removal_hook) != 1:
        raise RuntimeError('Agent seat removal observation hook changed')
    object_base = object_base.replace(removal_hook, removal_hook + '\n    AgentSeat::objectRemoved(this);')
    starport = (root / 'src/structures/StarPort.cpp').read_text()
    for old, new in {
        '                    currentProductionQueue.emplace_back(itemID,buildItem.price,payment.fromStarting);':
            '                    currentProductionQueue.emplace_back(itemID,buildItem.price,payment.fromStarting);\n'
            '                    AgentSeat::importPaid(this, itemID, payment.total.toDouble());',
        '    newUnit->getOwner()->informWasBuilt(newUnit, false);':
            '    newUnit->getOwner()->informWasBuilt(newUnit, false);\n'
            '    AgentSeat::produced(this, newUnit, currentProductionQueue.front().itemID);',
    }.items():
        if starport.count(old) != 1:
            raise RuntimeError('Agent seat shipment report hook changed: ' + old)
        starport = starport.replace(old, new)
    structure = (root / 'src/structures/StructureBase.cpp').read_text()
    for old, new in {
        '                setHealth(getMaxHealth());\n                repairing = false;':
            '                setHealth(getMaxHealth());\n                repairing = false;\n'
            '                AgentSeat::repairReceipt(this, true);',
        '        } else {\n            repairing = false;\n        }\n    } else if(owner->isAI()':
            '        } else {\n            repairing = false;\n'
            '            AgentSeat::repairReceipt(this, false);\n        }\n    } else if(owner->isAI()',
    }.items():
        if structure.count(old) != 1:
            raise RuntimeError('Agent seat repair receipt hook changed: ' + old)
        structure = structure.replace(old, new)
    return {'QuantBot': header + core, 'Player': header + player, 'BuilderBase': header + builder,
            'ObjectBase': header + object_base, 'StarPort': header + starport, 'StructureBase': header + structure}

def live_native_probes(commands, probes):
    return sum(any(command == probe or command.startswith(probe + ' ') for probe in probes)
               for command in map(str.strip, commands.splitlines()))


@contextmanager
def native_launch(build_dir, results=None):
    # Policy lives beside immutable runtime assets; all owners share its lock.
    policy = Path(build_dir).resolve().parent.parent / 'agent-seat-admission.json'
    if not policy.exists():
        yield
        return
    result_dir = Path(results).resolve() if results is not None else None
    announced = False
    while True:
        with policy.with_suffix('.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            settings = json.loads(policy.read_text())
            if result_dir is not None and any(result_dir.is_relative_to(Path(prefix).resolve())
                                              for prefix in settings.get('defer_results', [])):
                raise RuntimeError('Native launch deferred by owner policy')
            limits = [settings]
            limits.extend(owner for owner in settings.get('owner_limits', [])
                          if result_dir is not None and any(result_dir.is_relative_to(Path(prefix).resolve())
                                                           for prefix in owner['results']))
            commands = subprocess.check_output(['ps', '-axww', '-o', 'command='], text=True)
            for bound in limits:
                live = live_native_probes(commands, bound['probes'])
                if live >= bound['limit']:
                    break
            else:
                # Retain the admission lock through the first native snapshot.
                yield
                return
            if not announced:
                print(f'AGENT_SEAT_WAIT: {live} {bound.get("name", "global")} probes; limit {bound["limit"]}',
                      file=sys.stderr, flush=True)
                announced = True
        # An owner at its quota must not lock out other owners' free slots.
        time.sleep(1)


class NativeTrace:
    """Stream the unchanged native recording to gzip without accumulating game states."""
    def __init__(self, path):
        self.path = Path(path)
        self.read_fd, self.write_fd = os.pipe()
        self.error = None
        self.thread = threading.Thread(target=self._copy)
        self.thread.start()

    def _copy(self):
        try:
            with os.fdopen(self.read_fd, 'rb') as source, gzip.open(self.path, 'wb', compresslevel=1) as target:
                shutil.copyfileobj(source, target, length=65536)
        except OSError as error:
            self.error = error

    def release_writer(self):
        if self.write_fd is not None:
            os.close(self.write_fd)
            self.write_fd = None

    def finish(self):
        self.release_writer()
        self.thread.join()
        if self.error is not None:
            raise OSError('Native trace recording failed: ' + str(self.path)) from self.error


def trace_path(directory):
    directory = Path(directory)
    compressed, plain = directory / 'turns.jsonl.gz', directory / 'turns.jsonl'
    if compressed.exists() and plain.exists() and (directory / 'score.json').exists():
        if json.loads((directory / 'score.json').read_text()).get('run', {}).get('native_trace') == plain.name:
            return plain
    return compressed if compressed.exists() else plain


def open_trace(directory):
    """Read current compressed recordings and historical uncompressed evidence."""
    path = trace_path(directory)
    return gzip.open(path, 'rt') if path.suffix == '.gz' else path.open()


def trace_rows(directory):
    with open_trace(directory) as stream:
        for line in stream:
            yield json.loads(line)


class NativeShutdownError(RuntimeError):
    """Backend teardown failed after the native end acknowledgement was received."""
    def __init__(self, message, final_state):
        super().__init__(message)
        self.final_state = final_state


FRAME_WIDTH, FRAME_HEIGHT = 960, 640  # The native spectator capture size, raw RGBA.


class FrameTap:
    """Drains the spectator frames and keeps only the newest; the game blocks on a full pipe."""
    def __init__(self, read_fd):
        self.lock = threading.Lock()
        self.count, self.frame = 0, None
        threading.Thread(target=self._drain, args=(read_fd,), name='agent-seat-frames', daemon=True).start()

    def _drain(self, read_fd):
        size = FRAME_WIDTH * FRAME_HEIGHT * 4
        with open(read_fd, 'rb', buffering=0) as stream:
            while True:
                frame = bytearray(size)  # A published frame is never written again.
                view, got = memoryview(frame), 0
                while got < size:
                    read = stream.readinto(view[got:])
                    if not read:
                        return
                    got += read
                with self.lock:
                    self.count, self.frame = self.count + 1, frame

    def latest(self):
        with self.lock:
            return self.count, self.frame


class Game:
    def __init__(self, build_dir, results, *, preset='builder', seed=42, minutes=5,
                 mod='vanilla', level=4, fog=False, credit_floor=500, timeout=180,
                 extra_args=(), skirmish=None, custom_map=None, house='harkonnen',
                 partner_difficulty='hard', enemy_difficulty='easy', swap_starts=False,
                 scenario_sides=None, enemy_style=None, observer=False, versus=False,
                 opponent_preset='builder', compact_log=False, game_options=None, informed=False,
                 loss_on_last_building=False, realtime=None, spectate=False, video_stride=None):
        if preset not in ('builder', 'none', 'scripted-rusher'):
            raise ValueError('Preset must be builder, none or research-only scripted-rusher')
        if opponent_preset not in ('builder', 'none'):
            raise ValueError('Opponent preset must be builder or none')
        if preset == 'scripted-rusher' and (observer or versus or not fog or credit_floor != 0):
            raise ValueError('Research-only scripted-rusher requires fog, zero credit floor and a primary non-observer/non-versus seat')
        if informed not in (0, 1, 2):  # False/True are revisions 0 and 1
            raise ValueError('Informed seat revision must be 0 (off), 1 or 2')
        if informed and (preset != 'builder' or not observer or versus):
            raise ValueError('Informed army directives require the single observer builder seat')
        if loss_on_last_building and versus:
            raise ValueError('The last-building loss rule needs a single seat')
        if realtime is not None and not 0.25 <= realtime <= 8:
            raise ValueError('Real-time speed must be 0.25..8')
        if realtime is not None and (versus or informed):
            raise ValueError('Real time needs the single builder seat, not versus or informed')
        if versus:
            if not (skirmish or custom_map) or scenario_sides:
                raise ValueError('Versus requires a two-house skirmish or custom map without a roster override')
            if partner_difficulty != enemy_difficulty:
                raise ValueError('Versus requires the same QuantBot difficulty for both armies')
            if fog:
                raise ValueError('The versus 0.x suite uses fog off; fog evaluation is separate')
            if enemy_style or os.environ.get('BALANCE_HOUSE_STYLES'):
                raise ValueError('Versus requires identical, unmodified QuantBot commanders')
        if skirmish and custom_map:
            raise ValueError('Choose one skirmish specification or custom map')
        if enemy_style and not (skirmish or custom_map):
            raise ValueError('Enemy-only styles require a two-sided skirmish match')
        if enemy_style and os.environ.get('BALANCE_HOUSE_STYLES'):
            raise ValueError('Enemy-only style cannot be mixed with inherited house overrides')
        match_args = []
        if skirmish or custom_map:
            if house not in ('harkonnen', 'atreides'):
                raise ValueError('Seat matches currently control Harkonnen or Atreides')
            if scenario_sides:
                sides = scenario_sides.split(',')
            else:
                house_id = 0 if house == 'harkonnen' else 1
                other_id = 1 - house_id
                sides = [f'{house_id}:1:qBot{partner_difficulty.title()}',
                         f'{other_id}:2:qBot{enemy_difficulty.title()}']
            if swap_starts:
                sides.reverse()
            match_args = ['--scenario', '--scenario-sides', ','.join(sides),
                          '--skirmish' if skirmish else '--custom-map',
                          str(skirmish or Path(custom_map).resolve())]
        self.game_id = uuid.uuid4().hex
        self.turn_id = 0
        self.timeout = timeout
        self.closed = False
        self.frames = None
        self.results = Path(results).resolve()
        self.results.mkdir(parents=True, exist_ok=True)
        with native_launch(build_dir, self.results):
            self.log = (self.results / 'launcher.log').open('wb')
            self.command = [sys.executable, str(ROOT / 'scenarios/harness/run-campaign-balance.py'),
                            '--build-dir', str(Path(build_dir).resolve()), '--output-dir', str(self.results / 'game'),
                            '--agent-seat', preset, *(('--viewport', '960x640') if spectate else ('--headless-assets',)),
                            '--house', house,
                            '--seed', str(seed), '--minutes', str(minutes), '--mod', mod, '--level', str(level),
                            '--partner-difficulty', partner_difficulty, '--enemy-difficulty', enemy_difficulty,
                            '--wall-timeout', '0', *match_args, *extra_args,
                            *(('--game-options', str(Path(game_options).resolve())) if game_options else ())]
            native_read, self.write_fd = os.pipe()
            self.read_fd, native_write = os.pipe()
            self.buffer = b''
            self.selector = selectors.DefaultSelector()
            self.selector.register(self.read_fd, selectors.EVENT_READ)
            self.trace = NativeTrace(self.results / 'turns.jsonl.gz') if compact_log else None
            log_fds = (self.trace.write_fd,) if self.trace else ()
            self.env = dict(os.environ, AGENT_SEAT_GAME_ID=self.game_id,
                            AGENT_SEAT_READ_FD=str(native_read), AGENT_SEAT_WRITE_FD=str(native_write),
                            AGENT_SEAT_FOG=str(int(fog)), AGENT_SEAT_CREDIT_FLOOR=str(credit_floor),
                            AGENT_SEAT_LOG=f'/dev/fd/{self.trace.write_fd}' if self.trace else str(self.results / 'turns.jsonl'))
            if self.trace:
                self.env['AGENT_SEAT_LOG_FD'] = str(self.trace.write_fd)
            self.env.pop('MINIMAX_API_KEY', None)
            if versus:
                self.env.update(AGENT_SEAT_VERSUS='1', AGENT_SEAT_OPPONENT_PRESET=opponent_preset)
            elif observer:
                self.env['AGENT_SEAT_OBSERVER'] = '1'
            self.env.pop('AGENT_SEAT_INFORMED', None)
            if informed:
                self.env['AGENT_SEAT_INFORMED'] = str(int(informed))
            self.env.pop('AGENT_SEAT_LOSS_ON_LAST_BUILDING', None)
            if loss_on_last_building:
                self.env['AGENT_SEAT_LOSS_ON_LAST_BUILDING'] = '1'
            if enemy_style:
                self.env['BALANCE_HOUSE_STYLES'] = f'{1 if house == "harkonnen" else 0}={enemy_style}'
            for key in ('AGENT_SEAT_REALTIME', 'AGENT_SEAT_VIDEO', 'AGENT_SEAT_VIDEO_FD', 'AGENT_SEAT_VIDEO_STRIDE'):
                self.env.pop(key, None)
            if realtime is not None:
                self.env['AGENT_SEAT_REALTIME'] = str(float(realtime))
            if video_stride is not None:
                self.env['AGENT_SEAT_VIDEO_STRIDE'] = str(video_stride)
            frame_read, frame_fds = None, ()
            if spectate:
                frame_read, frame_write = os.pipe()
                frame_fds = (frame_write,)
                self.env.update(AGENT_SEAT_VIDEO=f'/dev/fd/{frame_write}', AGENT_SEAT_VIDEO_FD=str(frame_write))
            try:
                try:
                    self.process = subprocess.Popen(self.command, env=self.env, stdout=self.log, stderr=self.log,
                                                    pass_fds=(native_read, native_write, *log_fds, *frame_fds),
                                                    start_new_session=True)
                finally:
                    os.close(native_read)
                    os.close(native_write)
                    for fd in frame_fds:
                        os.close(fd)
                    if self.trace:
                        self.trace.release_writer()
                if frame_read is not None:
                    # The first frame is written before the first state, so draining starts now.
                    self.frames, frame_read = FrameTap(frame_read), None
                self.state = self._read()
                if self.state.get('game_id') != self.game_id:
                    raise RuntimeError('Native game did not acknowledge the requested seat')
                if realtime is not None and self.request('get_capabilities').get('realtime_speed') != float(realtime):
                    raise RuntimeError('Native probe does not support real-time play')
            except BaseException:
                if frame_read is not None:
                    os.close(frame_read)
                self.close()
                raise

    def _read(self):
        deadline = time.monotonic() + self.timeout
        while b'\n' not in self.buffer:
            left = deadline - time.monotonic()
            if left <= 0 or not self.selector.select(left):
                raise TimeoutError(f'Game transport timed out; diagnostics: {self.results / "launcher.log"}')
            chunk = os.read(self.read_fd, 65536)
            if not chunk:
                raise RuntimeError(f'Game transport closed; diagnostics: {self.results / "launcher.log"}')
            self.buffer += chunk
            if len(self.buffer) > 4 * 1024 * 1024:
                raise RuntimeError('Game reply exceeds 4 MiB')
        line, self.buffer = self.buffer.split(b'\n', 1)
        return json.loads(line)

    def request(self, method, *, turn_id=None, **parameters):
        if self.closed:
            raise RuntimeError('Game is closed')
        request = dict(schema=1, method=method, game_id=self.game_id,
                       turn_id=self.turn_id if turn_id is None else turn_id, **parameters)
        payload = request_bytes(request)
        # A single request/response stream, deliberately not safe for concurrent callers.
        view = memoryview(payload)
        while view:
            written = os.write(self.write_fd, view)
            view = view[written:]
        response = self._read()
        if 'error' in response:
            raise ValueError(response['error'])
        if 'cycle' in response and response.get('turn_id', -1) >= self.turn_id:
            self.state = response
            self.turn_id = response['turn_id']
        return response

    def get_state(self, **kwargs):
        return self.request('get_state', **kwargs)

    def send_orders(self, orders, **kwargs):
        return self.request('send_orders', orders=orders, **kwargs)

    def advance(self, seconds=30, **kwargs):
        return self.request('advance', seconds=seconds, **kwargs)

    def advance_cycles(self, cycles, **kwargs):
        return self.request('advance', cycles=cycles, **kwargs)

    def peek(self):
        """Real time: a current state that leaves the alert window open for the next decision."""
        return self.request('get_state', peek=True)

    def announce(self, text, item=None):
        """One line in the game's chat panel for a spectator; display only, recorded in the trace."""
        return self.request('announce', text=text, **({} if item is None else dict(item=item)))

    def _wait_for_exit(self):
        try:
            self.process.wait(timeout=self.timeout)
        except subprocess.TimeoutExpired as error:
            raise NativeShutdownError(
                f'Native shutdown exceeded {self.timeout}s after end acknowledgement; see {self.results / "launcher.log"}',
                self.state) from error
        if self.process.returncode:
            raise NativeShutdownError(
                f'Game exited {self.process.returncode} after end acknowledgement; see {self.results / "launcher.log"}',
                self.state)

    def end_game(self):
        if self.closed:
            return self.state
        try:
            self.state = self.request('end_game')
            self._wait_for_exit()
            return self.state
        finally:
            self.close()

    def close(self):
        if self.closed:
            return
        self.closed = True
        # A crashed launcher can leave the native child holding the recording pipe.
        if hasattr(self, 'process'):
            try:
                os.killpg(self.process.pid, signal.SIGTERM)
            except (ProcessLookupError, PermissionError):
                pass
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                pass
            try:
                os.killpg(self.process.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                pass
            self.process.wait()
        self.selector.close()
        os.close(self.read_fd)
        os.close(self.write_fd)
        self.log.close()
        if self.trace:
            self.trace.finish()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


class VersusGame(Game):
    """One paused native match, with two isolated builder views and a paired submit."""
    def __init__(self, build_dir, results, *, opponent_preset='builder', **kwargs):
        super().__init__(build_dir, results, versus=True, opponent_preset=opponent_preset, **kwargs)
        if self.state.get('mode') != 'versus' or len(self.state.get('seats', [])) != 2:
            self.close()
            raise RuntimeError('Native probe does not support the requested two-seat arena')

    def send_orders(self, seats, **kwargs):
        return self.request('send_orders', seats=seats, **kwargs)


def arguments(parser):
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build-int')
    parser.add_argument('--results', type=Path, required=True)
    parser.add_argument('--preset', choices=('builder', 'none', 'scripted-rusher'), default='builder')
    parser.add_argument('--seed', type=int, default=42)
    parser.add_argument('--minutes', type=int, default=5)
    parser.add_argument('--mod', default='vanilla')
    parser.add_argument('--level', type=int, choices=range(1, 10), default=4)
    parser.add_argument('--fog', action=argparse.BooleanOptionalAction, default=False)
    parser.add_argument('--observer', action='store_true', help='Use the test-only houseless observer; authorize building as the own QuantBot')
    parser.add_argument('--plain-trace', action='store_true', help='Record legacy uncompressed turns.jsonl for external consumers')
    parser.add_argument('--credit-floor', type=int, default=500)
    parser.add_argument('--timeout', type=int, default=180)
    parser.add_argument('--prebuilt-probe', type=Path, help='Reuse an explicitly pinned native seat probe')
    maps = parser.add_mutually_exclusive_group()
    maps.add_argument('--skirmish', help='Ordinary Random Skirmish key=value specification; see run-campaign-balance.py')
    maps.add_argument('--custom-map', type=Path, help='A two-slot ordinary skirmish map')
    parser.add_argument('--house', choices=('harkonnen', 'atreides'), default='harkonnen')
    parser.add_argument('--partner-difficulty', choices=('easy', 'medium', 'hard', 'brutal'), default='hard')
    parser.add_argument('--enemy-difficulty', choices=('easy', 'medium', 'hard', 'brutal'), default='easy')
    parser.add_argument('--swap-starts', action='store_true', help='Reverse the two map-slot assignments')
    parser.add_argument('--scenario-sides', help='Explicit house:team:class roster, including every named custom-map house')
    parser.add_argument('--enemy-style', help='QuantBot INI play-style overlay on the opposing house only; never on the builder commander')
    parser.add_argument('--game-options', type=Path, help='Frozen [Game Options] INI applied to the match')
    parser.add_argument('--informed', nargs='?', type=int, choices=(1, 2), const=1, default=0,
                        help='Informed benchmark seat revision (bare = 1): 1 = army attack/retreat/auto, '
                             '2 = army attack only; enemy unit rows and the engine catalog')
    parser.add_argument('--loss-on-last-building', action='store_true',
                        help='The seat loses as soon as its last building other than walls and parks is destroyed, '
                             'even with units left')


def game_from_args(args, **extra):
    return Game(args.build_dir, args.results, preset=args.preset, seed=args.seed,
                minutes=args.minutes, mod=args.mod, level=args.level, fog=args.fog,
                credit_floor=args.credit_floor, timeout=args.timeout,
                extra_args=['--prebuilt-probe', str(args.prebuilt_probe)] if args.prebuilt_probe else (),
                skirmish=args.skirmish, custom_map=args.custom_map, house=args.house,
                partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
                swap_starts=args.swap_starts, scenario_sides=args.scenario_sides,
                enemy_style=args.enemy_style, observer=args.observer, compact_log=not args.plain_trace,
                game_options=args.game_options, informed=args.informed,
                loss_on_last_building=args.loss_on_last_building, **extra)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    arguments(parser)
    args = parser.parse_args()
    game = game_from_args(args)
    try:
        print(json.dumps(game.state, separators=(',', ':')), flush=True)
        for line in sys.stdin:
            try:
                request = json.loads(line)
                if request.get('game_id') != game.game_id:
                    raise ValueError('wrong game_id')
                method = request.pop('method')
                request.pop('game_id')
                if request.pop('schema', 1) != 1:
                    raise ValueError('unsupported schema')
                response = game.request(method, **request)
                print(json.dumps(response, separators=(',', ':')), flush=True)
                if method == 'end_game':
                    game._wait_for_exit()
                    return game.process.returncode
            except (ValueError, KeyError, TypeError) as error:
                print(json.dumps({'error': str(error)}), flush=True)
    finally:
        game.close()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
