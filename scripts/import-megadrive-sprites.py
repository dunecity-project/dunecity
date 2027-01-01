#!/usr/bin/env python3
"""Extract real 1993 Sega Mega Drive ('Dune: The Battle for Arrakis') terrain,
building, unit, and FX sprite sheets from a 1 MiB Mega Drive ROM into
imported_sprites/megadrive/ as 8-bit indexed PNGs ready for GFXManager.

Palette layout in all exported indexed PNGs:
  0..63   Exact 4x16 Sega Mega Drive battlefield CRAM colors (index 0 = transparent on sprites)
  64..66  House-recolor 3-shade ramp (highlight, mid, shadow), remapped per house at load time.

Usage:
  python3 scripts/import-megadrive-sprites.py "/path/to/Dune - The Battle for Arrakis (USA).md"
"""

import argparse
import re
import struct
import sys
from pathlib import Path
from PIL import Image


def lcw_decompress(src: bytes, pos: int) -> bytes:
    out = bytearray()
    p = pos
    while True:
        c = src[p]
        p += 1
        if (c & 0x80) == 0:
            n = ((c >> 4) & 7) + 3
            rel = ((c & 0x0F) << 8) | src[p]
            p += 1
            s = len(out) - rel
            for i in range(n):
                out.append(out[s + i])
        elif (c & 0x40) == 0:
            n = c & 0x3F
            if n == 0:
                break
            out += src[p:p + n]
            p += n
        elif c == 0xFE:
            n = src[p] | (src[p + 1] << 8)
            v = src[p + 2]
            p += 3
            out += bytes([v]) * n
        elif c == 0xFF:
            n = src[p] | (src[p + 1] << 8)
            s = src[p + 2] | (src[p + 3] << 8)
            p += 4
            for i in range(n):
                out.append(out[s + i])
        else:
            n = (c & 0x3F) + 3
            s = src[p] | (src[p + 1] << 8)
            p += 2
            for i in range(n):
                out.append(out[s + i])
    return bytes(out)


def md_rgb(word: int) -> tuple[int, int, int]:
    return (
        ((word >> 1) & 7) * 255 // 7,
        ((word >> 5) & 7) * 255 // 7,
        ((word >> 9) & 7) * 255 // 7,
    )


def wall_frame_indices() -> list[int]:
    """DOS saves retain damaged-wall frames; the MD ROM only has intact connectivity pictures."""
    frames = list(range(13))
    for first, last, intact in ((13, 15, 2), (16, 18, 4), (19, 21, 3), (22, 24, 5),
                                (25, 27, 9), (28, 30, 7), (31, 37, 6), (38, 44, 11),
                                (45, 51, 10), (52, 58, 8), (59, 74, 12)):
        frames.extend([intact] * (last - first + 1))
    return frames


def house_lamp_data(rom: bytes, metatiles: int) -> bytes:
    """Resolve the VBlank lamp upload, not the single initial frame in the terrain tile bank."""
    upload = rom.find(b"\xD0\xC0\x30\x39" + struct.pack(">I", metatiles + 22 * 32 + 16))
    if upload >= 6 and rom[upload - 6:upload - 4] == b"\x20\x79":
        table = struct.unpack_from(">I", rom, upload - 4)[0]
        source = struct.unpack_from(">I", rom, table)[0]
    else:
        upload = rom.find(b"\xEF\x40\x41\xF9")       # original engine: ASL #7,D0; LEA frames,A0
        if upload < 0 or rom[upload + 8:upload + 12] != b"\xD0\xC0\x24\xBC":
            raise SystemExit("Could not locate the eight building-lamp upload frames")
        source = struct.unpack_from(">I", rom, upload + 4)[0]
    if source + 1024 > len(rom):
        raise SystemExit("Building-lamp upload is outside the ROM")
    return rom[source:source + 1024]


