#!/usr/bin/env python3
"""Generate the original maps shared by the three city campaigns and legacy saves.

Stable file IDs in data/maps/campaigns/DuneCity/DCITY_M01.INI .. DCITY_M16.INI, the original campaign,
alternate between (DCITY_M17.INI, added later, is also a Build from Scratch map):
  - Odd missions:  Build from Scratch (all houses start with 1 Construction Yard + 5000 credits;
                   natural terrain with 5-10% mountains, 30-40% sand, low spice, and buildable rock)
  - Even missions: Street Fight (dense pre-built SimCity-balanced urban districts flush against
                   enemy districts; Atreides starts with 5000 credits, computer houses start with 5000 too)

Every mission ends at 90 minutes: the team of the most populous house wins (TimeoutTrigger).
The campaign catalogue chooses the play order; never renumber the files.

Run:  python3 scripts/gen_city_campaign.py
"""

from __future__ import annotations

from collections import Counter, deque
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Set, Tuple
import math

REPO = Path(__file__).resolve().parent.parent
OUT_DIR = REPO / "data" / "maps" / "campaigns" / "DuneCity"

PLAYER_HOUSE = "Atreides"
ENEMY_ORDER = [
    "Harkonnen",
    "Ordos",
    "Fremen",
    "Sardaukar",
    "Mercenary",
    "Neutral",
    "Rebels",
]

# Map terrain glyphs (Dune Legacy INI v2, matching src/INIMap/INIMapLoader.cpp)
SAND = "-"
DUNES = "^"
ROCK = "%"
MOUNTAIN = "@"
SPICE = "~"

ALL_STARPORT_CHOAM: List[Tuple[str, int]] = [
    ("Carryall", 4),
    ("Devastator", 4),
    ("Deviator", 4),
    ("Harvester", 4),
    ("Infantry", 6),
    ("Launcher", 5),
    ("MCV", 2),
    ("Ornithopter", 4),
    ("Quad", 6),
    ("Raider Trike", 6),
    ("Saboteur", 4),
    ("Siege Tank", 5),
    ("Soldier", 6),
    ("Sonic Tank", 4),
    ("Tank", 6),
    ("Trike", 6),
    ("Trooper", 6),
    ("Troopers", 6),
]

SCRATCH_CHOAM: List[Tuple[str, int]] = [
    ("Carryall", 2),
    ("Harvester", 3),
    ("Launcher", 3),
    ("MCV", 2),
    ("Ornithopter", 2),
    ("Quad", 4),
    ("Siege Tank", 3),
    ("Tank", 4),
    ("Trike", 4),
]

FOOTPRINT: Dict[str, Tuple[int, int]] = {
    "Starport": (3, 3),
    "Stadium": (3, 3),
    "Nuclear": (3, 3),
    "Repair": (3, 2),
    "Const Yard": (2, 2),
    "Windtrap": (2, 2),
    "Spice Silo": (2, 2),
    "Light Fctry": (2, 2),
    "WOR": (2, 2),
    "Barracks": (2, 2),
    "Police Station": (2, 2),
    "Residential Zone": (2, 2),
    "Commercial Zone": (2, 2),
    "Industrial Zone": (2, 2),
    "R-Turret": (1, 1),
    "Park": (1, 1),
    "Road": (1, 1),
}

POWER_DRAW: Dict[str, int] = {
    "Starport": 50,
    "Stadium": 30,
    "Nuclear": -2000,
    "Repair": 15,
    "Const Yard": 0,
    "Windtrap": -100,
    "Spice Silo": 5,
    "Light Fctry": 20,
    "WOR": 20,
    "Barracks": 10,
    "Police Station": 20,
    "R-Turret": 25,
    "Park": 0,
    "Road": 0,
}

ZONE_POWER_L3 = {
    "Residential Zone": 12,
    "Commercial Zone": 18,
    "Industrial Zone": 24,
}


class Rng:
    """Deterministic LCG so maps regenerate byte-for-byte identically everywhere."""

    def __init__(self, seed: int) -> None:
        self.s = seed & 0xFFFFFFFF

    def next_u32(self) -> int:
        self.s = (1664525 * self.s + 1013904223) & 0xFFFFFFFF
        return self.s

    def rand_float(self) -> float:
        return self.next_u32() / 4294967296.0

    def randint(self, lo: int, hi: int) -> int:
        return lo + (self.next_u32() % (hi - lo + 1))

    def choice(self, seq: Sequence):
        return seq[self.next_u32() % len(seq)]


@dataclass(frozen=True)
class MissionSpec:
    number: int
    title: str
    mode: str  # "build" or "street_fight"
    size: int
    players: int
    tech: int
    grace_minutes: int
    seed: int
    briefing: str
    win: str
    lose: str
    enemies: Tuple[str, ...] = ()  # default: the first houses in ENEMY_ORDER


