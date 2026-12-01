# EnemyProximitySoftPenalty (protocol 197, QuantBot switch, default 0, Air dev ON)

Stefan, 2026-11-29: "penalise a little like pollution for building near enemy buildings. but you can build next
to enemy buildings see the save noman. they dont build near each other but turrets cant target buildings anyway
so they should be fine to".

## Cause, from the save (noman-20261129.dls, build 188, Dune City mod revision 95bb…, archived data only)

`tests/ai/enemy-gap-audit.py` loads the save headless and, before play, asks `QuantBot::findPlaceLocation` for
R/C/I zones and a Wind Trap with one safety input removed at a time (`ENEMY_GAP_ABLATION`), and classifies
every legal 2x2 origin within 3 tiles of an enemy building (`ENEMY_GAP_CENSUS`). Results:
`~/Documents/projects/dunecity-results/enemy-gap-noman-v2` (job 20261129T110108-job-fabe62).

- The rule: the site threat in `findPlaceLocation` (`TacticalSafetyPolicy::ordinarySiteUnderFireAllowed`,
  protocol 141). Every observed enemy weapon whose reach (range + 2) covers a footprint adds 100. Two or more
  refuse the site; one ranks it after every safe site. Enemy Gun and Rocket Turrets line every front.
- Census: in all four AI houses, every legal site within 3 tiles of an enemy building was under heavy fire
  (`clear=0`; house 1: 147 of 147, house 4: 87 of 87, house 5: 108 of 120 plus 12 recent-loss, house 7: 8 of 8).
- Ablation, OFF: house 1's R zone goes 33 tiles from the enemy (danger 0); without turret danger it goes 8 tiles
  away. House 4 has no R/C site at all; without turret danger it gets one 5 tiles from the enemy. Recent-loss
  danger and the score did not move the choice toward the enemy on their own.
- Turrets cannot fire on buildings while match rule Turrets Can Fire On Buildings is off (the default; the save
  has it off), so their danger to a building site is not real.
- Not the cause: build range, the old -10 enemy-border tile score (off since 141), IndustrySeparation.
  Remaining (unchanged, military): enemy units' and other attackers' danger; most near-enemy sites stay
  under that fire at the load (`heavy_fire_without_turrets`), but it moves with the units.

## Change (switch ON)

- `QuantBot::buildingSiteDanger` / `siteDangerAt`: a building site's threat leaves out observed enemy Gun/Rocket
  Turrets that cannot fire on buildings (`TacticalSafetyPolicy::turretSparesBuildings`, only while the match rule
  is off). Turrets, walls and Nuclear Plants keep `dangerAt`. Used by the placement search and the yard's
  placement re-check. The grid is stamped from the world as it stands now, with and without the spared
  turrets; whatever the cached `tacticalDanger` (up to 2 s old) holds beyond today's full stamp is added back.
  A turret missing from a stale cache therefore never cancels another attacker's fire (Integrator review;
  probe step 3b), and the result is a pure function of the world plus the saved grid: no new saved state.
- `TacticalSafetyPolicy::enemyProximityPenalty`: 20 per tile within 5 tiles of an enemy building (walls
  excluded), 100 when touching. That is the size of the pollution term on a lot beside industry
  (`residentialCommercialEnvironmentScore`, 3 per point).
- `ENEMY_PROXIMITY: event=placed ... in_turret_reach=1` is the activation line (`activation-events.json`).

## Acceptance

| Request line | Test | Measured | Result |
|---|---|---|---|
| a zone may be built next to an enemy building | `quantbot_enemy_proximity` (4P DuneCity, real yard) | ON: the finished Residential zone placed touching the enemy Wind Trap under 2 enemy Rocket Turrets; OFF holds it | PASS (20261129T111312-ctest-e34de9, d3ea357d) |
| "penalise a little like pollution" | `quantbot_enemy_proximity` | ON vs OFF score of the touching site differs by exactly 100 | PASS (same job) |
| turrets that can fire on buildings still count | `quantbot_enemy_proximity` | ON refuses the site with the rule on | PASS (same job) |
| noman: cities expand into the gap (10 game minutes) | `enemy-gap-audit.py` on noman | new buildings touching an enemy building: ON 48, OFF 2; within 3 tiles: ON 128, OFF 4; new buildings ON 432, OFF 303; ENEMY_PROXIMITY events 467 (263 in turret reach) | ON expands |
| existing placement/separation/strategy | quantbot_enemy_border_site, quantbot_held_site_threat, quantbot_police_placement, tile_non_infantry_lookup, quantbot_strategy, quantbot_redevelop_low_save, genome contracts, activation report | 9 of 9 passed (20261129T105538-ctest-1da953) | PASS |

Not verified: OFF/ON outcome over many games (no score study run); Air GUI play.

## Follow-up: turrets never make a building site dangerous, for every AI (2026-11-29)

Stefan, asked "Should the AI build under turrets that can fire on buildings?": "yes"; then "turn it on by
default i dont need an option for it - i want it on for the ai". The turret part is now a game rule with no
switch: `buildingSiteDanger`/`siteDangerAt` leave out observed enemy Gun and Rocket Turrets for every AI,
whether or not match rule Turrets Can Fire On Buildings is on (`TacticalSafetyPolicy::siteIgnoresAttacker`).
Turrets, walls and Nuclear Plants keep `dangerAt`; enemy units and other attackers still count. The 20-a-tile
proximity penalty stays behind `EnemyProximitySoftPenalty` (default 0).

