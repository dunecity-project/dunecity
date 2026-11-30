# Land value: each house's own cities (protocol 258, 2026-11-30)

`quantbot_redevelop_low_save` failed one line after protocol 255: "... and more land value", raised
in 0 of 2 relocation reads. House 0's move of an Industrial zone from (147,145) to (128,122) took
its 42 lots from 4110 to 1912, and house 4's first move took its 17 lots from 2518 to 2220, with
pollution falling in both. The AI-side fix (b1ee0bed5, predicting the centre shift) did not change
those reads and was not landed.

## Why

The base term of those lots fell, not pollution, crime or enemies. With the Micropolis Land Value
rule a block's distance term is measured to its city's centre, and the city was every developed
block touching it, whoever owned it. Diagnostic commits on e82e9bae9 (never landed) logged the lots'
city over time (`20261130T143648-lvc-probe-f0de6c`) and the contacts joining it
(`20261130T144812-lvc-probe2-1aae93`); both replayed the red run exactly (same orders, cycles and reads).

| | own blocks only | whole city at the order | whole city at the read |
|---|---|---|---|
| house 0 lot (147,150) | 1,310 blocks, centre (153,155), 13 tiles, steady | house 0's zones only, centre (153,156), 13 tiles | 6,962 blocks of houses 0, 1, 4, 5, 6, centre (96,96), 104 tiles |
| house 4 lot (73,131) | 2,523 blocks, centre (44,122), 36 tiles, steady | houses 0, 1 and 4, centre (81,133), 12 tiles | 6,879 blocks of houses 0, 1, 4, 5, 6, centre (96,96), 58 tiles |

What joined them was another house's blocks, never the house's own growth:

- House 0, cycle 107,952: its new roads beside the relocated zone, at blocks (128,120) and
  (126,122), touched house 6's road at (126,120), the only contacts into the 5,607-block rest of the
  city. Before that (101,868-107,640) house 0's city was its own; at the window's start it was joined
  through one ownerless road tile at (108,116).
- House 4, cycles 64,740 and 66,300: its blocks at (94,184)-(94,188) touched ownerless road tiles at
  (96,184)-(96,188), part of house 0's city; at 66,300, 59 cycles after the order, house 0's city
  joined house 6's.

Ownerless road tiles are the ring paved around every city building: it keeps the ground's owner,
none on bare rock (House.cpp).

## Model change

Micropolis simulates one city, its player's, and centres it on the centre of mass of every zone
(`micropolis.h:2052-2053` `cityCenterX/Y`; `scan.cpp:176-183` in `populationDensityScan`, "Find
Center of Mass for City"; `getCityCenterDistance`, `scan.cpp:392-409`). With several houses, that is
one city per house. `cityCentreDistances` (CityEffects.h), used by `runEffectsScans` and the
land-value audit, now builds each house's cities from its own developed blocks plus the ownerless
ones touching them, centred on that house's buildings only. A block in two houses' cities takes the
nearer centre; ownerless blocks no house's city reaches are cities of their own. With Micropolis Land
Value off nothing changes. Unconditional within that match rule, no new switch, no save change;
protocol 258. Not Stefan's rule: Main's assignment of 2026-11-30, which asked for the Micropolis
model.

A first version (9636fea8d) left ownerless blocks out of every house's city. Road rings then split
each house's city into pieces: both cross-platform goldens moved (f39391064c2c532c and
bfb3bad0c68c2980, the same on Linux, macOS and Windows, twice each) and in
`skirmish_generator_probe_city-redevelop` RoadLaneParks found 72 spare-lane tiles but no candidate,
so it never ordered (`20261130T144711-lvc-fix1-targeted-f78d3e`). It was not handed on.

## Results

| Check | Before (255, e82e9bae9) | After |
|---|---|---|
| relocation reads raised | 0 of 2 | 6 of 6 (6 moves, all cleaner) |
| house 0's 42-lot relocation read | 4110 → 1912 | 4130 → 5060 |
| blocks whose distance the rule changes, low save, switches off | - | 2,405 of 6,775 at the load; 5,400-5,500 of 6,900 once the cities had joined (mean distance 38 against 59) |
| `cross_platform_city_medium` / `_units_off` digests | d124851978f9ab8c / 1ee25c88e8d5ec14 | unchanged on aws-mel2, aws-mel4, Mac mini and PC, twice each: no repin |

Targeted set on the fix: 10/10 PASS (`20261130T150641-lvc-fix2-targeted-e23629`):
`quantbot_redevelop_low_save`, `skirmish_generator_probe_city-park` and `-city-redevelop`
(RoadLaneParks numbers identical to before), `quantbot_city_growth`, `quantbot_city_lessons`,
`quantbot_air-defense` x3, `save_compat_tests`, `dunelegacy_tests` (three new `cityCentreDistances`
cases). Goldens: `20261130T150642/150643-lvc-golden2-*`. Activation count: diagnostic run
`20261130T152057-lvc-activation-32534e`.

Not verified: other saves with touching cities, effects-scan time on the Mini performance gate,
and play on the Air. The clean-read acceptance approved for LauncherCentreAim (6945324d7) was not
needed and is not included.
