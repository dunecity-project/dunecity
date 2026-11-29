# AiPlanBuilding: planned buildings count as standing services (no switch; AiPlanBuilding on only) — 2026-11-29

Stefan, 2026-11-29, with save `police-20261129.dls` and a screenshot of six police stations side by side: "it seems
to plan but not think about what is already being planned to be built so it builds 5 police in same spot".

## Cause

A building a yard plans (AiPlanBuilding) never entered `QuantBot::reservedStructures` (`placeYardChoice`:
`if (!asPlan) reservedStructures[...]`). About 40 coverage and need checks read only that map. A planned building
kept other buildings off its plot, but it counted as no coverage. Every next yard (AiParallelYards) in
`selectCityServiceInvestment` still saw the district's crime, with no overlap penalty from the planned station, and
planned another station on the next free plot. Rocket turret cover, turret need, park terrain and landmark checks had
the same gap.

## Change

- `QuantBot::plannedStructures()` returns the ordinary-order sites (`reservedStructures`, keyed by yard) plus every
  plan the house's yards hold (key `kPlannedPlot`, which matches no yard, so a yard that plans again counts its own
  earlier plans). Plots that failed (Retry Planned Placement off) are left out. It reads the yard queues through the
  existing per-cycle `housePlans` cache and adds no saved state.
- With AiPlanBuilding off it returns exactly `reservedStructures`, so default games behave as before.
- Every coverage and need check reads it:
  - Police: overlap penalty, coverage field, committed cost, the station-exists test and first-police readiness.
  - Rocket turrets: city, front, perimeter, air-raid, airport-guard and palace-guard sites, cluster counts, core and
    ground-threat cover, and the turret coverage map.
  - Also park terrain and parks, landmark centres and palace districts, beachhead and colonisation cover, the airlift
    site, ground access and exits, and the placement cache key.
- Still read from `reservedStructures` alone: lookups by yard ID, the pass purge, save/load, and the overlap checks
  that already included plans.
- No save format change and no new switch. AI behaviour changes only with AiPlanBuilding on (Air dev ON). The
  integrator decides whether that needs a lockstep protocol number.

## Evidence

Test commits are parented on staging `56297ce43`.
- Fix: `297184242fa2031c87d6ba9fa648fe3129749592`, ref
  `refs/test/omp-01a22741-fc9e-709e-9eac-0ab3f6aba41a-PlanDuplicates2/plan-services-fix3`.
- Base: `7b71b99ed59717a1f9e08b5667a3fdb20b980d12`, `plan-services-base3`. It has the probe and harness without the
  fix.

| Request line | Test | Result |
|---|---|---|
| "builds 5 police in same spot" | `quantbot_plan_services`: three yards, two 24-tile districts on Alkozeltser 4, dangerous crime at four homes each. The first yard plans a station on the homes' road cross. The second yard and the empty district's yard want none. Once the second district fills, its yard plans one station there and the remaining yard wants no third. | Fix PASS. Base FAIL: the second yard planned another station at (32,93), next to the first at (30,93). |
| Plans count like orders | `quantbot_plan_services`: one station, then one rocket turret by the first yard, compared three ways (planned, ordered, absent). Measured: the whole police search, `findCityTurretPlaceLocation`, `coreCoverageShortfall` and `plannedParkTerrain` over the map. | Planned and ordered are identical. The ordered station stops the police choice (1 → 0). The ordered turret cuts core shortfall 8 → 7 and changes park terrain. |
| Stefan's save | `tests/ai/police-cluster-save.py`: 10 minutes from his save with his Air dev switches. Reports every AI house's standing, queued and planned police, and every new station site beside another station of the same house (same or neighbouring 6-tile police block). | See below. |
| No regressions | Targeted list (below). | 13/13 PASS |

The targeted list ran as queue job `20261130T001120-plansvc-fix3-0b695a` on aws, finishing 2026-11-30 00:15:08 AEDT:
`quantbot_plan_services`, `quantbot_plan_building`, `quantbot_police_placement`, `quantbot_police_budget`,
`quantbot_air-defense_{vanilla,dunecity,Dune2R}`, `quantbot_strategy`, `quantbot_cancel_stuck_build`,
`dunelegacy_tests`, `preplace_queue_tests`, `preplace_queue_probe` and `local_spectator_ordinary_round_trip`. The base
probe ran as job `20261130T001120-plansvc-base3-fe41bf` and failed, as expected.

### Stefan's save `police-20261129.dls`

- Inputs: SHA-256 `09bff9ef…8580`, 8 AI houses, every house with AiPlanBuilding active. It is not committed; it
  travels as a frozen `--game-options` input. The Air mod revision `87ad8bd9` it pins is archived under
  `tests/saves/data/workshop/revisions`, with only its 4 changed configuration files.
- Jobs: `20261130T000609-police-save-base2-e5192e` (base, FAIL as expected) and
  `20261130T000615-police-save-fix2-520f26` (fix, PASS). They ran on `1feb19c00`/`91f536d7f`, which have the same fix
  and harness code as the commits above; only the plan-services probe differs.

| | Police at load: standing + planned | After 10 min: standing + planned | Station sites added | Added beside another station |
|---|---|---|---|---|
| Base | 274 + 7 | 267 + 0 | 36 (7 of 8 houses) | **27** (7 houses; house 6: 9, house 0: 8) |
| Fix | 274 + 7 | 254 + 1 | 4 (2 houses) | **0** |

- At load, 387 pairs of one house's stations already stood in the same or neighbouring police block (largest group
  9); the original clusters are in the save.
- An earlier pair of runs on parent `00a0fa6f5` (`20261129T233625-police-save-base-0feec8` and
  `20261129T233631-police-save-fix-872a10`) gave: base 39 sites added, 23 beside another station; fix 6 added, 0
  beside another.
- Every house planned 216–559 buildings in each arm (`AI_PLAN event=planned`).

## Deviations and notes

- `quantbot_strategy` failed on parent `00a0fa6f5` and on the first fix commit with identical numbers (Specials
  mean_bps −13). It passes on `56297ce43` with and without the fix, so it is not related to this change.
- The test commit adds a CTest registration (`quantbot_plan_services`). The integrator's full real configure of
  `build-int` applies before handoff or push.
- Both arms lose standing stations over the 10 minutes: base 274 → 267 with up to 36 new sites, fix 274 → 254 with
  4. The cause of the losses was not examined; that the save's fighting destroys them is an inference.

## Not verified

- Not run in Stefan's GUI build or on his Air.
- No AWS qualifier run with AiPlanBuilding on.
- The equivalence is checked for police and rocket turrets. The other changed readers (parks, landmarks, beachhead,
  colonisation, airlift, ground access) share the accessor but have no case of their own.
