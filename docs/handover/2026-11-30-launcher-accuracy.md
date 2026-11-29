# Launcher accuracy: audit against Dune Dynasty, OpenDUNE and Dune Legacy; rockets aim at a building's centre (2026-11-30)

Stefan, 2026-11-30: "launcher missiles they just seem way less good compared to original dune legacy ones ... can
you double double check against dune dynasty and open dune". Launchers already "fire like dune dynasty" (his
earlier request). The audit found one unintended deviation from Dynasty and OpenDUNE: a rocket fired at a building
aimed at the nearest footprint tile (Dune Legacy's `getClosestCenterPoint`), while both originals aim at the
building's centre (`Tools_Index_GetTile`) and scatter from there.

## Change (protocol 255, unconditional, no save change)

Main's decision: fix it unconditionally, with no match option and no MOD19 bit. In `UnitBase::attack`, a
`Bullet_Rocket` or `Bullet_DRocket` (the Launcher's and the Deviator's rocket; in Tornie content also the Elite
Launcher and Gas Infantry, which fire the same rockets) fired at a structure aims at `getCenterPoint()`, the
building's true centre. This deliberately does not copy Dynasty's 3x2 quirk (its data aims at the third column).
Every other weapon, and every rocket at a unit or at ground, keeps its aim. The scatter, flight, arming distance,
blast, damage and cadence are unchanged.

## Results

`launcher_accuracy_probe` (new, headless nightly): 400 rockets per arm, target and range; time to kill is modelled
from each arm's own rockets and cadence and checked against real four-Launcher kill runs. Dynasty numbers come from
Dynasty's own C (`unit.c`, `map.c`, `UNIT.EMC`) in `tests/units/run-dynasty-launcher-reference.py`, 1,600 rockets
per case. The Legacy and 1.0.758 arms re-run their rocket code with the engine's own maths, because it is no
longer in the binary.

Hit rate, 9 tiles beyond the target's edge (6 tiles in brackets):

| Target | Before (nearest tile) | Now (centre) | Dynasty | Legacy 3f68ac17 | DuneCity 1.0.758 |
|---|---|---|---|---|---|
| Tank | 76% (84%) | 76% (84%), unchanged | 73% (87%) | 71% (75%) | 75% (0%) |
| Rocket Turret 1x1 | 22% (38%) | 22% (39%) | 22% (38%) | 78% (73%) | 85% (0%) |
| Windtrap 2x2 | 68% (76%) | **89% (92%)** | 89% (94%) | 94% (99%) | 96% (98%) |
| Heavy Factory 3x2 | 78% (84%) | **88% (93%)** | 67%* (75%*) | 96% (100%) | 96% (98%) |

\* Dynasty aims at a 3x2 building's third column. 1.0.758's rocket travels about 6.6 tiles before it can go off,
so it overshoots at 6 tiles.

Time for one Launcher to destroy a building at 9 tiles (modelled): Windtrap 19.4 s → 13.7 s, Heavy Factory
16.0 s → 13.9 s. Real four-Launcher runs: 0.7 s for both.

### Why Launchers still feel weaker than Legacy (unchanged, for Stefan to decide)

1. **Cadence (Dynasty, on purpose since `e77a96ba7`):** one pair every 12.3 s, against 5.76 s in Legacy (2.1×).
2. **Scatter (Dynasty):** rockets land up to about 1.06 tiles off, against at most about 0.64 in Legacy. Before
   `873c130ef`, 1.0.758 used a quarter of Dynasty's scatter by mistake; fixing that is why 1x1 turrets are hit
   22–39% instead of 73–85%.
3. **Half damage to units (our default, approved by Stefan 2026-09-29):** CityBalance does 37 at the centre
   instead of 75. Per rocket against a Tank at 9 tiles: now 6.5, with "Original Dune II damage" 13.6, Dynasty
   13.2, Legacy 17.8 (at 6 tiles: 9.0, 19.1, Dynasty 19.6).

One Launcher killing a Tank at 9 tiles (modelled): now 188 s, Original damage 87 s, Legacy 30 s; a Rocket Turret:
now 75 s, Legacy 7.6 s. Real four-Launcher kills of a Tank: 25.3 s at 6 tiles (12.8 s with Original damage),
54 s at 9 tiles (25 s). At 3 tiles every version, Dynasty included, misses almost every rocket: none can go off
before about 6 tiles of flight.

Everything else matches Dynasty within sampling error: flight, scatter, the arming distance, steering, detonation
and blast size.

## Tests

- `launcher_accuracy_probe` launch-heading check: real Launchers (both rockets of the pair), Deviators and a
  Combat Tank fire through `UnitBase::attack` at all four targets, 3 ranges and 8 directions. Every rocket's launch
  heading must equal the direction to the target's centre (288 rockets; on 90 of them the centre and the nearest
  tile give different headings), and every Tank shell must still fly to the nearest tile (96 shells, 48 of them
  where nearest ≠ centre). It also checks each rocket's damage against the target's measured health loss.
- Test commit `ddd00458613f63749dd374c52c5aecbd7f3cba39` (parent 4172763b8), job
  `20261130T020402-launcher-centre-aim-v1-f1c005`: 12/12 PASS on aws at 02:16 (launcher_accuracy_probe,
  projectile_mechanics/combat/continuation, weapon_reload_probe, quantbot_air-defense_{vanilla,dunecity,Dune2R},
  quantbot_enemy_proximity, turret_drill_save, cross_platform_city_medium and _units_off). The city goldens did not
  move, so there is no repin.
- Red control `0e01a450c` (the probe without the change), job `20261130T020402-launcher-centre-aim-control-8cdab0`:
  FAIL, "A Launcher rocket did not launch at the target's centre: windtrap_2x2 range 3 direction 0 heading 192
  want 186".

Not verified: a full real `cmake` configure of build-int with the new registration (the integrator runs it at
landing); Deviator rockets' hit rate (only their launch heading is checked; a Deviator rocket does not damage
buildings anyway); Tornie content.

## Sources

- **Dune Dynasty** (`gameflorist/dunedynasty` at `4469449c`): scatter and arming `src/unit.c#L2381-L2389`, step
  limit `#L343`, detonation `#L1745-L1770`; `src/tools/coord.c#L347-L370` (`Tile_MoveByRandom`); damage
  `src/map.c#L453`, `#L484`, `#L555`; firing and reload `src/script/unit.c#L641`, `#L712`, `#L719`, `#L724`;
  Launcher stats `src/table/unitinfo.c#L601-L603`; rocket stats `#L1476`, `#L1482-L1483`, `#L1490`; aim at a
  building's centre `src/tools/encoded_index.c#L216`.
- **OpenDUNE** (`5b3905d5`), same rules: `src/unit.c#L1985-L1993`, `#L114`, `#L205-L215`, `#L1419-L1444`;
  `src/tile.c#L306-L325`; `src/map.c#L427-L431`, `#L501`; `src/script/unit.c#L626`, `#L683`, `#L687`;
  `src/table/unitinfo.c#L591-L593`, `#L1454`; `src/tools.c#L173`.
- **Dune Legacy** on SourceForge (`3f68ac17d152505837ba1918e0f5f42f8ce202ee`): `src/Bullet.cpp#l72-l73`,
  `#l156-l157`, `#l333`, `#l407`; `src/Map.cpp#l201-l212`; `src/units/UnitBase.cpp#l196`, `#l225-l227`.
