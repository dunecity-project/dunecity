"""Two native players and a late public viewer on the real local signaling service."""
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import time

from native_probe import ROOT, build_probe, profile_env
from probe_profile import discard_profile_assets


def seed_legacy_vanilla_profile(profile: Path):
    """Simulate an upgraded profile whose mods/vanilla/mod.ini still has the legacy layout
    and a stale workshop-revision.ini, at the current game version."""
    cmake_text = (ROOT / 'CMakeLists.txt').read_text()
    version_match = re.search(r'project\(DuneCity VERSION ([^\s)]+)', cmake_text)
    if not version_match:
        raise RuntimeError('Could not read project VERSION from CMakeLists.txt')
    version = version_match.group(1)

    options_header = (ROOT / 'include/mod/BundledGameOptions.h').read_text()
    vanilla_block = re.search(r'inline std::string vanilla\(\)\s*\{\s*return\s+(.*?);\s*\}', options_header, re.S)
    if not vanilla_block:
        raise RuntimeError('Could not read BundledGameOptions::vanilla()')
    vanilla_options = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', vanilla_block.group(1))).encode().decode('unicode_escape')

    vanilla_dir = profile / 'mods' / 'vanilla'
    vanilla_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ROOT / 'config/ObjectData.ini.default', vanilla_dir / 'ObjectData.ini')
    shutil.copyfile(ROOT / 'config/QuantBot Config.ini.default', vanilla_dir / 'QuantBot Config.ini')
    (vanilla_dir / 'GameOptions.ini').write_bytes(vanilla_options.encode('utf-8'))
    (vanilla_dir / 'mod.ini').write_bytes((
        '[Mod]\n'
        'Display Name = Vanilla\n'
        'Author = "Dune City"\n'
        'Description = "Default game settings"\n'
        'Version = \n'
        f'Game Version = {version}\n'
        'Enables City Mode = false\n'
        'Version = ""\n'
        'Base Mod = ""\n'
    ).encode('utf-8'))
    (vanilla_dir / 'workshop-revision.ini').write_bytes((
        '[Workshop]\n'
        'Version = 1\n'
        'Name = Vanilla\n'
        'Base = vanilla\n'
        'Immutable = false\n'
    ).encode('utf-8'))


def php_literal(value):
    if isinstance(value, bool):
        return 'true' if value else 'false'
    if isinstance(value, int):
        return str(value)
    if isinstance(value, str):
        return "'" + value.replace('\\', '\\\\').replace("'", "\\'") + "'"
    if isinstance(value, list):
        return '[' + ','.join(map(php_literal, value)) + ']'
    return '[' + ','.join(php_literal(k) + '=>' + php_literal(v) for k, v in value.items()) + ']'


def stop(process, *, group=False):
    if group:
        try:
            os.killpg(process.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
    elif process.poll() is None:
        process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        if group:
            os.killpg(process.pid, signal.SIGKILL)
        else:
            process.kill()
        process.wait()


def run(build, out):
    binary = build_probe(build, 'multiplayer-probe.inc', 'runNativePeerProbe', rtc=True)
    service = ROOT / 'tools/p2p-signaling'
    php = shutil.which('php') or shutil.which('php8.3')
    if not php:
        raise RuntimeError('Multiplayer scenario requires PHP CLI')
    state = out / 'signaling-state'
    state.mkdir(mode=0o700)
    config = out / 'signaling.php'
    values = dict(state_dir=str(state), public_base_url='https://dunelegacy.com/p2p',
                  allowed_origins=['https://dunelegacy.com', 'https://www.dunelegacy.com'],
                  ice_servers=[], allow_plaintext_loopback=True, base_path='', app='dunecity',
                  required_game_protocol=0)
    config.write_text('<?php return ' + php_literal(values) + ';\n')
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    roles = ('Host', 'Partner', 'Viewer')
    processes = []
    logs = []
    server_log = (out / 'signaling.log').open('w')
    server = subprocess.Popen([php, '-d', 'opcache.enable=0', '-d', 'opcache.enable_cli=0',
                               '-S', f'127.0.0.1:{port}', '-t', str(service / 'public'),
                               str(service / 'bin/router.php')],
                              env=dict(os.environ, DUNECITY_P2P_CONFIG=str(config), PHP_CLI_SERVER_WORKERS='2'),
                              stdout=server_log, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        deadline = time.monotonic() + 15
        while True:
            try:
                with socket.create_connection(('127.0.0.1', port), 0.2):
                    break
            except OSError:
                if server.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError(f'Signaling server did not start; see {out / "signaling.log"}')
                time.sleep(0.05)
        for role in roles:
            directory = out / role
            directory.mkdir()
            env = profile_env(directory, size=(1060, 600) if role == 'Viewer' else (640, 480))
            if role == 'Host':
                seed_legacy_vanilla_profile(directory / 'profile')
            env.update(JOIN_ROLE=role, JOIN_OUT=str(out), JOIN_ENDPOINT=f'http://127.0.0.1:{port}',
                       JOIN_PEER_CASE='skirmish', JOIN_PEER_MOD='vanilla', JOIN_PEER_TIMEOUT_MS='150000')
            log = (out / (role + '.log')).open('w')
            logs.append(log)
            processes.append(subprocess.Popen([str(binary), '--window', '--showlog', '--non-interactive'], cwd=directory, env=env,
                                               stdout=log, stderr=subprocess.STDOUT))
        deadline = time.monotonic() + 150
        while not ((out / 'Viewer-live').exists() and all((out / (role + '-digest')).exists() for role in ('Host', 'Partner'))):
            if any(process.poll() is not None for process in processes) or time.monotonic() > deadline:
                raise RuntimeError(f'Native multiplayer did not finish; see {out}')
            time.sleep(0.05)
        host = (out / 'Host-trace').read_text().splitlines()
        peer = (out / 'Partner-trace').read_text().splitlines()
        if len(host) != 13 or host != peer or (out / 'Host-digest').read_bytes() != (out / 'Partner-digest').read_bytes():
            raise AssertionError('Two live native players desynchronized')
        (out / 'done').touch()
        for process in processes:
            if process.wait(timeout=15):
                raise AssertionError('Multiplayer game did not exit cleanly')
        print('SCENARIO_PASS: multiplayer_two_player checkpoints=13 moves=12/12')
        print('SCENARIO_PASS: public_watch duplicate_name=resolved live_observer=1')
    finally:
        for process in processes:
            stop(process)
        stop(server, group=True)
        for log in logs:
            log.close()
        server_log.close()
        for role in roles:
            discard_profile_assets(out / role / 'profile')
