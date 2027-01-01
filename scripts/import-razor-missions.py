#!/usr/bin/env python3
"""Generate the Razor and Full Version mods and their 22 campaigns (198 missions) from the original ROM hacks.

Input is M3tro's "Full Version" R82c in English (FullVersion_R82c_EN.gen, with the Russian build
FullVersion_R82c_RU.gen beside it) and a folder with the ROMs of Razor's "Dune Razor Missions" series, R82 V25 of 19.03.2026
(the complete pack, https://disk.yandex.ru/d/AUCPxPjITtd6fQ), plus the English builds of
10.01.2026 (https://disk.yandex.ru/d/NgrSVqebRpeMIA), which only supply the mission texts:

    dune_razor_missions_rus.bin          dune_razor_missions.bin
    dune_razor_missions_origins_rus.bin  dune_razor_missions_origins.bin
    dune_razor_missions_dynasty_rus.bin  dune_razor_missions_dynasty.bin
    dune_razor_missions_remix_rus.bin    dune_razor_missions_remix.bin
    dune_razor_missions_2_rus.bin        (no English build: scripts/razor-missions-2-english.json)

The author has released several R82c builds with different missions. Ours is the one published as
https://dunemod.store/Dune/Archive/M3tro_Full_version_ramka_mod.gen (SHA-256 21ea4dafdf21ac64...); the Russian one is
M3tro_DuneII_Full_Version_rus.gen in the same folder, whose texts are newer than those in the repository.

Every table, map, damage multiplier and tile comes straight from the ROMs. Nothing in the output is
written by hand except the engine mapping below and the translation of Missions 2.

Writes data/maps/campaigns/<set>/{RAZOR*,FULLV}_<H|A|O|F|S>0<1-9>.INI, mods/{Razor,FullVersion}/ObjectData.ini,
include/players/RazorAIRomData.h, include/units/RazorMovementRomData.h and imported_sprites/megadrive/razor/*.png.

    uv run --no-project --with pillow python3 scripts/import-razor-missions.py FOLDER FullVersion_R82c_EN.gen
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import re
import struct
from pathlib import Path
from typing import Callable, NamedTuple

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
ROM_VERSION = "R82 V25 19.03.2026"


class Campaigns(NamedTuple):
    """One ROM of the series. The order and the prefixes are include/misc/RazorMissionsCampaign.h's kSets."""
    prefix: str
    name: str
    rom: str
    houses: str
    folder: str            # in data/maps/campaigns


SETS = (
    Campaigns("RAZOR", "Razor Missions", "dune_razor_missions", "HAOFS", "Razor Missions"),
    Campaigns("RAZOR2", "Razor Missions 2", "dune_razor_missions_2", "HA", "Razor Missions 2"),
    Campaigns("RAZORO", "Razor Missions Origins", "dune_razor_missions_origins", "HAO", "Razor Origins"),
    Campaigns("RAZORD", "Razor Missions Dynasty", "dune_razor_missions_dynasty", "HAO", "Razor Dynasty"),
    Campaigns("RAZORR", "Razor Missions Remix", "dune_razor_missions_remix", "HAOF", "Razor Remix"),
)

FULL_VERSION_SET = Campaigns("FULLV", "Full Version", "FullVersion_R82c_EN", "HAOFS", "Full Version")

# --- ROM addresses, the same in every ROM of R82 V25. Rom.at() gives another hack's address of the same table ----
MAPS, MISSIONS, TEXTS = 0x83C04, 0x83CB8, 0x83D6C
TERRAIN_TYPES = 0x268
UNIT_INFO, STRUCTURE_INFO, FACTORY_LISTS = 0x82494, 0x831B4, 0x25E90
LANDSCAPES = 0x240A0                         # 28 bytes per landscape type; the first five are the throttles
UNIT_ICONS, STRUCTURE_ICONS = 0x5E308, 0x5E2A4                     # 32x24 pictures of the build menu
UNIT_ICON_LINES, STRUCTURE_ICON_LINES, ICON_COLOURS = 0x26206, 0x26226, 0x2623A
HARVEST_DUST = 0x8430E                       # sprite frame per layer (3) and direction (8)
TURRET_WEAPONS, TURRET_RANGES = 0x25E60, 0x25E6C
DAMAGE_MULTIPLIERS = 0x25C3A
AI_TABLES = dict(
    HARV_BONUS=0x242B0, ATTACK_WAVES=0x24996, UNIT_TARGET_PRIO=0x24DA2, STRUCT_TARGET_PRIO=0x24DE2,
    UNIT_BUILD_PRIO=0x24E08, PALACE_RELOAD=0x25306, PLAYER_HARVEST_RATE=0x25344, AI_HARVEST_RATE=0x25368,
    AIR_LIMITS=0x25913, TEAM_ANY_MOVE=0x25E1E, TEAM_EXCLUDED=0x25E20,
)
SPRITES, PALETTE, METATILES = 0x84582, 0x25F42, 0x5A290

# Razor V25 terrain mappings:
# - Dunes (144..159) use the 4-corner Marching Squares dual grid (NW=1, NE=2, SE=4, SW=8) so
#   every dune-to-dune join is continuous and every dune-to-sand edge is 100% pure sand.
#   Tuple entries (tl, tr, bl, br) compose the two rare diagonal saddles from ROM corner quadrants.
# - Mountains (160..175) use 4-way neighbors (U=1, R=2, D=4, L=8); mask 15 uses None -> seamless
#   pebbled plateau interior composed from metatile #105's top-left 2x2 VDP tiles (0113..0116).
RAZOR_DUNE_BITMASK = [
    (102, False), ( 87, False), ( 82, False), ( 89, False),
    ( 95, False), ((153, 127, 127, 147), False), (145, False), (146, False),
    ( 93, False), (151, False), ((127, 88, 148, 127), False), ( 84, False),
    ( 94, False), (157, False), ( 81, False), (159, False),
]
RAZOR_MOUNTAIN_BITMASK = [
    (173, False), (164, False), (162, False), (171, False),
    (161, False), ( 18, False), (161, False), ( 78, False),
    (164, False), (164, False), ( 76, False), (105, False),
    (169, False), ( 79, False), (104, False), (None, False),
]

# --- What each ROM item is in DuneCity --------------------------------------------------------
HOUSES = ("Harkonnen", "Atreides", "Ordos", "Fremen", "Sardaukar", "Mercenary")      # the last one: Full Version only
LETTERS = "HAOFS"
# DuneCity's names of the ground units: C++ enumerator, or two for a squad and its single man.
GROUND_UNITS = {
    2: ("Unit_Infantry", "Unit_Soldier"), 3: ("Unit_Troopers", "Unit_Trooper"), 4: ("Unit_GasInfantry",),
    5: ("Unit_EliteSiegeTank",), 6: ("Unit_Saboteur",), 7: ("Unit_Launcher",), 8: ("Unit_Deviator",), 9: ("Unit_Tank",),
    10: ("Unit_SiegeTank",), 11: ("Unit_Devastator",), 12: ("Unit_SonicTank",), 13: ("Unit_Trike",),
    14: ("Unit_FlameTank",), 15: ("Unit_Quad",), 16: ("Unit_Harvester",), 17: ("Unit_MCV",),
    27: ("Unit_EliteLauncher",), 28: ("Unit_RocketTrike",), 29: ("Unit_ChemicalSiegeTank",), 30: ("Unit_SonicTrike",),
}
MOVEMENT_LANDSCAPES = (("Sand", 0), ("Dunes", 2), ("Rock", 5), ("Slab", 10), ("Mountain", 15), ("Spice", 8), ("Bloom", 14))
TEXT_ORDER = (2, 0, 1, 3, 4)                 # the texts are stored Atreides, Ordos, Harkonnen, Fremen, Sardaukar
HOUSE_SECTIONS = {2: 0, 3: 1, 4: 2, 11: 3, 5: 4}
UNITS = {
    0: "Carryall", 1: "Ornithopter", 2: "Infantry", 3: "Troopers", 4: "Gas Infantry", 5: "Elite Siege Tank",
    6: "Saboteur", 7: "Launcher", 8: "Deviator", 9: "Tank", 10: "Siege Tank", 11: "Devastator", 12: "Sonic Tank",
    13: "Trike", 14: "Flame Tank", 15: "Quad", 16: "Harvester", 17: "MCV", 25: "Tame Sandworm", 26: "Frigate",
    27: "Elite Launcher", 28: "Rocket Trike", 29: "Chemical Siege Tank", 30: "Sonic Trike", 31: "Elite Ornithopter",
}
STRUCTURES = (
    "Slab1", "Slab4", "Palace", "Light Factory", "Heavy Factory", "Hightech Factory", "House IX", "WOR",
    "Construction Yard", "Windtrap", "Barracks", "Starport", "Refinery", "Repair Yard", "Wall", "Gun-Turret",
    "Rocket-Turret", "Spice Silo", "Radar",
)
MAP_NAMES = {"Slab1": "Concrete", "Construction Yard": "Const Yard", "Radar": "Outpost"}
MODES = {3: "Guard", 4: "Area Guard", 5: "Harvest", 7: "Stop", 8: "Ambush", 9: "Sabotage", 11: "Hunt"}
TEAM_MODES = {78: "Normal", 75: "Kamikaze", 71: "Guard", 83: "Staging", 70: "Flee"}
TEAM_TYPES = {70: "Foot", 87: "Wheeled", 84: "Tracked"}
LAYOUTS = {0: (1, 1), 3: (2, 2), 5: (3, 2), 6: (3, 3)}
WORM_SPEED = round(61.44 / 35, 4)             # speed 60 on sand (throttle 192): 35 frames per tile
SANDY = "-^~+"
VOID = 17                                    # the strips between and beyond the maps of Missions 2
DROPS = {0: "North", 1: "East", 2: "South", 3: "West", 4: "Air", 5: "Visible", 6: "Enemybase", 7: "Homebase"}
# Landscape type -> map character. 15 is the hack's boulder-strewn mountain: only infantry crosses it, as on
# full mountain. Type 7 (foothills) is open to every vehicle in the hack, so it is rock here.
TERRAIN = {0: "-", 1: "%", 2: "^", 3: "^", 4: "%", 5: "%", 6: "@", 7: "%", 8: "~", 9: "+", 10: "%", 11: "%",
           12: "%", 13: "%", 14: "O", 15: "@"}


class Hack(NamedTuple):
    """What differs between the ROM hacks that share this engine (include/mod/MegaDriveHack.h)."""
    mod: str
    author: str
    credits: str                                 # of the generated missions
    source: str                                  # of the generated object data
    versions: tuple[bytes, ...]                  # one of these texts is in the ROM
    address: Callable[[int], int]                # Razor's address of a table -> this hack's
    units: dict[int, str]                        # ROM unit -> DuneCity's name in ObjectData.ini and maps
    ground: dict[int, tuple[str, ...]]           # the ones that walk or drive -> C++ enumerators
    weapons: tuple[tuple[str, int], ...]         # ObjectData::kRazorWeaponClasses -> row of DAMAGE_MULTIPLIERS


RAZOR = Hack("Razor", "Razor", f"Razor, Ti_ and Zenon ({ROM_VERSION})",
             f'"Razor Missions" ({ROM_VERSION})', (ROM_VERSION.encode(), b"R82 V25 10.01.2026"), lambda at: at,
             UNITS, GROUND_UNITS, (("SmallArms", 0), ("LightRocket", 2), ("HeavyRocket", 3), ("CannonShell", 16),
                                   ("StingrayOrka", 17), ("SonicWave", 20)))

# M3tro's Full Version R82c is built from the same engine as Razor R82; its code and tables are only moved. Its units
# 4 and 5 are the single men of the squads 2 and 3, and it uses slots 14 and 27 to 31 for other units than Razor.
FULL_VERSION = Hack(
    "FullVersion", "M3tro", "M3tro (Full Version R82c)", '"Dune 2 Alternate: Full Version" (R82c)',
    (b"DUNEHACK R82c: FULL VERSION",),
    lambda at: at if at < 0x1000 else at - 80 if at < 0x21F00 else at if at < 0x25960 else at - 4,
    UNITS | {4: "Soldier", 5: "Trooper", 14: "Raider Trike", 27: "Elite Launcher", 28: "Gas Infantry",
             29: "Sonic Trike", 30: "Chemical Siege Tank"},
    GROUND_UNITS | {2: ("Unit_Infantry",), 3: ("Unit_Troopers",), 4: ("Unit_Soldier",), 5: ("Unit_Trooper",),
                    14: ("Unit_RaiderTrike",), 28: ("Unit_GasInfantry",), 29: ("Unit_SonicTrike",),
                    30: ("Unit_ChemicalSiegeTank",)},
    # Rockets that hit open sand use other rows (0x1D2C2): the anti-air rocket's is the cannon shell's.
    (("SmallArms", 0), ("LightRocket", 2), ("HeavyRocket", 3), ("CannonShell", 1), ("SonicWave", 20),
     ("HeavyRocketOnSand", 8), ("AntiAirRocket", 5), ("DeathHand", 11), ("Wreck", 6)))