MISSIONS: List[MissionSpec] = [
    MissionSpec(
        1, "Frontier Outpost", "build", 64, 2, 5, 6, 0xDC01,
        "Establish a city foothold on a contested rock basin and eliminate the Harkonnen outpost. "
        "Spice is scarce - grow your city tax base to fund your forces.",
        "The frontier basin belongs to House Atreides.",
        "Your outpost has fallen to the Harkonnen.",
    ),
    MissionSpec(
        2, "Alley Brawl", "street_fight", 32, 2, 9, 3, 0xDC02,
        "Urban warfare at point-blank range. Two full cities stand wall to wall against each other. "
        "Both sides hold 5,000 credits and a Starport - break the Harkonnen line first.",
        "The streets are yours. Harkonnen resistance is broken.",
        "Harkonnen forces overran your quarter.",
    ),
    MissionSpec(
        3, "Three-Way Foothold", "build", 96, 3, 6, 5, 0xDC03,
        "Harkonnen and Ordos have deployed on neighbouring shelves, and they are at war with each other "
        "as well as with you. Build your city from scratch, secure the central ridges, and outlast them both.",
        "Both enemy footholds are cleared.",
        "Your foothold was lost to a rival house.",
    ),
    MissionSpec(
        4, "Three Districts", "street_fight", 48, 3, 9, 4, 0xDC04,
        "Three dense city districts border one another across narrow streets. "
        "Harkonnen and Ordos are as well funded as you, but they are also at war with each other.",
        "All three districts fly the Atreides banner.",
        "Your district fell to a rival house.",
    ),
    MissionSpec(
        5, "Basin Expansion", "build", 128, 4, 7, 4, 0xDC05,
        "Harkonnen, Ordos and Fremen hold the other corners of this arid basin. "
        "Grow a strong city economy and eliminate every enemy base.",
        "The four-corner basin is secured.",
        "The hostile houses crushed your settlement.",
    ),
    MissionSpec(
        6, "Street Fight", "street_fight", 64, 4, 9, 5, 0xDC06,
        "Four mirrored cities fill every tile of the grid. "
        "Harkonnen, Ordos and Fremen fight you and each other with almost empty treasuries. "
        "Spend yours well, advance block by block and seize the Starports.",
        "The city grid is pacified under Atreides control.",
        "Enemy forces breached your core and destroyed your Construction Yard.",
    ),
    MissionSpec(
        7, "Five Strongholds", "build", 160, 5, 8, 3, 0xDC07,
        "Three enemy houses including the Emperor's Sardaukar have landed across this expanse. "
        "They are at war with each other too: build up with your ally, then finish them one at a time.",
        "Every enemy stronghold has fallen.",
        "The rival armies destroyed your base.",
    ),
    MissionSpec(
        8, "Urban Encirclement", "street_fight", 96, 5, 9, 5, 0xDC08,
        "Five adjoining urban districts form a dense battleground ringed by desert ridges. "
        "Three hostile cities surround your flank, and two of them are allied. They are short of money and "
        "you are not - hold your boulevards and push through each sector.",
        "The encircled megacity has been conquered.",
        "Enemy armour collapsed your urban perimeter.",
    ),
    MissionSpec(
        9, "Six-House Scramble", "build", 192, 6, 9, 2, 0xDC09,
        "Four enemy houses have established claims across this sector, in two rival pairs. "
        "With full technology unlocked, out-build and out-fight every rival.",
        "Six-house supremacy achieved. Only Atreides remains.",
        "Your colony could not withstand four hostile houses.",
    ),
    MissionSpec(
        10, "Metropolis Siege", "street_fight", 128, 6, 9, 6, 0xDC0A,
        "Six full cities stand locked together in a sprawling metropolis. "
        "Three enemy houses have joined forces and a fourth fights alone. "
        "All of them mobilize as soon as their grace period ends.",
        "The metropolis has fallen to House Atreides.",
        "Your sector was consumed by the siege.",
    ),
    MissionSpec(
        11, "Seven Houses", "build", 224, 7, 9, 8, 0xDB22,
        "Five hostile houses span this vast frontier: three in one alliance, two in another. "
        "Expand onto outer rock shelves, scale your urban economy, and defeat every challenger.",
        "Five hostile houses have been swept from the frontier.",
        "The rival coalition overwhelmed your cities.",
    ),
    MissionSpec(
        12, "Megacity War", "street_fight", 192, 7, 9, 6, 0xDC0C,
        "Seven full urban fortresses lock horns across this theatre. "
        "Three enemies hold one alliance and two hold another. "
        "Fight through dense streets and flanking desert passes to topple all five.",
        "The megacity belongs to House Atreides.",
        "Five hostile cities ground down your defences.",
    ),
    MissionSpec(
        13, "Arrakis Ascendant", "build", 256, 8, 9, 5, 0xDC0D,
        "Six hostile houses oppose you across an immense 256x256 desert expanse. "
        "Four of them fight as one and the other two have their own pact. "
        "Build from scratch before they march, then conquer the entire sector.",
        "Six Great Houses defeated. Arrakis bows to Atreides.",
        "Your expedition was overwhelmed on the open sands.",
    ),
    MissionSpec(
        14, "Imperial Street Fight", "street_fight", 256, 8, 9, 7, 0xDC0E,
        "The final reckoning: eight complete cities packed into an imperial megacity across 256x256. "
        "Your six enemies stand in two alliances of three. Defeat them all to claim total victory over Arrakis.",
        "All six enemy houses have fallen. Arrakis belongs to House Atreides!",
        "The imperial megacity claimed your army.",
    ),
    MissionSpec(
        15, "Last Stand of the Duke", "build", 256, 8, 9, 5, 0xDC0F,
        "You stand alone. Seven hostile houses rise across the open desert, and six of them have sworn a pact. "
        "Build fast, outgrow them, and hold until the Emperor's deadline.",
        "Seven houses broken against one. The desert remembers House Atreides.",
        "The coalition buried your last stand in the sand.",
    ),
    MissionSpec(
        16, "Siege of Arrakeen", "street_fight", 256, 8, 9, 7, 0xDC10,
        "Arrakeen itself is the battlefield: you and one ally hold two districts against six. "
        "Four of them fight as one and the other two have their own pact. "
        "Survive the grace period, then break both alliances street by street.",
        "Arrakeen is yours. No house remains to challenge Atreides.",
        "Arrakeen fell around you.",
    ),
    MissionSpec(
        17, "The Ordos Claim", "build", 96, 2, 5, 6, 0xDC11,
        "House Ordos has staked a claim across the basin. You have more room to build than you did "
        "at the outpost, so raise a larger city and drive them out.",
        "The Ordos claim is void. The basin is yours.",
        "The Ordos bought the basin with your blood.",
        enemies=("Ordos",),
    ),
]

# Computer houses on Atreides' team per mission: uneven sides, a smaller Atreides share as the
# campaign hardens (M15/M16 are 1v7). The rest are enemies.
ALLIES: Dict[int, int] = {
    1: 0, 2: 0, 3: 0, 4: 0, 5: 0, 6: 0, 7: 1, 8: 1,
    9: 1, 10: 1, 11: 1, 12: 1, 13: 1, 14: 1, 15: 0, 16: 1, 17: 0,
}

# How many enemies share each alliance; 1 means every enemy fights every other one. Missions not
# listed face one alliance of all enemies.
ENEMY_ALLIANCE_SIZE: Dict[int, int] = {3: 1, 4: 1, 6: 1, 7: 1, 8: 2, 9: 2, 10: 3, 11: 3, 12: 3, 13: 4, 14: 3,
                                   15: 6, 16: 4}

# Street fights whose equal treasuries let the first enemy push win: (player, each enemy).
STREET_CREDITS: Dict[int, Tuple[int, int]] = {2: (8000, 2000), 6: (10000, 1000), 8: (20000, 1000)}

# Build-mission enemy starting credits: late open maps otherwise let Atreides outgrow them.
BUILD_ENEMY_CREDITS: Dict[int, int] = {}

# Street Fights whose enemies keep the full district. The rest get the weakened one, or the first
# enemy push ends the game before the player can answer it.
FULL_ENEMY_DISTRICTS = {4, 14, 16}


# ---------------------------------------------------------------------------
# Terrain autogeneration (5-10% mountain, 30-40% sand, low spice, rock rest)
# ---------------------------------------------------------------------------

def stamp_blob(grid: List[List[str]], cx: int, cy: int, rx: float, ry: float,
               glyph: str, rng: Rng, protected: Set[Tuple[int, int]],
               only_on: Optional[Set[str]] = None) -> None:
    size = len(grid)
    lobes = [(rng.rand_float() * math.tau, 0.15 + rng.rand_float() * 0.25, rng.randint(2, 4))
             for _ in range(3)]
    x0 = max(0, int(cx - rx * 1.45))
    x1 = min(size - 1, int(cx + rx * 1.45))
    y0 = max(0, int(cy - ry * 1.45))
    y1 = min(size - 1, int(cy + ry * 1.45))
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            if (x, y) in protected:
                continue
            if only_on is not None and grid[y][x] not in only_on:
                continue
            dx = (x - cx) / max(1.0, rx)
            dy = (y - cy) / max(1.0, ry)
            ang = math.atan2(dy, dx)
            mod = 1.0 + sum(amp * math.sin(freq * ang + phase) for phase, amp, freq in lobes)
            if dx * dx + dy * dy <= mod * mod:
                grid[y][x] = glyph


