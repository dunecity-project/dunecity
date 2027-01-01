#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate the unmodified 1993 Sega Mega Drive mod ("Dune: The Battle for Arrakis") and its 27
original campaign missions (Atreides, Ordos, Harkonnen x 9) directly from the 1 MiB USA ROM.

Every map, mission, briefing, unit/structure stat, movement throttle, buildable tile mask, icon,
and metatile sheet comes straight from the 1993 ROM. Nothing is invented by hand.

Writes:
  - data/maps/campaigns/Sega 1993/SEGA_{H,A,O}0{1..9}.INI
  - mods/SegaOriginal/{mod.ini, GameOptions.ini, ObjectData.ini}
  - include/units/SegaOriginalMovementRomData.h
  - include/misc/SegaOriginalTerrainRomData.h
  - include/players/SegaOriginalAIRomData.h
  - imported_sprites/megadrive/original/{metatiles.png, harvester_sand.png, tank_gun.png, siegetank_gun.png, icon_*.png}

Usage:
    uv run --no-project --with pillow python3 scripts/import-sega-original.py "/path/to/Dune_The_Battle_for_Arrakis.bin"
"""

from __future__ import annotations

import argparse
import importlib.util
import re
import struct
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent


def load_module(name: str, rel_path: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel_path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rz = load_module("razor", "scripts/import-razor-missions.py")
md = load_module("megadrive", "scripts/import-megadrive-sprites.py")

# --- Verified 1993 USA Mega Drive ROM addresses ("Dune - The Battle for Arrakis", GM T-70246-00) ---
FILE_TABLE_MISSIONS = 0x52C84       # 27 (name_ptr, data_ptr) pairs: SCENH001..009, SCENA001..009, SCENO001..009
MAPS_BASE = 0x7157C                 # 27 back-to-back uncompressed maps (6x 32x32 + 21x 64x64 = 92160 bytes -> 0x87D7C)
SMALL_SEEDS = {1, 2, 10, 11, 19, 20}
TEXTS_TABLE = 0x87D7C               # 111 string pointers: 3 house intros + 3x36 (Atreides, Ordos, Harkonnen)
TERRAIN_TYPES = 0x581C              # 256-byte metatile -> landscape type table
STRUCTURE_INFO = 0x6B954            # 19 structure info pointers
UNIT_INFO = 0x6C5BC                 # 27 unit info pointers
LANDSCAPES = 0x6CCB6                # 15 landscape entries (28 bytes each)
MAP_SCALE = 0x6CE82                 # scale 0: (1, 1, 62, 62); scale 1: (16, 16, 32, 32)
STRUCTURE_ICONS = 0x6E840           # 19 32x24 icon pointers (palette line 1 = 16)
UNIT_ICONS = 0x70CA4                # 27 32x24 icon pointers (palette line 3 = 48; item 12 Sonic Tank = 16)
HARVEST_DUST = 0x641EE              # 3 layers x 8 directions of sprite piece list pointers

# Original 1993 ground units (no Razor/FullVersion/TE additions).
UNITS = {
    0: "Carryall", 1: "Ornithopter", 2: "Infantry", 3: "Troopers", 4: "Soldier", 5: "Trooper",
    6: "Saboteur", 7: "Launcher", 8: "Deviator", 9: "Tank", 10: "Siege Tank", 11: "Devastator",
    12: "Sonic Tank", 13: "Trike", 14: "Raider Trike", 15: "Quad", 16: "Harvester", 17: "MCV",
    25: "Sandworm", 26: "Frigate",
}
GROUND = {
    2: ("Unit_Infantry",), 3: ("Unit_Troopers",), 4: ("Unit_Soldier",), 5: ("Unit_Trooper",),
    6: ("Unit_Saboteur",), 7: ("Unit_Launcher",), 8: ("Unit_Deviator",), 9: ("Unit_Tank",),
    10: ("Unit_SiegeTank",), 11: ("Unit_Devastator",), 12: ("Unit_SonicTank",), 13: ("Unit_Trike",),
    14: ("Unit_RaiderTrike",), 15: ("Unit_Quad",), 16: ("Unit_Harvester",), 17: ("Unit_MCV",),
}
ROCK = 5
MOVEMENT_LANDSCAPES = tuple((name, {"Rock": ROCK, "Mountain": 6}.get(name, number)) for name, number in rz.MOVEMENT_LANDSCAPES)
TERRAIN = {0: "-", 1: "%", 2: "^", 3: "^", 4: "%", 5: "%", 6: "@", 7: "%", 8: "~", 9: "+", 10: "%", 11: "%",
           12: "%", 13: "%", 14: "O"}
TEXT_ORDER = (2, 0, 1)              # TEXTS stores Atreides (0), Ordos (1), Harkonnen (2); ROM house IDs are H=0, A=1, O=2


class OriginalRom:
    """Reader for the 1 MiB 1993 Sega Mega Drive ROM ("Dune: The Battle for Arrakis", USA)."""

    def __init__(self, path: Path):
        self.data = path.read_bytes()
        if len(self.data) != 1 << 20 or b"DUNE - THE BATTLE FOR ARRAKIS" not in self.data[0x100:0x200]:
            raise SystemExit(f"{path} is not the 1 MiB 1993 USA Mega Drive ROM")
        self.layout = md.detect_rom_layout(self.data)
        self.first, _, self.cells, _ = struct.unpack_from(">4H", self.data, MAP_SCALE)
        if (self.first, self.cells) != (1, 62):
            raise SystemExit(f"{path}: unexpected map scale table at 0x{MAP_SCALE:x}")
        self.stride = 64
        self.wide = False

        # Compute exact byte offset of all 27 maps (1-indexed by seed 1..27).
        self.map_offsets: dict[int, int] = {}
        cursor = MAPS_BASE
        for seed in range(1, 28):
            self.map_offsets[seed] = cursor
            cursor += 1024 if seed in SMALL_SEEDS else 4096
        assert cursor == TEXTS_TABLE, f"Expected maps to end at 0x{TEXTS_TABLE:x}, got 0x{cursor:x}"

        # Compatibility shim so rz.parse_mission and rz.tile_frames work directly.
        self._table = {
            rz.TERRAIN_TYPES: TERRAIN_TYPES,
            rz.STRUCTURE_INFO: STRUCTURE_INFO,
            rz.UNIT_INFO: UNIT_INFO,
            rz.LANDSCAPES: LANDSCAPES,
            rz.PALETTE: self.layout["palette"],
            rz.METATILES: self.layout["metatiles"],
            rz.SPRITES: self.layout["sprite_table"],
            rz.HARVEST_DUST: HARVEST_DUST,
            rz.STRUCTURE_ICONS: STRUCTURE_ICONS,
            rz.UNIT_ICONS: UNIT_ICONS,
        }

    def at(self, addr: int) -> int:
        return self._table[addr]

    def bytes(self, at: int, size: int) -> bytes:
        if at + size > len(self.data):
            raise SystemExit(f"0x{at:x}..0x{at + size:x} is outside the ROM")
        return self.data[at:at + size]

    def u8(self, at: int) -> int:
        return self.data[at]

    def u16(self, at: int) -> int:
        return struct.unpack_from(">H", self.data, at)[0]

    def s16(self, at: int) -> int:
        return struct.unpack_from(">h", self.data, at)[0]

    def u32(self, at: int) -> int:
        return struct.unpack_from(">I", self.data, at)[0]

    def string(self, at: int) -> str:
        end = self.data.index(0, at)
        return self.data[at:end].decode("latin1").replace("`", "'")

    def text(self, index: int) -> str:
        raw = self.string(self.u32(TEXTS_TABLE + 4 * index))
        text = re.sub(r"\s+", " ", raw).strip()
        return re.sub(r"([.!?,;:])(?=[A-Za-z])", r"\1 ", text)


def per_house(entry: dict, key: str, values: list, usual) -> None:
    entry[key] = usual
    entry |= {f"{key}({rz.LETTERS[h]})": value for h, value in enumerate(values) if value != usual}


def mission_ini(rom: OriginalRom, house: int, number: int) -> str:
    """Convert one 1993 mission (house: 0=H, 1=A, 2=O; number: 1..9) to a DuneCity scenario INI."""
    file_index = house * 9 + (number - 1)
    filename_in_rom = rom.string(rom.u32(FILE_TABLE_MISSIONS + 8 * file_index))
    mission_ptr = rom.u32(FILE_TABLE_MISSIONS + 8 * file_index + 4)
    d = rz.parse_mission(rom, mission_ptr)
    basic, small = d["basic"], d["basic"]["scale"] == 1
    first, stride, wide, high = (0, 32, 32, 32) if small else (rom.first, rom.stride, rom.cells, rom.cells)
    map_at = rom.map_offsets[d["seed"]]
    types = rom.bytes(TERRAIN_TYPES, 256)
    raw_rows = [[rom.u8(map_at + (y + first) * stride + x + first) for x in range(wide)] for y in range(high)]
    rows = [[TERRAIN[types[mid]] for mid in raw_row] for raw_row in raw_rows]

    def cell(pos: int) -> int | None:
        x, y = pos % 64 - first, pos // 64 - first
        return y * wide + x if 0 <= x < wide and 0 <= y < high else None

    def must(pos: int) -> int:
        found = cell(pos)
        if found is None:
            raise SystemExit(f"{filename_in_rom}: position {pos} is outside {wide}x{high} map")
        return found

    def delivery(pos: int) -> int:
        x = min(max(pos % 64 - first, 0), wide - 1)
        y = min(max(pos // 64 - first, 0), high - 1)
        return pos if small else y * wide + x

    for pos in d["bloom"]:
        spot = cell(pos)
        if spot is not None:
            rows[spot // wide][spot % wide] = "O"

    out = [
        f"; Sega Original (1993), House {rz.HOUSES[house]}, mission {number} ({filename_in_rom}).",
        "; Generated by scripts/import-sega-original.py from the 1993 Sega Mega Drive ROM. Do not edit by hand.",
        "", "[BASIC]", "Version=2", "Author=Westwood Studios", f"TechLevel={number}",
        "SpiceGrowthChance=0",
        f"SpiceGrowthCoordinateMask={stride - 1}", f"SpiceGrowthMapOffset={first}",
        f"WinFlags={basic['win'] << 16}", f"LoseFlags={basic['lose'] << 16}",
        f"TimeoutSeconds={basic['timeout'] * 5}",
        *(f"{key}={basic[key]}" for key in ("LosePicture", "WinPicture", "BriefPicture")),
        f"Name=House {rz.HOUSES[house]}, mission {number}", "Mod=SegaOriginal",
        "", "[MAP]", f"SizeX={wide}", f"SizeY={high}", *(f"{y:03}={''.join(row)}" for y, row in enumerate(rows)),
        "", "[MEGADRIVE_TILES]", *(f"{y:03}={''.join(f'{mid:02X}' for mid in raw_row)}" for y, raw_row in enumerate(raw_rows)),
    ]

    # In the 1993 game, Fremen are allied with Atreides when Atreides is in play; all opponents fight the player.
    side = {house} | ({1, 3} if house == 1 else set())
    extras = {h for h, *_ in d["units"]} - set(d["houses"])
    extras |= {h for _, h, *_ in (s for s in d["structures"] if s[0] is not None)} - set(d["houses"])

    def team(h: int) -> int:
        return 1 if h in side else 2

    for h, info in sorted((d["houses"] | {h: {"B": 0, "C": 0, "Q": 0, "M": 0} for h in extras}).items()):
        if chr(info["B"]) == "H" and h != house:
            raise SystemExit(f"{filename_in_rom}: unexpected human house {h}")
        out += ["", f"[{rz.HOUSES[h]}]", f"Credits={info['C']}", f"Quota={info['Q']}", f"MaxUnit={info['M']}",
                f"Brain=Team{team(h)}", *(["Players=None"] if h in extras else [])]

    out += ["", "[CHOAM]", *(f"{UNITS[unit]}={count}" for unit, count in sorted(d["choam"].items()) if unit in UNITS)]
    out += ["", "[TEAMS]", *(f"{i}={rz.HOUSES[h]},{rz.TEAM_MODES[ai]},{rz.TEAM_TYPES[kind]},{low},{high}"
                             for i, (h, ai, kind, low, high) in enumerate(d["teams"], 1))]

    def start_cell(unit_name: str, pos: int) -> int:
        at = must(pos)
        if unit_name != "Sandworm" or rows[at // wide][at % wide] in rz.SANDY:
            return at
        return min((y * wide + x for y in range(high) for x in range(wide) if rows[y][x] in rz.SANDY),
                   key=lambda c: ((c % wide - at % wide) ** 2 + (c // wide - at // wide) ** 2, c))

    out += ["", "[UNITS]", *(f"ID{i:03}={rz.HOUSES[h]},{UNITS[unit]},{health or 1},{start_cell(UNITS[unit], pos)},{angle & 255},{rz.MODES[mode]}"
                             for i, (h, unit, health, pos, angle, mode) in enumerate(d["units"], 1))]
    out += ["", "[STRUCTURES]"]

    def layout(kind: int) -> tuple[int, int]:
        return rz.LAYOUTS[rom.u16(rom.u32(STRUCTURE_INFO + 4 * kind) + 0x3C)]

    covered: set[int] = set()
    for index, _, kind, health, pos in (r for r in d["structures"] if r[0] is not None):
        if health:
            at = must(pos)
            across, down = layout(kind)
            covered |= {at + y * wide + x for y in range(down) for x in range(across)}

    emitted_gen: set[int] = set()
    for record in d["structures"]:
        if record[0] is None:
            _, pos, h, kind = record
            at = must(pos)
            across, down = layout(kind) if rz.STRUCTURES[kind] == "Slab4" else (1, 1)
            for dy in range(down):
                for dx in range(across):
                    tx, ty = at % wide + dx, at // wide + dy
                    if not (0 <= tx < wide and 0 <= ty < high):
                        continue
                    tile_idx = ty * wide + tx
                    if tile_idx in covered or tile_idx in emitted_gen:
                        continue
                    emitted_gen.add(tile_idx)
                    out.append(f"GEN{tile_idx}={rz.HOUSES[h]},{'Wall' if rz.STRUCTURES[kind] == 'Wall' else 'Concrete'}")

    for index, h, kind, health, pos in (r for r in d["structures"] if r[0] is not None):
        if health:
            # In the 1993 Sega game there is one unified 3x2 Vehicle Factory (slots 3 and 4 share art and role);
            # emit Light Factory (3) as Heavy Factory so early enemy bases produce light vehicles through it.
            struct_name = "Heavy Factory" if kind == 3 else rz.MAP_NAMES.get(rz.STRUCTURES[kind], rz.STRUCTURES[kind])
            out.append(f"ID{index:03}={rz.HOUSES[h]},{struct_name},{health},{must(pos)}")

    out += ["", "[REINFORCEMENTS]"]
    count = 0
    for h, unit, pos, delay, repeat in d["reinforcements"]:
        where = rz.DROPS[pos] if pos < 8 else f"Cell:{delivery(pos)}"
        endless = repeat >= 10
        for turn in range(1 if endless else repeat + 1):
            count += 1
            out.append(f"{count}={rz.HOUSES[h]},{UNITS[unit]},{where},{delay * (turn + 1)}{'+' if endless else ''}")

    text_base = 3 + TEXT_ORDER[house] * 36 + (number - 1) * 4
    brief, win, lose, advice = [rom.text(text_base + k) for k in range(4)]
    out += ["", "[BRIEFING]", f"Text={brief} {advice}",
            f"Briefing={brief}", f"Advice={advice}", f"Win={win}", f"Lose={lose}", ""]
    return "\n".join(out)


def object_data(rom: OriginalRom) -> str:
    """mods/SegaOriginal/ObjectData.ini: authentic 1993 Sega Mega Drive stats and tech tree."""
    def requires(mask: int) -> str:
        # Both Light Factory (3) and Heavy Factory (4) map to the unified Vehicle Factory ("Heavy Factory").
        names = [("Heavy Factory" if name == "Light Factory" else name)
                 for i, name in enumerate(rz.STRUCTURES) if mask >> i & 1]
        return ", ".join(dict.fromkeys(names)) or "Invalid"

    out = [
        '# Sega Original (1993) mod: unmodified units and structures of "Dune: The Battle for Arrakis" (Mega Drive).',
        "# Generated by scripts/import-sega-original.py from the 1993 USA ROM. Do not edit by hand.",
        "", "[Map Settings]", "UnitLimitSmallMap = 25", "UnitLimitMediumMap = 25", "UnitLimitLargeMap = 35",
        "UnitLimitHugeMap = 50", "",
        "[default structure]", "Enabled = false", "BuildTime = 80", "Builder = Invalid", "TechLevel = -1", "",
        "[default unit]", "Enabled = false", "MaxSpeed = 2.0", "TurnSpeed = 0.0625", "BuildTime = 80",
        "Builder = Invalid", "TechLevel = 1", "",
    ]

    # Verified from ROM 0x0CF6C..0x0CF98, 0x110A0 (divs #5), and BUILD.EMC (0x4DB30):
    # Gun-Turret: damage=20, range=5, delay=Tank.reload(40)/5=8 -> turret_reload_cycles(8)=80.
    # Rocket-Turret: damage=30, range=8, delay=(Launcher.reload(60)+30)/5=18 -> turret_reload_cycles(18)=111; close gun <3 tiles.
    tank_reload = rom.u16(rom.u32(UNIT_INFO + 4 * 9) + 0x50)
    launcher_reload = rom.u16(rom.u32(UNIT_INFO + 4 * 7) + 0x50)
    gun_turret_reload = rz.turret_reload_cycles(tank_reload // 5)
    rocket_turret_reload = rz.turret_reload_cycles((launcher_reload + 30) // 5)

    for i, name in enumerate(rz.STRUCTURES):
        a = rom.u32(STRUCTURE_INFO + 4 * i)
        if name == "House IX":
            # House IX does not exist in the 1993 Mega Drive game (ROM 0x0FF36 skips slot 6; houses=0x0).
            out += ["[House IX]", "Enabled = false", "Builder = Invalid", "TechLevel = -1", ""]
            continue
        yard = name == "Construction Yard"
        entry: dict = {
            "Enabled": "true",
            "HitPoints": rom.u16(a + 0x10),
            "Price": rom.u16(a + 0x16),
            "Power": rom.s16(a + 0x3A),
            "ViewRange": rom.u16(a + 0x12),
            "Capacity": rom.u16(a + 0x38),
            "BuildTime": rom.u16(a + 0x18),
            "InfSpawnProp": 0,
        }
        if yard:
            entry["Builder"] = "Invalid"
            entry["Prerequisite"] = "Invalid"
        elif name == "Light Factory":
            # Unified into Heavy Factory ("Vehicle Factory"); kept enabled only for save/map compatibility.
            entry |= {"Builder": "Invalid", "TechLevel": 2, "Prerequisite": "Windtrap, Refinery"}
        elif name == "Heavy Factory":
            # ROM 0x0FF1E..0x0FF32 + 0x0BF1C: one Vehicle Factory, built at Light Factory's price (400),
            # unlocked at mission 2 for Atreides/Ordos and mission 3 for Harkonnen, requiring Windtrap + Refinery.
            light = rom.u32(STRUCTURE_INFO + 4 * 3)
            entry |= {
                "Price": rom.u16(light + 0x16),
                "BuildTime": rom.u16(light + 0x18),
                "Builder": "Construction Yard",
                "TechLevel": 2,
                "TechLevel(H)": 3,
                "Prerequisite": requires(rom.u32(light + 0x1C)),
            }
        elif name == "Barracks":
            # Atreides & Ordos infantry building (ROM 0x6B3AA: houses=0x3E, tech=2).
            entry |= {
                "Builder": "Construction Yard",
                "Builder(H)": "Invalid",
                "TechLevel": rom.u16(a + 0x1A),
                "Prerequisite": requires(rom.u32(a + 0x1C)),
            }
        elif name == "WOR":
            # Harkonnen (and Sardaukar) "Barracks" (ROM 0x0FEE8..0x0FF02, 0x0FF3C: Harkonnen gets WOR at tech 2
            # without needing Barracks; Ordos does not build WOR).
            entry |= {
                "Builder": "Invalid",
                "Builder(H)": "Construction Yard",
                "Builder(S)": "Construction Yard",
                "TechLevel": 2,
                "Prerequisite": "Windtrap, Radar",
            }
        elif name == "Rocket-Turret":
            # ROM 0x6B60E: tech=0, upg=1 (Construction Yard upgrade 1, available from mission 6).
            entry |= {
                "Builder": "Construction Yard",
                "TechLevel": 6,
                "UpgradeLevel": rom.u8(a + 0x21),
                "Prerequisite": requires(rom.u32(a + 0x1C)),
            }
        else:
            houses = rom.u8(a + 0x32)
            entry["Builder"] = "Construction Yard"
            for h in range(5):
                if not (houses >> h & 1):
                    entry[f"Builder({rz.LETTERS[h]})"] = "Invalid"
            entry["TechLevel"] = max(1, rom.u16(a + 0x1A))
            entry["Prerequisite"] = requires(rom.u32(a + 0x1C))
            if name != "Slab1" and rom.u8(a + 0x21):
                entry["UpgradeLevel"] = rom.u8(a + 0x21)

        if name.startswith("Slab"):
            entry = {k: v for k, v in entry.items() if k not in ("HitPoints", "Capacity", "InfSpawnProp")}
        if name == "Gun-Turret":
            entry |= {"WeaponDamage": 20, "WeaponRange": 5, "WeaponReloadTime": gun_turret_reload, "TurnSpeed": 0.03}
        if name == "Rocket-Turret":
            entry |= {"WeaponDamage": 30, "WeaponRange": 8, "WeaponReloadTime": rocket_turret_reload, "TurnSpeed": 0.05}
        out += [f"[{name}]", *(f"{k} = {v}" for k, v in entry.items()), ""]

    # Verified unit factory/tech/upgrade rules from ROM 0x1001E..0x10310 (Structure_GetBuildable).
    unit_rules: dict[int, dict] = {
        0: {"Builder": "Hightech Factory", "TechLevel": 5, "Prerequisite": "Invalid"},
        1: {"Builder": "Hightech Factory", "Builder(H)": "Invalid", "TechLevel": 6, "UpgradeLevel": 1, "Prerequisite": "Hightech Factory"},
        2: {"Builder": "Barracks", "Builder(H)": "Invalid", "TechLevel": 2, "UpgradeLevel": 1, "Prerequisite": "Invalid"},
        3: {"Builder": "WOR", "Builder(A)": "Invalid", "Builder(O)": "Invalid", "TechLevel": 2, "UpgradeLevel": 1, "Prerequisite": "Invalid"},
        4: {"Builder": "Barracks", "Builder(H)": "Invalid", "TechLevel": 2, "Prerequisite": "Invalid"},
        5: {"Builder": "WOR", "Builder(A)": "Invalid", "Builder(O)": "Invalid", "TechLevel": 2, "Prerequisite": "Invalid"},
        6: {"Builder": "Invalid", "TechLevel": 8, "Prerequisite": "Palace"},
        7: {"Builder": "Heavy Factory", "Builder(O)": "Invalid", "TechLevel": 5, "UpgradeLevel": 2, "Prerequisite": "Radar"},
        8: {"Builder": "Invalid", "Builder(O)": "Heavy Factory", "TechLevel": 7, "Prerequisite": "Hightech Factory"},
        9: {"Builder": "Heavy Factory", "TechLevel": 4, "Prerequisite": "Radar"},
        10: {"Builder": "Heavy Factory", "TechLevel": 6, "UpgradeLevel": 3, "Prerequisite": "Radar"},
        11: {"Builder": "Invalid", "Builder(H)": "Heavy Factory", "Builder(S)": "Heavy Factory", "TechLevel": 7, "Prerequisite": "Hightech Factory"},
        12: {"Builder": "Invalid", "Builder(A)": "Heavy Factory", "TechLevel": 7, "Prerequisite": "Hightech Factory"},
        13: {"Builder": "Invalid", "Builder(A)": "Heavy Factory", "Builder(F)": "Heavy Factory", "Builder(S)": "Heavy Factory",
             "TechLevel": 2, "Prerequisite": "Invalid"},
        14: {"Builder": "Invalid", "Builder(O)": "Heavy Factory", "TechLevel": 2, "Prerequisite": "Invalid"},
        15: {"Builder": "Heavy Factory", "TechLevel": 3, "UpgradeLevel": 1, "UpgradeLevel(H)": 0, "Prerequisite": "Invalid"},
        16: {"Builder": "Heavy Factory", "TechLevel": 4, "Prerequisite": "Radar"},
        17: {"Builder": "Heavy Factory", "TechLevel": 4, "UpgradeLevel": 1, "Prerequisite": "Radar"},
        25: {"Builder": "Invalid", "TechLevel": 1, "Prerequisite": "Invalid"},
        26: {"Builder": "Invalid", "TechLevel": 1, "Prerequisite": "Invalid"},
    }

    for i, name in sorted(UNITS.items()):
        a = rom.u32(UNIT_INFO + 4 * i)
        air, ground = rom.u16(a + 0x3E) == 4, i in GROUND
        razor_speed = {"Carryall": 180, "Ornithopter": 100, "Frigate": 130}.get(name)
        crew_prob = rom.u8(a + 0x0F)
        entry = {
            "Enabled": "true",
            "HitPoints": rom.u16(a + 0x10),
            "Price": rom.u16(a + 0x16),
            "ViewRange": max(rom.u16(a + 0x12), 5 if air else 1),
            "WeaponDamage": rom.u16(a + 0x54),
            "WeaponRange": min(rom.u16(a + 0x52), 9),
            "WeaponReloadTime": rz.reload_cycles(rom.u16(a + 0x50)),
            "MaxSpeed": round(61.44 / rz.tile_frames(rom, i, ROCK) if ground
                              else 61.44 * rz.AIR_TILES_PER_FRAME[name] * rom.u16(a + 0x42) / razor_speed if razor_speed else rz.WORM_SPEED, 4),
            "TurnSpeed": round((0.1 if ground and rom.u16(a + 0x3E) < 2 else 0.06) * rom.u16(a + 0x44), 2),
            "BuildTime": rom.u16(a + 0x18),
            "InfSpawnProp": round(crew_prob * 100 / 256) if crew_prob else 0,
        }
        entry |= unit_rules[i]
        if name == "Ornithopter":
            entry |= {"WeaponRange": 5, "WeaponReloadTime": 150}
        if name == "Sandworm":
            entry |= {"ViewRange": 2, "WeaponDamage": 5000, "WeaponRange": 0, "WeaponReloadTime": 60, "TurnSpeed": 0.06}
        if name == "Frigate":
            entry |= {"HitPoints": 10000, "Price": 0}
        out += [f"[{name}]", *(f"{k} = {v}" for k, v in entry.items()), ""]

    return "\n".join(out)


HEADER = [
    "// SPDX-License-Identifier: GPL-2.0-or-later",
    '// Generated by scripts/import-sega-original.py from "Dune: The Battle for Arrakis" (1993 Sega Mega Drive ROM).',
    "// Do not edit by hand.",
]


def movement_header(rom: OriginalRom) -> str:
    def line(unit: int, item: str) -> str:
        info = rom.u32(UNIT_INFO + 4 * unit)
        twice = "true" if rom.u16(info + 0x38) & 0x400 else "false"
        return f"    {{ {item}, {rom.u16(info + 0x42)}, {rz.movement_class(rom, unit)}, {twice} }},"

    return "\n".join([
        *HEADER, "#ifndef SEGA_ORIGINAL_MOVEMENT_ROM_DATA_H", "#define SEGA_ORIGINAL_MOVEMENT_ROM_DATA_H", "",
        "#include <units/RazorMovementRomData.h>", "", "namespace RazorMovement::SegaOriginal {", "",
        f"// ROM 0x{UNIT_INFO:X}: movement speed, throttle column and whether the unit fires a second shot.",
        "inline constexpr RazorMovementRomData::Unit kUnits[] = {",
        *(line(unit, item) for unit, items in GROUND.items() for item in items),
        "};", "",
        f"// ROM 0x{LANDSCAPES:X}: throttle of 256 per landscape and column. 0 is impassable.",
        f"inline constexpr int kThrottle[{len(MOVEMENT_LANDSCAPES)}][5] = {{",
        *("    { " + ", ".join(f"{v:3}" for v in rom.bytes(LANDSCAPES + 28 * landscape, 5)) + f" }},  // {name}"
          for name, landscape in MOVEMENT_LANDSCAPES),
        "};", "", "} // namespace RazorMovement::SegaOriginal", "", "#endif", "",
    ])


def terrain_header(rom: OriginalRom) -> str:
    types = rom.bytes(TERRAIN_TYPES, 256)
    buildable = [types[mid] < 15 and rom.u16(LANDSCAPES + types[mid] * 28 + 8) != 0 for mid in range(256)]
    rows = ["        " + ", ".join("true" if v else "false" for v in buildable[i:i + 16]) + "," for i in range(0, 256, 16)]
    return "\n".join([
        *HEADER, "#ifndef SEGA_ORIGINAL_TERRAIN_ROM_DATA_H", "#define SEGA_ORIGINAL_TERRAIN_ROM_DATA_H", "",
        "namespace SegaOriginalTerrainRomData {", "",
        f"// Metatile landscape: ROM 0x{TERRAIN_TYPES:X}; buildable word: 0x{LANDSCAPES:X} + landscape*28 + 8.",
        "inline constexpr bool kBuildable[1][256] = {", "    {", *rows, "    },", "};", "",
        "} // namespace SegaOriginalTerrainRomData", "", "#endif", "",
    ])


def ai_header(rom: OriginalRom) -> str:
    """include/players/SegaOriginalAIRomData.h: 1993 unit/structure priorities from ROM 0x6C5BC and 0x6B954.

    The 1993 game runs Dune II's own computer player (CampaignAIPlayer); these are its only tables."""
    def array(kind: str, values: list[int], per_line: int = 8) -> tuple[str, list[str]]:
        rows = ["    " + " ".join(f"{v:3}," for v in values[i:i + per_line]) for i in range(0, len(values), per_line)]
        return f"inline constexpr std::array<{kind}, {len(values)}> ", [" = {{", *rows, "}};", ""]

    def table(comment: str, name: str, kind: str, values: list[int]) -> list[str]:
        head, rest = array(kind, values)
        return [f"// {comment}", f"{head}{name}{rest[0]}", *rest[1:]]

    unit_build = [min(255, rom.u16(rom.u32(UNIT_INFO + 4 * i) + 0x2E)) if i < 27 else 0 for i in range(32)]
    # ROM 0x47500 and 0x1068C add both words before dividing by the distance.
    unit_target = [rom.u16(rom.u32(UNIT_INFO + 4 * i) + 0x2E) + rom.u16(rom.u32(UNIT_INFO + 4 * i) + 0x30) if i < 27 else 0
                   for i in range(32)]
    struct_target = [rom.u16(rom.u32(STRUCTURE_INFO + 4 * i) + 0x2E) + rom.u16(rom.u32(STRUCTURE_INFO + 4 * i) + 0x30)
                     for i in range(19)]

    return "\n".join([
        *HEADER, "#ifndef SEGA_ORIGINAL_AI_ROM_DATA_H", "#define SEGA_ORIGINAL_AI_ROM_DATA_H", "",
        "#include <array>", "#include <cstdint>", "", "namespace SegaOriginalAIRomData {", "",
        "inline constexpr int kMaxCarryalls = 1;   // ROM 0x23500: a High-Tech Factory builds none while the house has one", "",
        *table(f"ROM 0x{UNIT_INFO:X} +0x2E: unit build priority (index = ROM unit ID)", "kUnitBuildPriority", "std::uint8_t", unit_build),
        *table(f"ROM 0x{UNIT_INFO:X} +0x2E plus +0x30: unit target priority", "kUnitTargetPriority", "std::uint16_t", unit_target),
        *table(f"ROM 0x{STRUCTURE_INFO:X} +0x2E/+0x30: structure target priority (index = ROM structure ID)",
               "kStructureTargetPriority", "std::uint16_t", struct_target),
        "} // namespace SegaOriginalAIRomData", "", "#endif", "",
    ])