class Rom:
    """One ROM of the series, with the few addresses that differ between them."""

    def __init__(self, path: Path, hack: Hack = RAZOR):
        self.data, self.hack, self.at = path.read_bytes(), hack, hack.address
        self.russian = path.stem.lower().endswith(("_rus", "_ru"))
        if not any(version in self.data for version in hack.versions):
            raise SystemExit(f"{path} is not a {hack.mod} ROM of the version this importer knows")
        # Missions 2 has maps of 128x128 cells; the others have 64x64, or 32x32 for the small ones.
        self.wide = self.bytes(self.at(0x20C0C), 8) == bytes.fromhex("00020002007d007d")
        # Of a full map, the first cell and the number of cells that are in play (ROM map info table).
        first, _, cells, _ = struct.unpack(">4H", self.bytes(self.at(0x20C0C if self.wide else 0x20AFC), 8))
        self.first, self.cells, self.stride = first, cells, 128 if self.wide else 64
        if not self.wide and (first, cells) != (1, 62):
            raise SystemExit(f"{path}: unexpected map size table")
        if hack is not RAZOR:
            # Address, first tile number, count: its map loader 0x280A8 and the four copies of 0x5DDC.
            self.tiles = ((0x1BFCA2, 0, 944), (0x1C9F0C, 0x3B0, 588), (0x1C92EC, 0x6C0, 41), (0x1C980C, 0x7CC, 36))
        elif self.wide:
            self.tiles = ((0x85486, 0, 924), (0x8F496, 0x39C, 605), (0x8E876, 0x6C0, 41), (0x8ED96, 0x7CC, 36))
        else:
            self.tiles = ((0x1A5DA2, 0, 924), (0x1AFDA6, 0x39C, 605), (0x1AF186, 0x6C0, 41), (0x1AF6A6, 0x7CC, 36))

    def bytes(self, at: int, size: int) -> bytes:
        if at + size > len(self.data):
            raise SystemExit(f"0x{at:x} is outside the ROM")
        return self.data[at:at + size]

    def u8(self, at: int) -> int:
        return self.bytes(at, 1)[0]

    def u16(self, at: int) -> int:
        return int.from_bytes(self.bytes(at, 2), "big")

    def s16(self, at: int) -> int:
        return int.from_bytes(self.bytes(at, 2), "big", signed=True)

    def u32(self, at: int) -> int:
        return int.from_bytes(self.bytes(at, 4), "big")

    def sprite(self, number: int) -> int:
        """Address of a sprite's list of pieces."""
        return self.u32(self.at(SPRITES) + 8 * number + 4) & 0xFFFFFF

    def string(self, at: int) -> str:
        raw = self.bytes(at, self.data.index(0, at) - at)
        return russian_text(raw) if self.russian else raw.decode("latin1").replace("`", "'")

    def text(self, index: int) -> str:
        raw = self.string(self.u32(self.at(TEXTS) + 4 * index))
        if self.russian:
            return raw
        text = re.sub(r"\s+", " ", raw).strip()
        text = re.sub(r"([.!?,;:])(?=[A-Za-z])", r"\1 ", text)        # the ROM breaks lines after punctuation
        if self.hack is not RAZOR:
            text = sentence_case(text)
        for name in HOUSES[:5] + ("Arrakis",):
            text = re.sub(rf"\b{name}\b", name, text, flags=re.I)
        text = re.sub(r"\bhouse (?=" + "|".join(HOUSES) + ")", "House ", text)
        text = re.sub(r"\bshai[- ]hulud", "Shai-Hulud", text, flags=re.I)
        return re.sub(r"(^|[.!?] )([a-z])", lambda m: m[1] + m[2].upper(), text)


# The Russian fonts reuse Latin lookalikes. Their other letters are Windows-1251, including A8 = Ё.
# The all-capital 8x8 fonts at Razor 0x57488..0x57EE8 (Full Version: -4) include Ъ/Ь/Й and Ё.
RUSSIAN_LOOKALIKES = str.maketrans("ABCEHKMOPTXYabcehkmoptxy", "АВСЕНКМОРТХУавсенкмортху")


def russian_text(raw: bytes) -> str:
    text = raw.decode("cp1251").replace("`", "'")
    # Keep actual Latin words/roman numerals; the Russian prose also spells whole words in lookalikes.
    def word(match: re.Match) -> str:
        word = match[0]
        if word.upper() in ("I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "MCV", "M.C.V",
                            "DUNE", "RAZOR", "MISSIONS", "FULL", "VERSION", "R82", "APC", "MLRS"):
            return word
        if re.search("[А-Яа-яЁё]", word) or all(char == "." or ord(char) in RUSSIAN_LOOKALIKES for char in word):
            return word.translate(RUSSIAN_LOOKALIKES)
        return word
    text = re.sub(r"[A-Za-zА-Яа-яЁё]+(?:\.[A-Za-z]+)*", word, text)
    # Full Version also uses the identical '3' tile for Cyrillic З inside words, never in quantities.
    text = re.sub(r"3(?=[А-Яа-яЁё])|(?<=[А-Яа-яЁё])3|(?<=[А-Яа-яЁё]\.)3(?=\.[А-Яа-яЁё])", "З", text)
    # A punctuation boundary is a new ROM line, not a missing word space. Keep decimals/initials intact.
    text = re.sub(r"([A-Za-zА-Яа-яЁё]{2,}[.!?]+|[IVX]\.|[,;:!?])(?=[А-Яа-яЁё])", r"\1 ", text)
    # Both ROM fonts display capitals even where the authored bytes mix upper/lower case.
    return re.sub(r"\s+", " ", text).strip().upper()


CAPITALS = {name.lower(): name for name in (
    "Radnor", "Cyril", "Ammon", "Syaksa", "Paul", "Muad'Dib", "Shaddam", "Vladimir", "Corrino", "Dune", "Harkonnens",
    "Emperor", "Paddishah-Emperor", "Baron", "Mentat", "I", "IV", "WoR", "MLRS", "APC", "IX", "Ixian")}


def sentence_case(text: str) -> str:
    """Full Version mixes the console game's all-capital sentences with new ones in small letters. One style for all."""
    def word(match: re.Match) -> str:
        raw = match[0]
        base, ending = (raw[:-2], raw[-2:].lower()) if raw[-2:].lower() == "'s" else (raw, "")
        if base.lower() in CAPITALS:
            return CAPITALS[base.lower()] + ending
        if "J" in raw:                           # M3tro's small letters have no j
            return raw.lower()
        return raw if raw[1:].islower() or len(raw) == 1 and raw.lower() != "a" else raw.lower()
    text = re.sub(r"[A-Za-z][A-Za-z'-]*", word, text)
    return re.sub(r"(^|[.!?] )([a-z])", lambda m: m[1] + m[2].upper(), text)


# --- Missions ---------------------------------------------------------------------------------

def parse_mission(rom: Rom, p: int) -> dict:
    d: dict = dict(basic={}, houses={}, teams=[], units=[], structures=[], reinforcements=[], choam={}, bloom=[], seed=0)
    while not rom.u8(p) & 0x80:
        section, key = rom.u8(p), rom.u8(p + 1)
        p += 2
        words = lambda n: [rom.u16(p + 2 * i) for i in range(n)]
        if section == 0 and key <= 2:
            size = rom.u16(p)
            d["basic"][("LosePicture", "WinPicture", "BriefPicture")[key]] = \
                rom.bytes(p + 2, size).split(b"\0")[0].decode("latin1")
            p += 2 + size
        elif section == 0 and key <= 8:
            d["basic"][("timeout", "scale", "cursor", "tactical", "lose", "win")[key - 3]] = rom.u16(p)
            p += 2
        elif section == 1 and key in b"BF":
            size = rom.u16(p)
            if key == ord("B"):
                d["bloom"] = [rom.u16(p + 2 + 2 * i) for i in range(size)]
            p += 2 + 2 * size
        elif section == 1 and key == ord("S"):
            d["seed"] = rom.u16(p)
            p += 2
        elif section in HOUSE_SECTIONS:
            d["houses"].setdefault(HOUSE_SECTIONS[section], {})[chr(key)] = rom.u16(p)
            p += 2
        elif section == 6:
            d["choam"][key] = rom.s16(p)
            p += 2
        elif section == 7:
            d["teams"].append(words(5))
            p += 10
        elif section == 8:
            d["units"].append(words(6))
            p += 12
        elif section == 9 and key == ord("G"):
            d["structures"].append((None, *words(3)))
            p += 6
        elif section == 9:
            d["structures"].append(tuple(words(5)))
            p += 10
        elif section == 10:
            d["reinforcements"].append((*words(3), rom.u8(p + 6), rom.u8(p + 7)))
            p += 8
        else:
            raise SystemExit(f"unknown mission record {section}/{key} at 0x{p - 2:x}")
    return d


