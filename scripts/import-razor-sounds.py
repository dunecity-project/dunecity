#!/usr/bin/env python3
"""Generate the Razor mod's sounds, voices and music from the original ROM hack.

Input is the folder with the ROMs that scripts/import-razor-missions.py reads, and the Genesis Plus GX
libretro core. The Mega Drive makes every sound on its own chips, so there are no sound files in the ROM to
copy: this starts the hack's own sound driver in the emulator, asks it for one sound at a time and records
what comes out. The five ROMs of 19.03.2026 have the same sounds, byte for byte. Their speech is
Russian; the English speech is the hack's own too, from its English build of 10.01.2026.

Which unit makes which sound is read from the ROM's tables. By hand is only what each ROM sound is called
in DuneCity (the tables below). Every file gets the same gain, so the hack's own balance stays.

Writes mods/Razor/data/SOUNDS.INI, mods/Razor/data/sfx_*.ogg and mods/Razor/data/music/.

    uv run --no-project --with numpy --with soundfile \\
        python3 scripts/import-razor-sounds.py FOLDER genesis_plus_gx_libretro.dylib
"""

from __future__ import annotations

import argparse
import ctypes as C
import os
import struct
import tempfile
from concurrent.futures import ProcessPoolExecutor
from multiprocessing import get_context
from pathlib import Path

import numpy as np
import soundfile

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "mods/Razor/data"
RUSSIAN, ENGLISH = "dune_razor_missions_rus.bin", "dune_razor_missions.bin"
GAIN = 2.3                        # the loudest sound then peaks just below full scale
RATE = 44100

# --- ROM addresses, the same in every ROM of R82 V25 -------------------------------------------
UNIT_INFO = 0x82494               # +0x5a: the sound a unit makes when it fires
SOUND_SEQUENCES = 0x253BA         # sound -> sequence of the GEMS driver
EXPLOSION_SOUNDS = 0x25410        # explosion -> sound
IMPACTS = 0x25D37                 # projectile -> explosion; six further on for a shell of a tank or a turret
TROOPER_ROCKET = 0x25DDC          # the sound a trooper makes beyond two tiles
MUSIC_SEQUENCES = 0x25432         # song -> sequence
WARNING_PAUSE = 0x25910           # house ticks of 15 s between two warnings of one kind
MENTAT_SONGS = 0x252AE            # briefing, win, lose: songs of Harkonnen, Atreides, Ordos, Fremen, Sardaukar
DRIVER_START, DRIVER_PLAY, GAME_BANK = 0x24020, 0x24024, 0x2407C

