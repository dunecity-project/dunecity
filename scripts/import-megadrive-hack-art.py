#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Take the pictures of M3tro's Full Version (R82c) and of r57shell's and Slava's Tournament Edition (2.1.2) from
their ROMs: units, buildings, terrain and build icons of the Mega Drive graphics style.

Writes imported_sprites/megadrive/fullversion/ and tournament/, in the layout of scripts/import-razor-missions.py. The
game falls back to imported_sprites/megadrive/ for a sheet a hack does not have, so one that is the same there is left out.

    uv run --no-project --with pillow python3 scripts/import-megadrive-hack-art.py FullVersion_R82c_EN.gen Dune2TE_2_1_2.bin
"""

from __future__ import annotations

import argparse
import importlib.util
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
sys.dont_write_bytecode = True
SPEC = importlib.util.spec_from_file_location("razor", ROOT / "scripts/import-razor-missions.py")
razor = sys.modules["razor"] = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(razor)

# --- Full Version -----------------------------------------------------------------------------
# Its Hi-Tech and Repair Yard are 3x2, and every kind of building has a picture of its own.
FULL_VERSION_ART = razor.Art(
    turreted={"tank": 111, "siegetank": 121, "mlrs": 126},
    vehicles={"devastator_base": 131, "sonictank_gun": 141, "launcher_gun": 146, "sandstorm": 367, "deviator": 391,
              "annihilator": 394, "harvester": 248, "mcv": 253, "frigate": 298},
    wheeled={"quad": 238, "trike": 243},
    foot={"infantry": 329, "troopers": 341, "soldier": 311, "trooper": 320, "sonicfremen": 401, "saboteur": 358},
    buildings={
        "palace": (3, 3, 4, range(358, 367)), "light_factory": (3, 2, 6, range(223, 229)),
        "heavy_factory": (3, 2, 8, range(377, 383)), "construction_yard": (2, 2, 4, range(387, 391)),
        "barracks": (2, 2, 4, range(391, 395)), "wor": (2, 2, 4, range(383, 387)),
        "starport": (3, 3, 10, range(255, 264)), "refinery": (3, 2, 10, range(264, 270)),
        "repair_yard": (3, 2, 10, range(270, 276)), "hightech_factory": (3, 2, 8, range(371, 377)),
        "radar": (2, 2, 6, range(296, 300)), "windtrap": (2, 2, 4, range(395, 399)),
        "ix": (2, 2, 4, range(367, 371)), "silo": (2, 2, 4, range(292, 296))},
    unit_icons={k: name for k, name in razor.UNIT_ICON_NAMES.items() if k not in (28, 29)} | {
        4: "soldier", 5: "trooper", 14: "raidertrike", 27: "mlrs", 28: "sonicfremen", 29: "sandstorm", 30: "annihilator",
        31: "su33"},
    orka="su33", badge=22)

# --- Tournament Edition -----------------------------------------------------------------------
# It has the original game's engine, not Razor's, and tables of its own.
TOURNAMENT_ADDRESS = {
    razor.SPRITES: 0x37500, razor.PALETTE: 0x3DF38, razor.METATILES: 0x8B3BE, razor.HARVEST_DUST: 0x24D4C,
    razor.UNIT_ICONS: 0x95476, razor.STRUCTURE_ICONS: 0x95412}
TOURNAMENT_ICON_COLOURS = 0x3E1FC                # signed byte per unit from 27 on


class TournamentRom(razor.Rom):
    def __init__(self, path: Path):
        self.data, self.at = path.read_bytes(), TOURNAMENT_ADDRESS.__getitem__
        # Address, first tile number, count: the maps' tile set and what its battlefield loader uploads.
        self.tiles = ((0x8E0BE, 0, 922), (0xB9602, 0x39A, 467), (0x39C42, 0x56D, 136), (0xBD062, 0x6C0, 41), (0xBD582, 0x7CC, 36))
        # The two tables' own first entries say whether this is the version whose addresses are above.
        if len(self.data) != 0x200000 or self.sprite(111) != 0x38234 or self.u16(0x3DF38 + 26) != 0x00AE:
            raise SystemExit(f"{path} is not Tournament Edition 2.1.2")
        # The Ornithopter flying north and east lies 8 pixels beside its place, though not in the 1993 game.
        self.data = bytearray(self.data)
        for sprite, field in ((289, 10), (295, 4)):
            for piece in range(self.u16(self.sprite(sprite)) + 1):
                at = self.sprite(sprite) + 2 + 12 * piece + field
                self.data[at:at + 2] = (self.s16(at) + 8).to_bytes(2, "big", signed=True)


def tournament_uploads(rom: razor.Rom, sid: int) -> dict[int, bytes]:
    """The Ornithopter's sprites (289 + 3 * direction + wing frame) get the wings' tiles from the code that shows them."""
    if 180 <= sid <= 182:                        # so do the three of smoke, theirs
        at, size, first = rom.u32(rom.at(razor.SPRITES) + 8 * sid), rom.u16(rom.sprite(sid) + 8), rom.u16(rom.sprite(sid) + 10) & 0x7FF
        return {first + t: rom.bytes(at + 32 * t, 32) for t in range(((size >> 10 & 3) + 1) * ((size >> 8 & 3) + 1))}
    if not 289 <= sid <= 297:
        return {}
    frame = (sid - 289) % 3
    chunks = ((0x5F5, 0xBDD42 + frame * 0x120, 9), (0x5FE, 0xBDC82 + frame * 32, 1), (0x5FF, 0xBDCE2 + frame * 32, 1))
    return {first + t: rom.bytes(at + 32 * t, 32) for first, at, count in chunks for t in range(count)}


def tournament_icon_look(rom: razor.Rom, lines: int, item: int) -> tuple[int, int | None, list[int]]:
    """The build menu's code: two bit masks and, for the units the hack added, a table."""
    plain = [0, 0, 0]
    if lines == razor.STRUCTURE_ICON_LINES:
        return (16 if 0xFFFA0603 >> item & 1 else 48), None, plain
    if item == 11:                               # the Devastator: line 3 with two darker colours
        return 48, 67, [rom.u16(rom.at(razor.PALETTE) + 2 * 61), 0x0008, 0x0004]
    if item >= 27:
        kind = rom.u8(TOURNAMENT_ICON_COLOURS + item - 27)
        if kind == 0:
            return 48, None, plain
        if kind < 128:
            return 16, None, plain
        return 16, 67, [0x0C08, 0x0804, 0x0202] if kind == 255 else [0x00AE, 0x000A, 0x0002]
    return (16 if 0x08001000 >> item & 1 else 48), None, plain


