#!/usr/bin/env python3
"""Draw the city road sheets: megadrive/city_roads.png at the Mega Drive art's own 32 px per tile, and
classic_city/roads_{1,2,3}x.png at the 16, 32 and 48 px per tile of the Classic zoom levels.

16 columns: connection mask (bit 0 north, 1 east, 2 south, 3 west).
9 rows: empty road, 4 phases of light traffic, 4 phases of heavy traffic (CitySpritePolicy.h).
Cars advance a quarter tile per phase and never straddle a tile edge, so traffic runs on from tile to tile.
"""
import math
from pathlib import Path
from PIL import Image, ImageFilter

T = 32
N, E, S, W = 1, 2, 4, 8
SPRITES = Path(__file__).resolve().parents[1] / "imported_sprites"
ASPHALT, LINE, LINE_WORN = (58, 58, 62), (206, 198, 166), (138, 134, 116)
KERB_LIGHT, KERB, GUTTER = (150, 142, 122), (112, 106, 92), (36, 36, 42)
PAVING, JOINT, DRIFT = (118, 112, 98), (92, 86, 74), (104, 88, 60)
CLASSIC = dict(ASPHALT=(66, 66, 70), LINE=(202, 190, 142), LINE_WORN=(134, 128, 104), KERB_LIGHT=(148, 144, 116),
               KERB=(108, 104, 80), GUTTER=(38, 38, 40), PAVING=(108, 106, 90), JOINT=(82, 80, 64), DRIFT=(98, 92, 66))
# body, roof highlight
CARS = [((176, 172, 160), (232, 228, 214)), ((150, 60, 40), (206, 104, 68)), ((60, 84, 140), (110, 140, 196)),
        ((176, 132, 48), (232, 190, 92)), ((88, 104, 80), (140, 158, 124)), ((196, 190, 176), (240, 236, 224)), ((48, 116, 116), (96, 172, 164))]


