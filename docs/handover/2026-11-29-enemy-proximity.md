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
- `buildingSiteDanger` (cached, 246 zone-growth form) now also carries the Rocket Turret range grid.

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
`quantbot_enemy_proximity` places an own Rocket Turret where one enemy turret reaches and refuses one where two do.