# --- What the ROM's sounds are in DuneCity ------------------------------------------------------
UNITS = {
    1: "Ornithopter", 2: "Soldier", 4: "Gas Infantry", 5: "Elite Siege Tank", 6: "Saboteur", 7: "Launcher",
    8: "Deviator", 9: "Tank", 10: "Siege Tank", 11: "Devastator", 12: "Sonic Tank", 13: "Trike", 14: "Flame Tank",
    15: "Quad", 27: "Elite Launcher", 28: "Rocket Trike", 29: "Chemical Siege Tank", 30: "Sonic Trike",
    31: "Elite Ornithopter",
}
PROJECTILES = {                   # engine projectile: (ROM projectile, fired by a tank or a turret)
    "LargeRocket": None, "Rocket": (19, True), "TurretRocket": (20, True), "DRocket": (21, True),
    "SmallRocket": (22, True), "ShellSmall": (23, False), "ShellMedium": (23, True), "ShellLarge": (23, True),
    "ShellTurret": (23, True), "Flame": (23, True),
}
SOUNDS = {
    "PlaceStructure": 70, "ButtonClick": 40, "InvalidAction": 26, "CreditsTick": 27, "CreditsDown": 21, "Tick": 28,
    "RadarNoise": 75, "ExplosionGas": 35, "ExplosionTiny": 39, "ExplosionSmall": 71, "ExplosionMedium": 56,
    "ExplosionLarge": 56, "ExplosionStructure": 56, "WormAttack": 32, "Gun": 20, "MachineGun": 73, "Rocket": 33,
    "RocketSmall": 74, "Sonic": 34, "Bloom": 69, "Scream1": 76, "Scream2": 76, "Scream3": 76, "Scream4": 76,
    "Scream5": 76, "Trumpet": 76, "Drop": 19, "Squashed": 78,
}
# None: the hack says nothing there. House names are missing on purpose: it has none, Dune II's stay.
VOICES = {
    "ConstructionComplete": 65, "YouHaveFailedYourMission": 58, "WarningWormSign": 84,
    "BaseIsUnderAttack": 66, "SaboteurApproaching": 64, "MissileApproaching": 83, "YesSir": 67, "Reporting": 79,
    "Acknowledged": 68, "Affirmative": 68, "MovingOut": 80, "InfantryOut": 80,
    "EnemyUnitsDetected": 64, "ReinforcementsArrived": 61, "HarvesterLost": 57, "HarvesterUnderAttack": 62,
    "HarvesterDeployed": None, "UnitDeployed": None, "UnitLaunched": None, "VehicleRepaired": None,
    "FrigateHasArrived": None, "YourMissionIsComplete": None, "RadarActivated": None, "RadarDeactivated": None,
    "SomethingUnderTheSand": None,
    "BloomLocated": None,         # the bang itself, which "Bloom" already plays
}
SPEECH = {57, 58, 61, 62, 64, 65, 66, 67, 68, 79, 80, 83}
GAME_SONGS = range(8, 18)         # the ten songs of the option "all"; the hack plays them in random order
MENU, MAP_CHOICE, FINALE, CREDITS = 92, 7, 17, 18


class Rom:
    def __init__(self, path: Path):
        self.path, self.data = path, path.read_bytes()

    def u8(self, at: int) -> int:
        return self.data[at]

    def s8(self, at: int) -> int:
        return struct.unpack_from(">b", self.data, at)[0]

    def s16(self, at: int) -> int:
        return struct.unpack_from(">h", self.data, at)[0]

    def u32(self, at: int) -> int:
        return struct.unpack_from(">I", self.data, at)[0]

    def sequence(self, sound: int) -> int:
        return self.u8(SOUND_SEQUENCES + sound)

    def explosion(self, number: int) -> int | None:
        sound = self.s8(EXPLOSION_SOUNDS + number)
        return self.sequence(sound) if sound >= 0 else None

    def song(self, number: int) -> int:
        return self.s16(MUSIC_SEQUENCES + 4 * number)


# --- Recording ------------------------------------------------------------------------------------
def patched(rom: Rom) -> bytes:
    """The ROM with a start-up routine that runs its sound driver and plays what we ask for at 0xFF0000."""
    code = bytes.fromhex(
        "46fc2700" "103900a10001" "0200000f" "670a" "23fc5345474100a14000"        # interrupts off, unlock the VDP
        "41f9" + f"{GAME_BANK:08x}" + "2f18" * 4 + "2079" + f"{DRIVER_START:08x}" "4e90" "4fef0010")
    loop = bytes.fromhex("303900ff0000" "67f8" "427900ff0000" "5340" "48c0" "2f00"
                         "2079" + f"{DRIVER_PLAY:08x}" "4e90" "588f")
    code += loop + b"\x60" + bytes([-(len(loop) + 2) & 0xFF])
    data = bytearray(rom.data)
    data[0x200:0x200 + len(code)] = code
    data[4:8] = struct.pack(">I", 0x200)
    return bytes(data)