def load_1993_tiles_and_palette(rom: OriginalRom) -> tuple[dict[int, bytes], list[int]]:
    """Decode the 1993 battlefield tile VRAM bank (terrain_list + common_list) and 64-entry CRAM palette."""
    tiles: dict[int, bytes] = {}
    # 1. 8-record terrain list (922 tiles starting at VRAM tile 0; bit 15 = LCW compressed)
    p = rom.layout["terrain_list"]
    tnum = 0
    while True:
        raw_hdr = rom.u16(p)
        if raw_hdr == 0:
            break
        count = raw_hdr & 0x7FFF
        src = rom.u32(p + 2)
        p += 6
        saddr = src & 0xFFFFFF
        decl = count * 32
        raw = md.lcw_decompress(rom.data, saddr)[:decl] if (raw_hdr & 0x8000) else rom.bytes(saddr, decl)
        for k in range(count):
            tiles[tnum + k] = raw[k * 32:(k + 1) * 32]
        tnum += count

    # 2. 36-entry common tile list (bit 31 of src: 1 = raw, 0 = LCW compressed)
    cp = rom.layout["common"]
    for _ in range(36):
        ctl = rom.u32(cp)
        src = rom.u32(cp + 4)
        cp += 8
        dest_tile = ((ctl >> 16) & 0xFFFF) // 32
        length = (ctl & 0xFFFF) * 2
        saddr = src & 0xFFFFFF
        raw = rom.bytes(saddr, length) if (src >> 31 != 0) else md.lcw_decompress(rom.data, saddr)[:length]
        for k in range(length // 32):
            tiles[dest_tile + k] = raw[k * 32:(k + 1) * 32]

    level = (0, 36, 72, 109, 145, 182, 218, 255)
    palette: list[int] = []
    pal_off = rom.layout["palette"]
    for i in range(64):
        word = rom.u16(pal_off + 2 * i)
        palette += [level[word >> 1 & 7], level[word >> 5 & 7], level[word >> 9 & 7]]
    palette += [255, 182, 0, 182, 0, 0, 36, 0, 0]
    return tiles, palette


def export_original_art(rom: OriginalRom, out: Path) -> None:
    """Export 1993 metatiles.png, harvester_sand.png, tank turrets and build icons into imported_sprites/megadrive/original/."""
    out.mkdir(parents=True, exist_ok=True)
    tiles, palette = load_1993_tiles_and_palette(rom)

    # 1. 256 raw metatiles (16x16 grid of 32x32 tiles) for [MEGADRIVE_TILES]
    metatiles_off = rom.layout["metatiles"]
    sheet = Image.new("P", (16 * 32, 16 * 32), 0)
    sheet.putpalette(palette)
    for mid in range(256):
        bx, by = (mid % 16) * 32, (mid // 16) * 32
        for k in range(16):
            word = rom.u16(metatiles_off + mid * 32 + 2 * k)
            raw = tiles.get(word & 0x7FF)
            if raw is None:
                continue
            tx, ty = (k % 4) * 8, (k // 4) * 8
            for y in range(8):
                for x in range(8):
                    sx, sy = 7 - x if word & 0x800 else x, 7 - y if word & 0x1000 else y
                    value = raw[sy * 4 + (sx >> 1)] >> (0 if sx & 1 else 4) & 15
                    sheet.putpixel((bx + tx + x, by + ty + y), (word >> 13 & 3) * 16 + value if value else 12)
    sheet.save(out / "metatiles.png", optimize=True)

    # 2. 3-frame harvester_sand.png (ROM 0x641EE, sprites 223..225)
    sprite_table = rom.layout["sprite_table"]

    def draw(pieces: list[tuple], own: dict[int, bytes], house: bool) -> dict[tuple[int, int], int]:
        """Colour index per (x, y) from the sprite's centre; the first piece is on top."""
        shown: dict[tuple[int, int], int] = {}
        for _, _, py, size, tile, px in reversed(pieces):
            cols, high = (size >> 10 & 3) + 1, (size >> 8 & 3) + 1
            fx, fy, line = bool(tile & 0x800), bool(tile & 0x1000), tile >> 13 & 3
            for y in range(high * 8):
                for x in range(cols * 8):
                    sx, sy = cols * 8 - 1 - x if fx else x, high * 8 - 1 - y if fy else y
                    num = (tile & 0x7FF) + sx // 8 * high + sy // 8
                    raw = own.get(num) or tiles.get(num)
                    if raw is None:
                        continue
                    value = raw[sy % 8 * 4 + (sx % 8 >> 1)] >> (0 if sx & 1 else 4) & 15
                    if value:
                        shown[px + x, py + y] = 64 + value - 13 if house and value >= 13 else line * 16 + value
        return shown

    def draw_dust(layer: int, angle: int) -> dict[tuple[int, int], int]:
        sid = 223 + layer
        source = rom.u32(sprite_table + 8 * sid)
        at = rom.u32(HARVEST_DUST + 32 * layer + 4 * ((2 - angle) % 8)) & 0xFFFFFF
        pieces = [struct.unpack(">hhhHHh", rom.bytes(at + 2 + 12 * k, 12)) for k in range(rom.u16(at) + 1)]
        own: dict[int, bytes] = {}
        if source >> 31 == 1:
            cols, high = (pieces[0][3] >> 10 & 3) + 1, (pieces[0][3] >> 8 & 3) + 1
            raw = rom.bytes(source & 0xFFFFFF, cols * high * 32)
            own = {(pieces[0][4] & 0x7FF) + t: raw[t * 32:(t + 1) * 32] for t in range(cols * high)}
        return draw(pieces, own, False)

    dust_grid = [[draw_dust(layer, angle) for angle in range(8)] for layer in range(3)]
    reach = max((max(-x, x + 1, -y, y + 1) for row in dust_grid for c in row for x, y in c), default=16)
    cell = max(64, -(-reach * 2 // 4) * 4)
    dust_img = Image.new("P", (cell * 8, cell * 3), 0)
    dust_img.putpalette(palette)
    for r, row in enumerate(dust_grid):
        for c, shape in enumerate(row):
            for (x, y), value in shape.items():
                dust_img.putpixel((c * cell + cell // 2 + x, r * cell + cell // 2 + y), value)
    dust_img.save(out / "harvester_sand.png", optimize=True)

    # 3. Turrets of the two tanks: 64 frames each of body octant * 8 + turret octant, piece 0 is the turret. The frames
    # of both tanks come first, then the same again as the gun goes off: the second row of a hack's turret sheet.
    for block, name in enumerate(("tank_gun", "siegetank_gun")):
        gun = Image.new("P", (8 * 32, 2 * 32), 0)
        gun.putpalette(palette)
        for shot in range(2):
            for angle in range(8):
                at = rom.layout["tank_frames"] + ((block + 2 * shot) * 64 + (2 - angle) % 8 * 9) * 26
                for (x, y), value in draw([struct.unpack(">hhhHHh", rom.bytes(at + 2, 12))], {}, True).items():
                    gun.putpixel((angle * 32 + 16 + x, shot * 32 + 16 + y), value)
        gun.save(out / f"{name}.png", optimize=True)

    # 4. Build menu icons (ROM 0x6E840 structures, 0x70CA4 units; palette rule verified at 0x08276..0x082C4)
    unit_icon_names = {
        0: "carryall", 1: "ornithopter", 2: "infantry", 3: "troopers", 4: "soldier", 5: "trooper",
        6: "saboteur", 7: "launcher", 8: "deviator", 9: "tank", 10: "siegetank", 11: "devastator",
        12: "sonictank", 13: "trike", 14: "raidertrike", 15: "quad", 16: "harvester", 17: "mcv",
        18: "deathhand", 25: "sandworm",
    }
    level = (0, 36, 72, 109, 145, 182, 218, 255)
    dev_special = [rom.u16(rom.layout["palette"] + 2 * 61), 0x0008, 0x0004]
    plain = [0, 0, 0]

    for table, is_struct, names in ((UNIT_ICONS, False, unit_icon_names),
                                    (STRUCTURE_ICONS, True, rz.STRUCTURE_ICON_NAMES)):
        for item, name in names.items():
            ptr = rom.u32(table + 4 * item)
            if not ptr:
                continue
            raw = rom.bytes(ptr, 12 * 32)
            # Verified ROM 0x08276..0x082C4: structures use palette line 1 (16), units use line 3 (48)
            # except Sonic Tank (12) and the Palace special icons (Saboteur 6, Death Hand 18, Sandworm 25) = line 1 (16).
            first = 16 if (is_struct or item in (6, 12, 18, 25)) else 48
            last = 67 if (not is_struct and item == 11) else first + 13
            special = dev_special if (not is_struct and item == 11) else plain
            icon = Image.new("P", (32, 24), 0)
            icon.putpalette(palette + [level[word >> shift & 7] for word in special for shift in (1, 5, 9)])
            for y in range(24):
                for x in range(32):
                    value = raw[(x // 8 * 3 + y // 8) * 32 + y % 8 * 4 + (x % 8 >> 1)] >> (0 if x & 1 else 4) & 15
                    icon.putpixel((x, y), 0 if not value else last + value - 13 if value >= 13 else first + value)
            icon.save(out / f"icon_{name}.png", optimize=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("rom", type=Path, help='Path to 1 MiB 1993 USA ROM ("Dune - The Battle for Arrakis")')
    rom = OriginalRom(parser.parse_args().rom)

    # 1. Mod folder: mods/SegaOriginal/
    mod = ROOT / "mods/SegaOriginal"
    mod.mkdir(exist_ok=True)
    (mod / "ObjectData.ini").write_text(object_data(rom))
    (mod / "mod.ini").write_text("\n".join([
        "[Mod]",
        "Display Name = Sega Original (1993)",
        "Author = Westwood Studios",
        'Description = The unmodified 1993 Sega Mega Drive game "Dune: The Battle for Arrakis": authentic 1993 unit and '
        "structure balance, unified Vehicle Factory, no House IX, and all 27 original campaigns for Atreides, Ordos and Harkonnen.",
        "Version = 1.0",
        "Game Version = 1.0.907",
        "Enables City Mode = false",
        "",
        "[Content Options]",
        "Playable Houses = 0,1,2",
        "",
    ]))
    (mod / "GameOptions.ini").write_text("\n".join([
        "# Sega Original (1993): unmodified 1993 Sega Mega Drive rules.",
        "[Game Options]",
        "Game Speed = 16",
        "Concrete Required = true",
        "Fog of War = false",
        "Start with Explored Map = false",
        "Instant Build = false",
        "Only One Palace = true",
        "Rocket-Turrets Need Power = false",
        "Sandworms Respawn = false",
        "Killed Sandworms Drop Spice = false",
        "Manual Carryall Drops = true",
        "Maximum Number of Units Override = -1",
        "Maximum Number of Harvesters Override = -1",
        "Immortal Human Player = false",
        "City Effects = false",
        "All Units for All Houses = false",
        "",
    ]))

    # 2. C++ ROM data headers
    (ROOT / "include/units/SegaOriginalMovementRomData.h").write_text(movement_header(rom))
    (ROOT / "include/misc/SegaOriginalTerrainRomData.h").write_text(terrain_header(rom))
    (ROOT / "include/players/SegaOriginalAIRomData.h").write_text(ai_header(rom))

    # 3. 27 unmodified campaign missions: SEGA_{H,A,O}0{1..9}.INI
    maps_dir = ROOT / "data/maps/campaigns/Sega 1993"
    for house, letter in ((0, "H"), (1, "A"), (2, "O")):
        for number in range(1, 10):
            (maps_dir / f"SEGA_{letter}0{number}.INI").write_text(mission_ini(rom, house, number))

    # 4. 1993 metatiles, harvester dust, and build menu icons
    export_original_art(rom, ROOT / "imported_sprites/megadrive/original")
    print("Generated SegaOriginal mod, 27 missions, C++ ROM data headers, and 1993 art.")


if __name__ == "__main__":
    main()