def rnd(x, y, k=0):
    v = (x * 374761393 + y * 668265263 + k * 2246822519) & 0xFFFFFFFF
    v = ((v ^ (v >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((v ^ (v >> 16)) & 0xFFFF) / 65536


def curve_centre(mask):
    """Corner a 90 degree bend turns around, or None."""
    return {N | E: (T, 0), E | S: (T, T), S | W: (0, T), W | N: (0, 0)}.get(mask)


def surface(mask):
    im = Image.new("RGB", (T, T))
    px = im.load()
    bend = curve_centre(mask)
    horizontal = mask in (0, E, W, E | W)
    vertical = mask in (N, S, N | S)
    for y in range(T):
        for x in range(T):
            r = rnd(x, y)
            d = -12 if r < .07 else 9 if r > .93 else -4 if r < .3 else 0
            c = tuple(v + d for v in ASPHALT)
            if bend:
                dist = math.hypot(x + .5 - bend[0], y + .5 - bend[1])
                edge = T - .5 - dist                      # px left to the outer kerb
                inner = dist                              # px left to the inner corner
                angle = math.degrees(math.atan2(abs(y + .5 - bend[1]), abs(x + .5 - bend[0])))
                centre = abs(dist - T / 2) < 1 and (8 < angle < 26 or 36 < angle < 54 or 64 < angle < 82)
                lit = (T - bend[0]) + (T - bend[1]) > 0 and x + y > T  # outer kerb facing the light
            else:
                sides = [v for bit, v in ((N, y), (S, T - 1 - y), (W, x), (E, T - 1 - x))
                         if not mask & bit and not (horizontal and bit in (E, W)) and not (vertical and bit in (N, S))]
                edge, inner = min(sides, default=99), 99
                centre = (horizontal and y in (T // 2 - 1, T // 2) and T * 5 // 32 <= x % (T // 2) < T * 11 // 32) \
                    or (vertical and x in (T // 2 - 1, T // 2) and T * 5 // 32 <= y % (T // 2) < T * 11 // 32)
                lit = edge == y and not mask & N or edge == x and not mask & W
            if edge < 0:                                  # beyond the bend: paving slabs
                c = JOINT if x % 8 == 7 or y % 8 == 7 else tuple(v + (8 if r > .85 else -6 if r < .15 else 0) for v in PAVING)
            elif edge < 1:
                c = KERB_LIGHT if lit else KERB
                along = x if horizontal or edge in (y, T - 1 - y) else y
                if along % 8 == 7:
                    c = tuple(v - 30 for v in c)          # kerb stone joints
            elif edge < 2:
                c = KERB if lit else tuple(v - 24 for v in KERB)
            elif edge < 3:
                c = GUTTER
            elif edge < 5 and r > .72:
                c = DRIFT                                 # drifted sand
            elif inner < 2:
                c = KERB
            elif inner < 3:
                c = GUTTER
            elif centre:
                c = LINE if r > .12 else LINE_WORN
            px[x, y] = c
    if not bend and not horizontal and not vertical:      # junction: worn stop lines on each arm
        for i in range(5, T - 4, 6):
            for bit, pts in ((N, ((i, 1), (i + 1, 1))), (S, ((i, T - 2), (i + 1, T - 2))),
                             (W, ((1, i), (1, i + 1))), (E, ((T - 2, i), (T - 2, i + 1)))):
                if mask & bit:
                    for p in pts:
                        px[p] = LINE_WORN
        m = T // 2 - 1
        for x, y in ((0, -1), (1, -1), (-1, 0), (2, 0), (-1, 1), (2, 1), (0, 2), (1, 2)):
            px[m + x, m + y] = (40, 40, 46)               # manhole
        for x, y in ((0, 0), (1, 0), (0, 1), (1, 1)):
            px[m + x, m + y] = (86, 86, 92)
    return im


def car(im, cx, cy, angle, colour):
    """7 x 4 px car (at 32 px per tile) with roof, windscreen, lights and a shadow, along angle (radians)."""
    px = im.load()
    s = T / 32
    cx, cy = cx * s, cy * s
    body, roof = CARS[colour % len(CARS)]
    ux, uy = math.cos(angle), math.sin(angle)
    for shadow in (True, False):
        for y in range(T):
            for x in range(T):
                dx, dy = x + .5 - cx - shadow, y + .5 - cy - shadow
                a, b = (dx * ux + dy * uy) / s, (-dx * uy + dy * ux) / s
                if abs(a) > 3.5 or abs(b) > 2:
                    continue
                if shadow:
                    px[x, y] = (22, 22, 28)
                elif a > 2.5:
                    px[x, y] = (250, 240, 180) if abs(b) > 1 else body
                elif a < -2.5:
                    px[x, y] = (190, 40, 28) if abs(b) > 1 else body
                elif 1 < a <= 2:
                    px[x, y] = (28, 34, 52)
                elif abs(b) < 1 and a > -2:
                    px[x, y] = roof
                else:
                    px[x, y] = body


def traffic(im, mask, phase, heavy):
    slots = [(phase + k) % 4 for k in ((0, 2) if heavy else (0,))]
    bend = curve_centre(mask)                             # positions below are for 32 px per tile; car() scales them
    if bend:
        a0 = {N | E: 90, E | S: 180, S | W: 270, W | N: 0}[mask]
        bend = tuple(32 if v else 0 for v in bend)
        for radius, turn, colour in ((22.5, 1, 0), (9.5, -1, 2)):
            for i, slot in enumerate(slots):
                f = (slot + .5) / 4
                a = math.radians(a0 + 90 * (f if turn > 0 else 1 - f))
                car(im, bend[0] + radius * math.cos(a), bend[1] + radius * math.sin(a), a + turn * math.pi / 2, colour + i)
        return
    horizontal, vertical = mask & (E | W) or not mask, mask & (N | S)
    if mask in (E, W): vertical = 0
    if mask in (N, S): horizontal = 0
    tee = bin(mask).count("1") == 3
    for i, slot in enumerate(slots):
        along = slot * 8 + 4
        if horizontal:
            for x, y, a, colour in ((along, 22, 0, (0, 3)), (32 - along, 10, math.pi, (1, 4))):
                if not tee or (mask & W or x > 16) and (mask & E or x < 16):
                    car(im, x, y, a, colour[i])
        if vertical:
            for x, y, a, colour in ((10, along, math.pi / 2, (2, 6)), (22, 32 - along, -math.pi / 2, (5, 1))):
                if not tee or (mask & N or y > 16) and (mask & S or y < 16):
                    car(im, x, y, a, colour[i])


def draw():
    sheet = Image.new("RGB", (16 * T, 9 * T))
    for mask in range(16):
        base = surface(mask)
        for row in range(9):
            im = base.copy()
            if row:
                traffic(im, mask, (row - 1) % 4, row > 4)
            sheet.paste(im, (mask * T, row * T))
    return sheet


def main():
    global T
    draw().convert("RGBA").save(SPRITES / "megadrive/city_roads.png")
    globals().update(CLASSIC)
    for T, zoom in ((48, 3), (32, 2)):
        sheet = draw()
        sheet.convert("RGBA").save(SPRITES / f"classic_city/roads_{zoom}x.png")
        if zoom == 3:                                     # the smallest level is the big one reduced
            small = sheet.resize((16 * 16, 9 * 16), Image.BOX).filter(ImageFilter.UnsharpMask(.8, 60, 0))
            small.convert("RGBA").save(SPRITES / "classic_city/roads_1x.png")
    print(f"Wrote the road sheets under {SPRITES}")


if __name__ == "__main__":
    main()