`quantbot_enemy_proximity` changed expectations (Stefan's words above): with the turrets, the site is taken
with the switch OFF and ON and with the fire-on-buildings rule off and on; the stale-picture Tanks still keep
it refused OFF and ON; the real yard path now runs with the switch OFF and the rule on, and places the zone
on the site touching the enemy building.

Fix (2026-11-29, after 245): 245 applied the "today's stamps plus the cached excess" grid to every tile, so with no
turret near a site it still differed from `tacticalDanger` (it added attackers' current positions). That changed
placements in every game and failed `economy_first_variant_A` (zones placed by minute 10: 3 vs 13, against 28 vs 11
before 245). Controls on `economy_first`: turret exemption off but the 245 grid kept, 3 vs 13 (unchanged, so not the
turret rule); site danger read from `tacticalDanger` as before 245, 28 vs 11. The grid now equals `tacticalDanger`
except on tiles an observed enemy Gun or Rocket Turret reaches now, which keep the 245 turret-free stamp.

## Replaced: enemy Rocket Turret range (2026-11-29, after 246)

Stefan: "ok so don't build buildings in range of enemy rocket turrets. apart from rocket turrets. you can build
rocket turrets offensively - our creeping maginot line". Every AI, no switch:
- No building (zones included; roads and concrete are not buildings) is placed with a footprint tile within an
  observed enemy Rocket Turret's weapon range, measured as the turret measures a target (blockDistance to the
  closest footprint tile). Enforced in `findPlaceLocation`, the yard's pre-stored site re-check, a final guard
  before every yard placement (`enemy_rocket_turret_range`), Gun Turret searches, beachhead zone sites and MCV
  deployment. Held buildings that accept threatened ground still never take such a site.
- A Rocket Turret may be placed inside that range.
- Outside the range a Rocket Turret adds no site danger. Enemy Gun Turrets are back to their pre-245 danger.
- The range grid is `rocketTurretCover` (cached on the observed enemy Rocket Turrets alone); `buildingSiteDanger`
  (cached, 246 zone-growth form) copies it for searches that also score danger.

`quantbot_enemy_proximity` retargeted, quoting him: a zone inside two enemy Rocket Turrets' range is refused
(switch OFF/ON, fire rule off/on) and, on the real yard path, not placed on its planned site; an own Rocket Turret
is placed inside that range; two Gun Turrets refuse the site; two Rocket Turrets whose stamp covers the site but
whose range does not reach it leave it taken, and the real yard path places the zone there.

Addition (Stefan): "but place rocket turrets only where you can only be hit by one enemy rocket turret, not more
than one". An AI Rocket Turret site within range of two or more observed enemy Rocket Turrets is refused, in every
turret search (front and drill masses, city, perimeter, cluster, air-raid, airport guard, threat, core, covered
defence, beachhead, colonist), the front/beachhead order checks, the colonist placement and the yard's final guard.
AiPlanBuilding plans are covered too: the engine places a finished plan on its plot by itself, past the yard's
guard, so `planBuilding` refuses a banned plot and `managePlans` drops a plan at once when an enemy Rocket Turret
comes to reach its plot (`AI_PLAN ... event=dropped reason=enemy_rocket_turret_range`). Before this, Stefan's slow
save showed zones placed under up to seven visible enemy Rocket Turrets through planned plots.
`quantbot_enemy_proximity` orders an own Rocket Turret on a buildable tile two enemy turrets reach (refused), then,
with one of them gone, on the same tile (placed), where a zone or Gun Turret is still banned.

### Results (landed a9c913d9a, protocol 252; test commit 1a54f9987 on 56297ce43)

Targeted `20261130T001739-rtrange-rebased-f8a74d`: 41/42. Passed include `quantbot_enemy_proximity`,
`quantbot_plan_building`, `zone_garrison_real_game` (A7 raids [3,2,2]; red on base 56297ce43, [2,0,3]),
`quantbot_strategy`, `economy_first` and variants A-E, `quantbot_air-defense_*`, `turret_front_probe`,
`cross_platform_city_medium(_units_off)`, `quantbot_redevelop_low_save`. Red: `turret_drill_save` 247 vs control
247, red on base too (269 vs 271). Perf `eight_cpu_p99` 1.518 (base 1.502), 1.534 on a first run.

`quantbot_redevelop_low_save` expectation changed (Main approved, quoting the rule above): the rule leaves fewer
legal Industrial sites on this save (relocate_no_site 9 vs 0, no_clear_site 11 vs 3), so 2 moves instead of 6
(need 2, was 3; reads need 2, one per move). New assertion: no move lands in enemy Rocket Turret range
(`REDEVELOP ... rocket_cover`), 0 of 2.

Stefan's slow save (minute 77.6, 10 minutes on, 3 replicates, all AI houses, no repair-under-fire rule):

| measure | base 56297ce43 | with the rule |
|---|---|---|
| value placed in enemy turret range | 127,050 | 5,167 |
| non-Rocket-Turret buildings placed in visible Rocket Turret range | (not counted) | 0 |
| structures lost | 1,258 | 409 |
| structure value lost | 185,733 | 64,750 |
| repair on structures hit in the last 5 s | 85,548 | 53,931 |
| credits gained | -1,843 | -10,228 |
| structure value gained | 7,583 | 15,700 |
| units lost (value) | 232,590 | 268,950 |
| Dune score gained | 3,964 | 3,234 |

Jobs: `20261130T003120-rtrange-audit-base56297-57c0ec`, `20261130T003107-rtrange-audit-rebased-cd9334`. Before
the plan fix the same audit showed 93 zones and 28 two-turret Rocket Turrets placed in visible range; after, 0.

Not verified: human-visible play on the Air; games where the AI cannot see the turret (the rule reads observed
turrets only).