def record(core: str, rom_file: str, sequence: int, seconds: float) -> tuple[np.ndarray, float, bool]:
    """Play one sequence; returns the stereo samples from its first sound on, their rate and whether it ended."""
    class GameInfo(C.Structure):
        _fields_ = [("path", C.c_char_p), ("data", C.c_void_p), ("size", C.c_size_t), ("meta", C.c_char_p)]

    class Info(C.Structure):
        _fields_ = [("geometry", C.c_uint * 4), ("aspect", C.c_float), ("fps", C.c_double), ("rate", C.c_double)]

    heard: list[np.ndarray] = []
    folder = os.path.dirname(rom_file).encode()

    def environment(command, data):
        if command in (9, 31):
            C.cast(data, C.POINTER(C.c_char_p)).contents.value = folder
            return True
        return command == 10

    def batch(data, frames):
        heard.append(np.ctypeslib.as_array(data, (frames * 2,)).copy())
        return frames

    os.dup2(os.open(os.devnull, os.O_WRONLY), 1)          # the core talks a lot; results go to the main process
    os.dup2(1, 2)
    lib = C.CDLL(core)
    callbacks = {
        "environment": C.CFUNCTYPE(C.c_bool, C.c_uint, C.c_void_p)(environment),
        "video_refresh": C.CFUNCTYPE(None, C.c_void_p, C.c_uint, C.c_uint, C.c_size_t)(lambda *_: None),
        "audio_sample": C.CFUNCTYPE(None, C.c_int16, C.c_int16)(lambda l, r: heard.append(np.array([l, r], np.int16))),
        "audio_sample_batch": C.CFUNCTYPE(C.c_size_t, C.POINTER(C.c_int16), C.c_size_t)(batch),
        "input_poll": C.CFUNCTYPE(None)(lambda: None),
        "input_state": C.CFUNCTYPE(C.c_int16, C.c_uint, C.c_uint, C.c_uint, C.c_uint)(lambda *_: 0),
    }
    for name, function in callbacks.items():
        getattr(lib, f"retro_set_{name}")(function)
    lib.retro_init()
    lib.retro_load_game.restype = C.c_bool
    lib.retro_get_memory_data.restype = C.c_void_p
    data = Path(rom_file).read_bytes()
    buffer = C.create_string_buffer(data, len(data))
    if not lib.retro_load_game(C.byref(GameInfo(rom_file.encode(), C.addressof(buffer), len(data), None))):
        raise RuntimeError(f"the emulator cannot start {rom_file}")
    info = Info()
    lib.retro_get_system_av_info(C.byref(info))
    memory = C.cast(lib.retro_get_memory_data(2), C.POINTER(C.c_uint16))

    def run(frames: int) -> np.ndarray:
        heard.clear()
        for _ in range(frames):
            lib.retro_run()
        return np.concatenate(heard).reshape(-1, 2)

    run(120)
    memory[0] = sequence + 1
    parts, quiet = [], 0
    for _ in range(int(seconds * info.fps / 10)):
        parts.append(run(10))
        quiet = quiet + 1 if np.ptp(parts[-1], axis=0).max() < 60 else 0
        if quiet > 18 and len(parts) > 30:
            break
    samples = np.concatenate(parts).astype(np.float64)
    level = np.abs(samples - np.median(samples, axis=0)).max(1)
    loud = np.nonzero(level > 40)[0]
    if not len(loud):
        raise RuntimeError(f"sequence {sequence} is silent")
    last = loud[-1] + 200 if quiet > 18 else len(samples)
    return (samples - np.median(samples, axis=0))[max(0, loud[0] - 20):last] / 32768, info.rate, quiet > 18


