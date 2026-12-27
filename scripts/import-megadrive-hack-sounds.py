#!/usr/bin/env python3
"""Generate the sounds, voices and music of the Full Version and Tournament Edition mods from their ROMs.

Both hacks play through the sound driver of the 1993 game, as Razor Missions does, so they are recorded the same
way (scripts/import-razor-sounds.py). Which unit makes which sound, what each house's announcer says and which song
belongs where is read from the ROM's tables; by hand is only what each ROM sound is called in DuneCity.

Many sounds are the same in Razor Missions, note for note and sample for sample. Those are not recorded again: the
game finds "sfx_*", "ru_*" and "song_*" in mods/Razor/data, and only the hack's own files are here.

Writes data/SOUNDS.INI, *.ogg and music/ of mods/FullVersion and mods/TournamentEdition. Recordings that are already
there are kept: delete the ones that are to be made again.

    uv run --no-project --with numpy --with soundfile python3 scripts/import-megadrive-hack-sounds.py \\
        FullVersion_R82c_EN.gen FullVersion_R82c_RU.gen Dune2TE_2_1_2.bin RAZOR_FOLDER genesis_plus_gx_libretro.dylib
"""

from __future__ import annotations

import argparse
import importlib.util
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from multiprocessing import get_context
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parent.parent
_spec = importlib.util.spec_from_file_location("razor_sounds", ROOT / "scripts/import-razor-sounds.py")
rz = importlib.util.module_from_spec(_spec)
sys.modules["razor_sounds"] = rz                  # the recording processes look their functions up by this name
_spec.loader.exec_module(rz)


class Tables(NamedTuple):
    """Where a ROM has what this script reads."""
    unit_info: int                # +0x59 the projectile, +0x5a the sound of firing
    sounds: int                   # sound -> sequence of the driver
    explosions: int               # explosion -> sound
    music: int                    # song -> sequence
    mentat: int                   # briefing, win, lose: songs of Harkonnen, Atreides, Ordos, Fremen, Sardaukar
    feedback: tuple[int, ...]     # announcement -> sequence, for each of the five houses
    warning_pause: int            # house ticks of 15 s between two warnings of one kind
    driver: tuple[int, int, int]  # start, play, bank


# The numbers of a sound in the ROM's table of sounds.
SOUNDS = {
    "PlaceStructure": 20, "ButtonClick": 38, "InvalidAction": 47, "CreditsTick": 52, "CreditsDown": 53, "Tick": 46,
    "RadarNoise": 62, "WormAttack": 63, "MachineGun": 59, "RocketSmall": 42, "Sonic": 43, "Scream1": 30, "Scream2": 31,
    "Scream3": 32, "Scream4": 33, "Scream5": 34, "Trumpet": 30, "Drop": 24, "Squashed": 35,
}
# The numbers of an explosion. A vehicle that blows up is 8 here: 6, which Razor Missions uses, makes no sound in either.
EXPLOSIONS = {"ExplosionGas": 7, "ExplosionTiny": 1, "ExplosionSmall": 2, "ExplosionMedium": 8, "ExplosionLarge": 8,
              "ExplosionStructure": 14, "Bloom": 19}
ANSWERS = {"YesSir": 17, "Reporting": 15, "Acknowledged": 18, "Affirmative": 18, "MovingOut": 16, "InfantryOut": 16}
DEATH_HAND_SOUND, TURRET_SOUND = 14, 67
UNITS = {1: "Ornithopter", 2: "Infantry", 4: "Soldier", 6: "Saboteur", 7: "Launcher", 8: "Deviator", 9: "Tank",
         10: "Siege Tank", 11: "Devastator", 12: "Sonic Tank", 13: "Trike", 14: "Raider Trike", 15: "Quad"}
SILENT = [name for name, sequence in rz.VOICES.items() if sequence is None]
GEMS_ARGUMENTS = {97: 1, 98: 1, 99: 0, 100: 1, 101: 0, 102: 1, 103: 1, 104: 1, 105: 1, 106: 1, 107: 1, 108: 2, 109: 0,
                  110: 1, 111: 2, 112: 2, 113: 4, 114: 2}


