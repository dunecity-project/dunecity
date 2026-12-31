"""The game Dune Bench plays on: the installed Dune City this runner ships with, or another copy."""
import hashlib
import os
from pathlib import Path
import platform

from common import BENCH_DIR, ROOT, sha256


def find_game():
    """The game executable: DUNECITY_GAME, else the game around this runner, else the checkout's build."""
    named = os.environ.get('DUNECITY_GAME')
    places = [Path(named)] if named else [
        ROOT / 'dunecity.exe', ROOT / 'dunecity', ROOT.parent / 'MacOS/dunecity', ROOT.parents[1] / 'bin/dunecity',
        ROOT / 'build-int/bin/dunecity.app/Contents/MacOS/dunecity', ROOT / 'build-int/bin/dunecity']
    for place in places:
        if place.is_file():
            return place.resolve()
    raise ValueError(f"Dune City was not found at {' or '.join(map(str, places[:4]))}; name it with --game")


def data_directory(game):
    for place in (game.parents[1] / 'Resources', game.parents[1] / 'share/DuneCity', game.parent, game.parent / 'data'):
        if (place / 'maps').is_dir():
            return place
    raise ValueError(f'{game} has no game data beside it')


def describe(game):
    """What was played, for the result: the version, and the hashes of the program and its data."""
    game = Path(game).resolve()
    if game.suffix == '.app':
        game /= 'Contents/MacOS/dunecity'
    data = data_directory(game)
    digest = hashlib.sha256()
    # What decides a game: the rules, mods, maps and original data. A portable game keeps the player's own
    # files in the same folder, so nothing else there counts.
    files = [*data.glob('*.PAK'), *(path for folder in ('config', 'mods', 'maps') for path in (data / folder).rglob('*'))]
    for path in sorted(path for path in files if path.is_file()):
        digest.update(f'{path.relative_to(data).as_posix()}\0{sha256(path)}\n'.encode())
    build = data / 'agent/bench/build.txt'
    version, commit = ((build if build.is_file() else BENCH_DIR / 'build.txt').read_text(encoding='utf-8').split('\n') + [''])[:2]
    return dict(game=game, data=data, version=version, source_sha=commit or None, binary_sha256=sha256(game),
                data_sha256=digest.hexdigest(), platform=platform.platform(), build_description='Installed game')
