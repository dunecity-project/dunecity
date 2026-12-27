#!/usr/bin/env python3
"""Extract SNES SimCity (1991, USA) city sprites and refine them to match
DuneCity's 1993 Sega Mega Drive graphics style (native zoom-1 = 32 px/tile).

Reads an unmodified SimCity (USA).sfc LoROM (512 KiB, SHA1 9140ae08...) and
writes all 13 DuneCity city/civic/aircraft sheets into --out:

    city_residential.png   15 x 8  cells of 64x64   (2x2 footprint)
    city_commercial.png     6 x 4  cells of 64x64   (2x2 footprint)
    city_industrial.png     5 x 18 cells of 64x64   (2x2 footprint, animated smoke)
    city_roads.png         16 x 9  cells of 32x32   (1x1 footprint, soft curbs + traffic)
    city_stadium.png        9 x 1  cells of 96x96   (3x3 footprint, animated crowd)
    city_airport.png        9 x 1  cells of 128x128 (4x4 footprint, animated radar)
    city_nuclear.png        9 x 1  cells of 96x96   (3x3 footprint, reactor pulse)
    city_park.png           8 x 1  cells of 32x32   (1x1 footprint, woods + fountain)
    city_police.png         4 x 1  cells of 64x64   (2x2 footprint)
    city_hospital.png       1 x 1  cell  of 64x64   (2x2 footprint)
    city_church.png         1 x 1  cell  of 64x64   (SNES School replacing Church)
    city_airplane.png       8 x 5  cells of 96x96   (SNES jetliner, 16 headings + takeoff)
    city_helicopter.png     8 x 1  cells of 64x64   (Mega Drive refined Micropolis copter)

Style alignment with Sega Mega Drive Dune II:
  - Earth/dirt pads tuned to Mega Drive ochre sand (182, 145, 72) with 1px grain
  - Neon grass toned to desert oasis green (72, 145, 36 / 36, 109, 36)
  - Road curbs softened to solid asphalt-grey with sleek 2px lane dashes
  - Edge-directed Scale2x/Scale3x pixel-art upscaling (zero blur) + 1px top-left
    catchlights, 1px bottom-right dark bevel/shadow definition, and crisp 1px
    outer lot grounding so city blocks match Mega Drive Dune II's 32 px/tile craft.

These sheets are the layout reference, not the shipped art. The ROM draws a 2x2 zone in
24x24 px, so enlarging it leaves flat, blocky buildings beside Dune's real 64x64 ones.
The sheets in imported_sprites/megadrive/ are redraws at true 32 px/tile over these same
cells (same footprint, silhouette and colours); the roads come from
scripts/draw-megadrive-city-roads.py. --out is therefore required and must be elsewhere.

Usage:
    python3 scripts/import-snes-simcity.py /path/to/SimCity.sfc --out /tmp/snes-city
"""

from __future__ import annotations

import argparse
import math
import struct
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SHIPPED = ROOT / "imported_sprites/megadrive"
DEFAULT_HELI = ROOT / "imported_sprites/micropolis/aircraft/city_helicopter.png"

# Exact SNES SimCity (USA) LoROM addresses (verified against SHA1 9140ae08d62a562ccb98576ba89f381f9f4f1439)
ADDR_L1_GFX = 0x07E584   # LC_LZ5 compressed 1024 x 4bpp 8x8 tiles
ADDR_L2_GFX = 0x05B000   # Uncompressed 4 frames x 160 x 4bpp animated tiles (VRAM 864..1023)
ADDR_L2_END = 0x068000
ADDR_L1_TBL = 0x02CF2D   # 958 x 16-bit BG1 (foreground/overlay) tilemap words
ADDR_L2_TBL = 0x02D6A9   # 958 x 16-bit BG2 (main map) tilemap words
ADDR_PAL_SUMMER = 0x058200
ADDR_PAL_OBJ = 0x058B00
ADDR_AIR_GFX = 0x069200  # Uncompressed 96 x 4bpp OBJ jetliner tiles
ADDR_AIR_END = 0x069E00

# DuneCity 4-bit road connection mask (bit0=N, bit1=E, bit2=S, bit3=W) -> SNES road tile ID
# Static = base, Light traffic = base + 16, Heavy traffic = base + 32
SNES_ROAD_MASKS = [
    50, 51, 50, 52,  # 0000, 0001(N), 0010(E), 0011(NE)
    51, 51, 53, 57,  # 0100(S), 0101(NS), 0110(ES), 0111(NES)
    50, 55, 50, 56,  # 1000(W), 1001(NW), 1010(EW), 1011(NEW)
    54, 59, 58, 60,  # 1100(SW), 1101(NSW), 1110(ESW), 1111(NESW)
]
TRAFFIC_PHASES = [0, 3, 2, 1]