class HackRom(rz.Rom):
    def __init__(self, path: Path, tables: Tables):
        super().__init__(path)
        self.t = tables

    def sequence(self, sound: int) -> int | None:
        found = self.s8(self.t.sounds + sound)
        return found if found >= 0 else None

    def explosion(self, number: int) -> int | None:
        sound = self.s8(self.t.explosions + number)
        return self.sequence(sound) if sound >= 0 else None

    def announcement(self, house: int, number: int) -> int | None:
        found = self.s8(self.t.feedback[house] + number)
        return found if found >= 0 else None

    def song(self, number: int) -> int:
        return self.s16(self.t.music + 4 * number)

    def attack(self, unit: int) -> int | None:
        """The unit's own sound, or that of what it fires."""
        info = lambda number: self.u32(self.t.unit_info + 4 * number)
        sound = self.s16(info(unit) + 0x5A)
        if sound < 0:
            sound = self.s16(info(self.u8(info(unit) + 0x59)) + 0x5A)
        return self.sequence(sound)

    def channels(self, sequence: int) -> int:
        """How many voices a sequence has; the driver's table has empty ones, which are silent."""
        table = self.u32(self.t.driver[2] + 4)
        return self.data[table + (self.data[table + 2 * sequence] | self.data[table + 2 * sequence + 1] << 8)]

    def notes(self, sequence: int) -> bytes:
        """Everything that decides how a sequence sounds: its notes and the instruments and samples they use."""
        d = self.data
        samples, sequences, envelopes, patches = (self.u32(self.t.driver[2] + 4 * k) for k in range(4))
        le = lambda at: d[at] | d[at + 1] << 8
        start, out = sequences + le(sequences + 2 * sequence), []
        for channel in range(d[start]):
            at = sequences + (le(start + 1 + 3 * channel) | d[start + 3 + 3 * channel] << 16)
            sampled = False
            while (byte := d[at]) != 96:
                at += 1
                if byte == 106:                   # whom to cut off when channels run out: nobody, alone
                    at += 1
                    continue
                out.append(bytes([byte]))
                if byte < 96 and sampled:
                    entry = samples + 12 * ((byte + 48) % 96)
                    first = samples + (le(entry + 1) | d[entry + 3] << 16)
                    out.append(d[entry:entry + 1] + d[entry + 4:entry + 12]
                               + d[first:first + le(entry + 4) + le(entry + 6) + le(entry + 8)])
                if byte < 96 or byte >= 128:
                    continue
                values = d[at:at + GEMS_ARGUMENTS[byte]]
                at += len(values)
                if byte == 97:
                    patch = patches + le(patches + 2 * values[0])
                    sampled = d[patch] == 1
                    out.append(d[patch:patch + {0: 39, 1: 2}.get(d[patch], 7)])
                elif byte == 98:
                    envelope = envelopes + le(envelopes + 2 * values[0])
                    end = envelope + 2
                    while d[end]:
                        end += 3
                    out.append(d[envelope:end])
                else:
                    out.append(values)
                if byte == 111:                   # back to the start, forever
                    break
            out.append(b"end")
        return b"|".join(out)


RAZOR_DRIVER = (rz.DRIVER_START, rz.DRIVER_PLAY, rz.GAME_BANK)


def feedback_of_1993_layout(path: Path, at: int) -> tuple[int, ...]:
    return tuple(rz.Rom(path).u32(at + 4 * house) for house in range(5))


class Hack(NamedTuple):
    mod: str
    title: str                    # as the header of the generated files says it
    author: str
    prefix: str
    units: dict[int, str]
    game_songs: range


FULL_VERSION = Hack("FullVersion", "Full Version", "Westwood Studios and the authors of Full Version", "fv", UNITS | {
    27: "Elite Launcher", 28: "Gas Infantry", 29: "Sonic Trike", 30: "Chemical Siege Tank", 31: "Elite Ornithopter"},
    range(8, 24))
# Tournament Edition offers only the first way of playing music, the five songs that the 1993 game plays.
TOURNAMENT = Hack("TournamentEdition", "Tournament Edition", "Westwood Studios and the authors of Tournament Edition", "te",
                  UNITS | {28: "Rocket Trike", 31: "Elite Ornithopter"}, range(8, 13))


