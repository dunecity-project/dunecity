# Garrisons and the AI military value limit; InfantryCap — 2026-11-29

## Current rule (protocol 183; supersedes 171/174)

Stefan, 2026-11-29: "make garrisons count to mvalue limit but cap troopers at 25% of army".

- **Garrisons count again, unconditionally.** Garrison occupants count toward the AI military value limit, exactly as they did before 171. `garrisonedMilitaryValue()` and its build-budget headroom are removed. `QuantBot::permitsPoliceReinforcement()` is back to its pre-171 body, so it walks no structures. That matters to the per-cycle police station path; see PerfFix. 174's composition fix is kept: `BuildPass.militaryValue` is still the whole army value.
- **InfantryCap**, set by `[Force Concentration] InfantryCap`, defaults to 0 and is on in the Air `DEV_SWITCHES`. It caps all AI infantry at 25% (`QuantBot::kInfantryCapPercent`) of the whole army military value. Infantry means Soldiers, Infantry and Infantry5 squads, Troopers, Troopers and Troopers5 squads, and Tornie Gas/Flame infantry. Garrisoned, carried and queued men all count. Army value is `militaryUnitValue()` plus military orders already in the AI's production queues, so several orders in one pass cannot overshoot the cap together.
  - The authoritative boundary is `QuantBot::doProduceItem`. Every controller's AI infantry order passes through it: the build pass, front garrison and capture-reserve training, levy, and infantry lanes. It refuses any order that would leave infantry above 25%. Each refusal increments `infantryCapBlocks_` (log only, not saved). An `INFANTRY_CAP: event=blocked` line is logged at most every 30 s per house.
  - Planners stop reserving cash for orders the cap would refuse: the infantry quota, the Trooper reserve, infantry-squad savings, lane backlog and levy.
  - Nothing fielded is removed. Above the cap the AI simply stops buying infantry. A unit leaving a garrison does not move the ratio, because garrisoned men are already counted.
  - Police reinforcement spawns are not purchases and are not capped.
- Lockstep: 171 introduced the exclusion, 174 moved it into budget headroom, and 183 reverts it and adds InfantryCap. Integrator assigns the numbers at landing. The save layout is unchanged (9910).

## Evidence

Test commit `c6d09668c283602148c4c6f12a59046ae2f3dd42` (parent `bb7747d8c`) and its data-only successor `e7206e8635cd`, which adds the archived Air mod revision. Queue job `20261129T053604-ctest-8eb70e` on aws-mel4 passed 6/6, green 2026-11-28T18:42:41Z.

| Case | Observed | Result |
|---|---|---|
| `garrison_military_cap_probe`, limit arms | 15 Troopers, worth 1500, at limit 1499. Garrisoned (15 occupants) and evacuated (0 occupants) arms both place 0 military orders. Plan budget = limit, and the plan's military and infantry values are 1500. | PASS |
| `garrison_military_cap_probe`, cap boundary | 15 garrisoned Troopers plus 4 Tanks, over 25%. A direct Trooper order is placed with the switch off and refused with it on. Refusals are counted and room is 0. After evacuation the ratio and men are unchanged and the order is still refused. | PASS |
| `garrison_military_cap_probe`, fill / full planner | Against 20 Tanks, orders are admitted until exactly 25%, and the next would exceed. With Infantry strategy and InfantryInMix over the cap, three `build()` passes give 0 infantry orders and other military orders > 0. | PASS |
| `zone_garrison_real_game` | A1–A12 PASS. A7 raid orders [4, 2, 3], 62 zones taken. | PASS |
| `police_reinforcement_limit`, `infantry_lanes_backlog_probe`, `strict_squad_orders_probe`, `genome_registry_contract` | Unchanged. | PASS |

### Stefan's save "2" (build f9e7536, protocol 175)

Stefan's report on this save: "troopers most of the men, no other units being built". `tests/ai/infantry-cap-save.py` continues the save for 5 minutes in two arms, both with his Air dev switches and the garrison revert: InfantryCap off and InfantryCap on. The save travels as a frozen `--game-options` `[Research Lab Save]`, SHA-256 `df5fa547…46ca`, and is not committed. The Air mod revision `003ae258` it pins is archived under `tests/saves/data/workshop/revisions`. Queue job `20261129T054003-infantry-cap-save2b-4efbf7` (source `e7206e8`): 2/2 passed.

| House | Infantry share at load | Troopers (garrisoned) | Off: infantry ordered / other military built | On: infantry ordered / other built / refusals |
|---|---|---|---|---|
| 0 | 73.3% | 850 (790) | 6 / 98 | 0 / 88 / 129 |
| 2 | 65.7% | 827 (791) | 12 / 108 | 0 / 110 / 96 |
| 3 | 70.6% | 874 (830) | 3 / 82 | 0 / 94 / 13 |
| 4 | 73.9% | 871 (818) | 8 / 136 | 0 / 130 / 306 |

- With the cap on, no house placed an infantry order while above the cap. The probe checks every cycle in which a production queue gains infantry, and found 0 violations. The 0–3 infantry "built" per house came from orders queued before the save was loaded. Every house built 88–130 other military units within 5 minutes.
- What drove the Troopers: 93–96% of each house's Troopers sat in zone garrisons. In the off arm, infantry orders (men, from `INFANTRY_ORDER ai=1`) came from these sources, matched against the garrison controller's `ZONE_GARRISON event=front_train`/`levy_train` lines:

| House | Front garrison | Capture reserve | Levy | Build pass |
|---|---|---|---|---|
| 0 | 13 | 5 | 0 | 0 |
| 2 | 17 | 7 | 12 | 0 |
| 3 | 5 | 1 | 3 | 0 |
| 4 | 18 | 6 | 0 | 0 |

  The garrison controller's front training was the main driver, followed by capture reserve and then levy. These three garrison paths account for every ordered man; the build pass's composition ordered none.

## Not verified

- With garrisons counting again, the off arm also builds other military units from this save. Neither arm reproduced "no other units being built" on build f9e7536. That build used the 171/174 exclusion, which this change removes, and the run did not replay it.
- No AWS qualifier run with InfantryCap on yet. Default-off behaviour is pre-171 behaviour plus 174's whole-army composition.
- The Tornie pricing path is covered by construction only, by mirroring `militaryUnitValue()`.