def lorom(addr: int) -> int:
    return (((addr >> 16) & 0x7F) << 15) | (addr & 0x7FFF)


def lc_lz5_decompress(rom: bytes, offset: int) -> bytes:
    d = bytearray()
    while True:
        c = rom[offset]
        offset += 1
        if c == 0xFF:
            break
        m = c & 0xE0
        length = c & 0x1F
        if m == 0xE0:
            m = (c << 3) & 0xE0
            length = rom[offset] | ((c & 0x03) << 8)
            offset += 1
        length += 1
        if m == 0x00:
            d.extend(rom[offset:offset + length])
            offset += length
        elif m == 0x20:
            r = rom[offset]
            offset += 1
            d.extend([r] * length)
        elif m == 0x40:
            r0, r1 = rom[offset], rom[offset + 1]
            offset += 2
            for i in range(length):
                d.append(r1 if (i & 1) else r0)
        elif m == 0x60:
            r = rom[offset]
            offset += 1
            for i in range(length):
                d.append((r + i) & 0xFF)
        else:
            if m & 0x40:
                ref = len(d) - rom[offset]
                offset += 1
            else:
                ref = rom[offset] | (rom[offset + 1] << 8)
                offset += 2
            inv = 0xFF if (m & 0x20) else 0x00
            for _ in range(length):
                d.append(d[ref] ^ inv)
                ref += 1
    return bytes(d)


def snes_bgr15(word: int) -> tuple[int, int, int]:
    return (
        (word & 0x1F) * 255 // 31,
        ((word >> 5) & 0x1F) * 255 // 31,
        ((word >> 10) & 0x1F) * 255 // 31,
    )


def decode_4bpp(buf: bytes, idx: int) -> list[int]:
    off = idx * 32
    out = [0] * 64
    for y in range(8):
        b0 = buf[off + y * 2]
        b1 = buf[off + y * 2 + 1]
        b2 = buf[off + 16 + y * 2]
        b3 = buf[off + 16 + y * 2 + 1]
        for x in range(8):
            bit = 7 - x
            out[y * 8 + x] = (
                ((b0 >> bit) & 1)
                | (((b1 >> bit) & 1) << 1)
                | (((b2 >> bit) & 1) << 2)
                | (((b3 >> bit) & 1) << 3)
            )
    return out


def lum(rgb: tuple[int, int, int]) -> float:
    return 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2]


def shade(rgb: tuple[int, int, int], delta: int) -> tuple[int, int, int]:
    return (
        max(0, min(255, rgb[0] + delta)),
        max(0, min(255, rgb[1] + delta)),
        max(0, min(255, rgb[2] + delta)),
    )


def hash1(x: int, y: int) -> int:
    v = ((x * 73856093) ^ (y * 19349663)) & 0xFFFF
    return (v ^ (v >> 7)) & 31


def scale2x_img(im: Image.Image) -> Image.Image:
    w, h = im.size
    src = list(im.getdata())
    ow = 2 * w
    out = [None] * (4 * w * h)
    for y in range(h):
        for x in range(w):
            p = src[y * w + x]
            a = src[(y - 1) * w + x] if y > 0 else p
            b = src[y * w + x + 1] if x < w - 1 else p
            c = src[y * w + x - 1] if x > 0 else p
            d = src[(y + 1) * w + x] if y < h - 1 else p
            out[(2 * y) * ow + 2 * x] = a if (c == a and c != d and a != b) else p
            out[(2 * y) * ow + 2 * x + 1] = b if (a == b and a != c and b != d) else p
            out[(2 * y + 1) * ow + 2 * x] = c if (d == c and d != b and c != a) else p
            out[(2 * y + 1) * ow + 2 * x + 1] = d if (b == d and b != a and d != c) else p
    res = Image.new("RGBA", (2 * w, 2 * h))
    res.putdata(out)
    return res


def scale3x_img(im: Image.Image) -> Image.Image:
    w, h = im.size
    src = list(im.getdata())
    ow, oh = 3 * w, 3 * h
    out = [None] * (ow * oh)

    def g(x: int, y: int):
        x = max(0, min(w - 1, x))
        y = max(0, min(h - 1, y))
        return src[y * w + x]

    for y in range(h):
        for x in range(w):
            A, B, C = g(x - 1, y - 1), g(x, y - 1), g(x + 1, y - 1)
            D, E, F = g(x - 1, y), g(x, y), g(x + 1, y)
            G, H, I = g(x - 1, y + 1), g(x, y + 1), g(x + 1, y + 1)
            if B != H and D != F:
                e0 = D if D == B else E
                e1 = B if (D == B and E != C) or (B == F and E != A) else E
                e2 = F if B == F else E
                e3 = D if (D == B and E != G) or (D == H and E != A) else E
                e4 = E
                e5 = F if (B == F and E != I) or (H == F and E != C) else E
                e6 = D if D == H else E
                e7 = H if (D == H and E != I) or (H == F and E != G) else E
                e8 = F if H == F else E
            else:
                e0 = e1 = e2 = e3 = e4 = e5 = e6 = e7 = e8 = E
            for dy, row in enumerate([(e0, e1, e2), (e3, e4, e5), (e6, e7, e8)]):
                for dx, val in enumerate(row):
                    out[(3 * y + dy) * ow + (3 * x + dx)] = val
    res = Image.new("RGBA", (ow, oh))
    res.putdata(out)
    return res