TOURNAMENT_ART = razor.Art(
    turreted={"tank": 111, "siegetank": 121},
    vehicles={"devastator_base": 131, "sonictank_gun": 141, "launcher_gun": 146, "deviator": 391, "harvester": 248,
              "mcv": 253, "frigate": 298},
    wheeled={"quad": 238, "trike": 243, "sandsnake": 378},
    foot={"infantry": 329, "troopers": 341, "soldier": 311, "trooper": 320, "saboteur": 301},
    # The Light Factory has the Heavy Factory's picture, and House IX's place is taken by the Harkonnen Barracks.
    buildings={
        "palace": (3, 3, 4, range(210, 219)), "light_factory": (3, 2, 6, range(223, 229)),
        "heavy_factory": (3, 2, 8, range(223, 229)), "construction_yard": (2, 2, 4, range(243, 247)),
        "barracks": (2, 2, 4, range(247, 251)), "wor": (2, 2, 4, range(239, 243)),
        "starport": (3, 3, 10, range(255, 264)), "refinery": (3, 2, 10, range(264, 270)),
        "repair_yard": (3, 2, 10, range(270, 276)), "hightech_factory": (2, 2, 8, range(229, 233)),
        "radar": (2, 2, 6, range(296, 300)), "windtrap": (2, 2, 4, range(251, 255)),
        "barracks_harkonnen": (2, 2, 4, range(219, 223)), "silo": (2, 2, 4, range(292, 296))},
    unit_icons={k: name for k, name in razor.UNIT_ICON_NAMES.items() if k < 27 or k == 31} | {
        4: "soldier", 5: "trooper", 14: "raidertrike", 28: "sandsnake"},
    ornithopter=lambda view, frame: 289 + 3 * view + frame,
    own_tiles=lambda source: source >> 31 == 1, more_tiles=tournament_uploads,
    recoil=lambda rom, sid: rom.sprite(sid) + 2 * 0x680, icon_look=tournament_icon_look)