def mission_ini(rom: Rom, campaigns: Campaigns, texts: list[str], changes: list[str], house: int, number: int) -> str:
    d = parse_mission(rom, rom.u32(rom.at(MISSIONS) + 4 * (house * 9 + number - 1)))
    if campaigns.prefix == "FULLV" and (house, number) == (4, 4):          # an Atreides Palace in the frame around the map
        d["structures"] = [s for s in d["structures"] if s[0] is None or s[4] != 4095]
    basic, small = d["basic"], d["basic"]["scale"] == 1
    # The large maps have a frame of cells that are not in play.
    first, stride, wide, high = (0, 32, 32, 32) if small else (rom.first, rom.stride, rom.cells, rom.cells)
    at = rom.u32(rom.at(MAPS) + 4 * (d["seed"] - 1))
    types = rom.bytes(rom.at(TERRAIN_TYPES), 256)
    if rom.wide:
        # Missions 2 fences the maps that are not square off with strips of void; nothing beyond them is used.
        void = lambda x, y: types[rom.u8(at + y * stride + x)] == VOID
        wide = next((x for x in range(first, first + wide) if void(x, first)), first + wide) - first
        high = next((y for y in range(first, first + high) if void(first, y)), first + high) - first
    # Positions of a small map still count 64 cells to a row.
    row = max(stride, 64)
    raw_rows = [[rom.u8(at + (y + first) * stride + x + first) for x in range(wide)] for y in range(high)]
    razor = rom.hack is RAZOR
    # Full Version also paints walls, concrete and pieces of buildings on its maps, which no house owns: the walls and the
    # concrete go to the house of the nearest building, the pieces are obstacles. Metatile 254 has no type; it is rock.
    terrain = TERRAIN if razor else TERRAIN | {12: "@", 255: "%"}
    rows = [[terrain[types[mid]] for mid in raw_row] for raw_row in raw_rows]

    def cell(pos: int) -> int | None:
        x, y = pos % row - first, pos // row - first
        return y * wide + x if 0 <= x < wide and 0 <= y < high else None

    def must(pos: int) -> int:
        found = cell(pos)
        if found is None:
            raise SystemExit(f"{campaigns.name}, {HOUSES[house]} {number}: position {pos} is outside the map")
        return found

    def delivery(pos: int) -> int:
        """Deliveries count 32 cells to a row on the small maps; on the large ones a few name the frame."""
        x, y = (min(max(pos % row - first, 0), wide - 1), min(max(pos // row - first, 0), high - 1))
        return pos if small else y * wide + x

    for pos in d["bloom"]:                       # a few of the hack's blooms lie outside its small maps
        spot = cell(pos)
        if spot is not None:
            rows[spot // wide][spot % wide] = "O"

    out = [
        f"; {campaigns.name}, House {HOUSES[house]}, mission {number}. Generated by scripts/import-razor-missions.py",
        f"; from the ROM hack by {rom.hack.credits}. Do not edit by hand.",
        "", "[BASIC]", "Version=2", f"Author={rom.hack.author}", f"TechLevel={number}",
        # ROM 0x24D74, 0x6FDC/0x1F728 (Missions 2: 0x1F838, Full Version: 0x1F6D8):
        # every 180 seconds, a chance of three radius-five fields on bare sand. These are not blooms or initial spice.
        f"SpiceGrowthChance={rom.u8(rom.at(0x24D74) + house * 9 + number - 1)}",
        f"SpiceGrowthCoordinateMask={rom.stride - 1}", f"SpiceGrowthMapOffset={first}",
        # The hack's own win and lose rules (include/misc/RazorMissionRules.h) sit above the classic flags.
        f"WinFlags={basic['win'] << 16}", f"LoseFlags={basic['lose'] << 16}",
        f"TimeoutSeconds={basic['timeout'] * 5}",
        *(f"{key}={basic[key]}" for key in ("LosePicture", "WinPicture", "BriefPicture")),
        f"Name=House {HOUSES[house]}, mission {number}", f"Mod={rom.hack.mod}",
        *changes,
        "", "[MAP]", f"SizeX={wide}", f"SizeY={high}", *(f"{y:03}={''.join(row)}" for y, row in enumerate(rows)),
        "", "[MEGADRIVE_TILES]", *(["Sheet=dynasty"] if campaigns.prefix == "RAZORD" else []), *(f"{y:03}={''.join(f'{mid:02X}' for mid in raw_row)}" for y, raw_row in enumerate(raw_rows)),
    ]

    units = rom.hack.units
    side = {house} | ({1, 3} if house in (1, 3) else set())      # the hack allies Atreides and Fremen with each other
    # The ROM can name a house only in a future wave. It still needs an owner and side before that wave arrives.
    extras = ({h for h, *_ in d["units"]} | {h for h, *_ in d["reinforcements"]}) - set(d["houses"])
    if not razor:                                # Full Version gives such houses whole bases, but still no commander
        extras |= {h for _, h, *_ in (s for s in d["structures"] if s[0] is not None)} - set(d["houses"])

    def team(h: int) -> int:
        """0x58C: Atreides and Fremen fight all the others, also when neither is the player. The Razor mod has never
        told the player's enemies apart."""
        return 1 if h in side else 2 if razor or h not in (1, 3) else 3

    for h, info in sorted((d["houses"] | {h: {"B": 0, "C": 0, "Q": 0, "M": 0} for h in extras}).items()):
        if chr(info["B"]) == "H" and h != house:
            raise SystemExit(f"{HOUSES[house]} {number}: unexpected human house {h}")
        out += ["", f"[{HOUSES[h]}]", f"Credits={info['C']}", f"Quota={info['Q']}", f"MaxUnit={info['M']}",
                f"Brain=Team{team(h)}", *(["Players=None"] if h in extras and not razor else [])]
    out += ["", "[CHOAM]", *(f"{units[unit]}={count}" for unit, count in sorted(d["choam"].items()) if unit in units)]
    out += ["", "[TEAMS]", *(f"{i}={HOUSES[h]},{TEAM_MODES[ai]},{TEAM_TYPES[kind]},{low},{high}"
                             for i, (h, ai, kind, low, high) in enumerate(d["teams"], 1))]
    def start(unit: str, pos: int) -> int:
        """One worm of the hack starts on a rocky cell; DuneCity's worms need sand, so it takes the nearest."""
        at = must(pos)
        if unit != "Tame Sandworm" or rows[at // wide][at % wide] in SANDY:
            return at
        return min((y * wide + x for y in range(high) for x in range(wide) if rows[y][x] in SANDY),
                   key=lambda c: ((c % wide - at % wide) ** 2 + (c // wide - at // wide) ** 2, c))

    unit_tiles = {start(units[unit], pos) for _, unit, _, pos, _, _ in d["units"]}
    # Action 9 is Sabotage, not Hunt (action table 0x20B7A). The engine's Saboteur has its own building assault.
    out += ["", "[UNITS]", *(f"ID{i:03}={HOUSES[h]},{units[unit]},{health or 1},{start(units[unit], pos)},{angle & 255},{MODES[mode] if mode != 9 or units[unit] in ('Infantry', 'Troopers', 'Gas Infantry', 'Soldier', 'Trooper') else 'Hunt'}"
                             for i, (h, unit, health, pos, angle, mode) in enumerate(d["units"], 1))]
    out += ["", "[STRUCTURES]"]

    def layout(kind: int) -> tuple[int, int]:
        return LAYOUTS[rom.u16(rom.u32(rom.at(STRUCTURE_INFO) + 4 * kind) + 0x3C)]

    # Six buildings of Full Version reach into the frame around the map: move them inside to the nearest site clear
    # of other buildings and starting units.
    sites: dict[int, int] = {}
    covered: set[int] = set()                    # a building replaces the walls and slabs drawn beneath it
    overhanging = []
    for index, _, kind, health, pos in (r for r in d["structures"] if r[0] is not None):
        across, down = layout(kind)
        at = must(pos)
        if health and (at % wide + across > wide or at // wide + down > high):
            overhanging.append((index, at, across, down))
        else:
            sites[index] = at
            if health:
                covered |= {at + y * wide + x for y in range(down) for x in range(across)}
    for index, at, across, down in overhanging:
        tx, ty = min(at % wide, wide - across), min(at // wide, high - down)
        blocked = covered | unit_tiles
        best = min(
            ((x, y) for y in range(high - down + 1) for x in range(wide - across + 1)
             if all((y + dy) * wide + (x + dx) not in blocked for dy in range(down) for dx in range(across))),
            key=lambda p: ((p[0] - tx) ** 2 + (p[1] - ty) ** 2, p[1], p[0]),
        )
        placed_at = best[1] * wide + best[0]
        sites[index] = placed_at
        covered |= {placed_at + y * wide + x for y in range(down) for x in range(across)}

    emitted_gen: set[int] = set()
    for record in d["structures"]:
        if record[0] is None:
            _, pos, h, kind = record
            at = must(pos)
            across, down = layout(kind) if STRUCTURES[kind] == "Slab4" else (1, 1)
            for dy in range(down):
                for dx in range(across):
                    tx, ty = at % wide + dx, at // wide + dy
                    if not (0 <= tx < wide and 0 <= ty < high):
                        continue
                    tile_idx = ty * wide + tx
                    if tile_idx in covered or tile_idx in emitted_gen or (not razor and STRUCTURES[kind] == "Wall" and tile_idx in unit_tiles):
                        continue
                    emitted_gen.add(tile_idx)
                    out.append(f"GEN{tile_idx}={HOUSES[h]},{'Wall' if STRUCTURES[kind] == 'Wall' else 'Concrete'}")
    planned_lines = []
    for index, h, kind, health, pos in (r for r in d["structures"] if r[0] is not None):
        # Health 0 marks the hack's planned buildings: the house has to build them itself, from its MCV.
        if health:
            out.append(f"ID{index:03}={HOUSES[h]},{MAP_NAMES.get(STRUCTURES[kind], STRUCTURES[kind])},{health},{sites[index]}")
        else:
            planned_lines.append(f"ID{index:03}={HOUSES[h]},{MAP_NAMES.get(STRUCTURES[kind], STRUCTURES[kind])},{sites[index]}")
    standing = [(sites[index], h) for index, h, _, health, _ in (r for r in d["structures"] if r[0] is not None) if health]
    placed = covered | emitted_gen
    for spot, kind in ((y * wide + x, types[mid]) for y, line in enumerate(raw_rows) for x, mid in enumerate(line)):
        if not razor and kind in (10, 11) and spot not in placed and standing and not (kind == 11 and spot in unit_tiles):
            nearest = min(standing, key=lambda s: ((s[0] % wide - spot % wide) ** 2 + (s[0] // wide - spot // wide) ** 2, s))
            out.append(f"GEN{spot}={HOUSES[nearest[1]]},{'Wall' if kind == 11 else 'Concrete'}")
    if planned_lines:
        out += ["", "[PLANNED_STRUCTURES]", *planned_lines]
    out += ["", "[REINFORCEMENTS]"]
    count = 0
    for h, unit, pos, delay, repeat in d["reinforcements"]:
        where = DROPS[pos] if pos < 8 else f"Cell:{delivery(pos)}"
        endless = repeat >= 10
        for turn in range(1 if endless else repeat + 1):
            count += 1
            out.append(f"{count}={HOUSES[h]},{units[unit]},{where},{delay * (turn + 1)}{'+' if endless else ''}")

    brief, win, lose, advice = texts
    out += ["", "[BRIEFING]", f"Text={brief} {advice}",
            f"Briefing={brief}", f"Advice={advice}", f"Win={win}", f"Lose={lose}", ""]
    return "\n".join(out)


# --- Object data ------------------------------------------------------------------------------

def movement_class(rom: Rom, unit: int) -> int:
    """The throttle column of a ground unit: foot, tracked, harvester, wheeled, or 4 for the Stingray's hover drive."""
    a = rom.u32(rom.at(UNIT_INFO) + 4 * unit)
    return 4 if rom.u16(a + 0x38) & 0x800 else rom.u16(a + 0x3E)


def tile_frames(rom: Rom, unit: int, landscape: int) -> int:
    """Frames (1/60 s) the hack takes for one straight tile. include/units/RazorMovement.h explains and repeats this."""
    speed = rom.u16(rom.u32(rom.at(UNIT_INFO) + 4 * unit) + 0x42) * rom.u8(rom.at(LANDSCAPES) + 28 * landscape + movement_class(rom, unit)) + 0x50 >> 8
    moves = -(-8 * 256 // (255 if speed >= 16 else speed * 16))
    return -(-3 * moves // 15) * 15 + (0 if unit in (6, 16, 17) else 5)


def reload_cycles(delay: int) -> int:
    """Game cycles (16 ms) from a unit's shot to its next one. The hack counts its delay down every third frame of 60
    a second and doubles it; a shot itself takes 5 more. Measured on every unit, scenarios/harness/razor-combat.inc."""
    return round((delay * 6 + 5) * 62.5 / 60)


def turret_reload_cycles(delay: int) -> int:
    """The same for the two turrets, whose script waits 53 frames of its own (174 and 232 frames measured)."""
    return round((delay * 3 + 53) * 62.5 / 60)


# Tiles an aircraft flies in a frame. The table's speeds (180, 100, 120) are scaled by each script's own throttle and cut
# to whole sixteenths of a tile per step, so these are measured.
AIR_TILES_PER_FRAME = {"Carryall": 0.133, "Ornithopter": 0.057, "Elite Ornithopter": 0.0727, "Frigate": 0.135}


def air_tiles_per_frame(rom: Rom, unit: int, name: str) -> float:
    """Full Version flies by the same scripts, but swaps the two ornithopters' speeds and has a Frigate of 120, not 130:
    the values measured in Razor for those speeds, the Frigate's in proportion."""
    if rom.hack is FULL_VERSION and name in ("Ornithopter", "Elite Ornithopter", "Frigate"):
        speed = rom.u16(rom.u32(rom.at(UNIT_INFO) + 4 * unit) + 0x42)
        return round(0.135 * speed / 130, 4) if name == "Frigate" else {100: 0.057, 120: 0.0727}[speed]
    return AIR_TILES_PER_FRAME.get(name, 0.1)


# Full Version's vehicles whose crew may get out (UNIT_INFO + 0x0E: who, + 0x0F: the chance of 256). Devastator, Heavy
# MLRS and Annihilator have the bytes too, but blow up instead, as M3tro's unit table says.
WRECKS_LEAVE_MEN = (7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 28, 29)


def house_troopers(rom: Rom, single: bool) -> dict:
    """Full Version's Troopers of the Fremen and the Sardaukar have weapons of their own (0x25D8A; code 0x1B026)."""
    found = {}
    for letter, k in (("F", 0), ("S", 1), ("M", 1)):     # the mercenaries use the Sardaukar's
        entry = 2 * k + single
        found |= {f"WeaponRange({letter})": rom.u16(rom.at(0x25D8A) + 2 * entry),
                  f"WeaponDamage({letter})": rom.u16(rom.at(0x25D92) + 2 * entry),
                  f"WeaponReloadTime({letter})": reload_cycles(rom.u16(rom.at(0x25D9A) + 2 * entry)),
                  f"ViewRange({letter})": rom.u16(rom.at(0x25DAA) + 2 * entry)}
    return found


def object_data(rom: Rom) -> str:
    """mods/<the hack's>/ObjectData.ini: its numbers in DuneCity's units."""
    razor = rom.hack is RAZOR

    def requires(mask: int, skip: tuple[str, ...] = ()) -> str:
        return ", ".join(s for i, s in enumerate(STRUCTURES) if mask >> i & 1 and s not in skip) or "Invalid"

    factory = {unit: STRUCTURES[row]                     # the first factory that lists a unit builds it
               for row in (6, 10, 7, 5, 3, 4) for unit in rom.bytes(rom.at(FACTORY_LISTS) + (row - 3) * 16, 16) if unit != 255}
    factory[3] = "WOR"                                   # both squads come from either infantry building
    factory[2] = "Barracks"
    if not razor:                                        # and so do Full Version's single men
        factory[4], factory[5] = "Barracks", "WOR"

    def barred(info: int) -> dict:
        """The upgrade the factory needs first, and the houses that cannot build the item."""
        houses, level = rom.u8(info + 0x32), rom.u8(info + 0x21)
        return ({"UpgradeLevel": level} if level else {}) | \
            {f"Builder({LETTERS[h]})": "Invalid" for h in range(5) if not houses >> h & 1}

    def house_requires(mask: int) -> dict:
        """A house that cannot build a required factory needs the one that stands in for it (0xA09E)."""
        found = {}
        for h in range(5):
            own = mask
            for lacking, instead in ((3, 4), (7, 10), (10, 7)):
                if mask >> lacking & 1 and not rom.u8(rom.u32(rom.at(STRUCTURE_INFO) + 4 * lacking) + 0x32) >> h & 1:
                    own = own & ~(1 << lacking) | 1 << instead
            if own != mask:
                found[f"Prerequisite({LETTERS[h]})"] = requires(own)
        return found

    out = [
        f"# {rom.hack.mod} mod: units and structures of the Mega Drive hack {rom.hack.source}.",
        "# Generated by scripts/import-razor-missions.py from the hack's own tables. Do not edit by hand.",
        "", "[Map Settings]", "UnitLimitSmallMap = 50", "UnitLimitMediumMap = 50", "UnitLimitLargeMap = 100",
        "UnitLimitHugeMap = 200", "",
        "[default structure]", "Enabled = false", "BuildTime = 80", "Builder = Invalid", "TechLevel = -1", "",
        "[default unit]", "Enabled = false", "MaxSpeed = 2.0", "TurnSpeed = 0.0625", "BuildTime = 80",
        "Builder = Invalid", "TechLevel = 1", "",
    ]

    guns = [rom.u16(rom.at(TURRET_WEAPONS) + 2 * i) for i in range(6)]       # damage, delay: rocket, rocket up close, gun
    ranges = [rom.u16(rom.at(TURRET_RANGES) + 2 * i) for i in range(2)]      # gun, rocket
    for i, name in enumerate(STRUCTURES):
        a = rom.u32(rom.at(STRUCTURE_INFO) + 4 * i)
        yard = name == "Construction Yard"
        entry = {
            "Enabled": "true", "HitPoints": rom.u16(a + 0x10), "Price": rom.u16(a + 0x16),
            "Power": rom.s16(a + 0x3A), "ViewRange": rom.u16(a + 0x12), "Capacity": rom.u16(a + 0x38),
            "BuildTime": rom.u16(a + 0x18), "InfSpawnProp": 0,           # nobody walks out of a destroyed building
            "Builder": "Invalid" if yard else "Construction Yard", "TechLevel": max(1, rom.u16(a + 0x1A)),
            "Prerequisite": "Invalid" if yard else requires(rom.u32(a + 0x1C)),
        }
        if yard:
            del entry["TechLevel"]                # it is never built, only unpacked from an MCV
        else:
            entry |= barred(a) | ({} if razor else house_requires(rom.u32(a + 0x1C)))
        if name == "Slab1":
            entry["Enabled"] = "false"            # the menu offers only the four-tile slab
        if razor:
            if name == "WOR":
                entry |= {"Enabled": "false", "Enabled(H)": "true", "Enabled(S)": "true"}
            elif name == "Barracks":
                entry |= {"Enabled(H)": "false", "Enabled(S)": "false"}
        if name.startswith("Slab"):
            entry = {k: v for k, v in entry.items() if k not in ("HitPoints", "Capacity", "InfSpawnProp")}
        if name == "Gun-Turret":
            entry |= {"WeaponDamage": guns[4], "WeaponRange": ranges[0], "WeaponReloadTime": turret_reload_cycles(guns[5]), "TurnSpeed": 0.03}
        if name == "Rocket-Turret":
            entry |= {"WeaponDamage": guns[0], "WeaponRange": ranges[1], "WeaponReloadTime": turret_reload_cycles(guns[1]), "TurnSpeed": 0.05}
        out += [f"[{name}]", *(f"{k} = {v}" for k, v in entry.items()), ""]

    # Unit entries count from zero. Razor also uses zero for units normally
    # gated by their factory, IX or the Palace. Keep the author's earliest
    # missions even on maps starting with those buildings (Emu-Land #1726477).
    razor_first_mission = {
        "Carryall": 2, "Tank": 3, "Gas Infantry": 5, "Deviator": 5, "Devastator": 5,
        "Sonic Tank": 5, "Tame Sandworm": 5, "Elite Launcher": 5,
    }
    squads = {"Infantry": "Soldier", "Troopers": "Trooper"}
    for i, name in sorted(rom.hack.units.items()):
        a = rom.u32(rom.at(UNIT_INFO) + 4 * i)
        air = rom.u16(a + 0x3E) == 4
        ground = i in rom.hack.ground
        built = i in factory
        entry = {
            "Enabled": "true", "HitPoints": rom.u16(a + 0x10), "Price": rom.u16(a + 0x16),
            "ViewRange": rom.u16(a + 0x12) or (5 if air else 1), "WeaponDamage": rom.u16(a + 0x54),
            "WeaponRange": min(rom.u16(a + 0x52), 9), "WeaponReloadTime": reload_cycles(rom.u16(a + 0x50)),
            # Ground units: the speed on rock (RazorMovement.h does the rest); 61.44 = 64 units per tile, 16 ms per
            # cycle, 60 frames a second. Aircraft: their mean way over all directions on a running ROM.
            "MaxSpeed": round(61.44 / tile_frames(rom, i, 5) if ground else 61.44 * air_tiles_per_frame(rom, i, name)
                              * (1.5 if rom.hack is RAZOR and name in ("Ornithopter", "Elite Ornithopter") else 1), 4),
            # Every second frame a unit turns by its turn speed * 4 of 256; on foot and on tracks it also
            # turns with each movement tick, every third frame.
            "TurnSpeed": round((0.1 if ground and rom.u16(a + 0x3E) < 2 else 0.06) * rom.u16(a + 0x44), 2),
            "BuildTime": rom.u16(a + 0x18),
            # Razor: the MCV's crew, one squad of Rocket Troopers. Full Version: the chance in percent of the man or squad
            # that MegaDriveRules::wreckLeaves() names.
            "InfSpawnProp": (100 if name == "MCV" else 0) if razor else
                            round(rom.u8(a + 0x0F) * 100 / 256) if i in WRECKS_LEAVE_MEN else 0,
            "Builder": factory.get(i, "Invalid"),
            "TechLevel": max(rom.u16(a + 0x1A) + 1, razor_first_mission.get(name, 1) if razor else 1),
            "Prerequisite": requires(rom.u32(a + 0x1C)),
        }
        if name in ("Ornithopter", "Elite Ornithopter"):
            entry |= {"WeaponRange": 5, "WeaponReloadTime": 150}       # the hack keeps the scripted attack run
        if name == "Tame Sandworm":
            entry |= {"WeaponDamage": 5000, "WeaponRange": 0, "WeaponReloadTime": 60, "MaxSpeed": WORM_SPEED}
        if name == "Frigate":
            entry |= {"HitPoints": 10000, "Price": 0}
        if not razor and i in (3, 5):
            entry |= house_troopers(rom, single=i == 5)
        if built:
            entry |= barred(a) | ({} if razor else house_requires(rom.u32(a + 0x1C)))
        if razor and name in squads:
            # The hack's squad is one unit. The factories sell "Infantry"; what walks out is DuneCity's Soldier with
            # the whole squad's numbers. The equal price tells the engine so (Game::usesRazorUnitRules).
            squad = dict(entry, Builder="Invalid")
            out += [f"[{squads[name]}]", *(f"{k} = {v}" for k, v in squad.items()), ""]
        out += [f"[{name}]", *(f"{k} = {v}" for k, v in entry.items()), ""]
    worm = rom.u32(rom.at(UNIT_INFO) + 4 * 25)           # the hacks have one worm, wild or called
    out += ["[Sandworm]", "Enabled = true", f"HitPoints = {rom.u16(worm + 0x10)}", "ViewRange = 2", "WeaponDamage = 5000",
            "WeaponReloadTime = 60", f"MaxSpeed = {WORM_SPEED}", "TurnSpeed = 0.06", ""]
    out += [
        f"# {'V25 p' if razor else 'P'}rojectile-type vs movement-class damage multipliers (ROM 0x{rom.at(DAMAGE_MULTIPLIERS):X}, 256 = 100%).",
        "# Columns: Foot, Tracked, Harvester, Wheeled, Air, Sandworm.",
        "[RazorDamageMultipliers]",
    ]
    for key, row in rom.hack.weapons:
        vals = [rom.u16(rom.at(DAMAGE_MULTIPLIERS) + row * 12 + 2 * col) for col in range(6)]
        out.append(f"{key} = {', '.join(str(v) for v in vals)}")
    out.append("")
    if razor:
        build_order = (
            "Slab4", "Wall", "Refinery", "Spice Silo", "Windtrap", "Barracks", "WOR",
            "Light Factory", "Heavy Factory", "Radar", "Hightech Factory", "House IX", "Starport",
            "Palace", "Gun-Turret", "Rocket-Turret", "Repair Yard",
            "MCV", "Harvester", "Tank", "Flame Tank", "Siege Tank", "Launcher",
            "Sonic Tank", "Devastator", "Deviator", "Sonic Trike", "Elite Siege Tank",
            "Trike", "Quad", "Rocket Trike",
        )
        blocks = "\n".join(out).split("\n[")
        header, sections = blocks[0], blocks[1:]
        rank = {name: i for i, name in enumerate(build_order)}
        for name in ("Map Settings", "default structure", "default unit"):
            rank[name] = -1
        sections.sort(key=lambda section: rank.get(section.split("]", 1)[0], len(rank)))
        return header + "\n[" + "\n[".join(sections)
    return "\n".join(out)


def object_changes(rom: Rom, first: Rom) -> list[str]:
    """The [OBJECT CHANGES] of a mission: where its ROM's numbers differ from Razor Missions', the mod's own."""
    def table(text: str) -> dict:
        section, found = "", {}
        for line in text.splitlines():
            if line.startswith("["):
                section = line[1:-1]
            elif " = " in line:
                key, value = line.split(" = ", 1)
                found[section, key] = value
        return found

    own, mod = table(object_data(rom)), table(object_data(first))
    changes = {key: value for key, value in own.items() if mod[key] != value}
    unknown = {key for _, key in changes} - {"TechLevel", "WeaponReloadTime"}
    if unknown or own.keys() != mod.keys():
        raise SystemExit(f"ObjectData::applyMissionChanges() does not know {unknown}")
    return ["", "[OBJECT CHANGES]", *(f"{item}.{key}={value}" for (item, key), value in changes.items())] if changes else []


# --- Sprites ----------------------------------------------------------------------------------

OCTANTS = [(0, 0, 0), (1, 0, 0), (2, 0, 0), (1, 0, 1), (0, 0, 1), (1, 1, 1), (2, 1, 0), (1, 1, 0)]
SECTORS = [(0, 0, 0), (1, 0, 0), (2, 0, 0), (3, 0, 0), (4, 0, 0), (3, 0, 1), (2, 0, 1), (1, 0, 1),
           (0, 0, 1), (1, 1, 1), (2, 1, 1), (3, 1, 1), (4, 1, 0), (3, 1, 0), (2, 1, 0), (1, 1, 0)]
TURRETED = {"tank": 111, "rhino": 116, "siegetank": 121, "wolverine": 126, "devastator": 131, "eradicator": 383}
VEHICLES = {"sonictank_gun": 141, "launcher_gun": 146, "stingray": 367, "deviator": 391, "hurricane": 394,
            "harvester": 248, "mcv": 253, "frigate": 298}
WHEELED = {"quad": 238, "trike": 243, "pitbull": 378}
FOOT = {"infantry": 329, "troopers": 341, "soldier": 311, "trooper": 320, "fedaykin": 311, "saboteur": 301}
SQUADS = ("infantry", "troopers")            # whole squads; soldier and trooper are single men, for saves from before
UNIT_ICON_NAMES = {                                                         # ROM unit -> icon_<name>.png
    0: "carryall", 1: "ornithopter", 2: "infantry", 3: "troopers", 4: "fedaykin", 5: "wolverine", 6: "saboteur",
    7: "launcher", 8: "deviator", 9: "tank", 10: "siegetank", 11: "devastator", 12: "sonictank", 13: "trike", 14: "rhino",
    15: "quad", 16: "harvester", 17: "mcv", 18: "deathhand", 25: "sandworm", 27: "hurricane", 28: "pitbull",
    29: "eradicator", 30: "stingray", 31: "orka"}
STRUCTURE_ICON_NAMES = {k: f"structure_{name}" for k, name in enumerate(
    ("slab1", "slab4", "palace", "light_factory", "heavy_factory", "hightech_factory", "ix", "wor", "construction_yard",
     "windtrap", "barracks", "starport", "refinery", "repair_yard", "wall", "gun_turret", "rocket_turret", "silo", "radar"))}

# The hack's own buildings: 32x32 metatiles left to right, top to bottom. Its Moto-Factory is 3x2 and its
# Hi-Tech 2x2 (getStructureSize). The third number is the frame count of DuneCity's sheet.
BUILDINGS = {
    "palace": (3, 3, 4, range(210, 219)), "light_factory": (3, 2, 6, range(223, 229)),
    "heavy_factory": (3, 2, 8, range(233, 239)), "construction_yard": (2, 2, 4, range(243, 247)),
    "barracks": (2, 2, 4, range(247, 251)), "wor": (2, 2, 4, range(371, 375)),
    "barracks_harkonnen": (2, 2, 4, range(371, 375)),
    "starport": (3, 3, 10, range(255, 264)), "refinery": (3, 2, 10, range(264, 270)),
    "repair_yard": (3, 2, 10, range(270, 276)), "hightech_factory": (2, 2, 8, range(292, 296)),
    "radar": (2, 2, 6, range(296, 300)), "windtrap": (2, 2, 4, range(358, 362)),
    "ix": (2, 2, 4, range(362, 366)), "silo": (2, 2, 4, range(366, 370)),
}
BUILDING_SITES = {(3, 3): range(318, 327), (3, 2): range(327, 333), (2, 2): range(333, 337)}


def icon_look(rom: Rom, lines: int, item: int) -> tuple[int, int | None, list[int]]:
    """Of a build icon: its palette line's first colour, where its last three colours are if not in that line, and
    the three colours that only an icon has."""
    colours = rom.u8(rom.at(lines) + item)
    return (48 if colours == 0 else 16), {254: 67, 255: 64}.get(colours), \
        [rom.u16(rom.at(ICON_COLOURS) + 2 * k) for k in range(3)]


class Art(NamedTuple):
    """Which picture of a ROM is what. scripts/import-megadrive-hack-art.py has those of the other hacks."""
    turreted: dict[str, int]                     # name of the sheets -> first sprite, of 64 frames with a turret
    vehicles: dict[str, int]                     # one picture, 3 sprites for 8 directions
    wheeled: dict[str, int]                      # the same with 5 sprites for 16 directions
    foot: dict[str, int]
    buildings: dict[str, tuple[int, int, int, range]]
    unit_icons: dict[int, str]
    orka: str = "orka"                           # sheet of the second aircraft, sprite 372
    ornithopter: Callable[[int, int], int] = lambda view, frame: 419 + view + 3 * frame    # sprite per direction, wings
    own_tiles: Callable[[int], bool] = lambda source: source != 1 and source >> 24 != 0x7F     # or else they are in the video memory
    recoil: Callable[[Rom, int], int] = lambda rom, sid: rom.sprite(sid + 1)       # the frames of a gun going off
    more_tiles: Callable[[Rom, int], dict[int, bytes]] = lambda rom, sid: {}        # uploaded by the sprite's own code
    shell: int | None = 176                      # cannon/machine-gun sprite; absent in the 1993 engine's sprite table
    icon_look: Callable[[Rom, int, int], tuple[int, int | None, list[int]]] = icon_look


RAZOR_ART = Art(TURRETED, VEHICLES, WHEELED, FOOT, BUILDINGS, UNIT_ICON_NAMES)


def megadrive_importer():
    spec = importlib.util.spec_from_file_location("megadrive", ROOT / "scripts/import-megadrive-sprites.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def tiles_and_palette(rom: Rom) -> tuple[dict, list[int]]:
    tiles = {}
    for source, first, count in rom.tiles:
        raw = rom.bytes(source, count * 32)
        tiles.update((first + t, raw[t * 32:t * 32 + 32]) for t in range(count))
    level = (0, 36, 72, 109, 145, 182, 218, 255)
    palette = []
    for i in range(64):
        word = rom.u16(rom.at(PALETTE) + 2 * i)
        palette += [level[word >> 1 & 7], level[word >> 5 & 7], level[word >> 9 & 7]]
    palette += [255, 182, 0, 182, 0, 0, 36, 0, 0]
    return tiles, palette


def export_metatiles(rom: Rom, path: Path, count: int = 256) -> None:
    """The first raw metatiles (16 in a row, of 32x32), for the exact terrain of maps with [MEGADRIVE_TILES]."""
    tiles, palette = tiles_and_palette(rom)
    sheet = Image.new("P", (16 * 32, count // 16 * 32), 0)
    sheet.putpalette(palette)
    for mid in range(count):
        bx, by = (mid % 16) * 32, (mid // 16) * 32
        for k in range(16):
            word = rom.u16(rom.at(METATILES) + mid * 32 + 2 * k)
            raw = tiles.get(word & 0x7FF)
            if raw is None:
                continue
            tx, ty = (k % 4) * 8, (k // 4) * 8
            for y in range(8):
                for x in range(8):
                    sx, sy = 7 - x if word & 0x800 else x, 7 - y if word & 0x1000 else y
                    value = raw[sy * 4 + (sx >> 1)] >> (0 if sx & 1 else 4) & 15
                    sheet.putpixel((bx + tx + x, by + ty + y), (word >> 13 & 3) * 16 + value if value else 12)
    sheet.save(path, optimize=True)


class Sheets:
    """Draws sprites into sheets in the layout of scripts/import-megadrive-sprites.py: palette 0-63 CRAM, 64-66 house
    colours."""

    def __init__(self, rom: Rom, out: Path, art: Art):
        out.mkdir(parents=True, exist_ok=True)
        self.rom, self.out, self.art = rom, out, art
        self.tiles, self.palette = tiles_and_palette(rom)

    def load(self, sid: int, frame: int = 0):
        rom = self.rom
        source = rom.u32(rom.at(SPRITES) + 8 * sid)
        at = frame & 0xFFFFFF or rom.sprite(sid)
        pieces = [struct.unpack(">hhhHHh", rom.bytes(at + 2 + 12 * k, 12)) for k in range(rom.u16(at) + 1)]
        own = self.art.more_tiles(rom, sid)
        if self.art.own_tiles(source):                    # own tiles, uploaded at the first piece's tile number
            cols, high = (pieces[0][3] >> 10 & 3) + 1, (pieces[0][3] >> 8 & 3) + 1
            raw = rom.bytes(source & 0xFFFFFF, cols * high * 32)
            own |= {(pieces[0][4] & 0x7FF) + t: raw[t * 32:t * 32 + 32] for t in range(cols * high)}
        return pieces, own

    def pixels(self, pieces, own, flip_x=0, flip_y=0, house=True, plain_line=0):
        """Colour index per (x, y) from the sprite's centre; piece 0 is on top."""
        shown = {}
        for _, _, py, size, tile, px in reversed(pieces):
            cols, high = (size >> 10 & 3) + 1, (size >> 8 & 3) + 1
            fx, fy, line = bool(tile & 0x800) ^ flip_x, bool(tile & 0x1000) ^ flip_y, tile >> 13 & 3 or plain_line
            left, top = (-px - cols * 8 if flip_x else px), (-py - high * 8 if flip_y else py)
            for y in range(high * 8):
                for x in range(cols * 8):
                    sx, sy = cols * 8 - 1 - x if fx else x, high * 8 - 1 - y if fy else y
                    number = (tile & 0x7FF) + sx // 8 * high + sy // 8
                    raw = own.get(number) or self.tiles[number]
                    value = raw[sy % 8 * 4 + (sx % 8 >> 1)] >> (0 if sx & 1 else 4) & 15
                    if value:
                        shown[left + x, top + y] = 64 + value - 13 if house and value >= 13 else line * 16 + value
        return shown

    def save(self, name: str, grid: list[list[dict]], least: int = 32) -> None:
        reach = max((max(-x, x + 1, -y, y + 1) for row in grid for c in row for x, y in c), default=16)
        cell = max(least, -(-reach * 2 // 4) * 4)
        img = Image.new("P", (cell * len(grid[0]), cell * len(grid)), 0)
        img.putpalette(self.palette)
        for r, row in enumerate(grid):
            for c, shape in enumerate(row):
                for (x, y), value in shape.items():
                    img.putpixel((c * cell + cell // 2 + x, r * cell + cell // 2 + y), value)
        img.save(self.out / f"{name}.png", optimize=True)

    def facing(self, sid: Callable[[int], int]) -> list[dict]:   # columns E, NE, N, NW, W, SW, S, SE
        return [self.pixels(*self.load(sid(v)), fx, fy) for v, fx, fy in (OCTANTS[(2 - a) % 8] for a in range(8))]


def export_sprites(rom: Rom, out: Path, art: Art = RAZOR_ART) -> None:
    sheets = Sheets(rom, out, art)
    tiles, palette, load, pixels, sheet = sheets.tiles, sheets.palette, sheets.load, sheets.pixels, sheets.save

    def facing(sid: int) -> list[dict]:
        return sheets.facing(lambda view: sid + view)

    for name, sid in art.turreted.items():
        at, fired = rom.sprite(sid), art.recoil(rom, sid)    # 64 frames: body octant * 8 + turret octant
        part = lambda angle, k, shot=0: pixels([struct.unpack(                # piece 0 is the turret, piece 1 the chassis
            ">hhhHHh", rom.bytes((fired if shot else at) + (2 - angle) % 8 * 9 * 26 + 2 + 12 * k, 12))], {})
        # The next 64 frames are the same tank as its gun goes off: the second row of the turret sheet.
        if any(part(angle, 1) != part(angle, 1, 1) for angle in range(8)):
            raise SystemExit(f"{name}: the chassis changes when the gun fires")
        sheet(f"{name}_gun", [[part(angle, 0, shot) for angle in range(8)] for shot in (0, 1)])
        sheet(f"{name}_base", [[part(angle, 1) for angle in range(8)]])
    for name, sid in art.vehicles.items():
        sheet(name, [facing(sid)])
    for name, sid in art.wheeled.items():
        sheet(name, [[pixels(*load(sid + v), fx, fy) for v, fx, fy in (SECTORS[(4 - 2 * a) % 16] for a in range(8))]])
    sheet("carryall", [facing(283), facing(286)])
    # The dust a harvester throws up behind it, already in its place: columns E, NE, N, ...; rows are the frames.
    sheet("harvester_sand", [[pixels(*load(223 + layer, rom.u32(rom.at(HARVEST_DUST) + 32 * layer + 4 * ((2 - angle) % 8))), house=False)
                              for angle in range(8)] for layer in range(3)])
    sheet("ornithopter", [sheets.facing(lambda view: art.ornithopter(view, frame)) for frame in range(3)])      # wing frames
    sheet(art.orka, [facing(372)] * 3)
    for name, sid in art.foot.items():                           # columns E, N, W, S; rows are the walk frames
        sheet(name, [[pixels(*load(sid + 3 * v + frame), fx) for v, fx in ((1, 0), (0, 0), (1, 1), (2, 0))]
                     for frame in ((0, 1, 2, 1) if name in SQUADS else (0, 1, 2))], 20)      # DuneCity's squads have 4
    worm = [222, 221, 218, 219, 220, 219, 218, 221, 222, 213]    # last: the idle worm's sprite, not open jaws
    sheet("sandworm", [[pixels(*load(sid), house=False)] for sid in worm], 48)

    lights = megadrive_importer().landing_lights(rom.data)
    for name, (wide, high, frames, idle) in art.buildings.items():
        img = Image.new("P", (frames * wide * 32, high * 32), 0)
        img.putpalette(palette)
        for frame in range(frames):
            for cell, number in enumerate(BUILDING_SITES[wide, high] if frame < 2 else idle):
                number = lights.get(number, {}).get(frame, number)
                for k in range(16):
                    word = rom.u16(rom.at(METATILES) + number * 32 + 2 * k)
                    raw = tiles[word & 0x7FF]
                    for y in range(8):
                        for x in range(8):
                            sx, sy = 7 - x if word & 0x800 else x, 7 - y if word & 0x1000 else y
                            value = raw[sy * 4 + (sx >> 1)] >> (0 if sx & 1 else 4) & 15
                            img.putpixel(((frame * wide + cell % wide) * 32 + k % 4 * 8 + x, (cell // wide) * 32 + k // 4 * 8 + y),
                                         (word >> 13 & 3) * 16 + value if value else 12)
        img.save(out / f"{name}.png", optimize=True)
    megadrive_importer().stamp_refinery_harvester(out / "refinery.png", out / "harvester.png")

    export_metatiles(rom, out / "metatiles.png")
    export_icons(rom, out, art, palette)
    if art is RAZOR_ART:
        Image.open(out / "icon_structure_wor.png").save(out / "icon_structure_barracks_harkonnen.png", optimize=True)
    export_world_art(rom, out, art)
    # Export Razor terrain sheet (11x8 of 32x32 = tiles 124..209) with clean bitmask-mapped dunes & mountains.
    terrain = Image.new("P", (11 * 32, 8 * 32), 0)
    terrain.putpalette(palette)
    w105 = [rom.u16(rom.at(METATILES) + 105 * 32 + 2 * k) for k in range(16)]
    pebbled_interior = [
        w105[0], w105[1], w105[0], w105[1],
        w105[4], w105[5], w105[4], w105[5],
        w105[0], w105[1], w105[0], w105[1],
        w105[4], w105[5], w105[4], w105[5],
    ]
    for idx, mid in enumerate(range(124, 210)):
        if 144 <= mid <= 159:
            src_mid, flip_x = RAZOR_DUNE_BITMASK[mid - 144]
        elif 160 <= mid <= 175:
            src_mid, flip_x = RAZOR_MOUNTAIN_BITMASK[mid - 160]
        else:
            src_mid, flip_x = mid, False
        if src_mid is None:
            words = pebbled_interior
        elif isinstance(src_mid, tuple):
            wtl, wtr, wbl, wbr = ([rom.u16(rom.at(METATILES) + m * 32 + 2 * k) for k in range(16)] for m in src_mid)
            words = [
                wtl[0],  wtl[1],  wtr[2],  wtr[3],
                wtl[4],  wtl[5],  wtr[6],  wtr[7],
                wbl[8],  wbl[9],  wbr[10], wbr[11],
                wbl[12], wbl[13], wbr[14], wbr[15],
            ]
        else:
            words = [rom.u16(rom.at(METATILES) + src_mid * 32 + 2 * k) for k in range(16)]
        bx, by = (idx % 11) * 32, (idx // 11) * 32
        for k, word in enumerate(words):
            raw = tiles[word & 0x7FF]
            tx, ty = (k % 4) * 8, (k // 4) * 8
            for y in range(8):
                for x in range(8):
                    sx, sy = 7 - x if word & 0x800 else x, 7 - y if word & 0x1000 else y
                    value = raw[sy * 4 + (sx >> 1)] >> (0 if sx & 1 else 4) & 15
                    ox = 31 - (tx + x) if flip_x else (tx + x)
                    terrain.putpixel((bx + ox, by + ty + y), (word >> 13 & 3) * 16 + value if value else 12)
    terrain.save(out / "terrain.png", optimize=True)



def export_world_art(rom: Rom, out: Path, art: Art, palette: list[int] | None = None) -> None:
    """Shared battlefield effects, debris and wall connectivity, retaining the ROM's palette words."""
    sheets = Sheets(rom, out, art)
    if palette is not None:
        sheets.palette = palette
    base = megadrive_importer()

    def strip(name: str, numbers, columns: int, clear: bool) -> None:
        img = Image.new("P", (columns * 32, -(-len(numbers) // columns) * 32), 0)
        img.putpalette(sheets.palette)
        for cell, mid in enumerate(numbers):
            for k in range(16):
                word = rom.u16(rom.at(METATILES) + mid * 32 + 2 * k)
                raw = sheets.tiles[word & 0x7FF]
                for y in range(8):
                    for x in range(8):
                        sx, sy = 7 - x if word & 0x800 else x, 7 - y if word & 0x1000 else y
                        value = raw[sy * 4 + sx // 2] >> (0 if sx & 1 else 4) & 15
                        img.putpixel((cell % columns * 32 + k % 4 * 8 + x,
                                      cell // columns * 32 + k // 4 * 8 + y),
                                     (word >> 13 & 3) * 16 + value if value else 0 if clear else 12)
        img.save(out / f"{name}.png", optimize=True)

    strip("wall", [33 + frame for frame in base.wall_frame_indices()], 25, False)
    strip("rock_damage", range(1, 7), 6, True)
    strip("sand_damage", range(7, 10), 3, True)
    strip("destroyed_structure", (357, 357, 354, 354, 340, 340, 342, 343, 344, 340, 356, 354, 340, 356), 14, True)
    strip("rocket_turret", (337, 337, *range(284, 292)), 10, False)
    strip("gun_turret", (337, 337, *range(276, 284)), 10, False)
    for name, first, count, cell in (("smoke", 180, 3, 32), ("explosion_small", 183, 5, 32),
                                    ("explosion_medium1", 203, 5, 40), ("explosion_medium2", 184, 5, 40),
                                    ("explosion_large1", 189, 5, 72), ("explosion_large2", 190, 5, 72),
                                    ("hit_gas", 208, 5, 32), ("explosion_spicebloom", 223, 3, 48)):
        sheets.save(name, [[sheets.pixels(*sheets.load(first + k), house=False) for k in range(count)]], cell)
    for name, sid in (("hit_shell_small", 153), ("hit_shell_medium", 154), ("hit_shell_large", 155)):
        sheets.save(name, [[sheets.pixels(*sheets.load(sid), house=False, plain_line=2)]], 24)
    if art.shell is not None:
        sheets.save("bullet_shell", [[sheets.pixels(*sheets.load(art.shell), house=False)]], 8)
    sheets.save("dead_infantry", [[sheets.pixels(*sheets.load(sid), house=True)
                                  for sid in (355, 355, 355, 355, 356, 356)]], 32)
    for name, sid in (("bullet_small_rocket", 273), ("bullet_medium_rocket", 263), ("bullet_large_rocket", 278)):
        views = [SECTORS[(4 - a) % 16] for a in range(16)]
        sheets.save(name, [[sheets.pixels(*sheets.load(sid + v), fx, fy, house=False, plain_line=2)
                            for v, fx, fy in views]], 20)
    base.export_house_lamp(base.house_lamp_data(rom.data, rom.at(METATILES)), sheets.palette, out / "house_lamp.png")


def export_icons(rom: Rom, out: Path, art: Art, palette: list[int]) -> None:
    # The build menu's pictures. The menu colours each with palette line 3 or 1; two units replace the last three
    # colours of line 1: the Devastator by three of its own, the Hurricane by the player's house colours.
    level = (0, 36, 72, 109, 145, 182, 218, 255)
    for table, lines, icons in ((rom.at(UNIT_ICONS), UNIT_ICON_LINES, art.unit_icons),
                                (rom.at(STRUCTURE_ICONS), STRUCTURE_ICON_LINES, STRUCTURE_ICON_NAMES)):
        for item, name in icons.items():
            raw = rom.bytes(rom.u32(table + 4 * item), 12 * 32)
            first, last, special = art.icon_look(rom, lines, item)
            last = last or first + 13
            icon = Image.new("P", (32, 24), 0)
            icon.putpalette(palette + [level[word >> shift & 7] for word in special for shift in (1, 5, 9)])
            for y in range(24):
                for x in range(32):
                    value = raw[(x // 8 * 3 + y // 8) * 32 + y % 8 * 4 + (x % 8 >> 1)] >> (0 if x & 1 else 4) & 15
                    icon.putpixel((x, y), 0 if not value else last + value - 13 if value >= 13 else first + value)
            icon.save(out / f"icon_{name}.png", optimize=True)


def export_mentats_and_crests(rom: Rom, out: Path) -> None:
    """Razor's five portraits and crests, at their original pixel size."""
    out.mkdir(parents=True, exist_ok=True)
    rgb = megadrive_importer().md_rgb

    def draw_piece(image: Image.Image, source: int, cols: int, rows: int,
                   left: int, top: int, palette: list[tuple[int, int, int]]) -> None:
        raw = rom.bytes(source, cols * rows * 32)
        for y in range(rows * 8):
            for x in range(cols * 8):
                value = raw[(x // 8 * rows + y // 8) * 32 + y % 8 * 4 + x % 8 // 2] >> (0 if x & 1 else 4) & 15
                if value:
                    image.putpixel((left + x, top + y), (*palette[value], 255))

    # 0x15328: three DMA spans of the body; 0x15424: five 0x240-byte eye and 0x460-byte mouth frames.
    for house, name in enumerate(("harkonnen", "atreides", "ordos", "fremen", "sardaukar")):
        palette = [rgb(rom.u16(0x2B0E0 + house * 32 + k * 2)) for k in range(16)]
        template = 0x151E0 if house == 3 and rom.u8(0x25920) else 0x15098
        body = Image.new("RGBA", (320, 224))
        base = rom.u32(0x2B180 + house * 4)
        for i in range(15, 40):
            y, size, tile, x = struct.unpack(">4H", rom.bytes(template + i * 8, 8))
            tile &= 0x7FF
            offset = (tile - 0x680) * 32 if 0x680 <= tile < 0x700 else \
                0xFC0 + (tile - 0x780) * 32 if tile >= 0x780 else 0x1F80 + (tile - 0x541) * 32
            draw_piece(body, base + offset, (size >> 10 & 3) + 1, (size >> 8 & 3) + 1,
                       x - 128, y - 128, palette)

        rest = Image.new("RGBA", body.size, (0, 0, 0, 255))
        rest.alpha_composite(body)
        for part, table, stride, first, last, positions, left, top, width, height in (
                ("eyes", 0x2B194, 0x240, 9, 11, 0x2B1BC, 32, 112, 48, 24),
                ("mouth", 0x2B1A8, 0x460, 11, 15, 0x2B1D0, 24, 136, 56, 40)):
            dx, dy = struct.unpack(">2h", rom.bytes(positions + house * 4, 4))
            strip = Image.new("RGB", (width * 5, height))
            for frame in range(5):
                face = Image.new("RGBA", body.size)
                for i in range(first, last):
                    y, size, tile, x = struct.unpack(">4H", rom.bytes(template + i * 8, 8))
                    tile = (tile & 0x7FF) - (0x589 if part == "eyes" else 0x59B)
                    draw_piece(face, rom.u32(table + house * 4) + frame * stride + tile * 32,
                               (size >> 10 & 3) + 1, (size >> 8 & 3) + 1, x - 128 + dx, y - 128 + dy, palette)
                composed = Image.new("RGBA", body.size, (0, 0, 0, 255))
                composed.alpha_composite(body)
                composed.alpha_composite(face)
                patch = composed.crop((left + dx, top + dy, left + dx + width, top + dy + height))
                strip.paste(patch.convert("RGB"), (frame * width, 0))
                if frame == 0:
                    rest.alpha_composite(face)
            strip.save(out / f"mentat_{name}_{part}.png", optimize=True)
        # The PC menu is 200 lines, not 224: keep the whole portrait and its original integer scale.
        rest.crop((0, 24, 320, 224)).convert("RGB").save(out / f"mentat_{name}.png", optimize=True)
        foreground = Image.new("RGBA", (320, 200))
        foreground.paste(body.crop((128, 24, 320, 224)), (128, 0))
        foreground.save(out / f"mentat_{name}_foreground.png", optimize=True)

    # 0x42306 is plane B (the silver cloth); 0x43106 is plane A (the frames and emblems).
    # 0x28050 describes the tile bank; 0x42204 contains the four CRAM lines.
    palette = [rgb(rom.u16(0x42204 + k * 2)) for k in range(64)]
    tiles = rom.u32(0x2805E)
    tilemap = rom.u32(0x28056)
    for name, left, top in (("atreides", 32, 32), ("ordos", 120, 32), ("harkonnen", 208, 32),
                            ("fremen", 72, 128), ("sardaukar", 168, 128)):
        # Preserve the existing 83x91 button box without stretching the ROM's 80x64 crest.
        image = Image.new("RGBA", (83, 91))
        for y in range(64):
            for x in range(80):
                for layer in (0x42306, tilemap):
                    word = rom.u16(layer + ((top + y) // 8 * 64 + (left + x) // 8) * 2)
                    sx, sy = (left + x) % 8, (top + y) % 8
                    if word & 0x800: sx = 7 - sx
                    if word & 0x1000: sy = 7 - sy
                    value = rom.u8(tiles + (word & 0x7FF) * 32 + sy * 4 + sx // 2) >> (0 if sx & 1 else 4) & 15
                    if value:
                        image.putpixel((x + 1, y + 13), (*palette[(word >> 13 & 3) * 16 + value], 255))
        image.save(out / f"herald_{name}.png", optimize=True)


def export_buildable_header(roms: list[Rom]) -> str:
    """The landscape's structure-admission flag, indexed by the map's original metatile."""
    rom = roms[0]
    def buildable(r: Rom) -> list[bool]:
        types = r.bytes(r.at(TERRAIN_TYPES), 256)
        return [r.u16(r.at(LANDSCAPES) + 28 * kind + 8) != 0 if kind < 16
                else r.hack is FULL_VERSION and mid == 254 for mid, kind in enumerate(types)]
    tables = [buildable(rom)]
    for r in roms[1:]:
        values = buildable(r)
        if values not in tables:
            tables.append(values)
    space = f"{rom.hack.mod}TerrainRomData"
    guard = f"{rom.hack.mod.upper()}_TERRAIN_ROM_DATA_H"
    out = [
        "// SPDX-License-Identifier: GPL-2.0-or-later",
        f"// Generated by scripts/import-razor-missions.py from {rom.hack.credits}. Do not edit by hand.",
        f"#ifndef {guard}", f"#define {guard}", "", f"namespace {space} {{", "",
        f"// Metatile landscape: ROM 0x{rom.at(TERRAIN_TYPES):X}; buildable word: 0x{rom.at(LANDSCAPES):X} + landscape*28 + 8.",
        "// Sheet 0 is the original terrain; Razor sheet 1 is Dynasty.",
        "inline constexpr bool kBuildable[][256] = {",
    ]
    for values in tables:
        out.append("    {")
        for start in range(0, 256, 16):
            out.append("        " + ", ".join("true" if value else "false" for value in values[start:start + 16]) + ",")
        out.append("    },")
    return "\n".join(out + ["};", "", f"}} // namespace {space}", "", "#endif", ""])


def export_movement_header(roms: list[Rom]) -> str:
    """include/units/RazorMovementRomData.h: speed, movement class and landscape throttles of the ground units.
    Another hack gets the same tables in a header and namespace of its own."""
    rom = roms[0]
    razor, ground = rom.hack is RAZOR, rom.hack.ground
    space = f"{rom.hack.mod}MovementRomData"
    guard = "RAZOR_MOVEMENT_ROM_DATA_H" if razor else f"{rom.hack.mod.upper()}_MOVEMENT_ROM_DATA_H"
    source = f"Razor Missions ({ROM_VERSION})" if razor else rom.hack.credits
    speed = lambda r, unit: r.u16(r.u32(r.at(UNIT_INFO) + 4 * unit) + 0x42)
    twice = lambda r, unit: "true" if r.u16(r.u32(r.at(UNIT_INFO) + 4 * unit) + 0x38) & 0x400 else "false"
    data = lambda r: ([(speed(r, unit), movement_class(r, unit), twice(r, unit)) for unit in ground],
                      [r.bytes(r.at(LANDSCAPES) + 28 * landscape, 5) for _, landscape in MOVEMENT_LANDSCAPES])
    if any(data(r) != data(rom) for r in roms):
        raise SystemExit("the ROMs no longer share their movement tables")
    out = [
        "// SPDX-License-Identifier: GPL-2.0-or-later",
        f"// Generated by scripts/import-razor-missions.py from {source}.",
        "// Do not edit by hand.",
        f"#ifndef {guard}", f"#define {guard}", "",
        "#include <data.h>" if razor else "#include <units/RazorMovementRomData.h>", "", f"namespace {space} {{", "",
        "struct Unit { int item; int speed; int column; bool firesTwice; };" if razor else "using RazorMovementRomData::Unit;", "",
        f"// ROM 0x{rom.at(UNIT_INFO):05X}: movement speed, throttle column (0 foot, 1 tracked, 2 harvester, 3 wheeled, 4 hover) and whether",
        "// the unit fires a second shot right after the first (flag 0x400).",
        "inline constexpr Unit kUnits[] = {",
        *(f"    {{ {item}, {speed(rom, unit)}, {movement_class(rom, unit)}, {twice(rom, unit)} }}," for unit, items in ground.items() for item in items),
        "};", "",
        *(("enum Landscape { " + ", ".join(name for name, _ in MOVEMENT_LANDSCAPES) + " };", "") if razor else ()),
        f"// ROM 0x{rom.at(LANDSCAPES):05X}: throttle of 256 per landscape and column. 0 is impassable.",
        f"inline constexpr int kThrottle[{len(MOVEMENT_LANDSCAPES)}][5] = {{",
        *("    { " + ", ".join(f"{v:3}" for v in rom.bytes(rom.at(LANDSCAPES) + 28 * landscape, 5)) + f" }},  // {name}"
          for name, landscape in MOVEMENT_LANDSCAPES),
        "};", "", f"}} // namespace {space}", "", "#endif", "",
    ]
    return "\n".join(out)


def export_ai_header(roms: list[Rom]) -> str:
    """include/players/RazorAIRomData.h: exact AI tables decoded from the ROMs. The last three tables differ per ROM.
    Another hack gets the same tables in a header and namespace of its own."""
    rom, t = roms[0], {key: roms[0].at(at) for key, at in AI_TABLES.items()}
    razor, space = rom.hack is RAZOR, f"{rom.hack.mod}AIRomData"
    guard = "RAZOR_AI_ROM_DATA_H" if razor else f"{rom.hack.mod.upper()}_AI_ROM_DATA_H"
    source = f"Razor Missions ({ROM_VERSION})" if razor else rom.hack.credits
    shared = lambda r: [r.bytes(t[key], size) for key, size in (
        ("UNIT_BUILD_PRIO", 32), ("UNIT_TARGET_PRIO", 64), ("STRUCT_TARGET_PRIO", 38), ("TEAM_EXCLUDED", 32),
        ("TEAM_ANY_MOVE", 2), ("PLAYER_HARVEST_RATE", 1), ("PALACE_RELOAD", 10), ("AIR_LIMITS", 4))]
    if any(shared(r) != shared(rom) for r in roms):
        raise SystemExit("the ROMs no longer share their AI tables")

    unit_build = [rom.u8(t["UNIT_BUILD_PRIO"] + i) for i in range(32)]
    unit_target = [rom.u16(t["UNIT_TARGET_PRIO"] + 2 * i) for i in range(32)]
    struct_target = [rom.u16(t["STRUCT_TARGET_PRIO"] + 2 * i) for i in range(19)]
    team_excl = [rom.u8(t["TEAM_EXCLUDED"] + i) for i in range(32)]
    team_any = rom.u16(t["TEAM_ANY_MOVE"]) != 0
    player_harv = rom.u8(t["PLAYER_HARVEST_RATE"])
    palace_reload = [rom.u16(t["PALACE_RELOAD"] + 2 * h) for h in range(5)]
    air_limits = [rom.u8(t["AIR_LIMITS"] + i) for i in range(4)]

    def fmt_1d(vals: list[int], per_line: int = 16) -> str:
        lines = []
        for i in range(0, len(vals), per_line):
            lines.append("    " + ", ".join(f"{v:3d}" for v in vals[i:i + per_line]) + ",")
        return "\n".join(lines)

    out = [
        "// SPDX-License-Identifier: GPL-2.0-or-later",
        f"// Generated by scripts/import-razor-missions.py from {source}.",
        "// Do not edit by hand.",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <array>",
        "#include <cstdint>",
        "",
        f"namespace {space} {{",
        "",
        "inline constexpr int kNumRomUnits = 32;",
        "inline constexpr int kNumRomStructures = 19;",
        "inline constexpr int kNumHouses = 5;",
        "inline constexpr int kNumMissions = 9;",
        "inline constexpr int kNumDifficulties = 4;",
        f"inline constexpr int kNumSets = {len(roms)};                    // {'RazorMissionsCampaign::kSets' if razor else 'its one campaign'}",
        "inline constexpr int kRebuildQueueSize = 50;          // ROM 0x09EE6 / 0x12FFA",
        "inline constexpr int kBuildCreditsMin = 200;          // ROM 0x0766E ($c8)",
        "inline constexpr int kProduceCreditsMin = 330;        // ROM 0x076A6 ($14a)",
        "inline constexpr int kNoRefineryReserveCredits = 600; // ROM 0x0777C ($258)",
        f"inline constexpr int kMaxCarryallsBeforeM6 = {air_limits[0]};      // ROM 0x{t['AIR_LIMITS']:05X}",
        f"inline constexpr int kMaxCarryallsFromM6 = {air_limits[1]};        // ROM 0x{t['AIR_LIMITS'] + 1:05X}",
        f"inline constexpr int kMaxCombatAir = {air_limits[2]};              // ROM 0x{t['AIR_LIMITS'] + 2:05X}",
        f"inline constexpr int kCarryallAirOffset = {air_limits[3]};         // ROM 0x{t['AIR_LIMITS'] + 3:05X}",
        f"inline constexpr bool kTeamAllowsAnyMoveType = {'true' if team_any else 'false'};  // ROM 0x{t['TEAM_ANY_MOVE']:05X}",
        *((f"inline constexpr std::uint8_t kPlayerHarvestRate = {player_harv}; // ROM 0x{t['PLAYER_HARVEST_RATE']:05X}",) if razor else (
            "", f"// ROM 0x{t['PLAYER_HARVEST_RATE']:05X}: a human's refinery credits per spice unit [mission 0..8][diff 0..3].",
            "inline constexpr std::array<std::array<std::uint8_t, kNumDifficulties>, kNumMissions> kPlayerHarvestRates = {{",
            *("    {{" + ", ".join(f"{v:2d}" for v in rom.bytes(t["PLAYER_HARVEST_RATE"] + 4 * m, 4)) + f"}}}}, // M{m + 1}" for m in range(9)),
            "}};")),
        "",
        f"// ROM 0x{t['UNIT_BUILD_PRIO']:05X}: AI factory unit build priorities (index = ROM unit ID 0..31).",
        "inline constexpr std::array<std::uint8_t, kNumRomUnits> kUnitBuildPriority = {{",
        fmt_1d(unit_build, 16),
        "}};",
        "",
        f"// ROM 0x{t['UNIT_TARGET_PRIO']:05X}: AI unit target priorities (index = ROM unit ID 0..31).",
        "inline constexpr std::array<std::uint16_t, kNumRomUnits> kUnitTargetPriority = {{",
        fmt_1d(unit_target, 8),
        "}};",
        "",
        f"// ROM 0x{t['STRUCT_TARGET_PRIO']:05X}: AI structure target priorities (index = ROM structure ID 0..18).",
        "inline constexpr std::array<std::uint16_t, kNumRomStructures> kStructureTargetPriority = {{",
        fmt_1d(struct_target, 8),
        "}};",
        "",
        f"// ROM 0x{t['TEAM_EXCLUDED']:05X}: non-zero entries are excluded from scenario [TEAMS] recruitment.",
        "inline constexpr std::array<std::uint8_t, kNumRomUnits> kTeamExcludedUnits = {{",
        fmt_1d(team_excl, 16),
        "}};",
        "",
        f"// ROM 0x{t['PALACE_RELOAD']:05X}: Palace reload ticks per ROM house (H, A, O, F, S).",
        "inline constexpr std::array<std::uint16_t, kNumHouses> kPalaceReload = {{",
        "    " + ", ".join(str(v) for v in palace_reload),
        "}};",
        "",
        f"// ROM 0x{t['AI_HARVEST_RATE']:05X}: AI refinery credits per spice unit [set][mission 0..8][diff 0..3]{' (player = 10)' if razor else ''}.",
        "inline constexpr std::array<std::array<std::array<std::uint8_t, kNumDifficulties>, kNumMissions>, kNumSets> kAiHarvestRate = {{",
    ]
    for r in roms:
        out.append("    {{")
        for m in range(9):
            vals = [r.u8(t["AI_HARVEST_RATE"] + m * 4 + d) for d in range(4)]
            out.append("        {{" + ", ".join(f"{v:2d}" for v in vals) + f"}}}}, // M{m + 1}")
        out.append("    }},")
    out += [
        "}};",
        "",
        f"// ROM 0x{t['HARV_BONUS']:05X}: Harvester cap offset [set][playerHouse 0..4][aiHouse 0..4][mission 0..8].",
        "inline constexpr std::array<std::array<std::array<std::array<std::int8_t, kNumMissions>, kNumHouses>, kNumHouses>, kNumSets> kHarvesterBonus = {{",
    ]
    for r in roms:
        out.append("    {{")
        for ph in range(5):
            out.append("        {{")
            for ah in range(5):
                vals = struct.unpack(">9b", r.bytes(t["HARV_BONUS"] + ph * 45 + ah * 9, 9))
                out.append("            {{" + ", ".join(f"{v:2d}" for v in vals) + "}},")
            out.append("        }},")
        out.append("    }},")
    out += [
        "}};",
        "",
        f"// ROM 0x{t['ATTACK_WAVES']:05X}: Staged units needed to release attack wave [set][diff 0..3][playerHouse 0..4][aiHouse 0..4][mission 0..8].",
        "inline constexpr std::array<std::array<std::array<std::array<std::array<std::uint8_t, kNumMissions>, kNumHouses>, kNumHouses>, kNumDifficulties>, kNumSets> kAttackWaveThreshold = {{",
    ]
    for r in roms:
        out.append("    {{")
        for d in range(4):
            out.append("        {{")
            for ph in range(5):
                out.append("            {{")
                for ah in range(5):
                    vals = r.bytes(t["ATTACK_WAVES"] + d * 225 + ph * 45 + ah * 9, 9)
                    out.append("                {{" + ", ".join(f"{v:2d}" for v in vals) + "}},")
                out.append("            }},")
            out.append("        }},")
        out.append("    }},")
    out += [
        "}};",
        "",
        f"}} // namespace {space}",
        "",
        f"#endif // {guard}",
        "",
    ]
    return "\n".join(out)


FACTORIES = ("LightFactory", "HeavyFactory", "HighTechFactory", "IX", "WOR", "ConstructionYard", "WindTrap", "Barracks")


def export_factory_header(rom: Rom) -> str:
    """include/structures/FullVersionFactoryRomData.h: what each factory makes, and its upgrades."""
    lists = [(FACTORIES[row - 3], [unit for unit in rom.bytes(rom.at(FACTORY_LISTS) + (row - 3) * 16, 16) if unit != 255])
             for row in (3, 4, 5, 6, 7, 10)]
    out = [
        "// SPDX-License-Identifier: GPL-2.0-or-later",
        f"// Generated by scripts/import-razor-missions.py from {rom.hack.credits}.",
        "// Do not edit by hand.",
        "#ifndef FULLVERSION_FACTORY_ROM_DATA_H", "#define FULLVERSION_FACTORY_ROM_DATA_H", "",
        "#include <data.h>", "", "#include <array>", "#include <cstdint>", "",
        "namespace FullVersionFactoryRomData {", "",
        "struct Product { int factory; int unit; };", "",
        f"// ROM 0x{rom.at(FACTORY_LISTS):05X}: the units each factory makes; some have several.",
        "inline constexpr Product kProducts[] = {",
    ]
    for factory, units in lists:
        out.append("    " + " ".join(f"{{Structure_{factory}, Unit_{rom.hack.units[unit].replace(' ', '')}}}," for unit in units))
    out += [
        "};", "",
        "/// Upgrade levels by [mission 0..8][house H, A, O, F, S][structure, counted from Structure_LightFactory's place in the ROM].",
        "using Levels = std::array<std::array<std::array<std::uint8_t, 8>, 5>, 9>;",
        "inline constexpr int kFactories[8] = {" + ", ".join(f"Structure_{name}" for name in FACTORIES) + "};", "",
    ]
    for name, at, what in (("kHumanStart", 0x24E4E, "a human's new building has"), ("kComputerStart", 0x2511E, "a computer's new building has"),
                           ("kMaximum", 0x24FB6, "a building can be upgraded to")):
        out += [f"// ROM 0x{rom.at(at):05X}: what {what}.", f"inline constexpr Levels {name} = {{{{"]
        for mission in range(9):
            rows = (rom.bytes(rom.at(at) + 40 * mission + 8 * house, 8) for house in range(5))
            out.append("    {{" + ", ".join("{{" + ", ".join(map(str, row)) + "}}" for row in rows) + f"}}}}, // M{mission + 1}")
        out += ["}};", ""]
    return "\n".join(out + ["} // namespace FullVersionFactoryRomData", "", "#endif", ""])


def localized_briefing(rom: Rom, house: int, number: int) -> str:
    ru_houses = ("Дом Харконненов", "Дом Атрейдесов", "Дом Ордосов", "Фремены", "Сардаукары")
    brief, win, lose, advice = [rom.text(5 + (TEXT_ORDER[house] * 9 + number - 1) * 4 + k) for k in range(4)]
    return "\n".join(["", "[BRIEFING.ru]", f"Name={ru_houses[house]}, миссия {number}", f"Text={brief} {advice}",
                      f"Briefing={brief}", f"Advice={advice}", f"Win={win}", f"Lose={lose}", ""])


def export_russian_catalogue(russian: Rom, english: Rom) -> None:
    """Names are mod-scoped; never change the shared Russian catalogue's Dune II item names."""
    strings = {}
    def add(key: str, value: str) -> None:
        if value:
            strings[key] = value

    unit_ids = {0: 195, 2: 199, 3: 201, 4: 203, 5: 205, 6: 207, 7: 209, 8: 211, 9: 213,
                10: 215, 11: 217, 12: 219, 13: 221, 14: 223, 15: 225, 16: 227, 17: 229, 25: 231}
    structure_ids = (233, 235, 237, 239, 241, 243, 245, 247, 249, 251, 253, 255, 256, 259, 261, 263, 265, 267, 269)
    for table, count, names, ids in ((0x83124, 32, russian.hack.units, unit_ids),
                                    (0x839DE, 19, dict(enumerate(STRUCTURES)), dict(enumerate(structure_ids)))):
        for item in range(count):
            ru = russian.string(russian.u32(russian.at(table) + 4 * item))
            en = english.string(english.u32(english.at(table) + 4 * item))
            if en.isascii():
                add(en, ru)
                add(en.strip().title(), ru)
            if item in names:
                add(names[item], ru)
            if item in ids:
                add(f"@DUNE.ENG|{ids[item]}", ru)
    aliases = {
        "Razor": {0: ("Carryall",), 1: ("Ornithopter",), 2: ("Raider Squad",), 3: ("Rocket Squad",),
                  4: ("Fedaykin",), 5: ("Wolverine",), 7: ("Specter",), 9: ("Predator",), 10: ("Mammoth",),
                  12: ("Shatterer",), 13: ("Mongoose",), 14: ("Rhino",), 15: ("Badger",),
                  25: ("Shai-Hulud",), 27: ("Hurricane",), 28: ("Pitbull",), 29: ("Eradicator",),
                  30: ("Stingray",), 31: ("Orka",)},
        "FullVersion": {1: ("Ornithopter",), 2: ("Infantry Squad",), 3: ("Trooper Squad",),
                        6: ("Commando",), 27: ("Heavy MLRS",), 28: ("Sonic Fremen",), 29: ("Sandstorm",),
                        30: ("Annihilator",), 31: ("SU-33",)},
    }
    for item, keys in aliases[russian.hack.mod].items():
        value = russian.string(russian.u32(russian.at(0x83124) + 4 * item))
        for key in keys:
            add(key, value)
    if russian.hack is RAZOR:
        for key, item in (("Moto-Factory", 3), ("War Factory", 4), ("Tech Center", 5)):
            add(key, russian.string(russian.u32(russian.at(0x839DE) + 4 * item)))
    # The single men are squad remnants in Razor, not the unused names in ROM slots 4/5.
    if russian.hack is RAZOR:
        for single, squad in (("Soldier", "Infantry"), ("Raider", "Infantry"), ("Trooper", "Troopers"),
                              ("Rocket Trooper", "Troopers")):
            strings[single] = strings[squad]
        for item, squad in ((203, "Infantry"), (205, "Troopers")):
            strings[f"@DUNE.ENG|{item}"] = strings[squad]
    unit_topics = {0: "carryall", 1: "orni", 2: "infantry", 3: "hyinfy", 6: "saboture",
                   7: "rtank", 8: "ordrtank", 9: "ltank", 10: "htank", 11: "harktank",
                   12: "stank", 13: "trike", 14: "otrike", 15: "quad", 16: "harvest", 17: "mcv",
                   18: "gold-bb", 25: "worm", 26: "frigate"}
    structure_topics = ("slab", "4slab", "palace", "liteftry", "hvyftry", "hitcftry", "ix", "wor",
                        "construc", "windtrap", "barrac", "starport", "refinery", "repair", "wall",
                        "turret", "rturret", "storage", "headqrts")
    for table, topics in ((0x83124, unit_topics), (0x839DE, dict(enumerate(structure_topics)))):
        for item, topic in topics.items():
            add(f"MentatName.{topic}.wsa", russian.string(russian.u32(russian.at(table) + 4 * item)))
    for house, index in zip(HOUSES, range(5)):
        add(f"HouseDescription.{house}", russian.text(index))
    for topic, index in (("fhark", 0), ("fartr", 1), ("fordos", 2)):
        add(f"MentatHouse.{topic}.wsa", HOUSES[index])
    # The compact menu labels (not the credits and sound test lists).
    menu_tables = (0x2592A, 0x2592E, 0x25932, 0x25936, 0x2593A, 0x25946, 0x2594A, 0x2594E)
    if russian.hack is FULL_VERSION:
        menu_tables = tuple(at - 4 for at in menu_tables)
    for table in menu_tables:
        en = english.string(english.u32(english.at(table)))
        ru = russian.string(russian.u32(russian.at(table)))
        add(en, ru)
        add(en.strip().title(), ru)
        add(en.strip().capitalize(), ru)
    difficulty = 0x25936 if russian.hack is RAZOR else 0x25932
    add("Difficulty", russian.string(russian.u32(russian.at(difficulty))).rstrip(":"))
    answers = russian.string(russian.u32(russian.at(0x25942 if russian.hack is RAZOR else 0x2593E))).split()
    for key, value in zip(("Yes", "No"), answers):
        add(key, value)
    if russian.hack is RAZOR:
        for key in ("Construction Yard", "@DUNE.ENG|249", "MentatName.construc.wsa"):
            add(key, "СТРОЙЦЕХ")
    # The house names in the rank table are fixed-width, not NUL-terminated.
    ru_at = russian.data.index("ХАРКОННЕН".encode("cp1251"), russian.at(0x259E8))
    for house, width in zip(HOUSES, (9, 11, 8, 8, 9)):
        add(house, russian_text(russian.bytes(ru_at, width)))
        ru_at += width
    quote = lambda value: json.dumps(value, ensure_ascii=False)
    out = ["# Generated by scripts/import-razor-missions.py from the Russian ROM.", 'msgid ""',
           'msgstr "Content-Type: text/plain; charset=UTF-8\\n"', ""]
    for key, value in sorted(strings.items()):
        out += [f"msgid {quote(key)}", f"msgstr {quote(value)}", ""]
    (ROOT / "mods" / russian.hack.mod / "data" / "Text.ru.po").write_text("\n".join(out), encoding="utf-8")


def write_missions(rom: Rom, campaigns: Campaigns, changes: list[str], english: Rom | None, translated: dict,
                   russian: Rom | None = None) -> None:
    for letter in campaigns.houses:
        house = LETTERS.index(letter)
        for number in range(1, 10):
            texts = translated[f"{letter}{number}"] if english is None else \
                [english.text(5 + (TEXT_ORDER[house] * 9 + number - 1) * 4 + k) for k in range(4)]
            path = ROOT / "data/maps/campaigns" / campaigns.folder / f"{campaigns.prefix}_{letter}{number:02}.INI"
            localized = russian if russian is not None else rom if rom.russian else None
            text = (mission_ini(rom, campaigns, texts, changes, house, number)
                    + (localized_briefing(localized, house, number) if localized is not None else ""))
            if path.exists():       # the ROM's Russian is upper case; the committed maps have it in sentence case
                edited = {line.upper(): line for line in path.read_text(encoding="utf-8").splitlines()}
                text = "\n".join(edited.get(line.upper(), line) for line in text.split("\n"))
            path.write_text(text, encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("roms", type=Path, help="the folder with the ROMs of Razor's series named above")
    parser.add_argument("full_version", type=Path, help="the ROM of Full Version R82c, in English")
    args = parser.parse_args()
    folder, full_version = args.roms, Rom(args.full_version, FULL_VERSION)
    roms = [Rom(folder / f"{campaigns.rom}_rus.bin") for campaigns in SETS]
    translated = json.loads((ROOT / "scripts/razor-missions-2-english.json").read_text())
    for campaigns, rom in zip(SETS, roms):
        english = Rom(folder / f"{campaigns.rom}.bin") if campaigns.prefix != "RAZOR2" else None
        changes = object_changes(rom, roms[0])
        write_missions(rom, campaigns, changes, english, translated)
    russian_full = Rom(args.full_version.with_name(args.full_version.name.replace("_EN", "_RU")), FULL_VERSION)
    write_missions(full_version, FULL_VERSION_SET, [], full_version, {}, russian_full)
    export_russian_catalogue(roms[0], Rom(folder / f"{SETS[0].rom}.bin"))
    export_russian_catalogue(russian_full, full_version)
    (ROOT / "mods/Razor/ObjectData.ini").write_text(object_data(roms[0]))
    (ROOT / "mods/FullVersion/ObjectData.ini").write_text(object_data(full_version))
    (ROOT / "include/players/RazorAIRomData.h").write_text(export_ai_header(roms))
    (ROOT / "include/units/RazorMovementRomData.h").write_text(export_movement_header(roms))
    (ROOT / "include/misc/RazorTerrainRomData.h").write_text(export_buildable_header(roms))
    (ROOT / "include/players/FullVersionAIRomData.h").write_text(export_ai_header([full_version]))
    (ROOT / "include/structures/FullVersionFactoryRomData.h").write_text(export_factory_header(full_version))
    (ROOT / "include/units/FullVersionMovementRomData.h").write_text(export_movement_header([full_version]))
    (ROOT / "include/misc/FullVersionTerrainRomData.h").write_text(export_buildable_header([full_version]))
    sprites = ROOT / "imported_sprites/megadrive/razor"
    export_sprites(roms[0], sprites)
    export_mentats_and_crests(roms[0], sprites)
    export_metatiles(roms[3], sprites / "metatiles_dynasty.png")      # the one ROM with its own tileset


if __name__ == "__main__":
    main()