def md_define_pass(im: Image.Image, *, is_building: bool = True,
                   add_curb_frame: bool = True, is_woods: bool = False) -> Image.Image:
    """Mega Drive Dune II 1px definition pass at native 32 px/tile zoom-1."""
    w, h = im.size
    src = list(im.getdata())
    out = list(src)

    def px(x: int, y: int):
        if x < 0 or y < 0 or x >= w or y >= h:
            return None
        return src[y * w + x]

    for y in range(h):
        for x in range(w):
            r, g, b, a = src[y * w + x]
            if a < 128:
                continue
            rgb = (r, g, b)
            L = lum(rgb)

            is_flat_patch = (
                0 < x < w - 1 and 0 < y < h - 1
                and src[y * w + x - 1][:3] == rgb
                and src[y * w + x + 1][:3] == rgb
                and src[(y - 1) * w + x][:3] == rgb
                and src[(y + 1) * w + x][:3] == rgb
            )

            # 1. Material-aware 1px Mega Drive micro-texture
            if rgb == (182, 145, 72):
                hv = hash1(x, y)
                if hv in (0, 7):
                    rgb = (145, 109, 36)
                elif hv in (3, 19):
                    rgb = (206, 170, 96)
                elif ((x + y) & 1) == 0 and hv < 10:
                    rgb = (168, 132, 60)
            elif rgb in ((72, 145, 36), (36, 109, 36), (24, 64, 16)):
                hv = hash1(x, y)
                if is_woods:
                    if hv in (0, 5, 11, 17, 23):
                        rgb = shade(rgb, -28)
                    elif hv in (2, 8, 14, 21):
                        rgb = shade(rgb, +28)
                    elif ((x ^ y) & 3) == 0:
                        rgb = shade(rgb, +14)
                else:
                    if hv in (1, 9, 17):
                        rgb = shade(rgb, -24)
                    elif hv in (4, 14):
                        rgb = shade(rgb, +22)
            elif is_flat_patch and is_building:
                if L > 165 and (x % 4 == 0 and y % 4 == 0):
                    rgb = shade(rgb, -14)
                elif 55 <= L <= 145 and hash1(x, y) in (2, 15):
                    rgb = shade(rgb, -10)
                elif 55 <= L <= 145 and hash1(x, y) == 25:
                    rgb = shade(rgb, +10)

            # 2. Crisp 1px top-left catchlight & bottom-right dark bevel/shadow
            p_l, p_u = px(x - 1, y), px(x, y - 1)
            p_r, p_d = px(x + 1, y), px(x, y + 1)
            l_l = lum(p_l[:3]) if p_l else L
            l_u = lum(p_u[:3]) if p_u else L
            l_r = lum(p_r[:3]) if p_r else L
            l_d = lum(p_d[:3]) if p_d else L

            if is_building or is_woods:
                if (L - min(l_l, l_u) >= 34) and (abs(L - l_r) < 18 or abs(L - l_d) < 18):
                    rgb = shade(rgb, +24)
                elif (L - min(l_r, l_d) >= 42) and (abs(L - l_l) < 18 or abs(L - l_u) < 18):
                    rgb = shade(rgb, -34)
                elif is_building and (max(l_l, l_u) - L >= 48) and 55 < L < 175:
                    rgb = shade(rgb, -38)

            out[y * w + x] = (*rgb, a)

    # 3. Crisp 1px Dune II perimeter bevel grounding on building lots
    if add_curb_frame:
        for x in range(w):
            r, g, b, a = out[x]
            out[x] = (*shade((r, g, b), +14), a)
            r, g, b, a = out[(h - 1) * w + x]
            out[(h - 1) * w + x] = (*shade((r, g, b), -42), a)
        for y in range(h):
            r, g, b, a = out[y * w]
            out[y * w] = (*shade((r, g, b), +14), a)
            r, g, b, a = out[y * w + w - 1]
            out[y * w + w - 1] = (*shade((r, g, b), -42), a)

    res = Image.new("RGBA", (w, h))
    res.putdata(out)
    return res