def export_more(rom: razor.Rom, out: Path, art: razor.Art) -> None:
    """The sheets that the Razor mod takes from the 1993 game: walls, craters, turrets, explosions and rockets."""
    sheets = razor.Sheets(rom, out, art)
    everything = out / "all.png"
    razor.export_metatiles(rom, everything, 352)
    img = Image.open(everything).copy()
    everything.unlink()

    def strip(name: str, numbers, row: int, clear: bool) -> None:
        sheet = Image.new("P", (row * 32, -(-len(numbers) // row) * 32), 0)
        sheet.putpalette(sheets.palette)
        for i, number in enumerate(numbers):
            cell = img.crop((number % 16 * 32, number // 16 * 32, number % 16 * 32 + 32, number // 16 * 32 + 32))
            # An empty pixel is black on the ground (colour 12), and lets it show through in a crater.
            sheet.paste(cell.point(lambda v: 0 if v == 12 else v) if clear else cell, (i % row * 32, i // row * 32))
        sheet.save(out / f"{name}.png", optimize=True)

    strip("wall", range(33, 108), 25, False)
    strip("rock_damage", range(7, 13), 6, True)
    strip("sand_damage", range(1, 4), 3, True)
    strip("rocket_turret", (337, 337, *range(284, 292)), 10, False)
    strip("gun_turret", (337, 337, *range(276, 284)), 10, False)
    for name, first, count, cell in (("smoke", 180, 3, 32), ("explosion_small", 183, 5, 32), ("explosion_medium1", 203, 5, 40),
                                     ("explosion_medium2", 184, 5, 40), ("explosion_large1", 189, 5, 72),
                                     ("explosion_large2", 190, 5, 72), ("hit_gas", 208, 5, 32)):
        sheets.save(name, [[sheets.pixels(*sheets.load(first + k), house=False, plain_line=2) for k in range(count)]], cell)
    for name, sid in (("bullet_small_rocket", 273), ("bullet_medium_rocket", 263), ("bullet_large_rocket", 278)):
        views = [razor.SECTORS[(4 - a) % 16] for a in range(16)]
        sheets.save(name, [[sheets.pixels(*sheets.load(sid + v), fx, fy, house=False, plain_line=2) for v, fx, fy in views]], 20)


def cells(path: Path) -> list[dict]:
    """The pictures in a sheet, whatever the empty space around them."""
    name, img = path.stem, Image.open(path)
    walkers, flyers = ("infantry", "troopers", "soldier", "trooper", "saboteur"), ("carryall", "ornithopter")
    if name in ("tank_gun", "siegetank_gun", *flyers) or name.endswith("_base") or img.width == img.height * 8:
        across = 8
    elif name in walkers:
        across = 4
    else:                                        # buildings, terrain and effects: the sheet as it is
        return [{(x, y): img.getpixel((x, y)) for x in range(img.width) for y in range(img.height)}]
    size, palette = img.width // across, img.getpalette()
    return [{(x - size // 2, y - size // 2): palette[value * 3:value * 3 + 3] for x in range(size) for y in range(size)
             if (value := img.getpixel((column * size + x, row * size + y)))}
            for row in range(img.height // size) for column in range(across)]


def export(rom: razor.Rom, folder: str, art: razor.Art) -> None:
    base = ROOT / "imported_sprites/megadrive"
    out = base / folder
    for old in out.glob("*.png"):
        old.unlink()
    razor.export_sprites(rom, out, art)
    if folder == "tournament":                   # it has the 1993 game's landscape, without Razor's straight mountain edges
        (out / "terrain.png").unlink()
        (out / "icon_structure_ix.png").rename(out / "icon_structure_barracks_harkonnen.png")
    empty = Image.new("P", Image.open(out / "devastator_base.png").size, 0)
    empty.putpalette(razor.tiles_and_palette(rom)[1])
    empty.resize((empty.width, empty.height * 2)).save(out / "devastator_gun.png", optimize=True)   # it has no turret
    export_more(rom, out, art)
    same = []
    for path in sorted(out.glob("*.png")):
        if (base / path.name).is_file() and cells(path) == cells(base / path.name):
            same.append(path.stem)
            path.unlink()
    print(f"{folder}: {len(list(out.glob('*.png')))} sheets; the 1993 game's: {', '.join(same) or 'none'}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("full_version", type=Path)
    parser.add_argument("tournament", type=Path)
    args = parser.parse_args()
    export(razor.Rom(args.full_version, razor.FULL_VERSION), "fullversion", FULL_VERSION_ART)
    export(TournamentRom(args.tournament), "tournament", TOURNAMENT_ART)


if __name__ == "__main__":
    main()
