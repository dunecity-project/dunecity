#!/usr/bin/env python3
"""Generate the Tournament Edition mod and its 25 duel maps from the original ROM hack.

Input is "Dune 2: Tournament Edition" 2.1.2 by r57shell and Slava (Dune2TE_2_1_2.bin, from the authors' own folder
https://disk.yandex.ru/d/gqHZV2hu75aUAg and dunemod.ru). The hack is built from the same engine as Razor Missions, so
the reading is scripts/import-razor-missions.py's; what lies here is where its tables are, and the few rules it adds.
Every number, map and position comes from the ROM. Where the authors' own balance sheet (knowledge_base_2.0.1.pdf,
written for 2.0.1) says otherwise, the ROM of 2.1.2 is followed.

Writes mods/TournamentEdition/{mod.ini,ObjectData.ini,GameOptions.ini} and "data/maps/skirmish/Tournament duels/2P - * - TE - *"
(map and picture).

    uv run --no-project --with pillow python3 scripts/import-tournament-edition.py ROM
"""

from __future__ import annotations

import argparse
import importlib.util
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent


def razor_importer():
    spec = importlib.util.spec_from_file_location("razor", ROOT / "scripts/import-razor-missions.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rz = razor_importer()

VERSION, AUTHORS = "2.1.2", "r57shell and Slava"

# Razor's address of a table -> Tournament Edition's.
ADDRESSES = {
    rz.TERRAIN_TYPES: 0x268, rz.UNIT_INFO: 0xC2A82, rz.STRUCTURE_INFO: 0xC37A2, rz.FACTORY_LISTS: 0x3DEB8,
    rz.LANDSCAPES: 0x3C2A4, rz.TURRET_WEAPONS: 0x3DE96, rz.TURRET_RANGES: 0x3DEA2, rz.PALETTE: 0x3DF38,
    rz.MISSIONS: 0x13E0E0, rz.MAPS: 0x11DA00, 0x20AFC: 0x27402, 0x20C0C: 0x27402,
}
UPGRADES_AT_START, UPGRADES_POSSIBLE = 0x3CC8C, 0x3CDF4      # [mission 0-8][house][factory - 3], a player's own
FACTORY_HIDDEN = 0x3DEB0                     # 1: no Light Factory for players ("Vehicle" is the one vehicle factory)
ELITE_TROOPERS = 0x3DE0A                     # range, damage, reload, price: Fremen and Sardaukar squad and man, the others'
AI_ATTACK_WAVES, AI_UNIT_TARGETS, AI_STRUCTURE_TARGETS, AI_UNIT_BUILD = 0x3C7D4, 0x3CBE0, 0x3CC20, 0x3CC46
# Whole rock (5) and mountain (6) stand for all of them: the edge of a rock (1: wheels at 64) and the foot of a mountain
# (7: vehicles at 64, 112 on foot) are slower in the ROM, but DuneCity has one kind of each.
ROCK = 5
MOVEMENT_LANDSCAPES = tuple((name, {"Rock": ROCK, "Mountain": 6}.get(name, number)) for name, number in rz.MOVEMENT_LANDSCAPES)
HARVEST_RATE, REBUILD_QUEUE = 0x3D15C, 26
LEVEL = 8                                    # the mission level every duel is played at (code 0xD65C)

# Units 4 and 5 are the single men of the squads 2 and 3. Units 27, 29 and 30 are left over from other builds: nothing
# in the ROM makes them. Unit 28 is sold by the Starport alone, 31 only comes with the Atreides Palace's Fremen.
UNITS = {k: v for k, v in rz.UNITS.items() if k not in (27, 29, 30)} | {
    4: "Soldier", 5: "Trooper", 14: "Raider Trike", 25: "Sandworm"}
GROUND = {k: v for k, v in rz.GROUND_UNITS.items() if k not in (27, 29, 30)} | {
    2: ("Unit_Infantry",), 3: ("Unit_Troopers",), 4: ("Unit_Soldier",), 5: ("Unit_Trooper",), 14: ("Unit_RaiderTrike",)}
HACK = rz.Hack(mod="TournamentEdition", author=AUTHORS, credits=AUTHORS, source=f'"Dune 2: Tournament Edition" {VERSION}',
               versions=(b"Tournament Edition Created by",), address=ADDRESSES.__getitem__, units=UNITS, ground=GROUND,
               weapons=())                       # its damage has no multipliers (code 0x1E404)

# Each house has a barracks of its own in the ROM: slot 6 (Dune II's House IX) is Harkonnen's, 7 (WOR) Ordos's and 10
# (Barracks) Atreides'. All three are called Barracks there.
FACTORIES = {3: "Light Factory", 4: "Heavy Factory", 5: "Hightech Factory", 6: "Barracks", 7: "WOR", 10: "Barracks"}
STRUCTURE_SLOTS = {"Barracks": (10, 6), "WOR": (7,), "House IX": ()}

NAMES = {3: "Bagel Of War", 4: "War Zone", 8: "Half of the Earth", 9: "Small Islands", 19: "Time to Fight", 20: "Duality",
         21: "Two Brothers", 22: "Forpost", 23: "Halve of a Whole", 24: "Legacy", 25: "One Land"}
MAPS = 25


def upgrades(rom, slot: int, house: int, needed: int) -> int | None:
    """How often a player upgrades a factory before it offers an item; None if it never does."""
    at = LEVEL * 40 + house * 8 + slot - 3
    if needed > max(rom.u8(UPGRADES_AT_START + at), rom.u8(UPGRADES_POSSIBLE + at)):
        return None
    return max(0, needed - rom.u8(UPGRADES_AT_START + at))


def per_house(entry: dict, key: str, values: list, usual) -> None:
    entry[key] = usual
    entry |= {f"{key}({rz.LETTERS[h]})": value for h, value in enumerate(values) if value != usual}


def object_data(rom) -> str:
    def requires(mask: int) -> str:
        # Owning the Vehicle factory counts as owning a Light Factory too (code 0xA7C6).
        names = [("Heavy Factory" if name == "Light Factory" else name)
                 for i, name in enumerate(rz.STRUCTURES) if mask >> i & 1]
        return ", ".join(dict.fromkeys(names)) or "Invalid"

    lists = {slot: [u for u in rom.bytes(rom.at(rz.FACTORY_LISTS) + (slot - 3) * 16, 16) if u < 32] for slot in FACTORIES}
    allowed = {slot: rom.u8(rom.u32(rom.at(rz.STRUCTURE_INFO) + 4 * slot) + 0x32) for slot in FACTORIES}
    hidden = {3} if rom.u8(FACTORY_HIDDEN) else set()
    assert hidden

    def makers(unit: int) -> list[tuple[str, int]]:
        """Per house the factory that makes a unit, and the upgrades it needs for it."""
        a = rom.u32(rom.at(rz.UNIT_INFO) + 4 * unit)
        found = []
        for house in range(5):
            options = [(FACTORIES[slot], upgrades(rom, slot, house, rom.u8(a + 0x21))) for slot in FACTORIES
                       if slot not in hidden and unit in lists[slot]
                       and rom.u8(a + 0x32) >> house & 1 and allowed[slot] >> house & 1]
            found.append(next((o for o in options if o[1] is not None), ("Invalid", 0)))
        return found

    limit = {info["M"] for n in range(MAPS) for info in rz.parse_mission(rom, rom.u32(rom.at(rz.MISSIONS) + 4 * n))["houses"].values()}
    assert limit == {55}
    out = [
        f'# Tournament Edition mod: units and structures of the Mega Drive hack "Dune 2: Tournament Edition" {VERSION}.',
        "# Generated by scripts/import-tournament-edition.py from the hack's own tables. Do not edit by hand.",
        "", "[Map Settings]", *(f"UnitLimit{size}Map = 55" for size in ("Small", "Medium", "Large", "Huge")), "",
        "[default structure]", "Enabled = false", "BuildTime = 80", "Builder = Invalid", "TechLevel = -1", "",
        "[default unit]", "Enabled = false", "MaxSpeed = 2.0", "TurnSpeed = 0.0625", "BuildTime = 80",
        "Builder = Invalid", "TechLevel = 1", "",
    ]

    guns = [rom.u16(rom.at(rz.TURRET_WEAPONS) + 2 * i) for i in range(6)]    # damage, delay: rocket, rocket up close, gun
    ranges = [rom.u16(rom.at(rz.TURRET_RANGES) + 2 * i) for i in range(2)]   # gun, rocket
    for i, name in enumerate(rz.STRUCTURES):
        if name == "House IX":
            continue                             # its slot is Harkonnen's Barracks
        a = rom.u32(rom.at(rz.STRUCTURE_INFO) + 4 * i)
        yard = name == "Construction Yard"
        entry = {
            "Enabled": "true", "HitPoints": rom.u16(a + 0x10), "Price": rom.u16(a + 0x16),
            "Power": rom.s16(a + 0x3A), "ViewRange": rom.u16(a + 0x12), "Capacity": rom.u16(a + 0x38),
            "BuildTime": rom.u16(a + 0x18), "InfSpawnProp": 0,
        }
        slots = STRUCTURE_SLOTS.get(name, (i,))
        for slot in slots[1:]:
            b = rom.u32(rom.at(rz.STRUCTURE_INFO) + 4 * slot)
            same = [rom.u16(at + k) for at in (a, b) for k in (0x10, 0x12, 0x16, 0x18, 0x1A, 0x1E, 0x38, 0x3A)]
            assert same[:8] == same[8:], name
        houses = sum(rom.u8(rom.u32(rom.at(rz.STRUCTURE_INFO) + 4 * slot) + 0x32) for slot in slots)
        level = upgrades(rom, 8, 0, rom.u8(a + 0x21))      # the Construction Yard's; the same for every house
        makes = [not yard and i not in hidden and level is not None and bool(houses >> h & 1) for h in range(5)]
        per_house(entry, "Builder", ["Construction Yard" if m else "Invalid" for m in makes],
                  "Construction Yard" if any(makes) else "Invalid")
        if not yard:
            entry["TechLevel"] = max(1, rom.u16(a + 0x1A))
        entry["Prerequisite"] = "Invalid" if yard else requires(rom.u32(a + 0x1C))
        if level:
            entry["UpgradeLevel"] = level
        if name.startswith("Slab"):
            entry = {k: v for k, v in entry.items() if k not in ("HitPoints", "Capacity", "InfSpawnProp")}
        if name == "Gun-Turret":
            entry |= {"WeaponDamage": guns[4], "WeaponRange": ranges[0], "WeaponReloadTime": rz.turret_reload_cycles(guns[5]), "TurnSpeed": 0.03}
        if name == "Rocket-Turret":
            entry |= {"WeaponDamage": guns[0], "WeaponRange": ranges[1], "WeaponReloadTime": rz.turret_reload_cycles(guns[1]), "TurnSpeed": 0.05}
        out += [f"[{name}]", *(f"{k} = {v}" for k, v in entry.items()), ""]

    elite = lambda row, man: rom.u16(ELITE_TROOPERS + 8 * row + 2 * man)
    for i, name in sorted(UNITS.items()):
        a = rom.u32(rom.at(rz.UNIT_INFO) + 4 * i)
        air, ground = rom.u16(a + 0x3E) == 4, i in GROUND
        made = makers(i)
        builder = next((m[0] for m in made if m[0] != "Invalid"), "Invalid")
        # What a wreck leaves behind: the high byte is the unit (4: a Soldier), the low one its chance of 256.
        crew = rom.u8(a + 0x0E)
        assert crew in (0, 4)
        razor_speed = {"Carryall": 180, "Ornithopter": 100, "Elite Ornithopter": 120, "Frigate": 130}.get(name)
        entry = {
            "Enabled": "true", "HitPoints": rom.u16(a + 0x10), "Price": rom.u16(a + 0x16),
            "ViewRange": max(rom.u16(a + 0x12), 5 if air else 1), "WeaponDamage": rom.u16(a + 0x54),
            "WeaponRange": rom.u16(a + 0x52), "WeaponReloadTime": rz.reload_cycles(rom.u16(a + 0x50)),
            # As in Razor's: the speed on rock (RazorMovement.h does the rest). Aircraft: Razor's measured speeds,
            # scaled by the two hacks' speeds of the same aircraft.
            "MaxSpeed": round(61.44 / rz.tile_frames(rom, i, ROCK) if ground
                              else 61.44 * rz.AIR_TILES_PER_FRAME[name] * rom.u16(a + 0x42) / razor_speed if razor_speed else rz.WORM_SPEED, 4),
            "TurnSpeed": round((0.1 if ground and rom.u16(a + 0x3E) < 2 else 0.06) * rom.u16(a + 0x44), 2),
            "BuildTime": rom.u16(a + 0x18), "InfSpawnProp": round(rom.u8(a + 0x0F) * 100 / 256) if crew else 0,
        }
        per_house(entry, "Builder", [m[0] for m in made], builder)
        # The ROM counts missions from 0 for units and from 1 for buildings (0xAC20, 0xACA6).
        entry |= {"TechLevel": rom.u16(a + 0x1A) + 1, "Prerequisite": requires(rom.u32(a + 0x1C))}
        level = max(m[1] for m in made)
        if level:
            per_house(entry, "UpgradeLevel", [m[1] if m[0] != "Invalid" else level for m in made], level)
        if name in ("Ornithopter", "Elite Ornithopter"):
            entry |= {"WeaponRange": 5, "WeaponReloadTime": 150}             # the scripted attack run, as in Razor's
        if name in ("Troopers", "Trooper"):
            # A rule of its own arms the troopers of Fremen (who only come from the Atreides Palace) and Sardaukar.
            man = 0 if name == "Troopers" else 1
            assert [elite(row, man + 2) for row in range(4)] == [rom.u16(a + k) for k in (0x52, 0x54, 0x50, 0x16)]
            for letter in "FS":
                entry |= {f"WeaponRange({letter})": elite(0, man), f"WeaponDamage({letter})": elite(1, man),
                          f"WeaponReloadTime({letter})": rz.reload_cycles(elite(2, man)), f"Price({letter})": elite(3, man)}
        if name == "Sandworm":
            entry |= {"ViewRange": 2, "WeaponDamage": 5000, "WeaponRange": 0, "WeaponReloadTime": 60, "TurnSpeed": 0.06}
        if name == "Frigate":
            entry |= {"HitPoints": 10000, "Price": 0}
        out += [f"[{name}]", *(f"{k} = {v}" for k, v in entry.items()), ""]
    return "\n".join(out)


def map_title(number: int) -> str:
    return NAMES.get(number, f"Duel {number}")


def duel(rom, number: int) -> tuple[str, str, list[list[int]], list[str], list[int], list[int]]:
    """File name, INI text, raw metatiles, terrain rows, start cells and wall cells of a duel map."""
    d = rz.parse_mission(rom, rom.u32(rom.at(rz.MISSIONS) + 4 * (number - 1)))
    small = d["basic"]["scale"] == 1
    # The large maps have a frame of cells that are not in play; positions of a small map still count 64 cells to a row.
    first, stride, size = (0, 32, 32) if small else (rom.first, rom.stride, rom.cells)
    at = rom.u32(rom.at(rz.MAPS) + 4 * (d["seed"] - 1))
    types = rom.bytes(rom.at(rz.TERRAIN_TYPES), 256)
    raw = [[rom.u8(at + (y + first) * stride + x + first) for x in range(size)] for y in range(size)]
    rows = [[rz.TERRAIN[types[mid]] for mid in line] for line in raw]

    def cell(pos: int) -> int:
        x, y = pos % 64 - first, pos // 64 - first
        if not (0 <= x < size and 0 <= y < size):
            raise SystemExit(f"duel {number}: position {pos} is outside the map")
        return y * size + x

    for pos in d["bloom"]:
        rows[cell(pos) // size][cell(pos) % size] = "O"
    # The house the ROM names is only a place on the map: either player can start there, with any house.
    player = {h: f"Player{n}" for n, h in enumerate(sorted(d["houses"]), 1)}
    title = map_title(number)
    name = f"2P - {size}x{size} - TE - {title}"
    out = [
        f"; Duel map {number} of Dune 2: Tournament Edition {VERSION}, {title}. Generated by scripts/import-tournament-edition.py",
        f"; from the Mega Drive ROM hack by {AUTHORS}. Do not edit by hand.",
        "", "[BASIC]", "Version=2", f"Author={AUTHORS}", f"TechLevel={LEVEL + 1}", "WinFlags=3", "LoseFlags=1",
        *(f"{key}={d['basic'][key]}" for key in ("LosePicture", "WinPicture", "BriefPicture")),
        f"Name={name}", "Mod=TournamentEdition",
        "", "[MAP]", f"SizeX={size}", f"SizeY={size}", *(f"{y:03}={''.join(row)}" for y, row in enumerate(rows)),
        "", "[MEGADRIVE_TILES]", *(f"{y:03}={''.join(f'{mid:02X}' for mid in line)}" for y, line in enumerate(raw)),
    ]
    for h, section in player.items():
        info = d["houses"][h]
        assert info["Q"] == 0
        out += ["", f"[{section}]", f"Credits={info['C']}", f"MaxUnit={info['M']}", f"Brain=Team{section[-1]}"]
    out += ["", "[CHOAM]", *(f"{UNITS[unit]}={count}" for unit, count in sorted(d["choam"].items()))]
    out += ["", "[STRUCTURES]"]
    starts, walls = {}, []
    for record in d["structures"]:
        if record[0] is None:
            _, pos, h, kind = record
            assert rz.STRUCTURES[kind] == "Wall"
            walls.append(cell(pos))
            out.append(f"GEN{cell(pos)}={player[h]},Wall")
        else:
            index, h, kind, health, pos = record
            starts[player[h]] = cell(pos)
            out.append(f"ID{index:03}={player[h]},{rz.MAP_NAMES.get(rz.STRUCTURES[kind], rz.STRUCTURES[kind])},{health},{cell(pos)}")
    assert not d["units"] and len(starts) == 2
    out += ["", "[REINFORCEMENTS]"]
    for i, (h, unit, pos, delay, repeat) in enumerate(d["reinforcements"], 1):
        assert repeat >= 10
        out.append(f"{i}={rz.HOUSES[h]},{UNITS[unit]},{rz.DROPS[pos]},{delay}+")
    return name, "\n".join(out + [""]), raw, rows, [starts["Player1"], starts["Player2"]], walls


def picture(raw: list[list[int]], rows: list[list[str]], starts: list[int], walls: list[int], path: Path) -> None:
    """The whole map with the hack's own tiles (exported by the sprite importer) or, without them, in plain colours."""
    size, zoom = len(raw), 16
    sheet = ROOT / "imported_sprites/megadrive/tournament/metatiles.png"
    tiles = Image.open(sheet).convert("RGB") if sheet.exists() else None
    colours = {"-": (222, 170, 82), "^": (198, 146, 66), "%": (120, 90, 70), "@": (70, 52, 44), "~": (206, 105, 40),
               "+": (165, 70, 25), "O": (240, 80, 200)}
    image = Image.new("RGB", (size * zoom, size * zoom))
    for y in range(size):
        for x in range(size):
            box = (x * zoom, y * zoom, (x + 1) * zoom, (y + 1) * zoom)
            if tiles:
                left, top = raw[y][x] % 16 * 32, raw[y][x] // 16 * 32
                image.paste(tiles.crop((left, top, left + 32, top + 32)).resize((zoom, zoom), Image.LANCZOS), box)
            else:
                image.paste(colours[rows[y][x]], box)
            if rows[y][x] == "O":
                image.paste(colours["O"], (box[0] + 4, box[1] + 4, box[2] - 4, box[3] - 4))
    for wall in walls:
        x, y = wall % size * zoom, wall // size * zoom
        image.paste((160, 160, 160), (x + 1, y + 1, x + zoom - 1, y + zoom - 1))
    for start, colour in zip(starts, ((190, 20, 20), (20, 60, 200))):
        x, y = start % size * zoom, start // size * zoom
        image.paste(colour, (x, y, x + 2 * zoom, y + 2 * zoom))
    image.quantize(128).save(path, optimize=True)


HEADER = ["// SPDX-License-Identifier: GPL-2.0-or-later",
          f"// Generated by scripts/import-tournament-edition.py from Dune 2: Tournament Edition {VERSION} by {AUTHORS}.",
          "// Do not edit by hand."]


def movement_header(rom) -> str:
    """include/units/TournamentRomData.h: as RazorMovementRomData.h, whose types it uses."""
    def line(unit, item):
        info = rom.u32(rom.at(rz.UNIT_INFO) + 4 * unit)
        twice = "true" if rom.u16(info + 0x38) & 0x400 else "false"
        return f"    {{ {item}, {rom.u16(info + 0x42)}, {rz.movement_class(rom, unit)}, {twice} }},"

    return "\n".join([
        *HEADER, "#ifndef TOURNAMENT_ROM_DATA_H", "#define TOURNAMENT_ROM_DATA_H", "",
        "#include <units/RazorMovementRomData.h>", "", "namespace RazorMovement::Tournament {", "",
        f"// ROM 0x{rom.at(rz.UNIT_INFO):X}: movement speed, throttle column and whether the unit fires a second shot.",
        "inline constexpr RazorMovementRomData::Unit kUnits[] = {",
        *(line(unit, item) for unit, items in GROUND.items() for item in items),
        "};", "",
        f"// ROM 0x{rom.at(rz.LANDSCAPES):X}: throttle of 256 per landscape and column. 0 is impassable.",
        f"inline constexpr int kThrottle[{len(MOVEMENT_LANDSCAPES)}][5] = {{",
        *("    { " + ", ".join(f"{v:3}" for v in rom.bytes(rom.at(rz.LANDSCAPES) + 28 * landscape, 5)) + f" }},  // {name}"
          for name, landscape in MOVEMENT_LANDSCAPES),
        "};", "", "} // namespace RazorMovement::Tournament", "", "#endif", ""])


def ai_header(rom) -> str:
    """include/players/TournamentAIRomData.h: the computer player's tables, as RazorAIRomData.h has them for Razor."""
    def array(kind, size, values, per_line=8):
        rows = ["    " + " ".join(f"{v:3}," for v in values[i:i + per_line]) for i in range(0, size, per_line)]
        return [f"inline constexpr std::array<{kind}, {size}> ", " = {{", *rows, "}};", ""]

    def table(comment, name, kind, values):
        head, *rest = array(kind, len(values), values)
        return [f"// ROM 0x{comment}", f"{head}{name}{rest[0]}", *rest[1:]]

    # The game has a wave size per difficulty, player's house, computer's house and mission; what is left of three of
    # the difficulties was overwritten by other data. The fourth says the same for all three houses.
    waves = [list(rom.bytes(AI_ATTACK_WAVES + 3 * 225 + player * 45 + house * 9, 9)) for player in range(3) for house in range(3)]
    usual = max(waves, key=waves.count)
    return "\n".join([
        *HEADER, "#ifndef TOURNAMENT_AI_ROM_DATA_H", "#define TOURNAMENT_AI_ROM_DATA_H", "",
        "#include <array>", "#include <cstdint>", "", "namespace TournamentAIRomData {", "",
        f"inline constexpr int kRebuildQueueSize = {REBUILD_QUEUE};",
        "// ROM 0xAAEA: aircraft a computer player keeps.",
        "inline constexpr int kMaxCarryallsBeforeM6 = 6;", "inline constexpr int kMaxCarryallsFromM6 = 4;",
        "inline constexpr int kMaxCombatAir = 4;",
        f"inline constexpr std::uint8_t kHarvestRate = {rom.u8(HARVEST_RATE)};   // ROM 0x{HARVEST_RATE:X}: credits per load, for players and computers", "",
        *table(f"{AI_UNIT_BUILD:X}: which unit a factory prefers (index = ROM unit ID)", "kUnitBuildPriority", "std::uint8_t",
               rom.bytes(AI_UNIT_BUILD, 32)),
        *table(f"{AI_UNIT_TARGETS:X}: how much a unit is worth as a target", "kUnitTargetPriority", "std::uint16_t",
               [rom.u16(AI_UNIT_TARGETS + 2 * i) for i in range(32)]),
        *table(f"{AI_STRUCTURE_TARGETS:X}: how much a building is worth as a target (index = ROM structure ID)",
               "kStructureTargetPriority", "std::uint16_t", [rom.u16(AI_STRUCTURE_TARGETS + 2 * i) for i in range(19)]),
        *table(f"{AI_ATTACK_WAVES + 675:X}: units that make an attack wave, per mission", "kAttackWave", "std::uint8_t", usual),
        "} // namespace TournamentAIRomData", "", "#endif", ""])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("rom", type=Path)
    rom = rz.Rom(parser.parse_args().rom, HACK)

    mod = ROOT / "mods/TournamentEdition"
    mod.mkdir(exist_ok=True)
    (mod / "ObjectData.ini").write_text(object_data(rom))
    (mod / "mod.ini").write_text("\n".join([
        "[Mod]", "Display Name = Tournament Edition", f"Author = {AUTHORS}",
        'Description = The Mega Drive hack "Dune 2: Tournament Edition": three evenly matched houses, one factory for all '
        "vehicles, quick duels from a single Construction Yard, and its 25 duel maps.",
        "Version = 1.0", "Game Version = 1.0.900", "Enables City Mode = false",
        "", "[Content Options]", "Playable Houses = 0,1,2", ""]))
    (mod / "GameOptions.ini").write_text("\n".join([
        "# Tournament Edition keeps Dune II's rules, one Palace to a player and its own unit limit (ObjectData.ini).",
        "[Game Options]", "Game Speed = 16", "Concrete Required = true", "Fog of War = false",
        "Start with Explored Map = false", "Instant Build = false", "Only One Palace = true",
        "Rocket-Turrets Need Power = false", "Sandworms Respawn = false", "Killed Sandworms Drop Spice = false",
        "Manual Carryall Drops = true", "Maximum Number of Units Override = -1",
        "Maximum Number of Harvesters Override = -1", "Immortal Human Player = false", "City Effects = false",
        "All Units for All Houses = false", ""]))
    (ROOT / "include/units/TournamentRomData.h").write_text(movement_header(rom))
    (ROOT / "include/misc/TournamentEditionTerrainRomData.h").write_text(rz.export_buildable_header([rom]))
    (ROOT / "include/players/TournamentAIRomData.h").write_text(ai_header(rom))
    maps = ROOT / "data/maps/skirmish/Tournament duels"
    for number in range(1, MAPS + 1):
        name, text, *drawing = duel(rom, number)
        (maps / f"{name}.ini").write_text(text)
        picture(*drawing, maps / f"{name}.png")


if __name__ == "__main__":
    main()