def upscale_defined(raw: Image.Image, target_px: int, *,
                    is_building: bool = True, add_curb_frame: bool = True,
                    is_woods: bool = False) -> Image.Image:
    w = raw.width
    if w * 3 == target_px:
        up = scale3x_img(raw)
    else:
        up = scale2x_img(raw)
        while up.width < target_px:
            up = scale2x_img(up)
        if up.width != target_px:
            up = up.resize((target_px, target_px), Image.NEAREST)
    return md_define_pass(up, is_building=is_building,
                          add_curb_frame=add_curb_frame, is_woods=is_woods)


def rotsprite(im: Image.Image, target_size: int, degrees: float) -> Image.Image:
    """RotSprite-style crisp pixel-art rotation into a square target_size canvas."""
    big = im
    while big.width < target_size * 4:
        big = scale2x_img(big)
    bw, bh = big.size
    src = list(big.getdata())
    cos_t = math.cos(math.radians(degrees))
    sin_t = math.sin(math.radians(degrees))
    cx, cy = bw / 2.0, bh / 2.0
    scale = min(bw, bh) / float(target_size)
    out = [(0, 0, 0, 0)] * (target_size * target_size)
    half = target_size / 2.0
    for y in range(target_size):
        for x in range(target_size):
            dx = (x + 0.5 - half) * scale
            dy = (y + 0.5 - half) * scale
            # CCW rotation in screen space (y-down): map dst pixel back to src via +deg
            sx = cx + dx * cos_t - dy * sin_t
            sy = cy + dx * sin_t + dy * cos_t
            ix, iy = int(math.floor(sx)), int(math.floor(sy))
            if 0 <= ix < bw and 0 <= iy < bh:
                out[y * target_size + x] = src[iy * bw + ix]
    res = Image.new("RGBA", (target_size, target_size))
    res.putdata(out)
    return res


def add_sprite_outline(im: Image.Image, outline_rgb=(18, 18, 28)) -> Image.Image:
    """Add a crisp 1px dark Mega Drive outline around non-transparent sprite pixels."""
    w, h = im.size
    src = list(im.getdata())
    out = list(src)
    for y in range(h):
        for x in range(w):
            if src[y * w + x][3] >= 128:
                continue
            for dx, dy in [(-1, 0), (1, 0), (0, -1), (0, 1)]:
                nx, ny = x + dx, y + dy
                if 0 <= nx < w and 0 <= ny < h and src[ny * w + nx][3] >= 128:
                    out[y * w + x] = (*outline_rgb, 255)
                    break
    res = Image.new("RGBA", (w, h))
    res.putdata(out)
    return res


