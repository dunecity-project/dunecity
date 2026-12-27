#!/usr/bin/env python3
"""Draw the city road sheets: megadrive/city_roads.png at the Mega Drive art's own 32 px per tile, and
classic_city/roads_{1,2,3}x.png at the 16, 32 and 48 px per tile of the Classic zoom levels.
16 columns: connection mask (bit 0 north, 1 east, 2 south, 3 west).

Also the cars that src/dunecity/CityTrafficView.cpp drives over them: city_cars.png and cars_{1,2,3}x.png.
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
HEADINGS = 32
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


def cars(size):
    """Sheet of 7 x 4 px cars (at 32 px per tile) with roof, windscreen, lights and a shadow: a column per
    heading, clockwise from east, and a row per colour. Cells are 3/8 tile, see CityTrafficView.h."""
    cell, s = size * 3 // 8, size / 32
    sheet = Image.new("RGBA", (HEADINGS * cell, len(CARS) * cell))
    px = sheet.load()
    for heading in range(HEADINGS):
        angle = heading * 2 * math.pi / HEADINGS
        ux, uy = math.cos(angle), math.sin(angle)
        for row, (body, roof) in enumerate(CARS):
            for shadow in (True, False):
                for y in range(cell):
                    for x in range(cell):
                        dx, dy = x + .5 - cell / 2 - shadow, y + .5 - cell / 2 - shadow
                        a, b = (dx * ux + dy * uy) / s, (-dx * uy + dy * ux) / s
                        if abs(a) > 3.5 or abs(b) > 2:
                            continue
                        if shadow:
                            c = (16, 16, 20, 150)
                        elif a > 2.5:
                            c = (250, 240, 180) if abs(b) > 1 else body
                        elif a < -2.5:
                            c = (190, 40, 28) if abs(b) > 1 else body
                        elif 1 < a <= 2:
                            c = (28, 34, 52)
                        elif abs(b) < 1 and a > -2:
                            c = roof
                        else:
                            c = body
                        px[heading * cell + x, row * cell + y] = c if len(c) == 4 else c + (255,)
    return sheet


def draw():
    sheet = Image.new("RGB", (16 * T, T))
    for mask in range(16):
        sheet.paste(surface(mask), (mask * T, 0))
    return sheet


def main():
    global T
    draw().convert("RGBA").save(SPRITES / "megadrive/city_roads.png")
    cars(T).save(SPRITES / "megadrive/city_cars.png")
    globals().update(CLASSIC)
    for T, zoom in ((48, 3), (32, 2)):
        sheet = draw()
        sheet.convert("RGBA").save(SPRITES / f"classic_city/roads_{zoom}x.png")
        cars(T).save(SPRITES / f"classic_city/cars_{zoom}x.png")
        if zoom == 3:                                     # the smallest level is the big one reduced
            small = sheet.resize((16 * 16, 16), Image.BOX).filter(ImageFilter.UnsharpMask(.8, 60, 0))
            small.convert("RGBA").save(SPRITES / "classic_city/roads_1x.png")
            big = cars(T)
            big.resize((big.width // 3, big.height // 3), Image.BOX).save(SPRITES / "classic_city/cars_1x.png")
    print(f"Wrote the road and car sheets under {SPRITES}")


if __name__ == "__main__":
    main()