def spectrum(samples: np.ndarray, rate: float) -> np.ndarray:
    """What is heard in every twentieth of a second: the loudness of 60 bands, less each band's average."""
    size = int(rate / 20)
    mono = samples.mean(1)
    pieces = mono[:len(mono) // size * size].reshape(-1, size) * np.hanning(size)
    heard = np.abs(np.fft.rfft(pieces, axis=1))
    edges = np.geomspace(3, heard.shape[1] / 3, 61).astype(int)
    bands = np.stack([heard[:, low:max(high, low + 1)].mean(1) for low, high in zip(edges[:-1], edges[1:])], 1)
    bands = np.log1p(bands * 4096)
    return bands - bands.mean(0)


def alike(a: np.ndarray, b: np.ndarray) -> float:
    return float((a * b).sum() / np.sqrt((a * a).sum() * (b * b).sum() + 1e-9))


def one_round(samples: np.ndarray, rate: float) -> tuple[np.ndarray, float]:
    """One round of a song that plays forever, and how alike two of its rounds are.

    Every channel of these songs starts with the driver's endless loop command, so there is no intro.
    """
    size, bands = int(rate / 20), spectrum(samples, rate)
    half = len(bands) // 2
    scores = np.array([alike(bands[half:], bands[half - lag:len(bands) - lag]) for lag in range(200, half)])
    lag = int(np.nonzero(scores > scores.max() - 0.04)[0][0])
    lag = max(range(max(0, lag - 3), min(len(scores), lag + 4)), key=scores.__getitem__) + 200

    # The same again in steps of one millisecond, on the loudness of the last 80 seconds.
    step = int(rate / 1000)
    mono = np.abs(samples.mean(1))
    fine = mono[:len(mono) // step * step].reshape(-1, step).mean(1)
    width = min(80000, len(fine) - lag * size // step - 100)
    last = fine[-width:] - fine[-width:].mean()

    def close(length: int) -> float:
        other = fine[len(fine) - width - length:len(fine) - length]
        return alike(other - other.mean(), last)
    length = max(range(lag * size // step - 60, lag * size // step + 61), key=close) * step
    fade = int(rate / 50)
    if scores[lag - 200] < 0.65 or 2 * length + fade > len(samples):
        raise RuntimeError(f"no loop found: likeness {scores[lag - 200]:.3f}, {length / rate:.1f} s")

    # The second round: its first notes still have the end of the round before under them. The chips are never
    # in exactly the same state twice, so its first 20 ms come out of what really follows its end.
    body = samples[length:2 * length].copy()
    ramp = np.linspace(0, 1, fade)[:, None]
    body[:fade] = samples[2 * length:2 * length + fade] * (1 - ramp) + body[:fade] * ramp
    return body, float(scores[lag - 200])


def write(path: Path, samples: np.ndarray, rate: float, quality: float) -> None:
    samples = np.clip(samples * GAIN, -1, 1)
    if samples.ndim == 2 and np.array_equal(samples[:, 0], samples[:, 1]):
        samples = samples[:, 0]
    channels = 1 if samples.ndim == 1 else samples.shape[1]
    with soundfile.SoundFile(path, "w", int(round(rate)), channels, format="OGG", subtype="VORBIS",
                             compression_level=1 - quality) as file:
        for at in range(0, len(samples), 65536):
            file.write(samples[at:at + 65536])


def sound(job: tuple[str, str, int]) -> str:
    core, rom_file, sequence = job
    samples, rate, _ = record(core, rom_file, sequence, 10)
    write(DATA / f"sfx_{sequence:03d}.ogg", samples.mean(1), rate, 0.4)
    return f"sound {sequence}: {len(samples) / rate:.2f} s, peak {np.abs(samples).max() * GAIN:.2f}"


def song(job: tuple[str, str, int]) -> str:
    core, rom_file, sequence = job
    samples, rate, ended = record(core, rom_file, sequence, 300)
    path = DATA / "music" / f"song_{sequence:03d}.ogg"
    how = "ends"
    if not ended:
        samples, likeness = one_round(samples, rate)
        how = f"one round (likeness {likeness:.2f})"
    write(path, samples, rate, 0.1)
    return f"song {sequence}: {len(samples) / rate:.2f} s, {how}, peak {np.abs(samples).max() * GAIN:.2f}, " \
           f"{path.stat().st_size // 1024} KiB"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path)
    parser.add_argument("core", type=Path)
    parser.add_argument("--jobs", type=int, default=8)
    options = parser.parse_args()
    rom, english = Rom(options.folder / RUSSIAN), Rom(options.folder / ENGLISH)

    attack = {name: rom.sequence(rom.s16(rom.u32(UNIT_INFO + 4 * unit) + 0x5A)) for unit, name in sorted(UNITS.items())}
    attack["Trooper"] = rom.sequence(rom.s16(TROOPER_ROCKET))
    attack["Trooper Close"] = rom.sequence(rom.s16(rom.u32(UNIT_INFO + 4 * 3) + 0x5A))
    attack["Gun-Turret"] = rom.sequence(67)               # 0x807E
    attack["Rocket-Turret"] = rom.sequence(rom.s16(rom.u32(UNIT_INFO + 4 * 20) + 0x5A))
    attack["Palace"] = rom.sequence(rom.s16(rom.u32(UNIT_INFO + 4 * 18) + 0x5A))
    impact = {}
    for name, how in PROJECTILES.items():
        # A Death Hand is the only projectile that takes its explosion from its own unit info.
        number = rom.s16(rom.u32(UNIT_INFO + 4 * 18) + 0x56) if how is None else rom.u8(IMPACTS + how[0] + 6 * how[1])
        impact[name] = rom.explosion(number)
    impact["Gas Infantry"] = rom.explosion(rom.u8(IMPACTS + 23))      # a light shell in the hack, a gas cloud here

    pause = rom.s16(WARNING_PAUSE) * 15
    repeat = {"BaseIsUnderAttack": pause, "EnemyUnitsDetected": pause, "WarningWormSign": pause,
              "HarvesterUnderAttack": rom.s16(0x64E8) // 60}

    def section(title: str, entries: dict[str, int | None]) -> str:
        return f"[{title}]\n" + "".join(f"{k} = {'-' if v is None else f'sfx_{v:03d}.ogg'}\n" for k, v in entries.items())

    (DATA / "music").mkdir(parents=True, exist_ok=True)
    for old in (*DATA.glob("sfx_*.ogg"), *(DATA / "music").glob("song_*.ogg")):
        old.unlink()
    header = ("; Generated by scripts/import-razor-sounds.py from the Razor Missions ROMs. Do not edit.\n"
              "; Attack: by the unit that fires. Impact: by its projectile, or the unit that fired it. '-' is silent, as in the hack.\n")
    (DATA / "SOUNDS.INI").write_text(header + "\n".join((
        section("Sounds", SOUNDS), section("Attack", attack), section("Impact", impact), section("Voices", VOICES),
        "; Seconds before the same warning is given again.\n[Repeat]\n" + "".join(
            f"{name} = {seconds}\n" for name, seconds in repeat.items()))))

    slots: dict[str, list[int]] = {"peace": [rom.song(number) for number in GAME_SONGS], "menu": [MENU]}
    for kind, row in (("briefing", 0), ("win", 1), ("lose", 2)):
        for column, house in enumerate("HAOFS"):
            slots[f"{kind}{house}"] = [rom.song(rom.s16(MENTAT_SONGS + 10 * row + 2 * column))]
    slots |= {"mapchoice": [MAP_CHOICE], "finaleH": [FINALE], "finaleA": [FINALE], "finaleO": [FINALE],
              "credits": [CREDITS]}
    manifest = ("; Generated by scripts/import-razor-sounds.py from the Razor Missions ROMs. Do not edit.\n"
                "[Soundtrack]\nFormat = 1\nName = Razor Missions\nAuthor = Westwood Studios, Razor and Ti_\n")
    for slot, songs in slots.items():
        manifest += f"\n[{slot}]\n" + "".join(f"Track{i} = song_{q:03d}.ogg\n" for i, q in enumerate(songs, 1))
    (DATA / "music/manifest.ini").write_text(manifest)

    used = {v for table in (SOUNDS, attack, impact, VOICES) for v in table.values() if v is not None}
    with tempfile.TemporaryDirectory() as scratch:
        files = {}
        for name, source in (("march", rom), ("english", english)):
            files[name] = str(Path(scratch) / f"{name}.bin")
            Path(files[name]).write_bytes(patched(source))
        core = str(options.core.resolve())
        # The emulator holds one machine per process, and a second sound in the same one could hear the first.
        with ProcessPoolExecutor(options.jobs, mp_context=get_context("spawn"), max_tasks_per_child=1) as pool:
            work = [pool.submit(song, (core, files["march"], q)) for q in sorted({q for s in slots.values() for q in s})]
            work += [pool.submit(sound, (core, files["english" if q in SPEECH else "march"], q)) for q in sorted(used)]
            for job in work:
                print(job.result(), flush=True)


if __name__ == "__main__":
    main()