class SnesSimCityExtractor:
    def __init__(self, rom: bytes):
        self.rom = rom
        self.l1_gfx = lc_lz5_decompress(rom, lorom(ADDR_L1_GFX))
        self.l2_gfx = rom[lorom(ADDR_L2_GFX):lorom(ADDR_L2_END)]
        self.l1_tbl = struct.unpack_from("<958H", rom, lorom(ADDR_L1_TBL))
        self.l2_tbl = struct.unpack_from("<958H", rom, lorom(ADDR_L2_TBL))
        self.subpals = self._load_tuned_palettes()
        self.tile_cache: dict[tuple[int, int, bool], Image.Image] = {}

    def _load_tuned_palettes(self) -> list[list[tuple[int, int, int]]]:
        base = lorom(ADDR_PAL_SUMMER)
        subpals = []
        for sp in range(8):
            cols = []
            for c in range(16):
                word = self.rom[base + (sp * 16 + c) * 2] | (self.rom[base + (sp * 16 + c) * 2 + 1] << 8)
                r, g, b = snes_bgr15(word)
                if (r, g, b) == (180, 148, 115):
                    r, g, b = 182, 145, 72      # Mega Drive Dune II ochre sand/earth
                elif (r, g, b) == (0, 238, 0):
                    r, g, b = 72, 145, 36       # Oasis green highlight
                elif (r, g, b) == (0, 131, 0):
                    r, g, b = 36, 109, 36       # Oasis green mid
                elif (r, g, b) == (0, 57, 0):
                    r, g, b = 24, 64, 16        # Oasis green shadow
                elif (r, g, b) == (74, 246, 8):
                    r, g, b = 109, 182, 36
                else:
                    r = max(0, min(255, int(round(132 + (r - 132) * 1.12))))
                    g = max(0, min(255, int(round(132 + (g - 132) * 1.12))))
                    b = max(0, min(255, int(round(132 + (b - 132) * 1.12))))
                cols.append((r, g, b))
            subpals.append(cols)
        return subpals

    def render_tile(self, tid: int, anim_frame: int = 0, road_curb: bool = False) -> Image.Image:
        key = (tid, anim_frame, road_curb)
        if key in self.tile_cache:
            return self.tile_cache[key]
        img = Image.new("RGBA", (8, 8))
        px = img.load()
        w2 = self.l2_tbl[tid]
        t2, p2, hf2, vf2 = w2 & 0x3FF, (w2 >> 10) & 7, bool(w2 & 0x4000), bool(w2 & 0x8000)
        pix2 = decode_4bpp(self.l2_gfx, anim_frame * 160 + (t2 - 864)) if t2 >= 864 else decode_4bpp(self.l1_gfx, t2)
        for y in range(8):
            sy = 7 - y if vf2 else y
            for x in range(8):
                sx = 7 - x if hf2 else x
                c = pix2[sy * 8 + sx]
                rgb = self.subpals[p2][c] if c else self.subpals[0][0]
                if road_curb and c == 12:
                    rgb = (82, 82, 82)
                px[x, y] = (*rgb, 255)
        w1 = self.l1_tbl[tid]
        t1, p1, hf1, vf1 = w1 & 0x3FF, (w1 >> 10) & 7, bool(w1 & 0x4000), bool(w1 & 0x8000)
        if t1 != 768:
            pix1 = decode_4bpp(self.l2_gfx, anim_frame * 160 + (t1 - 864)) if t1 >= 864 else decode_4bpp(self.l1_gfx, t1)
            for y in range(8):
                sy = 7 - y if vf1 else y
                for x in range(8):
                    sx = 7 - x if hf1 else x
                    c = pix1[sy * 8 + sx]
                    if c != 0:
                        px[x, y] = (*self.subpals[p1][c], 255)
        self.tile_cache[key] = img
        return img

    def composite_raw(self, base: int, size: int, anim_frame: int = 0,
                      replacements: dict[int, int] | None = None) -> Image.Image:
        replacements = replacements or {}
        raw = Image.new("RGBA", (size * 8, size * 8))
        for n in range(size * size):
            tid = replacements.get(base + n, base + n)
            raw.paste(self.render_tile(tid, anim_frame), ((n % size) * 8, (n // size) * 8))
        return raw

    def composite_defined(self, base: int, size: int, target_px: int,
                          anim_frame: int = 0,
                          replacements: dict[int, int] | None = None) -> Image.Image:
        raw = self.composite_raw(base, size, anim_frame, replacements)
        return upscale_defined(raw, target_px, is_building=True, add_curb_frame=True)

    def build_road_cell(self, tid: int, anim_frame: int = 0) -> Image.Image:
        """Build a 32x32 Mega Drive asphalt road cell with softened grey curbs."""
        raw = self.render_tile(tid, anim_frame, road_curb=True)
        # Keep 4-way and T-junction crosswalk dashes crisp by running Scale2x on curves/straights
        is_junction = (tid % 16) in (8, 9, 10, 11, 12)  # tiles 56..60 (and +16/+32)
        up = raw.resize((32, 32), Image.NEAREST) if is_junction else scale2x_img(scale2x_img(raw))
        w, h = up.size
        src = list(up.getdata())
        out = list(src)
        for y in range(h):
            for x in range(w):
                r, g, b, a = src[y * w + x]
                if abs(r - g) < 8 and abs(g - b) < 8 and 60 <= r <= 105:
                    if (r, g, b) == (82, 82, 82):
                        # Softened solid grey concrete-asphalt curb with 1px inner gutter shadow
                        rgb = (102, 100, 92)
                        for dx, dy in [(-1, 0), (1, 0), (0, -1), (0, 1)]:
                            nx, ny = x + dx, y + dy
                            if 0 <= nx < w and 0 <= ny < h:
                                nr, ng, nb, _ = src[ny * w + nx]
                                if (nr, ng, nb) != (82, 82, 82) and lum((nr, ng, nb)) < 140:
                                    rgb = (54, 54, 50)
                                    break
                        out[y * w + x] = (*rgb, a)
                    else:
                        hv = hash1(x, y)
                        base_rgb = (58, 58, 62)
                        if hv in (0, 11):
                            base_rgb = (48, 48, 52)
                        elif hv in (5, 21):
                            base_rgb = (68, 68, 72)
                        out[y * w + x] = (*base_rgb, a)
                elif r > 200 and g > 200 and b > 170:
                    # Slim 4px-thick lane/crosswalk markings down to crisp 2px Mega Drive scale
                    up_d = y > 0 and lum(src[(y - 1) * w + x][:3]) > 200
                    dn_d = y < h - 1 and lum(src[(y + 1) * w + x][:3]) > 200
                    lt_d = x > 0 and lum(src[y * w + x - 1][:3]) > 200
                    rt_d = x < w - 1 and lum(src[y * w + x + 1][:3]) > 200
                    if (
                        (not up_d and dn_d and y + 2 < h and lum(src[(y + 2) * w + x][:3]) > 200)
                        or (not dn_d and up_d and y - 2 >= 0 and lum(src[(y - 2) * w + x][:3]) > 200)
                        or (not lt_d and rt_d and x + 2 < w and lum(src[y * w + x + 2][:3]) > 200)
                        or (not rt_d and lt_d and x - 2 >= 0 and lum(src[y * w + x - 2][:3]) > 200)
                    ):
                        out[y * w + x] = (58, 58, 62, 255)
                    else:
                        out[y * w + x] = (218, 210, 178, 255)
        res = Image.new("RGBA", (w, h))
        res.putdata(out)
        return res

    def build_nuclear_frame(self, phase: int) -> Image.Image:
        """SNES Nuclear Plant with gentle purple reactor-dome energy pulse on active phases 1..8."""
        im = self.composite_defined(631, 4, 96, anim_frame=0)
        if phase == 0:
            return im
        # Smooth pulse across phases 1..8 (0 -> peak -> 0)
        wave = math.sin((phase - 1) / 8.0 * 2.0 * math.pi)
        delta_r = int(round(wave * 32))
        delta_g = int(round(max(0.0, wave) * 44))
        delta_b = int(round(wave * 24))
        src = list(im.getdata())
        out = []
        for r, g, b, a in src:
            # Target the glowing purple cooling domes (high B, high R, very low G)
            if b > 140 and r > 100 and g < 60:
                out.append((
                    max(0, min(255, r + delta_r)),
                    max(0, min(255, g + delta_g)),
                    max(0, min(255, b + delta_b)),
                    a,
                ))
            else:
                out.append((r, g, b, a))
        res = Image.new("RGBA", im.size)
        res.putdata(out)
        return res

    def build_airplane_sheet(self) -> Image.Image:
        """Build 8x5 cells of 96x96 (zoom-1) from SNES GFX_Sprite_Airplane ($069200)."""
        air0 = self.rom[lorom(ADDR_AIR_GFX):lorom(ADDR_AIR_END)]
        base = lorom(ADDR_PAL_OBJ) + 1 * 32  # OBJ subpalette 1 (silver/white/blue jetliner)
        pal = [snes_bgr15(self.rom[base + c * 2] | (self.rom[base + c * 2 + 1] << 8)) for c in range(16)]
        # Crisp Mega Drive silver/steel-white highlight & royal blue livery
        pal[5] = (72, 72, 92)
        pal[6] = (156, 160, 192)
        pal[7] = (242, 244, 255)

        def tile_im(t: int) -> Image.Image:
            p = decode_4bpp(air0, t)
            im = Image.new("RGBA", (8, 8), (0, 0, 0, 0))
            px = im.load()
            for y in range(8):
                for x in range(8):
                    c = p[y * 8 + x]
                    if c:
                        px[x, y] = (*pal[c], 255)
            return im

        def assemble(grid: list[list[int | None]]) -> Image.Image:
            h = len(grid) * 8
            w = max(len(r) for r in grid) * 8
            im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
            for r, row in enumerate(grid):
                for c, t in enumerate(row):
                    if t is not None:
                        im.paste(tile_im(t), (c * 8, r * 8))
            return im

        def to_cell_96(sprite: Image.Image) -> Image.Image:
            # Upscale 2x with Scale2x (32px -> 64px) then center in 96x96 cell with crisp 1px dark outline
            up = scale2x_img(sprite)
            canvas = Image.new("RGBA", (96, 96), (0, 0, 0, 0))
            ox = (96 - up.width) // 2
            oy = (96 - up.height) // 2
            canvas.paste(up, (ox, oy), up)
            return add_sprite_outline(canvas)

        jet_left = assemble([[0x04, 0x05, 0x06, 0x07], [0x08, 0x09, 0x0A, 0x0B]])
        jet_right = jet_left.transpose(Image.FLIP_LEFT_RIGHT)
        # Exact SNES OAM layout: nose (0x11, 0x12) above wings (0x18..0x1B) and tail (0x15, 0x16)
        jet_up = assemble([
            [None, 0x11, 0x12, None],
            [0x18, 0x19, 0x1A, 0x1B],
            [None, 0x15, 0x16, None],
        ])
        jet_down = jet_up.transpose(Image.FLIP_TOP_BOTTOM)

        jet_nw = assemble([[0x24, 0x25, 0x26, 0x27], [0x28, 0x29, 0x2A, 0x2B]])
        jet_ne = jet_nw.transpose(Image.FLIP_LEFT_RIGHT)
        jet_sw = jet_nw.transpose(Image.FLIP_TOP_BOTTOM)
        jet_se = jet_ne.transpose(Image.FLIP_TOP_BOTTOM)

        # ANGLETYPE order: RIGHT, RIGHTUP, UP, LEFTUP, LEFT, LEFTDOWN, DOWN, RIGHTDOWN
        row0_raw = [jet_right, jet_ne, jet_up, jet_nw, jet_left, jet_sw, jet_down, jet_se]
        row0 = [to_cell_96(s) for s in row0_raw]

        # Row 1: 8 in-between headings (k*45 + 22.5 deg CCW from east), RotSprite from nearest axis frame
        inbetween_src = [
            (jet_right, 22.5), (jet_up, -22.5), (jet_up, 22.5), (jet_left, -22.5),
            (jet_left, 22.5), (jet_down, -22.5), (jet_down, 22.5), (jet_right, -22.5),
        ]
        row1 = []
        for base_im, deg in inbetween_src:
            pad = Image.new("RGBA", (48, 48), (0, 0, 0, 0))
            pad.paste(base_im, ((48 - base_im.width) // 2, (48 - base_im.height) // 2), base_im)
            rot = rotsprite(pad, 96, deg)
            row1.append(add_sprite_outline(rot))

        # Rows 2..4: SNES shrinking takeoff frames (facing EAST like Micropolis takeoff rows)
        tk_grids = [
            [[0x34, 0x35, 0x36, 0x37], [0x38, 0x39, 0x3A, 0x3B]],
            [[0x44, 0x45, 0x46, 0x47], [0x48, 0x49, 0x4A, 0x4B]],
            [[0x54, 0x55, 0x56, 0x57], [0x58, 0x59, 0x5A, 0x5B]],
        ]
        takeoff_rows = []
        for g in tk_grids:
            tk = assemble(g).transpose(Image.FLIP_LEFT_RIGHT)
            cell = to_cell_96(tk)
            takeoff_rows.append([cell] * 8)

        sheet = Image.new("RGBA", (8 * 96, 5 * 96), (0, 0, 0, 0))
        for r, row_cells in enumerate([row0, row1] + takeoff_rows):
            for c, cell in enumerate(row_cells):
                sheet.paste(cell, (c * 96, r * 96))
        return sheet

    def build_helicopter_sheet(self, mic_heli_path: Path) -> Image.Image:
        """Refine Micropolis 32x32x8 traffic helicopter to 64x64x8 Mega Drive style
        (SNES SimCity omitted the traffic helicopter)."""
        src = Image.open(mic_heli_path).convert("RGBA")
        out = Image.new("RGBA", (8 * 64, 64), (0, 0, 0, 0))
        for c in range(8):
            cell = src.crop((c * 32, 0, (c + 1) * 32, 32))
            up = scale2x_img(cell)
            # Tune harsh pure red rotor ring & flat grey body into crisp Mega Drive steel/amber/red
            px = list(up.getdata())
            tuned = []
            for r, g, b, a in px:
                if a < 128:
                    tuned.append((0, 0, 0, 0))
                elif r > 220 and g < 40 and b < 40:
                    # Rotor sweep ring: subtle semi-translucent Mega Drive steel-red
                    tuned.append((182, 72, 36, 200))
                elif abs(r - g) < 12 and abs(g - b) < 12 and r > 120:
                    # Fuselage silver -> Mega Drive cool steel
                    tuned.append((min(255, r + 10), min(255, g + 14), min(255, b + 28), a))
                else:
                    tuned.append((r, g, b, a))
            up.putdata(tuned)
            out.paste(up, (c * 64, 0))
        return out

    def build_all(self, out_dir: Path, mic_heli_path: Path) -> None:
        out_dir.mkdir(parents=True, exist_ok=True)

        # 1. Residential (15 x 8 cells of 64x64)
        res = Image.new("RGBA", (15 * 64, 8 * 64))
        perimeter = [0, 1, 2, 5, 8, 7, 6, 3]
        for value in range(4):
            cells = [self.composite_defined(128, 3, 64)]
            for house in range(3):
                for count in range(1, 9):
                    repl = {128 + n: 137 + value * 3 + house for n in perimeter[:count]}
                    cells.append(self.composite_defined(128, 3, 64, replacements=repl))
            for density in range(4):
                cells.append(self.composite_defined(149 + (value * 4 + density) * 9, 3, 64))
            for idx, img in enumerate(cells):
                col = idx % 15
                row = value * 2 + idx // 15
                res.paste(img, (col * 64, row * 64))
        res.save(out_dir / "city_residential.png")

        # 2. Commercial (6 x 4 cells of 64x64)
        com = Image.new("RGBA", (6 * 64, 4 * 64))
        for value in range(4):
            com.paste(self.composite_defined(311, 3, 64), (0, value * 64))
            for density in range(5):
                com.paste(
                    self.composite_defined(320 + (value * 5 + density) * 9, 3, 64),
                    ((1 + density) * 64, value * 64),
                )
        com.save(out_dir / "city_commercial.png")

        # 3. Industrial (5 x 18 cells of 64x64; value tier * 9 + phase)
        ind = Image.new("RGBA", (5 * 64, 18 * 64))
        empty_ind = self.composite_defined(500, 3, 64)
        for value in range(2):
            for phase in range(9):
                row = value * 9 + phase
                ind.paste(empty_ind, (0, row * 64))
                af = 0 if phase == 0 else (phase - 1) % 4
                for density in range(4):
                    ind.paste(
                        self.composite_defined(509 + (value * 4 + density) * 9, 3, 64, anim_frame=af),
                        ((1 + density) * 64, row * 64),
                    )
        ind.save(out_dir / "city_industrial.png")

        # 4. Roads (16 x 9 cells of 32x32)
        roads = Image.new("RGBA", (16 * 32, 9 * 32))
        for row in range(9):
            for mask, base_tid in enumerate(SNES_ROAD_MASKS):
                if row == 0:
                    tid, af = base_tid, 0
                elif row <= 4:
                    tid, af = base_tid + 16, TRAFFIC_PHASES[(row - 1) % 4]
                else:
                    tid, af = base_tid + 32, TRAFFIC_PHASES[(row - 1) % 4]
                roads.paste(self.build_road_cell(tid, af), (mask * 32, row * 32))
        roads.save(out_dir / "city_roads.png")

        # 5. Stadium (9 x 1 cells of 96x96)
        stad = Image.new("RGBA", (9 * 96, 96))
        stad.paste(self.composite_defined(599, 4, 96, anim_frame=0), (0, 0))
        for phase in range(8):
            stad.paste(self.composite_defined(599, 4, 96, anim_frame=phase % 4), ((phase + 1) * 96, 0))
        stad.save(out_dir / "city_stadium.png")

        # 6. Airport (9 x 1 cells of 128x128)
        airp = Image.new("RGBA", (9 * 128, 128))
        airp.paste(self.composite_defined(663, 6, 128, anim_frame=0), (0, 0))
        for phase in range(8):
            airp.paste(self.composite_defined(663, 6, 128, anim_frame=phase % 4), ((phase + 1) * 128, 0))
        airp.save(out_dir / "city_airport.png")

        # 7. Nuclear Plant (9 x 1 cells of 96x96)
        nuke = Image.new("RGBA", (9 * 96, 96))
        for phase in range(9):
            nuke.paste(self.build_nuclear_frame(phase), (phase * 96, 0))
        nuke.save(out_dir / "city_nuclear.png")

        # 8. Park (8 x 1 cells of 32x32: 4 woods + 4 animated fountain frames)
        park = Image.new("RGBA", (8 * 32, 32))
        for i, tid in enumerate([32, 34, 36, 38]):
            park.paste(
                upscale_defined(self.render_tile(tid), 32, is_building=False,
                                add_curb_frame=False, is_woods=True),
                (i * 32, 0),
            )
        for f in range(4):
            fnt = self.composite_defined(789, 3, 32, anim_frame=f)
            park.paste(fnt, ((4 + f) * 32, 0))
        park.save(out_dir / "city_park.png")

        # 9. Police Station (4 x 1 cells of 64x64)
        pd_cell = self.composite_defined(581, 3, 64)
        pd = Image.new("RGBA", (4 * 64, 64))
        for f in range(4):
            pd.paste(pd_cell, (f * 64, 0))
        pd.save(out_dir / "city_police.png")

        # 10. Hospital (1 x 1 cell of 64x64)
        self.composite_defined(293, 3, 64).save(out_dir / "city_hospital.png")

        # 11. Church slot -> SNES School (1 x 1 cell of 64x64)
        self.composite_defined(302, 3, 64).save(out_dir / "city_church.png")

        # 12. City Airplane (8 x 5 cells of 96x96)
        self.build_airplane_sheet().save(out_dir / "city_airplane.png")

        # 13. City Helicopter (8 x 1 cells of 64x64)
        self.build_helicopter_sheet(mic_heli_path).save(out_dir / "city_helicopter.png")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, help="Path to SimCity (USA).sfc ROM (512 KiB)")
    parser.add_argument("--out", type=Path, required=True, help="Output directory for the reference sheets")
    parser.add_argument("--micropolis-helicopter", type=Path, default=DEFAULT_HELI,
                        help="Path to Micropolis city_helicopter.png")
    args = parser.parse_args()
    if args.out.resolve() == SHIPPED.resolve():
        parser.error("--out would overwrite the redrawn sheets the game ships")
    rom = args.rom.read_bytes()
    if len(rom) != 524288:
        raise SystemExit(f"Expected 524288-byte unheadered SNES LoROM, got {len(rom)} bytes")
    extractor = SnesSimCityExtractor(rom)
    extractor.build_all(args.out, args.micropolis_helicopter)
    print(f"Generated 13 Mega Drive city sprite sheets in {args.out}")


if __name__ == "__main__":
    main()
