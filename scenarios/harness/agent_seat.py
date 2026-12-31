#!/usr/bin/env python3
"""Thin synchronous client for the real, test-only DuneCity builder seat (schema 1).

No model SDK or MCP dependency. The native game owns the simulation, authority checks,
plans, queues, turn IDs and retry receipts. This module owns its child and transport.
"""
import argparse
from contextlib import contextmanager, suppress
import gzip
import json
import os
from pathlib import Path
import select
import selectors
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import uuid

import agent_seat_platform

ROOT = Path(__file__).resolve().parents[2]


def request_bytes(request):
    """Encode the exact bounded native packet; reject non-JSON numeric values."""
    payload = (json.dumps(request, separators=(',', ':'), allow_nan=False) + '\n').encode()
    if len(payload) > 65536:
        raise ValueError('Request exceeds 64 KiB')
    return payload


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
            agent_seat_platform.lock(lock)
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
            with os.fdopen(self.read_fd, 'rb') as source, gzip.open(self.path, 'wb', compresslevel=6) as target:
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
                 loss_on_last_building=False, realtime=None, spectate=False, video_stride=None,
                 concrete_first=False, partner_role='both', ai_telemetry=False):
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
        if partner_role not in ('both', 'fighter'):
            raise ValueError('Partner role must be both or fighter')
        fighter = partner_role == 'fighter'
        if fighter and (preset != 'builder' or not observer or versus):
            raise ValueError('The fighter partner needs the single observer builder seat')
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
        match_args, enemy_classes = [], None
        if skirmish or custom_map:
            if house not in ('harkonnen', 'atreides'):
                raise ValueError('Seat matches currently control Harkonnen or Atreides')
            house_id = 0 if house == 'harkonnen' else 1
            partner_class = f'qBot{"Fighter" if fighter else ""}{partner_difficulty.title()}'
            if scenario_sides:
                sides = scenario_sides.split(',')
                seat = [side.split(':') for side in sides
                        if side.split(':')[0].strip().lower() in (house, str(house_id))]
                if fighter and (len(seat) != 1 or len(seat[0]) != 3 or seat[0][2].strip() != partner_class):
                    raise ValueError(f'The fighter partner needs the {house} side to name class {partner_class}')
            else:
                other_id = 1 - house_id
                sides = [f'{house_id}:1:{partner_class}',
                         f'{other_id}:2:qBot{enemy_difficulty.title()}']
            rows = [side.split(':') for side in sides]
            seat_teams = {row[1] for row in rows if row[0].strip().lower() in (house, str(house_id))}
            enemy_classes = sorted({row[2].strip() for row in rows if row[1] not in seat_teams})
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
        self.enemy_classes = enemy_classes  # player classes of the other teams; None on campaign levels
        self.results = Path(results).resolve()
        self.results.mkdir(parents=True, exist_ok=True)
        with native_launch(build_dir, self.results):
            self.log = (self.results / 'launcher.log').open('wb')
            telemetry_args = () if ai_telemetry or '--no-ai-telemetry' in extra_args else ('--no-ai-telemetry',)
            self.command = [sys.executable, str(ROOT / 'scenarios/harness/run-campaign-balance.py'),
                            '--build-dir', str(Path(build_dir).resolve()), '--output-dir', str(self.results / 'game'),
                            '--agent-seat', preset, *(('--viewport', '960x640') if spectate else ('--headless-assets',)),
                            '--house', house,
                            '--seed', str(seed), '--minutes', str(minutes), '--mod', mod, '--level', str(level),
                            '--partner-difficulty', partner_difficulty, '--enemy-difficulty', enemy_difficulty,
                            '--wall-timeout', '0', *telemetry_args, *match_args, *extra_args,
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
            self.env.pop('AGENT_SEAT_CONCRETE_FIRST', None)
            if concrete_first:
                self.env['AGENT_SEAT_CONCRETE_FIRST'] = '1'
            self.env.pop('BALANCE_PARTNER_ROLE', None)
            if fighter:
                self.env['BALANCE_PARTNER_ROLE'] = 'fighter'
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


class GameClosed(RuntimeError):
    """The hosting game went away: it closed the agent connection or stopped the agent."""
    def __init__(self, message='the game closed the agent connection'):
        super().__init__(message)


class WatchClosed(RuntimeError):
    """The person watching a match closed its window."""
    def __init__(self):
        super().__init__('The game window was closed')


class AttachedGame:
    """A seat in a game a player started. The game spawned this process (dunecity-agent play) and listens
    on a loopback port for it; this process connects, sends the token the game gave it in its environment
    as the first line, and then speaks the agent-seat protocol: newline-delimited JSON, the game's state
    line first.

    The game runs in real time and never waits, so reads have no timeout; when the game goes away a read
    sees end of file and raises GameClosed. There is no process to manage: close() only closes the
    connection, and end_game() hands the house back to the game's own AI, which keeps playing."""
    frames = None
    process = None
    MESSAGE_LIMIT = 16 * 1024 * 1024

    def __init__(self, port, token, game_id, results):
        self.game_id = game_id
        self.results = Path(results).resolve()
        self.closed, self.buffer, self.scanned = False, bytearray(), 0
        self.state = self.turn_id = self.capabilities = None
        self.connection = None
        try:
            self._connect(port, token)
            if self.capabilities.get('hosted') is not True:
                raise RuntimeError('The agent connection is not a hosted seat')
        except BaseException:
            self.close()
            raise

    def _connect(self, port, token, timeout=None):
        """Open the connection and read the game's first state. timeout bounds every later read as well."""
        self.connection = socket.create_connection(('127.0.0.1', port), timeout=30)
        self.connection.settimeout(timeout)
        self.connection.sendall(token.encode('ascii') + b'\n')
        state = self._read()
        if 'error' in state:
            raise RuntimeError(f"The game refused the agent: {state['error']}")
        if state.get('game_id') != self.game_id:
            raise RuntimeError(f"The game sent game_id {state.get('game_id')!r}, expected {self.game_id!r}")
        self.state, self.turn_id = state, state['turn_id']
        self.capabilities = self.request('get_capabilities')

    def _read(self):
        while True:
            end = self.buffer.find(b'\n', self.scanned)
            if end >= 0:
                break
            self.scanned = len(self.buffer)
            if self.scanned > self.MESSAGE_LIMIT:
                raise RuntimeError('A game message exceeds 16 MiB')
            self._receive()
        line = bytes(self.buffer[:end])
        del self.buffer[:end + 1]
        self.scanned = 0
        message = json.loads(line)
        if not isinstance(message, dict):
            raise RuntimeError('The game sent a message that is not a JSON object')
        return message

    def request(self, method, *, turn_id=None, **parameters):
        if self.closed:
            raise GameClosed('the agent connection is closed')
        payload = request_bytes(dict(schema=1, method=method, game_id=self.game_id,
                                     turn_id=self.turn_id if turn_id is None else turn_id, **parameters))
        try:
            self.connection.sendall(payload)
        except (BrokenPipeError, ConnectionError) as error:
            raise GameClosed() from error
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
        """A current state that leaves the alert window open for the next decision."""
        return self.request('get_state', peek=True)

    def _receive(self):
        try:
            chunk = self.connection.recv(1 << 16)
        except ConnectionError as error:
            raise GameClosed() from error
        if not chunk:
            raise GameClosed()
        self.buffer += chunk

    def idle(self, seconds, wake=None):
        """Wait between requests for up to seconds, or until the wake socket is readable (then True).
        The game sends nothing unprompted, so a connection that turns readable here has closed: GameClosed
        now rather than at the next request. Bytes it did send stay buffered for the next reply."""
        if self.closed:
            raise GameClosed('the agent connection is closed')
        watched = [self.connection] if wake is None else [self.connection, wake]
        ready = select.select(watched, [], [], seconds)[0]
        if self.connection in ready:
            self._receive()
        return wake is not None and wake in ready

    def announce(self, text, item=None):
        """One line in the game's chat panel; the reply says whether the player can see it."""
        return self.request('announce', text=text, **({} if item is None else dict(item=item)))

    def end_game(self):
        """The final state, at once; the game goes on with its own AI for this house."""
        if self.closed:
            return self.state
        try:
            self.state = self.request('end_game')
            return self.state
        finally:
            self.close()

    def close(self):
        if self.closed:
            return
        self.closed = True
        if self.connection is not None:
            self.connection.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


HOUSES = ('harkonnen', 'atreides', 'ordos', 'fremen', 'sardaukar', 'mercenary',
          'neutral', 'rebels', 'custom', 'wildspade', 'kleshmersh', 'tharpique')


def watch_settings(source):
    """What a watched match takes from the player's own Dune City.ini: their window, sound, language, view and
    game speed. Never a rule of the game: every benchmark game is played by the same ones."""
    kept, section = {'General': ['Play Intro = false'], 'Video': [], 'Audio': [], 'Game Options': []}, ''
    lines = Path(source).read_text(encoding='utf-8', errors='replace').splitlines() if source and Path(source).is_file() else []
    for line in lines:
        line = line.strip()
        if line.startswith('['):
            section = line[1:].split(']', 1)[0].strip()
        elif '=' in line and line[0] not in '#;' and section in kept:
            key = line.split('=', 1)[0].strip().lower()
            if key == 'game speed' if section == 'Game Options' else key != 'play intro':
                kept[section].append(line)
    return ''.join(f'[{name}]\n' + ''.join(line + '\n' for line in rows) for name, rows in kept.items())


class InstalledGame(AttachedGame):
    """One paused match played by the installed game itself: Dune Bench on Windows, macOS and Linux.
    The game reads the match from AGENT_SEAT_* (AgentSeat::playMatch), writes the port and token of its
    loopback connection to a file and exits when the match ends. It plays headless, or with watch=<the AI's
    name> in a window, at the speed the person watching picks: the same match, cycle for cycle. The watch
    file holds their settings and gets back what they changed, for the next game."""

    def __init__(self, game, results, *, preset='builder', seed=42, minutes=5, fog=False, credit_floor=500,
                 timeout=180, skirmish=None, custom_map=None, house='harkonnen', partner_difficulty='hard',
                 enemy_difficulty='easy', swap_starts=False, scenario_sides=None, game_options=None,
                 informed=0, loss_on_last_building=False, concrete_first=False, partner_role='both',
                 watch=None, watch_file=None):
        if bool(skirmish) == bool(custom_map):
            raise ValueError('A match needs one skirmish specification or custom map')
        fighter = 'Fighter' if partner_role == 'fighter' else ''
        sides = [side.split(':', 1) for side in scenario_sides.split(',')] if scenario_sides else [
            [house, f'1:qBot{fighter}{partner_difficulty.title()}'],
            ['atreides' if house == 'harkonnen' else 'harkonnen', f'2:qBot{enemy_difficulty.title()}']]
        if swap_starts:
            sides.reverse()
        self.watch = ''.join(c for c in watch or '' if ' ' <= c <= '~')[:40]
        self.watch_file = Path(watch_file) if self.watch and watch_file else None
        # A watched game answers when its watcher lets it: they may slow it down or pause it.
        self.results, self.timeout, self.game_id = Path(results).resolve(), None if self.watch else timeout, uuid.uuid4().hex
        self.closed, self.buffer, self.scanned = False, bytearray(), 0
        self.state = self.turn_id = self.capabilities = self.connection = self.process = None
        # The game plays in a short temporary folder: its copies of the mods sit in deep folders, and
        # Windows ends a path at 260 characters. A game that was killed leaves its folder behind.
        for left in Path(tempfile.gettempdir()).glob('dune-bench-*/profile/Dune City.log'):
            with suppress(OSError):
                if time.time() - left.stat().st_mtime > 86400:
                    shutil.rmtree(left.parents[1], ignore_errors=True)
        self.directory = Path(tempfile.mkdtemp(prefix='dune-bench-'))
        profile = self.directory / 'profile'
        profile.mkdir()
        self.results.mkdir(parents=True, exist_ok=True)
        (profile / 'Dune City.ini').write_text(
            watch_settings(self.watch_file) if self.watch else
            '[Video]\nPhysical Width = 640\nPhysical Height = 480\nWidth = 640\nHeight = 480\n'
            'Fullscreen = false\nPreferred Renderer = software\n[General]\nPlay Intro = false\n', encoding='utf-8')
        env = {key: value for key, value in os.environ.items()
               if not key.startswith(('AGENT_SEAT_', 'BALANCE_', 'DUNECITY_')) and not key.endswith('_API_KEY')}
        # File names are relative to the game's folder, so any characters in the player's folder names work.
        env.update(dict(AGENT_SEAT_WATCH=self.watch) if self.watch else
                   dict(DUNECITY_HEADLESS_ASSETS='1', SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
                        SDL_RENDER_DRIVER='software'))
        env.update(DUNECITY_USERDIR=str(profile), DUNECITY_AI_TELEMETRY='0',
                   DUNECITY_PATH_WORKERS='1', AGENT_SEAT_ENDPOINT='endpoint', AGENT_SEAT_LOG='turns.jsonl',
                   AGENT_SEAT_OBSERVER='1', AGENT_SEAT_PRESET=preset, AGENT_SEAT_GAME_ID=self.game_id,
                   AGENT_SEAT_FOG=str(int(fog)), AGENT_SEAT_CREDIT_FLOOR=str(credit_floor),
                   AGENT_SEAT_SEED=str(seed), AGENT_SEAT_MINUTES=str(minutes),
                   AGENT_SEAT_HOUSE=str(HOUSES.index(house)),
                   AGENT_SEAT_SIDES=','.join(f'{HOUSES.index(name)}:{rest}' for name, rest in sides))
        if informed:
            env['AGENT_SEAT_INFORMED'] = str(int(informed))
        for name, wanted in (('LOSS_ON_LAST_BUILDING', loss_on_last_building), ('CONCRETE_FIRST', concrete_first)):
            if wanted:
                env['AGENT_SEAT_' + name] = '1'
        if skirmish:
            env['AGENT_SEAT_SKIRMISH'] = skirmish
        for name, source in (('AGENT_SEAT_MAP', custom_map), ('AGENT_SEAT_GAME_OPTIONS', game_options)):
            if source:
                shutil.copyfile(source, self.directory / Path(source).name)
                env[name] = Path(source).name
        endpoint = self.directory / 'endpoint'
        try:
            with (self.results / 'launcher.log').open('wb') as log:
                self.process = subprocess.Popen([str(game), '--window', '--non-interactive'], cwd=self.directory,
                                                env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=log,
                                                **agent_seat_platform.NEW_GROUP)
            deadline = time.monotonic() + timeout
            while not endpoint.exists():
                if self.process.poll() is not None or time.monotonic() > deadline:
                    raise self._failure('The game did not start the match')
                time.sleep(0.05)
            port, token = endpoint.read_text(encoding='ascii').split()
            self._connect(int(port), token, self.timeout)
            if self.watch:  # The game that started this test brings the window to the front.
                (self.results / 'window.pid').write_text(str(self.process.pid), encoding='ascii')
        except BaseException:
            self.close()
            raise

    def _failure(self, what):
        """What went wrong, with the last thing the game said about it."""
        said = []
        for log in (self.directory / 'profile' / 'Dune City.log', self.results / 'launcher.log'):
            if log.is_file():
                said += log.read_text(encoding='utf-8', errors='replace').splitlines()
        said = [line.strip() for line in said if line.strip()]
        fatal = [said[index + 1] for index, line in enumerate(said[:-1]) if line.startswith('An unhandled exception')]
        errors = [line for line in said if 'error' in line.lower() or 'exception' in line.lower()]
        return RuntimeError(f"{what}: {(fatal or errors or said or ['the game printed nothing'])[-1]}")

    def _receive(self):
        try:
            super()._receive()
        except TimeoutError as error:
            raise TimeoutError(f'The game did not answer for {self.timeout} seconds') from error
        except GameClosed as error:
            if (self.directory / 'closed').is_file():
                (self.results / 'closed').touch()  # For the runner: stop here, nothing failed.
                raise WatchClosed() from error
            raise self._failure('The game stopped') from error

    def end_game(self):
        """The final state; the game then exits by itself."""
        if self.closed:
            return self.state
        try:
            self.state = self.request('end_game')
            self.connection.close()
            try:
                self.process.wait(timeout=self.timeout or 180)
            except subprocess.TimeoutExpired as error:
                raise NativeShutdownError(f'The game did not exit within {self.timeout or 180}s', self.state) from error
            if self.process.returncode:
                raise NativeShutdownError(f'The game exited with {self.process.returncode}', self.state)
            return self.state
        finally:
            self.close()

    def close(self):
        if self.closed:
            return
        super().close()
        if self.process is not None:
            if self.process.poll() is None:
                agent_seat_platform.end(self.process)
                try:
                    self.process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    agent_seat_platform.end(self.process, force=True)
                    self.process.wait()
        (self.results / 'window.pid').unlink(missing_ok=True)
        if self.watch_file and (self.directory / 'profile/Dune City.ini').is_file():
            with suppress(OSError):
                shutil.copyfile(self.directory / 'profile/Dune City.ini', self.watch_file)
        # Keep the recording and the logs; the rest is copies of the game's own files.
        recording, kept = self.directory / 'turns.jsonl', self.results / 'game'
        if recording.is_file():
            with recording.open('rb') as source, gzip.open(self.results / 'turns.jsonl.gz', 'wb', compresslevel=6) as target:
                shutil.copyfileobj(source, target)
        kept.mkdir(exist_ok=True)
        for log, name in (('profile/Dune City.log', 'run.log'), ('dunecity-crash.log', 'dunecity-crash.log')):
            if (self.directory / log).is_file():
                shutil.copyfile(self.directory / log, kept / name)
        for _ in range(20):  # Windows frees the files of a game that was ended a moment later.
            shutil.rmtree(self.directory, ignore_errors=True)
            if not self.directory.exists():
                break
            time.sleep(0.1)


def arguments(parser):
    parser.add_argument('--game', type=Path, help='Play on this installed game; without it a test build plays (developers)')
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
    parser.add_argument('--ai-telemetry', action='store_true', help='Keep raw native AI decision telemetry (events.jsonl) for debugging')
    parser.add_argument('--credit-floor', type=int, default=500)
    parser.add_argument('--timeout', type=int, default=180)
    parser.add_argument('--prebuilt-probe', type=Path, help='Reuse an explicitly pinned native seat probe')
    maps = parser.add_mutually_exclusive_group()
    maps.add_argument('--skirmish', help='Ordinary Random Skirmish key=value specification; see run-campaign-balance.py')
    maps.add_argument('--custom-map', type=Path, help='A two-slot ordinary skirmish map')
    parser.add_argument('--house', choices=('harkonnen', 'atreides', 'mercenary'), default='harkonnen')
    parser.add_argument('--partner-difficulty', choices=('easy', 'medium', 'hard', 'brutal'), default='hard')
    parser.add_argument('--enemy-difficulty', choices=('easiest', 'easy', 'medium', 'hard', 'brutal'), default='easy')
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
    parser.add_argument('--concrete-first', action='store_true',
                        help="The seat's house plans the concrete slabs under each planned building first "
                             '(the Construction Yard switch; without it a seat plans with the switch off)')
    parser.add_argument('--watch', metavar='NAME',
                        help='Play the installed game in a window under this name for the AI, for a person to watch')
    parser.add_argument('--watch-file', type=Path, metavar='INI',
                        help="With --watch: the watcher's Dune City settings; what they change while watching is saved here")
    parser.add_argument('--partner-role', choices=('both', 'fighter'), default='both',
                        help="The observer seat's own QuantBot: both = the builder seat's usual partner; "
                             'fighter = it commands only the army and pulls harvesters out of danger, and the seat '
                             'also moves harvesters, deploys MCVs at chosen sites and orders every repair')


def game_from_args(args, **extra):
    if args.game:
        if args.mod != 'vanilla' or args.enemy_style or not args.observer or extra:
            raise ValueError('The installed game plays vanilla matches from the observer seat')
        return InstalledGame(args.game, args.results, preset=args.preset, seed=args.seed, minutes=args.minutes,
                             fog=args.fog, credit_floor=args.credit_floor, timeout=args.timeout,
                             skirmish=args.skirmish, custom_map=args.custom_map, house=args.house,
                             partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
                             swap_starts=args.swap_starts, scenario_sides=args.scenario_sides,
                             game_options=args.game_options, informed=args.informed,
                             loss_on_last_building=args.loss_on_last_building, concrete_first=args.concrete_first,
                             partner_role=args.partner_role, watch=args.watch, watch_file=args.watch_file)
    if args.watch:
        raise ValueError('--watch needs the installed game (--game)')
    return Game(args.build_dir, args.results, preset=args.preset, seed=args.seed,
                minutes=args.minutes, mod=args.mod, level=args.level, fog=args.fog,
                credit_floor=args.credit_floor, timeout=args.timeout,
                extra_args=['--prebuilt-probe', str(args.prebuilt_probe)] if args.prebuilt_probe else (),
                skirmish=args.skirmish, custom_map=args.custom_map, house=args.house,
                partner_difficulty=args.partner_difficulty, enemy_difficulty=args.enemy_difficulty,
                swap_starts=args.swap_starts, scenario_sides=args.scenario_sides,
                enemy_style=args.enemy_style, observer=args.observer, compact_log=not args.plain_trace,
                game_options=args.game_options, informed=args.informed,
                loss_on_last_building=args.loss_on_last_building, concrete_first=args.concrete_first,
                partner_role=args.partner_role, ai_telemetry=getattr(args, 'ai_telemetry', False), **extra)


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