def all_connected(grid: List[List[str]], points: Sequence[Tuple[int, int]]) -> bool:
    if len(points) <= 1:
        return True
    size = len(grid)
    start = points[0]
    if grid[start[1]][start[0]] == MOUNTAIN:
        return False
    seen = {start}
    q = deque([start])
    targets = set(points)
    found = 1
    while q:
        x, y = q.popleft()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = x + dx, y + dy
            if 0 <= nx < size and 0 <= ny < size and (nx, ny) not in seen and grid[ny][nx] != MOUNTAIN:
                seen.add((nx, ny))
                if (nx, ny) in targets:
                    found += 1
                    if found == len(targets):
                        return True
                q.append((nx, ny))
    return found == len(targets)


def carve_pass(grid: List[List[str]], a: Tuple[int, int], b: Tuple[int, int]) -> None:
    size = len(grid)
    x, y = a
    tx, ty = b
    while (x, y) != (tx, ty):
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                nx, ny = x + dx, y + dy
                if 0 <= nx < size and 0 <= ny < size and grid[ny][nx] == MOUNTAIN:
                    grid[ny][nx] = SAND
        if abs(tx - x) >= abs(ty - y):
            x += 1 if tx > x else -1
        else:
            y += 1 if ty > y else -1


def fill_natural_terrain(
    grid: List[List[str]],
    protected_rock: Set[Tuple[int, int]],
    connect_points: Sequence[Tuple[int, int]],
    rng: Rng,
    sand_target: float = 0.35,
    mountain_target: float = 0.075,
    spice_target: float = 0.028,
) -> None:
    """Populate all non-protected tiles with natural Arrakis terrain hitting exact global shares:
    5-10% mountain, 30-40% sand (sand+dunes), ~2-4% low spice, remainder rock."""
    size = len(grid)
    total = size * size
    target_mtn = int(round(total * mountain_target))
    target_sand = int(round(total * sand_target))
    target_spice = int(round(total * spice_target))

    # 1. Seed natural rock shelves across the map
    num_shelves = max(8, (size // 12) * 3)
    for _ in range(num_shelves):
        cx = rng.randint(2, size - 3)
        cy = rng.randint(2, size - 3)
        r = max(2.5, size * (0.07 + rng.rand_float() * 0.09))
        stamp_blob(grid, cx, cy, r, r * (0.7 + 0.6 * rng.rand_float()), ROCK, rng, protected_rock)

    # Adjust rock/sand ratio cleanly using organic edge growth or erosion
    def count_glyph(gs: Sequence[str]) -> int:
        s = set(gs)
        return sum(1 for row in grid for ch in row if ch in s)

    # First ensure we have at least enough sand to carve mountains + spice + sand_target
    want_non_rock = target_sand + target_mtn + target_spice
    cur_non_rock = count_glyph((SAND, DUNES, MOUNTAIN, SPICE))

    # If too much sand (too little rock), grow rock along rock edges
    while cur_non_rock > want_non_rock:
        ring = []
        for y in range(size):
            for x in range(size):
                if grid[y][x] == SAND and (x, y) not in protected_rock:
                    if any(0 <= x + dx < size and 0 <= y + dy < size and grid[y + dy][x + dx] == ROCK
                           for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                        ring.append((x, y))
        if not ring:
            break
        need = cur_non_rock - want_non_rock
        step = max(1, len(ring) // need)
        picks = ring if len(ring) <= need else [ring[i] for i in range(0, len(ring), step)][:need]
        for x, y in picks:
            grid[y][x] = ROCK
            cur_non_rock -= 1

    # If too little sand (too much rock), erode unprotected rock from sand edges
    while cur_non_rock < want_non_rock:
        ring = []
        for y in range(size):
            for x in range(size):
                if grid[y][x] == ROCK and (x, y) not in protected_rock:
                    if any(0 <= x + dx < size and 0 <= y + dy < size and grid[y + dy][x + dx] != ROCK
                           for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                        ring.append((x, y))
        if not ring:
            # Fallback: open sand pockets away from protected tiles
            candidates = [(x, y) for y in range(size) for x in range(size)
                          if grid[y][x] == ROCK and (x, y) not in protected_rock]
            if not candidates:
                break
            cx, cy = rng.choice(candidates)
            stamp_blob(grid, cx, cy, max(2.0, size * 0.06), max(2.0, size * 0.06), SAND, rng, protected_rock)
            cur_non_rock = count_glyph((SAND, DUNES, MOUNTAIN, SPICE))
            continue
        need = want_non_rock - cur_non_rock
        step = max(1, len(ring) // need)
        picks = ring if len(ring) <= need else [ring[i] for i in range(0, len(ring), step)][:need]
        for x, y in picks:
            grid[y][x] = SAND
            cur_non_rock += 1

    # 2. Place organic mountain ridges (5-10% of map), keeping all start points connected
    mtn_attempts = 0
    cur_mtn = count_glyph((MOUNTAIN,))
    while cur_mtn < target_mtn and mtn_attempts < 250:
        mtn_attempts += 1
        cx = rng.randint(1, size - 2)
        cy = rng.randint(1, size - 2)
        if (cx, cy) in protected_rock:
            continue
        rx = max(1.5, size * (0.03 + rng.rand_float() * 0.045))
        ry = max(1.5, size * (0.03 + rng.rand_float() * 0.045))
        stamp_blob(grid, cx, cy, rx, ry, MOUNTAIN, rng, protected_rock)
        cur_mtn = count_glyph((MOUNTAIN,))

    # Ensure every start is passably connected
    if not all_connected(grid, connect_points):
        for pt in connect_points[1:]:
            carve_pass(grid, connect_points[0], pt)

    # Trim excess mountains cleanly from edges if above 9.2%
    max_mtn = int(total * 0.092)
    cur_mtn = count_glyph((MOUNTAIN,))
    while cur_mtn > max_mtn:
        edge = [
            (x, y) for y in range(size) for x in range(size)
            if grid[y][x] == MOUNTAIN
            and any(0 <= x + dx < size and 0 <= y + dy < size and grid[y + dy][x + dx] != MOUNTAIN
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        ]
        if not edge:
            break
        excess = cur_mtn - max_mtn
        step = max(1, len(edge) // excess)
        picks = edge if len(edge) <= excess else [edge[i] for i in range(0, len(edge), step)][:excess]
        for x, y in picks:
            grid[y][x] = ROCK
            cur_mtn -= 1

    # Re-ensure sand share is squarely in [32%, 38%] after mountain placement
    cur_sand = count_glyph((SAND, DUNES))
    lo_sand, hi_sand = int(total * 0.32), int(total * 0.38)
    while cur_sand < lo_sand:
        ring = [
            (x, y) for y in range(size) for x in range(size)
            if grid[y][x] == ROCK and (x, y) not in protected_rock
            and any(0 <= x + dx < size and 0 <= y + dy < size and grid[y + dy][x + dx] in (SAND, DUNES)
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        ]
        if not ring:
            break
        need = lo_sand - cur_sand
        step = max(1, len(ring) // need)
        picks = ring if len(ring) <= need else [ring[i] for i in range(0, len(ring), step)][:need]
        for x, y in picks:
            grid[y][x] = SAND
            cur_sand += 1
    while cur_sand > hi_sand:
        ring = [
            (x, y) for y in range(size) for x in range(size)
            if grid[y][x] == SAND and (x, y) not in protected_rock
            and any(0 <= x + dx < size and 0 <= y + dy < size and grid[y + dy][x + dx] == ROCK
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        ]
        if not ring:
            break
        excess = cur_sand - hi_sand
        step = max(1, len(ring) // excess)
        picks = ring if len(ring) <= excess else [ring[i] for i in range(0, len(ring), step)][:excess]
        for x, y in picks:
            grid[y][x] = ROCK
            cur_sand -= 1

    # 3. Low spice patches on open sand (2-4% of map)
    sand_tiles = [(x, y) for y in range(size) for x in range(size) if grid[y][x] == SAND]
    cur_spice = 0
    spice_attempts = 0
    while cur_spice < target_spice and sand_tiles and spice_attempts < 120:
        spice_attempts += 1
        cx, cy = rng.choice(sand_tiles)
        r = max(1.5, min(6.0, size * (0.025 + rng.rand_float() * 0.025)))
        stamp_blob(grid, cx, cy, r, r, SPICE, rng, protected_rock, only_on={SAND})
        cur_spice = count_glyph((SPICE,))

    # Trim spice if over 4.2%
    max_spice = int(total * 0.042)
    while cur_spice > max_spice:
        edge = [
            (x, y) for y in range(size) for x in range(size)
            if grid[y][x] == SPICE
            and any(0 <= x + dx < size and 0 <= y + dy < size and grid[y + dy][x + dx] != SPICE
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
        ]
        if not edge:
            break
        excess = cur_spice - max_spice
        step = max(1, len(edge) // excess)
        picks = edge if len(edge) <= excess else [edge[i] for i in range(0, len(edge), step)][:excess]
        for x, y in picks:
            grid[y][x] = SAND
            cur_spice -= 1

    # Add subtle dunes on ~15% of open sand for visual texture (still counts as sand)
    for _ in range(max(4, size // 8)):
        if not sand_tiles:
            break
        cx, cy = rng.choice(sand_tiles)
        r = max(1.5, size * 0.035)
        stamp_blob(grid, cx, cy, r, r, DUNES, rng, protected_rock, only_on={SAND})


# ---------------------------------------------------------------------------
# Build-from-scratch mission builder
# ---------------------------------------------------------------------------

def ring_start_positions(size: int, players: int) -> List[Tuple[int, int]]:
    margin = max(4, min(14, size // 7))
    cx = (size - 2) / 2.0
    cy = (size - 2) / 2.0
    radius = (size / 2.0) - margin
    pts: List[Tuple[int, int]] = []
    # Start Atreides in NW (-135 deg) and distribute enemies evenly around the ring
    for i in range(players):
        angle = -3.0 * math.pi / 4.0 + (math.tau * i) / players
        x = int(round(cx + radius * math.cos(angle)))
        y = int(round(cy + radius * math.sin(angle)))
        x = max(margin, min(size - margin - 2, x))
        y = max(margin, min(size - margin - 2, y))
        pts.append((x, y))
    return pts


def build_scratch_mission(spec: MissionSpec) -> str:
    size = spec.size
    rng = Rng(spec.seed)
    houses = [PLAYER_HOUSE, *(spec.enemies or ENEMY_ORDER[: spec.players - 1])]
    starts = ring_start_positions(size, spec.players)

    grid = [[SAND for _ in range(size)] for _ in range(size)]
    protected_rock: Set[Tuple[int, int]] = set()
    shelf_r = max(4, min(16, int(size * 0.14)))
    for sx, sy in starts:
        for dy in range(-shelf_r, shelf_r + 2):
            for dx in range(-shelf_r, shelf_r + 2):
                nx, ny = sx + dx, sy + dy
                if 0 <= nx < size and 0 <= ny < size and dx * dx + dy * dy <= shelf_r * shelf_r:
                    grid[ny][nx] = ROCK
                    if dx * dx + dy * dy <= (max(3, shelf_r - 1)) ** 2:
                        protected_rock.add((nx, ny))

    fill_natural_terrain(grid, protected_rock, starts, rng)

    # Verify exact terrain ratios
    counts = Counter(ch for row in grid for ch in row)
    total = size * size
    mtn_pct = 100.0 * counts[MOUNTAIN] / total
    sand_pct = 100.0 * (counts[SAND] + counts[DUNES]) / total
    spice_pct = 100.0 * counts[SPICE] / total
    rock_pct = 100.0 * counts[ROCK] / total
    assert 5.0 <= mtn_pct <= 10.0, f"M{spec.number:02d} mountain {mtn_pct:.1f}% out of [5, 10]%"
    assert 30.0 <= sand_pct <= 40.0, f"M{spec.number:02d} sand {sand_pct:.1f}% out of [30, 40]%"
    assert 1.0 <= spice_pct <= 5.0, f"M{spec.number:02d} spice {spice_pct:.1f}% not low"
    assert all_connected(grid, starts), f"M{spec.number:02d} starts not passably connected!"

    structures: List[Tuple[str, str, int, int, Optional[int]]] = []
    for house, (sx, sy) in zip(houses, starts):
        structures.append((house, "Const Yard", sx, sy, None))

    print(
        f"DCITY_M{spec.number:02d}.INI (Build {size}x{size}, {spec.players}P): "
        f"rock={rock_pct:.1f}% sand={sand_pct:.1f}% mtn={mtn_pct:.1f}% spice={spice_pct:.1f}%"
    )
    return render_ini(
        spec=spec,
        grid=grid,
        houses=houses,
        credits_by_house={h: 5000 if i <= ALLIES[spec.number] else BUILD_ENEMY_CREDITS.get(spec.number, 5000)
                          for i, h in enumerate(houses)},
        allies=houses[1: 1 + ALLIES[spec.number]],
        structures=structures,
        roads=[],
        choam=SCRATCH_CHOAM,
        research=True,
        strict_choam=False,
    )


# ---------------------------------------------------------------------------
# Street Fight urban block templates (SimCity-equilibrium verified!)
# ---------------------------------------------------------------------------

def verify_city_balance(name: str, structs: List[Tuple[str, int, int, Optional[int]]],
                        roads: Set[Tuple[int, int]], w: int, h: int) -> None:
    counts = Counter(s[0] for s in structs)
    assert counts["Const Yard"] == 1
    assert counts["Starport"] == 1
    assert counts["Stadium"] == 1
    assert counts["Repair"] == 1
    assert counts["Nuclear"] >= 1
    assert counts["Police Station"] >= 4
    assert counts["R-Turret"] >= 4

    # Power surplus at max L3
    produced = sum(-POWER_DRAW[s[0]] for s in structs if POWER_DRAW.get(s[0], 0) < 0)
    max_draw = sum(max(0, POWER_DRAW.get(s[0], 0)) + ZONE_POWER_L3.get(s[0], 0) for s in structs)
    assert max_draw <= produced, f"{name}: max L3 power draw {max_draw} > produced {produced}"

    # SimCity R/C/I demand equilibrium check at both L2 and L3 (no Airport -> comPop <= 100)
    dune_r_norm = (counts["Barracks"] + counts["WOR"]) * 5
    dune_i_pop = (
        counts["Const Yard"] * 4
        + counts["Starport"] * 4
        + counts["Repair"] * 3
        + counts["Spice Silo"] * 1
        + counts["Light Fctry"] * 1
    )
    for label, rw, cw, iw in (("L2", 3, 3, 3), ("L3", 5, 5, 4)):
        norm_r = counts["Residential Zone"] * rw + dune_r_norm
        com_p = counts["Commercial Zone"] * cw
        ind_p = counts["Industrial Zone"] * iw + dune_i_pop
        jobs = com_p + ind_p
        emp = jobs / norm_r
        res_ratio = min(2.0, 1.0 + (emp - 1.0) + 0.02)
        labor = min(1.3, norm_r / jobs)
        com_ratio = min(2.0, ((norm_r + com_p + ind_p) / 3.7) * labor / com_p)
        ind_ratio = min(2.0, labor * 1.2)
        rd = int((res_ratio - 1.0) * 600)
        cd = int((com_ratio - 1.0) * 600)
        id_ = int((ind_ratio - 1.0) * 600)
        assert com_p <= 100, f"{name} {label}: comPop {com_p} > 100 without Airport"
        assert rd > 0 and cd > 0 and id_ > 0, f"{name} {label}: negative demand R={rd} C={cd} I={id_}"

    # Verify 100% tile coverage of the urban block
    occ: Set[Tuple[int, int]] = set(roads)
    for sname, sx, sy, _ in structs:
        fw, fh = FOOTPRINT[sname]
        for dy in range(fh):
            for dx in range(fw):
                pt = (sx + dx, sy + dy)
                assert 0 <= pt[0] < w and 0 <= pt[1] < h, f"{name}: OOB {sname} at {pt}"
                assert pt not in occ, f"{name}: overlap at {pt} by {sname}"
                occ.add(pt)
    assert len(occ) == w * h, f"{name}: covered {len(occ)}/{w*h} tiles"


def build_template_32x16() -> Tuple[List[Tuple[str, int, int, Optional[int]]], Set[Tuple[int, int]]]:
    """32x16 urban half for Mission 2 (32x32 2P Street Fight). 19 R / 7 C / 14 I, 100% coverage."""
    W, H = 32, 16
    x_roads = {4, 9, 14, 15, 20, 25, 26, 29}
    y_roads = {4, 9, 12, 13}
    structs: List[Tuple[str, int, int, Optional[int]]] = []
    roads: Set[Tuple[int, int]] = set()
    for y in range(H):
        for x in range(W):
            if x in x_roads or y in y_roads:
                roads.add((x, y))

    # Special 4x4 blocks: (0,0) Repair, (5,0) Starport, (10,0) Nuclear, (16,0) Stadium, (10,5) CY+4T
    structs.append(("Repair", 0, 1, None))
    for x in range(0, 4):
        roads.add((x, 0))
        roads.add((x, 3))
    roads.update({(3, 1), (3, 2)})

    structs.append(("Starport", 5, 0, None))
    for x in range(5, 8):
        roads.add((x, 3))
    for y in range(0, 3):
        roads.add((8, y))
    structs.append(("R-Turret", 8, 3, None))

    structs.append(("Nuclear", 10, 0, None))
    for y in range(0, 3):
        roads.add((13, y))
    for x in range(10, 13):
        structs.append(("Park", x, 3, None))
    structs.append(("R-Turret", 13, 3, None))

    structs.append(("Stadium", 16, 0, None))
    for x in range(16, 19):
        structs.append(("Park", x, 3, None))
    for y in range(0, 3):
        structs.append(("Park", 19, y, None))
    structs.append(("R-Turret", 19, 3, None))

    structs.append(("Const Yard", 11, 6, None))
    for tx, ty in ((10, 5), (13, 5), (10, 8), (13, 8)):
        structs.append(("R-Turret", tx, ty, None))
    for rx, ry in ((11, 5), (12, 5), (10, 6), (10, 7), (13, 6), (13, 7), (11, 8), (12, 8)):
        roads.add((rx, ry))

    special_cells = {
        (x, y) for bx, by in ((0, 0), (5, 0), (10, 0), (16, 0), (10, 5))
        for x in (bx, bx + 2) for y in (by, by + 2)
    }
    fixed_2x2: Dict[Tuple[int, int], str] = {
        (0, 5): "Windtrap",
        (5, 5): "Spice Silo",
        (21, 5): "Spice Silo",
        (16, 5): "Light Fctry",
        (16, 7): "WOR",
        (18, 7): "Barracks",
        (2, 7): "Police Station",
        (7, 7): "Police Station",
        (21, 2): "Police Station",
        (27, 7): "Police Station",
        (7, 10): "Park2x2",
        (18, 5): "Park2x2",
    }

    # Remaining 40 2x2 slots -> 19 R / 7 C / 14 I (clean industrial parks on east & far-west edges)
    ind_slots = {
        (21, 0), (23, 0), (23, 2), (27, 0), (27, 2), (30, 0), (30, 2),
        (30, 5), (30, 7), (30, 10), (30, 14), (0, 7), (0, 10), (0, 14),
    }
    com_slots = {
        (5, 10), (10, 10), (16, 10), (21, 7), (23, 7), (27, 10), (27, 14),
    }

    x_origins = [0, 2, 5, 7, 10, 12, 16, 18, 21, 23, 27, 30]
    y_origins = [0, 2, 5, 7, 10, 14]
    for y in y_origins:
        for x in x_origins:
            if (x, y) in special_cells:
                continue
            if (x, y) in fixed_2x2:
                kind = fixed_2x2[(x, y)]
                if kind == "Park2x2":
                    for dy in range(2):
                        for dx in range(2):
                            structs.append(("Park", x + dx, y + dy, None))
                else:
                    structs.append((kind, x, y, None))
            elif (x, y) in ind_slots:
                structs.append(("Industrial Zone", x, y, 2))
            elif (x, y) in com_slots:
                structs.append(("Commercial Zone", x, y, 2))
            else:
                structs.append(("Residential Zone", x, y, 3 if y <= 10 else 2))

    verify_city_balance("32x16", structs, roads, W, H)
    return structs, roads


def build_template_48x16() -> Tuple[List[Tuple[str, int, int, Optional[int]]], Set[Tuple[int, int]]]:
    """48x16 urban strip for Mission 4 (48x48 3P Street Fight). 28 R / 13 C / 21 I, 100% coverage."""
    W, H = 48, 16
    x_roads = {4, 9, 14, 15, 20, 25, 26, 31, 36, 37, 42, 45}
    y_roads = {4, 9, 12, 13}
    structs: List[Tuple[str, int, int, Optional[int]]] = []
    roads: Set[Tuple[int, int]] = set()
    for y in range(H):
        for x in range(W):
            if x in x_roads or y in y_roads:
                roads.add((x, y))

    # Special 4x4 blocks:
    # (0,0) Repair, (5,0) Starport, (10,0) Nuclear #1, (21,0) Stadium, (32,0) Nuclear #2, (16,5) CY+4T
    structs.append(("Repair", 0, 1, None))
    for x in range(0, 4):
        roads.add((x, 0))
        roads.add((x, 3))
    roads.update({(3, 1), (3, 2)})

    structs.append(("Starport", 5, 0, None))
    for x in range(5, 8):
        roads.add((x, 3))
    for y in range(0, 3):
        roads.add((8, y))
    structs.append(("R-Turret", 8, 3, None))

    structs.append(("Nuclear", 10, 0, None))
    for y in range(0, 3):
        roads.add((13, y))
    for x in range(10, 13):
        structs.append(("Park", x, 3, None))
    structs.append(("R-Turret", 13, 3, None))

    structs.append(("Stadium", 21, 0, None))
    for x in range(21, 24):
        structs.append(("Park", x, 3, None))
    for y in range(0, 3):
        structs.append(("Park", 24, y, None))
    structs.append(("R-Turret", 24, 3, None))

    structs.append(("Nuclear", 32, 0, None))
    for y in range(0, 3):
        roads.add((35, y))
    for x in range(32, 35):
        structs.append(("Park", x, 3, None))
    structs.append(("R-Turret", 35, 3, None))

    structs.append(("Const Yard", 17, 6, None))
    for tx, ty in ((16, 5), (19, 5), (16, 8), (19, 8)):
        structs.append(("R-Turret", tx, ty, None))
    for rx, ry in ((17, 5), (18, 5), (16, 6), (16, 7), (19, 6), (19, 7), (17, 8), (18, 8)):
        roads.add((rx, ry))

    special_cells = {
        (x, y) for bx, by in ((0, 0), (5, 0), (10, 0), (21, 0), (32, 0), (16, 5))
        for x in (bx, bx + 2) for y in (by, by + 2)
    }
    fixed_2x2: Dict[Tuple[int, int], str] = {
        (16, 0): "Windtrap",
        (27, 0): "Windtrap",
        (5, 5): "Spice Silo",
        (10, 5): "Spice Silo",
        (27, 5): "Spice Silo",
        (32, 5): "Spice Silo",
        (21, 5): "Light Fctry",
        (29, 5): "Light Fctry",
        (21, 7): "WOR",
        (23, 7): "WOR",
        (12, 7): "Barracks",
        (27, 7): "Barracks",
        (2, 7): "Police Station",
        (10, 7): "Police Station",
        (18, 2): "Police Station",
        (29, 2): "Police Station",
        (38, 7): "Police Station",
        (43, 7): "Police Station",
        (7, 7): "Park2x2",
        (23, 5): "Park2x2",
        (34, 7): "Park2x2",
        (40, 5): "Park2x2",
    }

    # Remaining 62 2x2 slots -> 28 R / 13 C / 21 I
    ind_slots = {
        (38, 0), (40, 0), (38, 2), (40, 2), (43, 0), (43, 2), (46, 0), (46, 2),
        (46, 5), (46, 7), (46, 10), (46, 14), (43, 5), (43, 10), (43, 14),
        (0, 5), (0, 7), (0, 10), (0, 14), (2, 5), (2, 10),
    }
    com_slots = {
        (5, 7), (5, 10), (10, 10), (16, 10), (21, 10), (27, 10), (32, 10),
        (38, 5), (38, 10), (40, 7), (40, 10), (34, 5), (40, 14),
    }

    x_origins = [0, 2, 5, 7, 10, 12, 16, 18, 21, 23, 27, 29, 32, 34, 38, 40, 43, 46]
    y_origins = [0, 2, 5, 7, 10, 14]
    for y in y_origins:
        for x in x_origins:
            if (x, y) in special_cells:
                continue
            if (x, y) in fixed_2x2:
                kind = fixed_2x2[(x, y)]
                if kind == "Park2x2":
                    for dy in range(2):
                        for dx in range(2):
                            structs.append(("Park", x + dx, y + dy, None))
                else:
                    structs.append((kind, x, y, None))
            elif (x, y) in ind_slots:
                structs.append(("Industrial Zone", x, y, 2))
            elif (x, y) in com_slots:
                structs.append(("Commercial Zone", x, y, 2))
            else:
                structs.append(("Residential Zone", x, y, 3 if y <= 10 else 2))

    verify_city_balance("48x16", structs, roads, W, H)
    return structs, roads


def build_template_32x32() -> Tuple[List[Tuple[str, int, int, Optional[int]]], Set[Tuple[int, int]]]:
    """Proven 32x32 SimCity-balanced Street Fight district (41 R / 18 C / 32 I, 14 R-Turrets,
    2 spread Nuclear Plants, Repair Yard, Starport, central Stadium, 8 Police Stations)."""
    QUAD = 32
    road_lines = {4, 9, 14, 15, 20, 25, 26, 29}
    bands = [(0, 4), (5, 4), (10, 4), (16, 4), (21, 4), (27, 2), (30, 2)]
    structs: List[Tuple[str, int, int, Optional[int]]] = []
    roads: Set[Tuple[int, int]] = set()
    for y in range(QUAD):
        for x in range(QUAD):
            if x in road_lines or y in road_lines:
                roads.add((x, y))

    # (0,0) Repair Yard (3x2) + U-shaped service apron
    structs.append(("Repair", 0, 1, None))
    for x in range(0, 4):
        roads.add((x, 0))
        roads.add((x, 3))
    roads.update({(3, 1), (3, 2)})

    # (1,0) Starport + apron + corner turret
    structs.append(("Starport", 5, 0, None))
    for x in range(5, 8):
        roads.add((x, 3))
    for y in range(0, 3):
        roads.add((8, y))
    structs.append(("R-Turret", 8, 3, None))

    # (0,1) Nuclear #1 + corner turret
    structs.append(("Nuclear", 0, 5, None))
    for x in range(0, 3):
        structs.append(("Park", x, 8, None))
    for y in range(5, 8):
        roads.add((3, y))
    structs.append(("R-Turret", 3, 8, None))

    # (3,0) Nuclear #2 (16+ tiles away) + corner turret
    structs.append(("Nuclear", 16, 0, None))
    for y in range(0, 3):
        roads.add((19, y))
    for x in range(16, 19):
        structs.append(("Park", x, 3, None))
    structs.append(("R-Turret", 19, 3, None))

    # (2,2) Const Yard + 4 corner turrets + road ring
    structs.append(("Const Yard", 11, 11, None))
    for tx, ty in ((10, 10), (13, 10), (10, 13), (13, 13)):
        structs.append(("R-Turret", tx, ty, None))
    for rx, ry in ((11, 10), (12, 10), (10, 11), (10, 12), (13, 11), (13, 12), (11, 13), (12, 13)):
        roads.add((rx, ry))

    # (3,2) Central Stadium + corner turret
    structs.append(("Stadium", 16, 10, None))
    for x in range(16, 19):
        structs.append(("Park", x, 13, None))
    for y in range(10, 13):
        structs.append(("Park", 19, y, None))
    structs.append(("R-Turret", 19, 13, None))

    special_blocks = {(0, 0), (1, 0), (0, 1), (3, 0), (2, 2), (3, 2)}
    cell_coords = [0, 2, 5, 7, 10, 12, 16, 18, 21, 23, 27, 30]
    coord_to_band = {}
    for bi, (start, width) in enumerate(bands):
        for off in range(0, width, 2):
            coord_to_band[start + off] = bi

    fixed_2x2: Dict[Tuple[int, int], str] = {
        (10, 0): "Windtrap",
        (0, 10): "Windtrap",
        (10, 5): "Spice Silo",
        (5, 10): "Spice Silo",
        (5, 5): "Spice Silo",
        (2, 18): "Spice Silo",
        (21, 10): "Light Fctry",
        (10, 21): "Light Fctry",
        (18, 16): "WOR",
        (16, 18): "WOR",
        (23, 12): "Barracks",
        (12, 23): "Barracks",
        (12, 2): "Police Station",
        (2, 12): "Police Station",
        (21, 7): "Police Station",
        (7, 21): "Police Station",
        (27, 2): "Police Station",
        (2, 27): "Police Station",
        (21, 21): "Police Station",
        (27, 27): "Police Station",
        (2, 16): "Park2x2",
        (7, 7): "Park2x2",
        (12, 7): "Park2x2",
        (7, 12): "Park2x2",
        (27, 10): "Park2x2",
        (10, 27): "Park2x2",
        (21, 18): "TurretEast",
        (18, 21): "TurretSouth",
        (16, 16): "TurretDiag",
    }

    def zone_for(x: int, y: int) -> Tuple[str, int]:
        a, b = min(x, y), max(x, y)
        if a <= 5 and b >= 21:
            return ("Industrial Zone", 2)
        if a == 0 and b in (16, 18):
            return ("Industrial Zone", 2)
        if a == 2 and b == 18:
            return ("Industrial Zone", 2)
        if a == 7 and b in (27, 30):
            return ("Industrial Zone", 2)
        if a in (10, 16) and b == 30:
            return ("Industrial Zone", 2)
        if (x, y) in ((30, 30), (27, 27), (23, 23), (18, 18)):
            return ("Commercial Zone", 2)
        if a == 7 and b in (18, 21):
            return ("Commercial Zone", 2)
        if a == 12 and b in (16, 21, 27):
            return ("Commercial Zone", 2)
        if a == 16 and b in (21, 23, 27):
            return ("Commercial Zone", 2)
        if a == 18 and b == 23:
            return ("Commercial Zone", 2)
        return ("Residential Zone", 3 if (a >= 7 and b <= 23) else 2)

    for y in cell_coords:
        for x in cell_coords:
            if (coord_to_band[x], coord_to_band[y]) in special_blocks:
                continue
            if (x, y) in fixed_2x2:
                kind = fixed_2x2[(x, y)]
                if kind == "Park2x2":
                    for dy in range(2):
                        for dx in range(2):
                            structs.append(("Park", x + dx, y + dy, None))
                elif kind == "TurretEast":
                    structs.extend([("Park", x, y, None), ("Park", x, y + 1, None),
                                    ("R-Turret", x + 1, y, None), ("R-Turret", x + 1, y + 1, None)])
                elif kind == "TurretSouth":
                    structs.extend([("Park", x, y, None), ("Park", x + 1, y, None),
                                    ("R-Turret", x, y + 1, None), ("R-Turret", x + 1, y + 1, None)])
                elif kind == "TurretDiag":
                    roads.add((x, y))
                    structs.extend([("R-Turret", x + 1, y, None), ("R-Turret", x, y + 1, None)])
                    roads.add((x + 1, y + 1))
                else:
                    structs.append((kind, x, y, None))
            else:
                zname, zlvl = zone_for(x, y)
                structs.append((zname, x, y, zlvl))

    verify_city_balance("32x32", structs, roads, QUAD, QUAD)
    return structs, roads


def stamp_city_block(
    owner: str,
    structs: List[Tuple[str, int, int, Optional[int]]],
    roads: Set[Tuple[int, int]],
    w: int,
    h: int,
    ox: int,
    oy: int,
    flip_x: bool,
    flip_y: bool,
    out_structs: List[Tuple[str, str, int, int, Optional[int]]],
    out_roads: List[Tuple[str, int, int]],
    grid: List[List[str]],
    protected_rock: Set[Tuple[int, int]],
) -> Tuple[int, int]:
    """Stamp a pre-built urban block at (ox, oy) with optional mirroring. Returns CY coord."""
    cy_pos = (ox + w // 2, oy + h // 2)
    for dy in range(h):
        for dx in range(w):
            grid[oy + dy][ox + dx] = ROCK
            protected_rock.add((ox + dx, oy + dy))
    for sname, sx, sy, lvl in structs:
        fw, fh = FOOTPRINT[sname]
        tx = ox + (w - sx - fw if flip_x else sx)
        ty = oy + (h - sy - fh if flip_y else sy)
        out_structs.append((owner, sname, tx, ty, lvl))
        if sname == "Const Yard":
            cy_pos = (tx, ty)
    for rx, ry in sorted(roads):
        tx = ox + (w - 1 - rx if flip_x else rx)
        ty = oy + (h - 1 - ry if flip_y else ry)
        out_roads.append((owner, tx, ty))
    return cy_pos


def build_street_fight_mission(spec: MissionSpec) -> str:
    size = spec.size
    rng = Rng(spec.seed)
    houses = [PLAYER_HOUSE] + ENEMY_ORDER[: spec.players - 1]
    grid = [[ROCK if size <= 64 else SAND for _ in range(size)] for _ in range(size)]
    protected_rock: Set[Tuple[int, int]] = set()
    all_structs: List[Tuple[str, str, int, int, Optional[int]]] = []
    all_roads: List[Tuple[str, int, int]] = []
    cy_points: List[Tuple[int, int]] = []

    if size == 32 and spec.players == 2:
        t_structs, t_roads = build_template_32x16()
        placements = [
            (houses[0], 0, 0, False, False),
            (houses[1], 0, 16, False, True),
        ]
        tw, th = 32, 16
    elif size == 48 and spec.players == 3:
        t_structs, t_roads = build_template_48x16()
        placements = [
            (houses[0], 0, 0, False, False),
            (houses[1], 0, 16, False, True),
            (houses[2], 0, 32, False, False),
        ]
        tw, th = 48, 16
    else:
        t_structs, t_roads = build_template_32x32()
        tw, th = 32, 32
        if size == 64 and spec.players == 4:
            placements = [
                (houses[0], 0, 0, False, False),
                (houses[1], 32, 0, True, False),
                (houses[2], 0, 32, False, True),
                (houses[3], 32, 32, True, True),
            ]
        elif size == 96 and spec.players == 5:
            # 5 contiguous 32x32 districts in a cross cluster (enemy walls flush against Atreides!)
            placements = [
                (houses[0], 32, 0, False, False),
                (houses[1], 32, 32, False, True),
                (houses[2], 0, 32, False, False),
                (houses[3], 64, 32, True, False),
                (houses[4], 32, 64, True, True),
            ]
        elif size == 128 and spec.players == 6:
            # 3x2 contiguous 96x64 megacity centered at (16, 32)
            placements = [
                (houses[0], 16, 32, False, False),
                (houses[1], 48, 32, True, False),
                (houses[2], 80, 32, True, False),
                (houses[3], 16, 64, False, True),
                (houses[4], 48, 64, True, True),
                (houses[5], 80, 64, True, True),
            ]
        elif size == 192 and spec.players == 7:
            # 7 contiguous 32x32 districts centered in 192x192
            placements = [
                (houses[0], 48, 48, False, False),
                (houses[1], 80, 48, True, False),
                (houses[2], 112, 48, True, False),
                (houses[3], 48, 80, False, True),
                (houses[4], 80, 80, True, True),
                (houses[5], 112, 80, True, True),
                (houses[6], 80, 112, False, True),
            ]
        elif size == 256 and spec.players == 8:
            # 4x2 contiguous 128x64 imperial megacity centered at (64, 96)
            placements = [
                (houses[0], 64, 96, False, False),
                (houses[1], 96, 96, True, False),
                (houses[2], 128, 96, False, False),
                (houses[3], 160, 96, True, False),
                (houses[4], 64, 128, False, True),
                (houses[5], 96, 128, True, True),
                (houses[6], 128, 128, False, True),
                (houses[7], 160, 128, True, True),
            ]
        else:
            raise ValueError(f"Unsupported street fight layout: {size}x{size}, {spec.players}P")

    enemy_structs = weaken_enemy_block(t_structs)
    friends = [PLAYER_HOUSE] + houses[1: 1 + ALLIES[spec.number]]
    for owner, ox, oy, fx, fy in placements:
        cy = stamp_city_block(
            owner, t_structs if owner == PLAYER_HOUSE or (owner not in friends and spec.number in FULL_ENEMY_DISTRICTS)
            else enemy_structs, t_roads, tw, th, ox, oy, fx, fy,
            all_structs, all_roads, grid, protected_rock,
        )
        cy_points.append(cy)

    # Larger street-fight maps (>= 96x96) surround the contiguous megacity with Arrakis terrain
    if size >= 96:
        fill_natural_terrain(grid, protected_rock, cy_points, rng)

    counts = Counter(ch for row in grid for ch in row)
    total = size * size
    print(
        f"DCITY_M{spec.number:02d}.INI (StreetFight {size}x{size}, {spec.players}P): "
        f"{len(all_structs)} structures, {len(all_roads)} roads, "
        f"rock={100*counts[ROCK]/total:.1f}% sand={100*(counts[SAND]+counts[DUNES])/total:.1f}% "
        f"mtn={100*counts[MOUNTAIN]/total:.1f}% spice={100*counts[SPICE]/total:.1f}%"
    )
    return render_ini(
        spec=spec,
        grid=grid,
        houses=houses,
        credits_by_house={h: 5000 if h in friends and h != PLAYER_HOUSE
                          else STREET_CREDITS.get(spec.number, (5000, 5000))[h != PLAYER_HOUSE] for h in houses},
        allies=friends[1:],
        structures=all_structs,
        roads=all_roads,
        choam=ALL_STARPORT_CHOAM,
        research=False,
        strict_choam=True,
    )


# ---------------------------------------------------------------------------
# INI serialization
# ---------------------------------------------------------------------------

def weaken_enemy_block(
    structs: List[Tuple[str, int, int, Optional[int]]],
) -> List[Tuple[str, int, int, Optional[int]]]:
    """An enemy district: one Light Factory, WOR and Barracks, every other Rocket Turret, and
    zones one level lower. Removed buildings become park, so the block stays fully occupied."""
    out: List[Tuple[str, int, int, Optional[int]]] = []
    seen: Counter = Counter()
    for sname, x, y, lvl in structs:
        seen[sname] += 1
        drop = (sname in ("Light Fctry", "WOR", "Barracks") and seen[sname] > 1) \
            or (sname == "R-Turret" and seen[sname] % 2 == 0)
        if drop:
            fw, fh = FOOTPRINT[sname]
            out.extend(("Park", x + dx, y + dy, None) for dy in range(fh) for dx in range(fw))
        elif sname.endswith(" Zone") and lvl is not None:
            out.append((sname, x, y, max(1, lvl - 1)))
        else:
            out.append((sname, x, y, lvl))
    return out


def render_ini(
    spec: MissionSpec,
    grid: List[List[str]],
    houses: Sequence[str],
    credits_by_house: Dict[str, int],
    allies: Sequence[str],
    structures: Sequence[Tuple[str, str, int, int, Optional[int]]],
    roads: Sequence[Tuple[str, int, int]],
    choam: Sequence[Tuple[str, int]],
    research: bool,
    strict_choam: bool,
) -> str:
    size = spec.size
    lines: List[str] = [
        f"; DuneCity campaign, mission {spec.number}: {spec.title}.",
        f"; Mode: {spec.mode} | Size: {size}x{size} | Players: {spec.players} "
        f"(Atreides and {len(allies)} allies vs {spec.players - 1 - len(allies)} enemies).",
        "; Generated by scripts/gen_city_campaign.py -- do not hand-edit.",
        "",
        "[BASIC]",
        "Version=2",
        "License=CC-BY-SA",
        "Author=DuneCity",
        f"TechLevel={spec.tech}",
        f"Research={'true' if research else 'false'}",
        f"StrictChoam={'true' if strict_choam else 'false'}",
        "WinFlags=11",
        "LoseFlags=1",
        "LosePicture=LOSTBILD.WSA",
        "WinPicture=WIN1.WSA",
        "BriefPicture=ATTACK.WSA",
        "TimeOut=90",
        "",
        "[MAP]",
        f"SizeX={size}",
        f"SizeY={size}",
    ]
    for y, row in enumerate(grid):
        lines.append(f"{y:03d}={''.join(row)}")
    lines.append("")

    alliance = ENEMY_ALLIANCE_SIZE.get(spec.number)
    for i, h in enumerate(houses, 1):
        nth_enemy = i - 2 - len(allies)
        brain = ("Human" if h == PLAYER_HOUSE else "Team1" if h in allies
                 else f"Team{i - nth_enemy % alliance}" if alliance else "Team2")
        lines.extend([
            f"[{h}]",
            "Quota=0",
            f"Credits={credits_by_house[h]}",
            f"Brain={brain}",
            "",
        ])

    lines.append("[CHOAM]")
    for unit, qty in choam:
        lines.append(f"{unit}={qty}")
    lines.append("")

    lines.append("[STRUCTURES]")
    sid = 0
    for owner, sname, x, y, lvl in structures:
        pos = y * size + x
        if lvl is not None:
            lines.append(f"ID{sid:04d}={owner},{sname},256,{pos},{lvl}")
        else:
            lines.append(f"ID{sid:04d}={owner},{sname},256,{pos}")
        sid += 1
    # The loader lays roads only from GEN lines; an ID line places nothing.
    for owner, x, y in roads:
        lines.append(f"GEN{y * size + x}={owner},Road")
    lines.append("")

    lines.append("[UNITS]")
    lines.append("")

    if spec.grace_minutes > 0:
        lines.extend([
            "[EVENTS]",
            f"FirstEnemyAttack={spec.grace_minutes}",
            "",
        ])

    lines.extend([
        "[BRIEFING]",
        f"Name={spec.title}",
        f"Text={spec.briefing}"
        + (f" Allies: {', '.join(allies)} fight beside you." if allies else "")
        + " After 90 minutes the side with the largest city wins.",
        f"Win={spec.win}",
        f"Lose={spec.lose}",
        "",
    ])
    return "\n".join(lines) + "\n"


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for spec in MISSIONS:
        text = build_scratch_mission(spec) if spec.mode == "build" else build_street_fight_mission(spec)
        path = OUT_DIR / f"DCITY_M{spec.number:02d}.INI"
        path.write_text(text, encoding="utf-8")


if __name__ == "__main__":
    main()