def export_house_lamp(raw: bytes, palette: list[int], path: Path) -> None:
    """The ROM uploads four 8x8 tiles every eight video frames, cycling eight phases (0x3982)."""
    lamp = Image.new("P", (8 * 16, 16), 0)
    lamp.putpalette(palette)
    for frame in range(8):
        for y in range(16):
            for x in range(16):
                tile = y // 8 * 2 + x // 8
                value = raw[frame * 128 + tile * 32 + y % 8 * 4 + x % 8 // 2]
                value = value >> (0 if x & 1 else 4) & 15
                if value:
                    lamp.putpixel((frame * 16 + x, y), 64 + value - 13 if value >= 13 else value)
    lamp.save(path, optimize=True)


def landing_lights(rom: bytes) -> dict[int, dict[int, int]]:
    """Metatile of a dark landing pad -> our sheet frame -> the same pad with its lamps lit.

    While a delivery is due, the ROM steps the Refinery's and the Starport's pads through this table (Razor: 0x8612 and
    0x84200): dark, every lamp, the centre, the sides and corners. Each step takes 40 video frames. Ours are the
    buildings' waiting frames 4..7, of which the last one stays dark.
    """
    pads = (266, 269, 259, 260, 262, 263)
    table = re.search(b"".join(re.escape(struct.pack(">H", pad)) + b"(.{6})" + re.escape(bytes(8)) for pad in pads), rom, re.S)
    if table is None:
        raise SystemExit("Could not locate the landing lights of the Refinery and the Starport")
    return {pad: dict(enumerate(struct.unpack(">3H", lit), 4)) for pad, lit in zip(pads, table.groups())}


def detect_rom_layout(rom: bytes) -> dict:
    """Locate the battlefield tables cleanly for both USA and Europe 1 MiB ROMs."""
    if len(rom) != 1 << 20:
        raise SystemExit(f"Expected 1 MiB Mega Drive ROM, got {len(rom)} bytes")

    # 1. Locate 8-record 922-tile terrain list
    terrain_list = None
    for off in range(0x80000, len(rom) - 60, 2):
        p = off
        total = 0
        recs = 0
        ok = True
        while recs <= 12:
            raw = struct.unpack_from(">H", rom, p)[0]
            if raw == 0:
                break
            tiles = raw & 0x7FFF
            src = struct.unpack_from(">I", rom, p + 2)[0]
            if tiles < 1 or tiles > 128 or (src & 0xFF000000) != 0 or src < 0x1000 or src >= len(rom):
                ok = False
                break
            total += tiles
            recs += 1
            p += 6
        if ok and recs == 8 and total == 922:
            terrain_list = off
            break
    if terrain_list is None:
        raise SystemExit("Could not locate 922-tile battlefield terrain list in ROM")

    # 2. Locate stage-4 pointer to terrain_list; stage+8 is battlefield 128-byte CRAM palette
    stage_ptr = rom.find(struct.pack(">I", terrain_list))
    if stage_ptr < 0:
        raise SystemExit("Could not locate stage-4 palette pointer in ROM")
    pal_off = struct.unpack_from(">I", rom, stage_ptr + 8)[0]

    # 3. Locate 36-entry common tile list
    common_off = None
    for off in range(0x9000, 0xC000, 2):
        ok = True
        for k in range(36):
            ctl, src = struct.unpack_from(">II", rom, off + k * 8)
            dest = (ctl >> 16) & 0xFFFF
            ln = (ctl & 0xFFFF) * 2
            saddr = src & 0xFFFFFF
            if dest % 32 != 0 or ln == 0 or ln % 32 != 0 or ln > 0x8000 or saddr >= len(rom) or saddr < 0x1000:
                ok = False
                break
        if ok and struct.unpack_from(">I", rom, off + 36 * 8)[0] == 0:
            common_off = off
            break
    if common_off is None:
        raise SystemExit("Could not locate 36-entry common tile list in ROM")

    # 4. Locate 27-group ICON.MAP pointer (self-pointing ptr == addr + 4 near 0x4AA24)
    icon_map = None
    for cand in range(0x4AA00, 0x4AA80, 2):
        if struct.unpack_from(">I", rom, cand)[0] == cand + 4:
            icon_map = cand + 4
            break
    if icon_map is None:
        raise SystemExit("Could not locate Mega Drive ICON.MAP in ROM")
    # Metatiles start immediately after ICON.MAP (EU: 0x4AA28 -> 0x4ADE8 = +0x3C0)
    metatiles = icon_map + 0x3C0

    # 5. Locate 357-sprite table near 0x60E84
    embedded = {109, 110, 116, 117, 118, 126, 127, 128}
    sprite_table = None
    for base in range(0x60D80, 0x61200, 2):
        ok = True
        valid = 0
        for sid in range(357):
            src, desc = struct.unpack_from(">II", rom, base + sid * 8)
            if src == 0:
                continue
            saddr = src & 0xFFFFFF
            daddr = desc & 0xFFFFFF
            if saddr >= len(rom) or daddr >= len(rom) or daddr < 0x1000:
                ok = False
                break
            if not (64 <= sid <= 106) and sid not in embedded:
                n = struct.unpack_from(">H", rom, daddr)[0] + 1
                if n > 16:
                    ok = False
                    break
            valid += 1
        if ok and valid > 250:
            sprite_table = base
            break
    if sprite_table is None:
        raise SystemExit("Could not locate 357-sprite table in ROM")

    # 6. Locate 4x64x26 tank frame tables near 0x2EC72
    tank_frames = None
    for off in range(0x2E800, 0x2F400, 2):
        if all(struct.unpack_from(">H", rom, off + b * 64 * 26 + k * 26)[0] == 1
               for b in range(4) for k in range(64)):
            tank_frames = off
            break
    if tank_frames is None:
        raise SystemExit("Could not locate tank frame table in ROM")

    return {
        "terrain_list": terrain_list,
        "palette": pal_off,
        "common": common_off,
        "icon_map": icon_map,
        "metatiles": metatiles,
        "sprite_table": sprite_table,
        "tank_frames": tank_frames,
    }


def stamp_refinery_harvester(refinery_path: Path, harvester_path: Path) -> None:
    """Stamp the Mega Drive south-facing Harvester onto Refinery unloading frames 8..9.

    Verified against Genesis Plus GX hardware frames: while unloading spice, the
    house-colored Harvester sits parked facing south centered at (80, 49) on the
    96x64 Refinery landing pad. Preserves palette indices 64..66 for house ramps.
    """
    if not refinery_path.is_file() or not harvester_path.is_file():
        return
    ref = Image.open(refinery_path).copy()
    harv = Image.open(harvester_path)
    cw, ch = harv.width // 8, harv.height
    south = harv.crop((6 * cw, 0, 7 * cw, ch))
    sp = south.load()
    rp = ref.load()
    dx = 80 - cw // 2
    dy = 49 - ch // 2
    for frame in (8, 9):
        fx0 = frame * 96
        if fx0 + 96 > ref.width:
            continue
        for y in range(ch):
            ry = dy + y
            if not (0 <= ry < ref.height):
                continue
            for x in range(cw):
                c = sp[x, y]
                rx = dx + x
                if c != 0 and 0 <= rx < 96:
                    rp[fx0 + rx, ry] = c
    ref.save(refinery_path, optimize=True)


def export_feedback_art(source: Path, out: Path) -> None:
    """Razor's replacement sheets; palette slots 64..66 are the three house shades."""
    out.mkdir(parents=True, exist_ok=True)
    house = {(0, 145, 255): 64, (0, 72, 219): 65, (0, 0, 72): 66}

    def indexed(image: Image.Image, colored: bool) -> Image.Image:
        image = image.convert("RGBA")
        colors = sorted({p[:3] for p in image.getdata()
                         if p[3] and p[:3] != (255, 0, 255)
                         and (not colored or p[:3] not in house)})
        slots = [i for i in range(1, 256) if i not in (64, 65, 66)]
        if len(colors) > len(slots):
            raise ValueError("Feedback art exceeds the indexed palette")
        mapping = dict(zip(colors, slots))
        if colored:
            mapping.update(house)
        palette = [0] * 768
        for color, slot in mapping.items():
            palette[slot * 3:slot * 3 + 3] = color
        result = Image.new("P", image.size, 0)
        result.putpalette(palette)
        result.putdata([0 if not p[3] or p[:3] == (255, 0, 255) else mapping[p[:3]]
                        for p in image.getdata()])
        result.info["transparency"] = 0
        return result

    for name, colored in (("explosion_small_unit", False), ("terrain_tracks", False),
                          ("explosion_medium_unit", True), ("explosion_heavy_unit", True)):
        indexed(Image.open(source / f"{name}.png"), colored).save(out / f"{name}.png", optimize=True)
    air = Image.new("RGBA", (192, 32), (255, 0, 255, 255))
    for i, name in enumerate(("Dead Thopter.png", "Carryall Dead.png")):
        sprite = Image.open(source / name).convert("RGBA")
        for frame in range(3):
            air.paste(sprite, ((i * 3 + frame) * 32, 0))
    indexed(air, True).save(out / "dead_air_unit.png", optimize=True)
    elite = Image.new("RGBA", (96, 32), (255, 0, 255, 255))
    for frame in range(3):
        elite.paste(Image.open(source / "Dead Orka.png"), (frame * 32, 0))
    indexed(elite, True).save(out / "dead_orka.png", optimize=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, help="Path to 1 MiB Dune - The Battle for Arrakis Mega Drive ROM")
    parser.add_argument("--out", type=Path, default=Path("imported_sprites/megadrive"),
                        help="Output directory (default: imported_sprites/megadrive)")
    args = parser.parse_args()

    rom = args.rom.read_bytes()
    lay = detect_rom_layout(rom)
    print("Detected ROM layout:", {k: hex(v) for k, v in lay.items()})

    out_dir: Path = args.out
    out_dir.mkdir(parents=True, exist_ok=True)

    # Decode 2048-tile VRAM (terrain + 36 common chunks)
    vram = [b"\x00" * 32] * 2048
    p = lay["terrain_list"]
    tid = 0
    while True:
        raw = struct.unpack_from(">H", rom, p)[0]
        p += 2
        if raw == 0:
            break
        src = struct.unpack_from(">I", rom, p)[0]
        p += 4
        tiles = raw & 0x7FFF
        decl = tiles * 32
        saddr = src & 0xFFFFFF
        dec = lcw_decompress(rom, saddr)[:decl] if (raw & 0x8000) else rom[saddr:saddr + decl]
        for t in range(tiles):
            vram[tid + t] = dec[t * 32:(t + 1) * 32]
        tid += tiles

    for i in range(36):
        ctl, src = struct.unpack_from(">II", rom, lay["common"] + i * 8)
        dest = (ctl >> 16) & 0xFFFF
        ln = (ctl & 0xFFFF) * 2
        saddr = src & 0xFFFFFF
        data = rom[saddr:saddr + ln] if (src >> 31 != 0) else lcw_decompress(rom, saddr)[:ln]
        start_tile = dest // 32
        for t in range(ln // 32):
            if start_tile + t < 2048:
                vram[start_tile + t] = data[t * 32:(t + 1) * 32]

    # Build 256-entry master palette:
    #   0..63  : exact 4x16 Mega Drive battlefield CRAM colors
    #   64..66 : house-recolor 3-shade slots (default Harkonnen MD red)
    pal_rgb: list[tuple[int, int, int]] = []
    for line in range(4):
        for w in struct.unpack_from(">16H", rom, lay["palette"] + line * 32):
            pal_rgb.append(md_rgb(w))
    pal_rgb.extend([(255, 182, 0), (182, 0, 0), (36, 0, 0)])  # 64, 65, 66
    while len(pal_rgb) < 256:
        pal_rgb.append((0, 0, 0))
    flat_palette = [c for rgb in pal_rgb for c in rgb]

    def new_indexed(w: int, h: int) -> Image.Image:
        img = Image.new("P", (w, h), 0)
        img.putpalette(flat_palette)
        return img

    def save_indexed(img: Image.Image, name: str) -> None:
        img.save(out_dir / name, optimize=True)

    # Load 27 ICON.MAP groups
    imap = lay["icon_map"]
    meta_base = lay["metatiles"]
    offs = [struct.unpack_from(">H", rom, imap + i * 2)[0] for i in range(27)] + [(meta_base - imap) // 2]
    groups = [
        [struct.unpack_from(">H", rom, imap + j * 2)[0] for j in range(offs[g], offs[g + 1])]
        for g in range(27)
    ]

    def blit_vdp_words(img: Image.Image, ws: list[int] | tuple[int, ...], dx: int, dy: int,
                       transparent0: bool = False, flip_x: bool = False) -> None:
        for idx16, w in enumerate(ws):
            tx, ty = (idx16 % 4) * 8, (idx16 // 4) * 8
            t_id = w & 0x7FF
            fx = bool(w & 0x800)
            fy = bool(w & 0x1000)
            pal_line = (w >> 13) & 3
            tile = vram[t_id]
            for y in range(8):
                sy = 7 - y if fy else y
                for x in range(8):
                    sx = 7 - x if fx else x
                    b = tile[sy * 4 + (sx >> 1)]
                    ci = (b >> 4) if (sx % 2 == 0) else (b & 15)
                    if transparent0 and ci == 0:
                        continue
                    # For opaque tiles, avoid writing index 0 (transparent key) by mapping black to pal0[12]=black
                    out_ci = (pal_line * 16 + ci) if ci != 0 else (0 if transparent0 else 12)
                    lx = 31 - (tx + x) if flip_x else (tx + x)
                    img.putpixel((dx + lx, dy + ty + y), out_ci)

    def meta_words(meta_id: int) -> tuple[int, ...]:
        return struct.unpack_from(">16H", rom, meta_base + meta_id * 32)

    def blit_metatile(img: Image.Image, meta_id: int, dx: int, dy: int,
                      transparent0: bool = False, flip_x: bool = False) -> None:
        blit_vdp_words(img, meta_words(meta_id), dx, dy, transparent0=transparent0, flip_x=flip_x)

    # 1. Terrain (11x8 of 32x32 = tiles 124..209)
    # In the 1993 Mega Drive ROM, dunes are 45-degree diagonal waves whose borders depend on
    # the 4 shared corners (Marching Squares dual grid: NW=1, NE=2, SE=4, SW=8 where a corner
    # is active iff all 3 neighbors at that corner are dunes). Because adjacent tiles always
    # agree on their two shared corners, every dune-to-dune join is continuous and every
    # dune-to-sand edge is 100% pure sand with zero square cutoffs.
    # Mountain slots 160..175 map the 4-way neighbor bitmask (U=1, R=2, D=4, L=8) strictly from
    # real 1993 Mega Drive 8x8 VDP tiles so plateaus, edges, corners and ridges connect cleanly.
    def quadrant_words(tl: int, tr: int, bl: int, br: int) -> list[int]:
        wtl, wtr, wbl, wbr = meta_words(tl), meta_words(tr), meta_words(bl), meta_words(br)
        return [
            wtl[0],  wtl[1],  wtr[2],  wtr[3],
            wtl[4],  wtl[5],  wtr[6],  wtr[7],
            wbl[8],  wbl[9],  wbr[10], wbr[11],
            wbl[12], wbl[13], wbr[14], wbr[15],
        ]

    dune_corner_words: list[tuple[int, ...] | list[int]] = [
        meta_words(102),                  # 0:  none (standalone Mega Drive ripple)
        meta_words( 87),                  # 1:  NW
        meta_words( 82),                  # 2:  NE
        meta_words( 89),                  # 3:  NW+NE (south edge tapering into sand)
        meta_words( 95),                  # 4:  SE
        quadrant_words(153, 127, 127, 147), # 5:  NW+SE diagonal saddle
        meta_words(145),                    # 6:  NE+SE (west edge of dune mass)
        meta_words(146),                    # 7:  NW+NE+SE (concave SW)
        meta_words( 93),                    # 8:  SW
        meta_words(151),                    # 9:  NW+SW (east edge of dune mass)
        quadrant_words(127, 88, 148, 127),  # 10: NE+SW diagonal saddle
        meta_words( 84),                  # 11: NW+NE+SW (concave SE)
        meta_words( 94),                  # 12: SE+SW (north edge of dune mass)
        meta_words(157),                  # 13: NW+SE+SW (concave NE)
        meta_words( 81),                  # 14: NE+SE+SW (concave NW)
        meta_words(159),                  # 15: NW+NE+SE+SW (full interior double dune wave)
    ]
    w143 = meta_words(143)
    w161 = meta_words(161)
    w163 = meta_words(163)
    w164 = meta_words(164)
    w171 = meta_words(171)
    # Compose straight mesa edges, 1-wide ridges and seamless pebbled plateau interior from the
    # 1993 ROM's own mountain 8x8 VRAM tiles (slots 78/79/104/105 are zeroed in the 1 MiB ROM).
    mtn_pebbled_interior = [
        w163[2], w163[3], w163[2], w163[3],
        w163[6], w163[7], w163[6], w163[7],
        w163[2], w163[3], w163[2], w163[3],
        w163[6], w163[7], w163[6], w163[7],
    ]
    mtn_west_edge = [
        w171[0], w171[1], w163[2], w163[3],
        w171[4], w171[5], w163[6], w163[7],
        w171[0], w171[1], w163[2], w163[3],
        w171[4], w171[5], w163[6], w163[7],
    ]
    mtn_east_edge = list(w164[0:8]) + list(w164[0:8])
    mtn_south_edge = [
        w163[2],  w163[3],  w163[2],  w163[3],
        w163[6],  w163[7],  w163[6],  w163[7],
        w171[10], w171[11], w171[10], w171[11],
        w171[14], w171[15], w171[14], w171[15],
    ]
    mtn_north_edge = [
        w161[2],  w161[3],  w161[2],  w161[3],
        w161[6],  w161[7],  w161[6],  w161[7],
        w161[10], w161[11], w161[10], w161[11],
        w161[14], w161[15], w161[14], w161[15],
    ]
    mtn_ud_ridge = [
        w171[0], w164[1], w164[2], w164[3],
        w171[4], w164[5], w164[6], w164[7],
        w171[0], w164[1], w164[2], w164[3],
        w171[4], w164[5], w164[6], w164[7],
    ]
    mtn_rl_ridge = [
        w143[0],  w143[1],  w143[2],  w143[3],
        w171[10], w171[11], w171[10], w171[11],
        w171[14], w171[15], w171[14], w171[15],
        w143[12], w143[13], w143[14], w143[15],
    ]
    mountain_bitmask_words: list[tuple[int, ...] | list[int]] = [
        meta_words(173),       # 0: Island (standalone Mega Drive peak)
        w164,                  # 1: U (south ridge tip)
        meta_words(162),       # 2: R (west ridge tip)
        w171,                  # 3: UR (SW pebbled mesa corner)
        w161,                  # 4: D (north rim cap)
        mtn_ud_ridge,          # 5: UD (N-S 1-wide vertical ridge)
        w161,                  # 6: RD (NW sunlit rim corner)
        mtn_west_edge,         # 7: URD (west sunlit rim + pebbled plateau)
        w164,                  # 8: L (east dark cliff end)
        w164,                  # 9: UL (SE mesa corner, mates with south cliff & east cliff)
        mtn_rl_ridge,          # 10: RL (E-W 1-wide horizontal ridge)
        mtn_south_edge,        # 11: URL (south pebbled plateau + dark cliff)
        meta_words(169),       # 12: DL (NE mesa corner, mates with north rim & east cliff)
        mtn_east_edge,         # 13: UDL (east straight vertical dark cliff)
        mtn_north_edge,        # 14: RDL (north sunlit rim)
        mtn_pebbled_interior,  # 15: URDL (seamless interior pebbled plateau)
    ]
    terrain = new_indexed(11 * 32, 8 * 32)
    for i, mid in enumerate(range(124, 210)):
        if 144 <= mid <= 159:
            blit_vdp_words(terrain, dune_corner_words[mid - 144], (i % 11) * 32, (i // 11) * 32, transparent0=False)
        elif 160 <= mid <= 175:
            blit_vdp_words(terrain, mountain_bitmask_words[mid - 160], (i % 11) * 32, (i // 11) * 32, transparent0=False)
        else:
            blit_metatile(terrain, mid, (i % 11) * 32, (i // 11) * 32, transparent0=False)
    save_indexed(terrain, "terrain.png")

    # 2. Walls (25x3 of 32x32 = tiles 33..107)
    walls = new_indexed(25 * 32, 3 * 32)
    for i, shape in enumerate(wall_frame_indices()):
        mid = groups[6][shape]
        blit_metatile(walls, mid, (i % 25) * 32, (i // 25) * 32, transparent0=False)
    save_indexed(walls, "wall.png")

    # 3. Blast craters (transparent0=True)
    # The ROM's dark craters (group 1) belong on rock; its light craters (group 2) on sand.
    # Groups 3..5 are unused / house-beacon markers rather than DOS sand-damage/dead/tracks.
    for fname, tids in [
        ("rock_damage.png", groups[1][:6]),
        ("sand_damage.png", groups[2][:3]),
    ]:
        strip = new_indexed(len(tids) * 32, 32)
        for i, mid in enumerate(tids):
            blit_metatile(strip, mid, i * 32, 0, transparent0=True)
        save_indexed(strip, fname)

    # 4. All 16 Buildings & Turrets
    # MD building sets have 3 frames: build1, build2, idle (each tw*th metatiles).
    # DuneCity buildings have N frames (4, 6, 8, or 10): 0=build1, 1=build2, 2..N-1=idle/working.
    # Mega Drive streamlined the DOS tech tree (merging Light Factory into Heavy Factory,
    # WOR into Barracks, IX into High-Tech, and making High-Tech 2x2), leaving metatiles
    # 219..222, 233..234, 235..238, and 239..242 zeroed in the ROM. Supply completed-frame
    # compositions built strictly from real Mega Drive building metatiles for those four.
    completed_overrides = {
        "light_factory.png":    [224, 225, 227, 228],           # MD vehicle factory yard with Quads/Trikes
        "hightech_factory.png": [229, 230, 266, 231, 232, 269], # MD 2x2 High-Tech hangar + MD landing pad
        "ix.png":               [297, 230, 231, 232],           # MD octagonal tech vault + blue lab + dome
        "wor.png":              [247, 248, 249, 250],           # MD troop compound (Barracks/WOR)
    }
    building_specs = [
        ("palace.png",            11, 3, 3,  4),
        ("light_factory.png",     12, 2, 2,  6),
        ("heavy_factory.png",     13, 3, 2,  8),
        ("hightech_factory.png",  14, 3, 2,  8),
        ("ix.png",                15, 2, 2,  4),
        ("wor.png",               16, 2, 2,  4),
        ("construction_yard.png", 17, 2, 2,  4),
        ("barracks.png",          18, 2, 2,  4),
        ("windtrap.png",          19, 2, 2,  4),
        ("starport.png",          20, 3, 3, 10),
        ("refinery.png",          21, 3, 2, 10),
        ("repair_yard.png",       22, 3, 2, 10),
        ("silo.png",              25, 2, 2,  4),
        ("radar.png",             26, 2, 2,  6),
    ]
    lights = landing_lights(rom)
    for fname, set_id, tw, th, dc_frames in building_specs:
        tids = groups[set_id]
        per_frame = tw * th
        md_frames = len(tids) // per_frame
        sheet = new_indexed(dc_frames * tw * 32, th * 32)
        for f in range(dc_frames):
            # MD frame 0 = construction site, frame 1 = destroyed rubble, frame 2 = completed building.
            if f < 2:
                chunk = tids[0:per_frame]
            elif fname in completed_overrides:
                chunk = completed_overrides[fname]
            else:
                src_f = md_frames - 1
                chunk = tids[src_f * per_frame:(src_f + 1) * per_frame]
                if fname in ("starport.png", "refinery.png"):
                    chunk = [lights.get(mid, {}).get(f, mid) for mid in chunk]
            fx0 = f * tw * 32
            for idx_cell, mid in enumerate(chunk):
                cx = (idx_cell % tw) * 32
                cy = (idx_cell // tw) * 32
                blit_metatile(sheet, mid, fx0 + cx, cy, transparent0=False)
            if f >= 2:
                # Subtle radar dish pulse across Radar's 4 active frames (2..5)
                if fname == "radar.png":
                    pulse_colors = [23, 25, 64, 24]
                    pc = pulse_colors[(f - 2) % 4]
                    for py in range(18, 22):
                        for px in range(fx0 + 18, fx0 + 22):
                            sheet.putpixel((px, py), pc)
        save_indexed(sheet, fname)

    # Turrets (1x1, 10 frames: 0=build1, 1=build2, 2..9 = 8 directions). Both the game (TurretBase: frame
    # (10 - angle) % 8 + 2) and the metatiles run N, NE, E, SE, S, SW, W, NW.
    for fname, set_id in [("gun_turret.png", 23), ("rocket_turret.png", 24)]:
        tids = groups[set_id]
        sheet = new_indexed(10 * 32, 32)
        blit_metatile(sheet, tids[0], 0, 0, transparent0=False)
        blit_metatile(sheet, tids[0], 32, 0, transparent0=False)
        for direction in range(8):
            blit_metatile(sheet, tids[2 + direction], (2 + direction) * 32, 0, transparent0=False)
        save_indexed(sheet, fname)

    # 5. Sprite piece renderer (357 sprites + 4x64 tank frames)
    sprite_base = lay["sprite_table"]
    embedded = {109, 110, 116, 117, 118, 126, 127, 128}

    def render_sprite_pieces(
        img: Image.Image,
        pieces: list[tuple[int, int, int, int, int, int]],
        dyn_tiles: dict[int, bytes],
        cx: int,
        cy: int,
        cell_rect: tuple[int, int, int, int],
        flip_x_outer: bool = False,
        flip_y_outer: bool = False,
        house_colored: bool = True,
        default_pal_line: int = 0,
    ) -> None:
        x0, y0, x1, y1 = cell_rect
        # Draw pieces in reverse order? In Mega Drive VDP, piece 0 has highest priority (drawn ON TOP of piece 1)!
        for cw, ch, py, size_w, tile_w, px in reversed(pieces):
            cols_p = ((size_w >> 10) & 3) + 1
            rows_p = ((size_w >> 8) & 3) + 1
            fx_p = bool(tile_w & 0x800) ^ flip_x_outer
            fy_p = bool(tile_w & 0x1000) ^ flip_y_outer
            base_tid = tile_w & 0x7FF
            pw, ph = cols_p * 8, rows_p * 8
            pal_line = (tile_w >> 13) & 3
            if pal_line == 0:
                pal_line = default_pal_line
            # Mirror piece offset around sprite origin when flipped
            ox = (-px - pw) if flip_x_outer else px
            oy = (-py - ph) if flip_y_outer else py
            for y in range(ph):
                for x in range(pw):
                    sx = (pw - 1 - x) if fx_p else x
                    sy = (ph - 1 - y) if fy_p else y
                    tid_cur = base_tid + (sx // 8) * rows_p + (sy // 8)
                    tbytes = dyn_tiles.get(tid_cur, vram[tid_cur])
                    b = tbytes[(sy % 8) * 4 + ((sx % 8) >> 1)]
                    ci = (b >> 4) if ((sx % 8) % 2 == 0) else (b & 15)
                    if ci == 0:
                        continue
                    dx, dy = cx + ox + x, cy + oy + y
                    if x0 <= dx < x1 and y0 <= dy < y1:
                        if house_colored and ci >= 13:
                            out_ci = 64 + (ci - 13)
                        else:
                            out_ci = pal_line * 16 + ci
                        img.putpixel((dx, dy), out_ci)

    def load_slot(sid: int) -> tuple[list[tuple[int, int, int, int, int, int]], dict[int, bytes]]:
        src, desc = struct.unpack_from(">II", rom, sprite_base + sid * 8)
        if src == 0:
            return [], {}
        saddr = src & 0xFFFFFF
        daddr = desc & 0xFFFFFF
        n = 1 if sid in embedded else (struct.unpack_from(">H", rom, daddr)[0] + 1)
        dyn_tiles: dict[int, bytes] = {}
        if (src >> 31) != 0:
            sz = rom[daddr + 8]
            cnt = ((sz >> 2) + 1) * ((sz & 3) + 1) if sz < 16 else 0
            first = struct.unpack_from(">H", rom, daddr + 10)[0] & 0x7FF
            for t in range(cnt):
                dyn_tiles[first + t] = rom[saddr + t * 32:saddr + (t + 1) * 32]
        pieces = []
        for pi in range(n):
            pieces.append(struct.unpack_from(">hhhHHh", rom, daddr + 2 + pi * 12))
        return pieces, dyn_tiles

    # Octant direction table: md_octant (0=N..7=NW) -> (variant_offset, flip_x, flip_y)
    # From directions.bin: 0:(0,0), 1:(1,0), 2:(2,0), 3:(1,fy), 4:(0,fy), 5:(1,fx|fy), 6:(2,fx), 7:(1,fx)
    octant_map = [
        (0, False, False),  # 0: N
        (1, False, False),  # 1: NE
        (2, False, False),  # 2: E
        (1, False, True),   # 3: SE
        (0, False, True),   # 4: S
        (1, True,  True),   # 5: SW
        (2, True,  False),  # 6: W
        (1, True,  False),  # 7: NW
    ]

    # Sector 16-dir table (for Trike, Quad, Rockets): md_sector 0=N .. 15=NNW -> (variant 0..4, fx, fy)
    sector_map = [
        (0, False, False),  # 0: N
        (1, False, False),  # 1: NNE
        (2, False, False),  # 2: NE
        (3, False, False),  # 3: ENE
        (4, False, False),  # 4: E
        (3, False, True),   # 5: ESE
        (2, False, True),   # 6: SE
        (1, False, True),   # 7: SSE
        (0, False, True),   # 8: S
        (1, True,  True),   # 9: SSW
        (2, True,  True),   # 10: SW
        (3, True,  True),   # 11: WSW
        (4, True,  False),  # 12: W
        (3, True,  False),  # 13: WNW
        (2, True,  False),  # 14: NW
        (1, True,  False),  # 15: NNW
    ]

    def export_8dir_unit(fname: str, base_sid: int, cell: int, use_sector: bool = False,
                         house_colored: bool = True, default_pal: int = 0) -> None:
        sheet = new_indexed(8 * cell, cell)
        for dc_ang in range(8):
            if use_sector:
                md_sec = ((4 - dc_ang * 2) % 16)
                voff, fx, fy = sector_map[md_sec]
            else:
                md_oct = (2 - dc_ang) % 8
                voff, fx, fy = octant_map[md_oct]
            pieces, dyn = load_slot(base_sid + voff)
            cx, cy = dc_ang * cell + cell // 2, cell // 2
            render_sprite_pieces(sheet, pieces, dyn, cx, cy,
                                 (dc_ang * cell, 0, (dc_ang + 1) * cell, cell),
                                 fx, fy, house_colored, default_pal)
        save_indexed(sheet, fname)

    # Ground vehicles (native MD 32x32 or 48x48 cells at zoom=1!)
    # Check Tank & SiegeTank chassis + turret separately from tank_frames table!
    # In tank_frames: block 0 (0..63) = Tank normal (primary*8 + secondary), block 1 (64..127) = SiegeTank normal!
    # Piece 1 = chassis, Piece 0 = turret!
    def export_tank_parts(base_fname: str, gun_fname: str, block_idx: int, cell: int = 32) -> None:
        base_img = new_indexed(8 * cell, cell)
        gun_img = new_indexed(8 * cell, cell)
        tbase = lay["tank_frames"] + block_idx * 64 * 26
        for dc_ang in range(8):
            md_oct = (2 - dc_ang) % 8
            # Entry (primary=md_oct, secondary=md_oct) gives exact chassis and turret for that octant!
            off = tbase + (md_oct * 8 + md_oct) * 26
            turret_piece = struct.unpack_from(">hhhHHh", rom, off + 2)
            chassis_piece = struct.unpack_from(">hhhHHh", rom, off + 14)
            cx, cy = dc_ang * cell + cell // 2, cell // 2
            rect = (dc_ang * cell, 0, (dc_ang + 1) * cell, cell)
            render_sprite_pieces(base_img, [chassis_piece], {}, cx, cy, rect, False, False, True, 0)
            render_sprite_pieces(gun_img, [turret_piece], {}, cx, cy, rect, False, False, True, 0)
        save_indexed(base_img, base_fname)
        save_indexed(gun_img, gun_fname)

    export_tank_parts("tank_base.png", "tank_gun.png", 0, 32)
    export_tank_parts("siegetank_base.png", "siegetank_gun.png", 1, 32)

    # Devastator (complete vehicle in base, transparent empty gun!)
    export_8dir_unit("devastator_base.png", 131, 40)
    save_indexed(new_indexed(8 * 40, 40), "devastator_gun.png")

    # Sonic Tank & Launcher (complete vehicle drawn in gun layer so it cleanly covers Tank_Base!)
    export_8dir_unit("sonictank_gun.png", 141, 36)
    export_8dir_unit("launcher_gun.png", 146, 36)

    # Quad, Trike, Harvester, MCV
    export_8dir_unit("quad.png", 238, 32, use_sector=True)
    export_8dir_unit("trike.png", 243, 32, use_sector=True)
    export_8dir_unit("harvester.png", 248, 44, use_sector=False)
    stamp_refinery_harvester(out_dir / "refinery.png", out_dir / "harvester.png")
    export_8dir_unit("mcv.png", 253, 44, use_sector=False)

    # Carryall (8x2 of 48x48: row 0 empty = 283, row 1 carrying = 286)
    carry = new_indexed(8 * 48, 2 * 48)
    for row_i, base_sid in enumerate([283, 286]):
        for dc_ang in range(8):
            md_oct = (2 - dc_ang) % 8
            voff, fx, fy = octant_map[md_oct]
            pieces, dyn = load_slot(base_sid + voff)
            cx, cy = dc_ang * 48 + 24, row_i * 48 + 24
            render_sprite_pieces(carry, pieces, dyn, cx, cy,
                                 (dc_ang * 48, row_i * 48, (dc_ang + 1) * 48, (row_i + 1) * 48),
                                 fx, fy, True, 0)
    save_indexed(carry, "carryall.png")

    # Frigate (8x1 of 48x48: base 298)
    export_8dir_unit("frigate.png", 298, 48, use_sector=False)

    # Ornithopter (8x3 of 32x32: base 289..297; 3 directions x 3 wing frames)
    orni = new_indexed(8 * 32, 3 * 32)
    for frame in range(3):
        for dc_ang in range(8):
            md_oct = (2 - dc_ang) % 8
            voff, fx, fy = octant_map[md_oct]
            # MD ornithopter slots: 289..291 (dir 0..2 frame 0), 292..294 (frame 1), 295..297 (frame 2)
            sid = 289 + voff * 3 + frame
            pieces, dyn = load_slot(sid)
            cx, cy = dc_ang * 32 + 16, frame * 32 + 16
            render_sprite_pieces(orni, pieces, dyn, cx, cy,
                                 (dc_ang * 32, frame * 32, (dc_ang + 1) * 32, (frame + 1) * 32),
                                 fx, fy, True, 0)
    save_indexed(orni, "ornithopter.png")

    # Infantry & Troopers (4 cols = [E, N, W, S]; single = 3 rows, multi-squad = 4 rows)
    # MD single infantry (Soldier 311, Trooper 320, Saboteur 301): 3 dirs (N=0, E=1, S=2; W=E+fx) x 3 frames
    def export_infantry(fname: str, base_sid: int, cell: int, num_rows: int = 3) -> None:
        sheet = new_indexed(4 * cell, num_rows * cell)
        # DuneCity cols: 0=E, 1=N, 2=W, 3=S
        dir_map = [
            (1, False),  # E
            (0, False),  # N
            (1, True),   # W (E flipped horizontally)
            (2, False),  # S
        ]
        walk_seq = [0, 1, 2, 1]
        for col, (vdir, fx) in enumerate(dir_map):
            for row in range(num_rows):
                f = walk_seq[row % len(walk_seq)]
                sid = base_sid + vdir * 3 + f
                pieces, dyn = load_slot(sid)
                cx, cy = col * cell + cell // 2, row * cell + cell // 2
                render_sprite_pieces(sheet, pieces, dyn, cx, cy,
                                     (col * cell, row * cell, (col + 1) * cell, (row + 1) * cell),
                                     fx, False, True, 0)
        save_indexed(sheet, fname)

    export_infantry("soldier.png",  311, 20, 3)
    export_infantry("trooper.png",  320, 20, 3)
    export_infantry("saboteur.png", 301, 20, 3)
    export_infantry("infantry.png", 329, 28, 4)
    export_infantry("troopers.png", 341, 28, 4)

    # Nine attack frames, then sprite 213: the idle worm's sand disturbance.
    worm_sids = [222, 221, 218, 219, 220, 219, 218, 221, 222, 213]
    worm = new_indexed(48, len(worm_sids) * 48)
    for row, sid in enumerate(worm_sids):
        pieces, dyn = load_slot(sid)
        render_sprite_pieces(worm, pieces, dyn, 24, row * 48 + 24,
                             (0, row * 48, 48, (row + 1) * 48), False, False, False, 0)
    save_indexed(worm, "sandworm.png")
    export_house_lamp(house_lamp_data(rom, meta_base), flat_palette, out_dir / "house_lamp.png")

    # Respect each sprite's palette words; smoke and dust use line 0, fire uses line 2.
    def export_fx_strip(fname: str, sids: list[int], cell: int, pal_line: int = 0) -> None:
        sheet = new_indexed(len(sids) * cell, cell)
        for i, sid in enumerate(sids):
            pieces, dyn = load_slot(sid)
            render_sprite_pieces(sheet, pieces, dyn, i * cell + cell // 2, cell // 2,
                                 (i * cell, 0, (i + 1) * cell, cell), False, False, False, pal_line)
        save_indexed(sheet, fname)

    export_fx_strip("smoke.png",               [180, 181, 182],           32)
    export_fx_strip("explosion_small.png",     [183, 184, 185, 186, 187], 32, 2)
    export_fx_strip("explosion_medium1.png",   [203, 204, 205, 206, 207], 40, 2)
    export_fx_strip("explosion_medium2.png",   [184, 185, 186, 187, 188], 40, 2)
    export_fx_strip("explosion_large1.png",    [189, 190, 191, 192, 193], 72, 2)
    export_fx_strip("explosion_large2.png",    [190, 191, 192, 193, 194], 72, 2)
    export_fx_strip("explosion_spicebloom.png",[223, 224, 225],           48)
    export_fx_strip("hit_gas.png",             [208, 209, 210, 211, 212], 32, 2)

    # Cannon shells and machine-gun rounds share sprite 176 in the ROM.
    if 0 < (struct.unpack_from(">I", rom, sprite_base + 176 * 8 + 4)[0] & 0xFFFFFF) < len(rom):
        export_fx_strip("bullet_shell.png", [176], 8)
    for fname, sid in (("hit_shell_small.png", 153), ("hit_shell_medium.png", 154), ("hit_shell_large.png", 155)):
        export_fx_strip(fname, [sid], 24, 2)
    corpses = new_indexed(6 * 32, 32)
    for col, sid in enumerate((355, 355, 355, 355, 356, 356)):
        pieces, dyn = load_slot(sid)
        render_sprite_pieces(corpses, pieces, dyn, col * 32 + 16, 16,
                             (col * 32, 0, (col + 1) * 32, 32), False, False, True, 0)
    save_indexed(corpses, "dead_infantry.png")
    # Every slot uses a self-contained ROM rubble tile (no craters sliced across 1x1/3x2/2x2 seams).
    rubble = new_indexed(14 * 32, 32)
    for col, mid in enumerate((357, 357, 354, 354, 340, 340, 342, 343, 344, 340, 356, 354, 340, 356)):
        blit_metatile(rubble, mid, col * 32, 0, transparent0=True)
    save_indexed(rubble, "destroyed_structure.png")

    # Rockets (16x1 of 20x20)
    for fname, base_sid in [
        ("bullet_small_rocket.png",  273),
        ("bullet_medium_rocket.png", 263),
        ("bullet_large_rocket.png",  278),
    ]:
        cell = 20
        sheet = new_indexed(16 * cell, cell)
        for dc_sec in range(16):
            # DuneCity ROCKET_ROW: 0=E, 4=N, 8=W, 12=S -> md_sec = (4 - dc_sec) % 16
            md_sec = (4 - dc_sec) % 16
            voff, fx, fy = sector_map[md_sec]
            pieces, dyn = load_slot(base_sid + voff)
            render_sprite_pieces(sheet, pieces, dyn, dc_sec * cell + cell // 2, cell // 2,
                                 (dc_sec * cell, 0, (dc_sec + 1) * cell, cell),
                                 fx, fy, False, 2)
        save_indexed(sheet, fname)

    pngs = sorted(out_dir.glob("*.png"))
    total_kb = sum(p.stat().st_size for p in pngs) / 1024.0
    print(f"Exported {len(pngs)} Mega Drive PNG sheets ({total_kb:.1f} KiB total) to {out_dir}")


if __name__ == "__main__":
    main()