def impacts(rom: HackRom, tournament: bool) -> dict[str, int | None]:
    if tournament:                # 0x1DF28: rocket 3, a trooper's 2, the Deviator's gas, else 1 for the big and 0 for the small
        how = {"Rocket": 3, "TurretRocket": 1, "DRocket": 7, "SmallRocket": 2, "ShellSmall": 0, "ShellMedium": 1,
               "ShellLarge": 1, "ShellTurret": 1}
    else:                         # projectile -> explosion; six further on when a tank or a turret fired it
        table = 0x25D33
        how = {name: rom.u8(table + entry[0] + 6 * entry[1]) for name, entry in rz.PROJECTILES.items()
               if entry is not None and name != "Flame"}
    return {"LargeRocket": rom.sequence(DEATH_HAND_SOUND)} | {name: rom.explosion(number) for name, number in how.items()}


def convert(hack: Hack, rom: HackRom, russian: HackRom | None, known: dict[str, dict[bytes, str]]) -> list[tuple]:
    """Write SOUNDS.INI and the music's manifest; returns the recordings they need: (song or sound, ROM, sequence, file)."""
    data = ROOT / "mods" / hack.mod / "data"
    (data / "music").mkdir(parents=True, exist_ok=True)
    header = f"; Generated by scripts/import-megadrive-hack-sounds.py from the {hack.title} ROM. Do not edit.\n"
    wanted: dict[Path, tuple] = {}

    def file(sequence: int | None, source: HackRom = rom, kind: str = "sfx") -> str:
        if sequence is None or source.channels(sequence) == 0:
            return "-"
        if source is not rom and source.notes(sequence) == rom.notes(sequence):
            return file(sequence)                 # no speech, or not translated
        shared = known[kind].get(source.notes(sequence))
        if shared:
            return shared
        name = f"{hack.prefix}_{ {'sfx': '', 'ru': 'ru_', 'song': 'song_'}[kind] }{sequence:03d}.ogg"
        path = data / "music" / name if kind == "song" else data / name
        wanted[path] = (rz.song if kind == "song" else rz.sound, source, sequence, path)
        return name

    sounds = {name: rom.sequence(number) for name, number in SOUNDS.items()}
    sounds |= {name: rom.explosion(number) for name, number in EXPLOSIONS.items()}
    sounds |= {"Gun": rom.attack(4), "Rocket": rom.attack(7)}
    attack = {name: rom.attack(unit) for unit, name in sorted(hack.units.items())}
    far = rom.sequence(rom.s16(0x25DD8)) if hack is FULL_VERSION else rom.sequence(42)
    attack |= {"Troopers": far, "Trooper": far, "Trooper Close": rom.attack(3), "Gun-Turret": rom.sequence(TURRET_SOUND),
               "Rocket-Turret": rom.attack(20), "Palace": rom.attack(18)}

    def spoken(source: HackRom, kind: str) -> tuple[dict[str, str], list[dict[str, str]]]:
        numbers = rz.ANNOUNCEMENTS | {"BloomLocated": 36}
        answers = {name: file(source.sequence(number), source, kind) for name, number in ANSWERS.items()}
        houses = [{name: file(source.announcement(house, number), source, kind) for name, number in numbers.items()}
                  for house in range(len(rz.HOUSES))]
        return answers | houses[1], [{k: v for k, v in own.items() if houses[1][k] != v} for own in houses]

    section = lambda title, entries: f"[{title}]\n" + "".join(f"{k} = {v}\n" for k, v in entries.items())
    parts = [section("Sounds", {k: file(v) for k, v in sounds.items()}),
             section("Attack", {k: file(v) for k, v in attack.items()}),
             section("Impact", {k: file(v) for k, v in impacts(rom, hack is TOURNAMENT).items()})]
    for source, kind, title in ((rom, "sfx", "Voices"), (russian, "ru", "Voices Russian")):
        if source is None:
            continue
        common, houses = spoken(source, kind)
        silent = {name: "-" for name in SILENT if name not in common} if kind == "sfx" else {}
        parts.append(section(title, common | silent))
        parts += [section(f"{title} {name}", own) for name, own in zip(rz.HOUSES, houses) if own]
    pause = rom.s16(rom.t.warning_pause) * 15
    repeat = {name: pause for name in ("BaseIsUnderAttack", "EnemyUnitsDetected", "WarningWormSign")}
    if hack is FULL_VERSION:
        repeat["HarvesterUnderAttack"] = rom.s16(0x6498) // 60
    parts.append("; Seconds before the same warning is given again.\n" + section("Repeat", repeat))
    (data / "SOUNDS.INI").write_text(
        header + "; Attack: by the unit that fires. Impact: by its projectile. '-' is silent, as in the hack.\n"
        "; Files named sfx_, ru_ or song_ are the same in Razor Missions and lie in its folder.\n" + "\n".join(parts))

    songs = {"peace": [rom.song(number) for number in hack.game_songs], "menu": [rom.song(28)]}
    for row, kind in enumerate(("briefing", "win", "lose")):
        for column, house in enumerate("HAOFS"):
            songs[f"{kind}{house}"] = [rom.song(rom.s16(rom.t.mentat + 10 * row + 2 * column))]
    songs |= {"mapchoice": [rom.song(29)], **{f"finale{house}": [rom.song(38)] for house in "HAO"}, "credits": [rom.song(33)]}
    slots = {slot: [file(number, kind="song") for number in numbers] for slot, numbers in songs.items()}
    text = rz.manifest(hack.title, hack.author, slots, "")
    (data / "music/manifest.ini").write_text(header + text.split("\n", 1)[1])
    for old in data.rglob("*.ogg"):
        if old not in wanted:
            old.unlink()
    return [job for path, job in sorted(wanted.items()) if not path.exists()]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("full_version", "full_version_russian", "tournament", "razor", "core"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--list", action="store_true", help="write the tables, but only say what would be recorded")
    options = parser.parse_args()

    def full_version(path: Path) -> HackRom:
        return HackRom(path, Tables(0x82490, rz.SOUND_SEQUENCES, rz.EXPLOSION_SOUNDS, rz.MUSIC_SEQUENCES, rz.MENTAT_SONGS,
                                    feedback_of_1993_layout(path, 0x61B8), rz.WARNING_PAUSE, RAZOR_DRIVER))
    english, russian = full_version(options.full_version), full_version(options.full_version_russian)
    tournament = HackRom(options.tournament, Tables(0xC2A82, 0x3D192, 0x3D1E8, 0x3D202, 0x3D0EC, (0x3D29E,) * 5, 0x146A0,
                                                    (0x3C220, 0x3C224, 0x3C27C)))

    # What Razor's folder has, by the notes it was recorded from.
    known: dict[str, dict[bytes, str]] = {"sfx": {}, "ru": {}, "song": {}}
    razor_tables = Tables(rz.UNIT_INFO, rz.SOUND_SEQUENCES, rz.EXPLOSION_SOUNDS, rz.MUSIC_SEQUENCES, rz.MENTAT_SONGS, (),
                          rz.WARNING_PAUSE, RAZOR_DRIVER)
    march, january = (HackRom(options.razor / name, razor_tables) for name in (rz.RUSSIAN, rz.ENGLISH))
    for path in sorted(rz.DATA.glob("*_*.ogg")):
        kind, number = path.stem.split("_")
        source = january if kind == "sfx" and int(number) in rz.SPEECH else march
        known[kind].setdefault(source.notes(int(number)), path.name)
    for path in sorted((rz.DATA / "music").glob("song_*.ogg")):
        known["song"].setdefault(march.notes(int(path.stem[5:])), path.name)

    work = convert(FULL_VERSION, english, russian, known) + convert(TOURNAMENT, tournament, None, known)
    if options.list:
        for function, rom, sequence, path in work:
            print(function.__name__, rom.path.name, sequence, path.relative_to(ROOT))
        return
    with tempfile.TemporaryDirectory() as scratch:
        files = {}
        for name, rom in (("english", english), ("russian", russian), ("tournament", tournament)):
            files[rom.path] = str(Path(scratch) / f"{name}.bin")
            Path(files[rom.path]).write_bytes(rz.patched(rom, *rom.t.driver))
        core = str(options.core.resolve())
        with ProcessPoolExecutor(options.jobs, mp_context=get_context("spawn"), max_tasks_per_child=1) as pool:
            jobs = {path: pool.submit(function, (core, files[rom.path], sequence, path), *([True] if function is rz.song else []))
                    for function, rom, sequence, path in sorted(work, key=lambda job: job[0] is not rz.song)}
            failed = []
            for path, job in jobs.items():
                try:
                    print(path.name, job.result(), flush=True)
                except Exception as error:
                    failed.append(f"{path.relative_to(ROOT)}: {error}")
    if failed:
        raise SystemExit("not recorded:\n" + "\n".join(failed))


if __name__ == "__main__":
    main()
