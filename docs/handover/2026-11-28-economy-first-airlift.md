# Economy-first AI and MCV colony airlift — 2026-11-28

## Stefan's requirements and decisions

- Escape the low/no-spice poverty trap while retaining the old behavior by default.
- “MCVs may expand whenever”; leave home only when it has room for fewer than four more usable 2×2 buildings. Aim for one yard per ten free 2×2 spots, capped at nine and respecting the lobby limit.
- On opening unit spend: “try different things”. Compare A–E in one default-OFF build; do not equate an implementation gate with an experiment's growth outcome.
- The purpose hold includes planned, unbought MCVs, opening zones and Palaces: three Palaces plus nineteen zones in the first three minutes. Keep base probe expectations unchanged.
- With Manual Carryall Drops enabled, carry an away-bound MCV and hold a real, paid Rocket Turret for the new yard. With it disabled, drive the MCV and keep the turret until deployment. This switch must work independently of EconomyFirst.
- Count real flights, MCV losses before deployment (air/ground), powered new-yard protection within ten simulated seconds, OFF-arm flights, and paid material/factory time held.
- The enemy-within-twelve-tiles caution was not requested. It was removed: trips delayed by that extra rule = **0**. This is not a claim that no launch had nearby enemies.
- Report actual turret position relative to the new yard and nearest enemy. The retained geometry trace measures the nearest enemy **structure**, not moving units; distances are rounded octile tile distances.

## Implementation and boundaries

A is canonical EconomyFirst. Pacing/turret variants and AirliftColonists remain shipped-default OFF. Air development-copy opt-ins are explicit playtest settings, not shipped-default or winner promotion.

| Arm | Unit pacing | Rocket Turrets |
|---|---|---|
| A | none | ordinary policy |
| B | all non-MCV unit commitments | scheduled |
| C | all non-MCV unit commitments | ordinary policy |
| D | none | scheduled |
| E | Starport-only commitments | ordinary policy |

The unit commitment ceiling is 3,850 by minute three and 8,050 by minute ten; it is then released. Visible hostile air releases emergency Rocket infantry before the pacing gate. Ground emergencies retain the existing release. Scheduled Rocket admission follows zero before minute three, 29 by minute ten, 50 by twenty, and 77 by thirty-one. These are admission ceilings, not promises that an underfunded or defeated AI can finish the quota.

Opening “spend” below means **factory-valued accepted non-MCV unit order commitments**, not actual credits already paid. Cancellations, queue progress and Starport discounts make these different accounting concepts. All producible unit-ID families are classified; appended structures are not treated as units.

Airlift reuses the saved job/supplier fields, with explicit Preparing → owned ground material → flight → deployed-yard material phases. Ordinary paid home work finishes before the supplier becomes a colony supplier. Retargets and supplier replacement reset ownership before choosing another supplier. A booked, not-yet-picked-up flight is canceled if its paid supplier disappears; an already airborne MCV is not unsafely dropped. Legal diagonal +3,+3 reservations remain owned, and deployment retargeting does not forfeit paid material. Cancellation releases only the mission's material. Existing power and legal-placement checks still apply.

The real-engine probe uses genuine production, pickup, movement and deployment—no teleport, fabricated completed turret or inserted successful state. It covers the OFF arm, manual-drops-OFF ground mode, independent ON flight, and EconomyFirst-ON flight; retarget/busy-home, supplier destruction before pickup, square-corner reservation, and exact supplier save/reload are required witnesses.

## Qualification policy

Default-OFF and canonical A remain strict. B–E gates require activation, exact admission curves, emergency air Rocket release and clean execution. Original immediate-production probe assertions are retained and their designed conflicts are reported by name rather than rewritten or treated as runtime errors. Signals, sanitizer errors and unrecognized failures never count as designed conflicts. Growth misses are separately reported and disqualify recommendation, not implementation correctness.

| Arm | Named designed conflicts | Growth probe outcome |
|---|---:|---|
| A | 0 | strict base and all regressions pass |
| B | 5 | 30 zones vs OFF 7 |
| C | 3 | 11 vs 7, required 17: **one miss; disqualified** |
| D | 2 | 19 vs 7 |
| E | 3 | 68 vs 7 |

Conflicts: ordinary MCV first-factory ranking (B/C/E); Easy/Medium first-factory import priority (B/C/E); Brutal unlimited immediate production/import (B/C/E); funded immediate Rocket protection (B/D); and reinforce-on turret-front deadline before the schedule's minute-three opening (B/D). The original names/messages are retained in the qualification output. B/D additionally witness `accepted=77 placed=1 rejected=6 met=1` in the real-engine scheduled-curve probe.

## Experimental method

The Air benchmark is explicitly **“air-1v3 map, FFA rotation”**, not allied 1v3. Stefan's Air playtest is the real allied-1v3 observation; these FFA results do not substitute for it. Each A–E map arm uses seeds 9441–9464 and four house rotations: 96 cases, one candidate versus three OFF controls. All are Brutal. Air duration is ninety simulated minutes; BigCityLife is 120. AWS research priority is ten.

Score is the candidate's placing score minus the mean of its three OFF controls. First average the four rotations per seed, then bootstrap the 24 seed means for the 95% interval. All completed cases are included: never condition the score on surviving, meeting the footprint target or firing a preferred mechanic. Five-arm intervals are exploratory and not multiplicity-adjusted. Mechanical activations are explicit positive counts; an arbitrary 50%-of-games footprint threshold is not a qualification rule.

MCV loss is tracked by native assigned-ID birth/deploy/lost events, with in-flight versus ground state at destruction. The historical 51/221 (23%, 25 last recorded hits by Ornithopters) is contextual evidence, not a matched control for these FFA cohorts. In particular, many newly produced MCVs deploy at home. A zero observed loss is reported as 0/N, not proof of zero true risk or a meaningful [0,0] risk interval.

Holding cost uses the native `wait_s` on each actual placement/release, which floors that episode to seconds; closed totals are reported as a lower bound and an exclusive upper bound one second per episode higher. Nominal credit-value seconds use observed Rocket order prices from the same game/house. Open episodes and ready markers superseded without an end event are separately censored, never bridged into a later paid item or imputed to game end. Turret protection uses all away deployments as its denominator, not just successful placements. Real outward flights and away-bound/deployed cohorts are reported separately.

## Observed scoped green receipts

| Test source | Job | Actual result | Scope |
|---|---|---:|---|
| `bcfa78d3f13f35f09d21947606b1e7ba118cca58` | `20261128T160351-ctest-534eb0` | 14/14 | default-OFF AI regression set |
| `1ef0bcd77133fe093ac561677d41026a9e2145a9` | `20261128T170800-ctest-cf1e6d` | 2/2 | policy and exact current/9905-prefix persistence |
| `12778396f76d041389edc25ba2324d3627da8e0d` | `20261128T173906-ctest-897e6a` | 3/3 | canonical A, full A regressions and registry; emergency visible-air Rocket release |
| `f828560bda29dd39c0b4d7a62a41480819e9e760` | `20261128T183019-ctest-8d54c0` | 2/2 | literal scheduled turret curve and B |
| `b7fe5f334eb00345def526e7eba0272eeb4ce004` | `20261128T194811-ctest-d7e1c7` | 6/6 | strict base plus A/B/C/D/E qualification; counted named designed conflicts; C growth miss remains disqualifying |
| `1530c6ef7c4f436dc3fdf3e9637987d20bc6b027` | `20261128T202815-ctest-aa7cbe` | 2/2 | ownership/retarget/source-loss physical regressions and strict base; protocol163 only |
| `4a11d608855bbef1d28aa4da3dc042b280ec94c0` | `20261128T204028-ctest-975e1c` | 2/2 | current protocol164 fixed-capture prefix: same physical MCV and strict base; terminal20:44:25AEDT after Air staging |
| `8e4ab2fe7e6401f8b9a92e311abc4a15cfdc4ebe` | `20261128T212738-ctest-7e04dd` | 2/2 | pre-pickup guard excludes actually lifted/landed MCVs; mandatory physical landed-reference regression plus strict base |
| `2bef12d5e9149810c0f286df2d9e802c354b906e` | `20261128T220425-ctest-aa0503` | 3/3 | original all-rock far fixture enforces one Yard/live far edge95 for12000cycles; direct turret plus strict A13/13 and E14/14 |

## Landing-guard follow-up qualification

The one-line guard correction is `8e4ab2fe7e6401f8b9a92e311abc4a15cfdc4ebe` (only the Airlift implementation and its existing MCV probe). Job `20261128T212738-ctest-7e04dd` actually passed **2/2** on aws-mel2: physical MCV 68.3 s and strict base EconomyFirst 128.2 s. It was handed to Integrator immediately for Stefan's already-enabled Air playtest.

The durable CTest log now retains the mandatory in-engine assertion witness:

```
CAMPAIGN_BALANCE_RESULT: probe=mcv_deployment outcome=passed colonist_flight_arms=2 colonist_ground_arms=1 colonies_covered=3 actual_landed_guard=1
```

This new regression never sets `lifted` or `landed` to manufacture success. It observes an actual carried MCV become active on the ground, injects only an unresolved supplier ID, and requires the real landing transition while the real paid material remains intact. It then restores that existing supplier reference and completes actual deployment and timely powered protection. The old condition would take the pre-pickup cancellation instead.

## The final 90-tile turret qualification blocker

The A/E final integration failures were both the unchanged `drill-far` zero-order assertion, not new pacing deviations. A retained diagnostic run proved that the bot had founded another Construction Yard at **(106,16), cycle 4289**, beside the enemy Yard at (110,30): live edge fourteen, so the production `edge <= 24` admission was correct. The private fixture's own comment promised no second Yard, but its 30,000 credits, repeated 5,000 top-up and instant construction did not enforce that premise.

The terrain-only diagnostic hypothesis was rejected: `e5b52bb...`, job `20261128T215130-ctest-50c28c`, failed the new live-edge invariant. `47771d591a661c9b1a7a371e77cdd7e2684f3441`, job `20261128T220013-ctest-931e4d`, retained the exact intrusive Yard/cycle witness. Neither red candidate was landed or treated as a pass.

Final fix **`2bef12d5e9149810c0f286df2d9e802c354b906e`** changes only the existing private turret fixture: retain its original all-rock map, set the existing lobby Yard cap to one only in the far case, and require that one-Yard/greater-than-existing-24-tile precondition throughout the entire original 12,000-cycle observation. The old zero-orders assertion and every positive/near test remain unchanged. No production suppression, distance relaxation or waiver was added.

Actual job **`20261128T220425-ctest-aa0503` passed 3/3**: direct turret front 75.7 s; A 212.3 s, **13/13** subchecks; E 211.8 s, **14/14** subchecks. The durable direct witness is `drill-far no drill order in 12000 cycles; live far edge at least 95`. Integrator and Main received the green fix immediately.

## Score artifact authority

The older `e49d7fad9ca3774b5db21511e88cb6a960586d9d` A–E multi-host runs do **not** establish a same-binary comparison: legacy CSVs omit `probe_hash`, and retained probes on mel2/mel4 actually differ in bytes. Do not infer a qualified winner from their raw score/footprint verdicts, and do not backfill a source SID as a binary hash. ClusterInfra traced the drift to generated diagnostic `__FILE__` staging paths, fixed prefix mapping, and added actual per-game SHA-256 recording; the three-host full-probe proof matched byte for byte.

The artifact-authoritative comparison source floor is `670c64157151b356a82a1c5ddb4328ac1707286b`; the composed feature/far-fixture source is `edad50e5eb68b0ab37061930c6756f53a0a3eea2`. Its exact admitted inputs/job IDs are in `outputs/air-game-20261128/canonical-edad50e5-admission.json` (under the projects output directory, not the repository). That file is explicitly an input ledger, **not a results or promotion claim**. Qualification requires one identical actual full `probe_hash` in every final game row, complete 24-seed/four-rotation panels and explicit mechanic activation. All three workers were declared at the new admission; accepted jobs are never widened.

The actual composed-source qualification is **15/15 passed**, job `20261128T220944-integrate-final15-repaired-p165-ec956f` on `edad50e5eb68b0ab37061930c6756f53a0a3eea2`: strict base, all A–E, force/strategy, power, persistence, UI/native coverage and turret-drill save checks. This is the Integrator-run scoped qualification whose saved report was read; it is not a claim that every repository test or release gate passes.

## Airlift observations: baseline before landing-guard fix

Pinned source: `4a11d608855bbef1d28aa4da3dc042b280ec94c0`. Each row is a complete 24-seed/four-rotation, 96-case comparison with one ON and three matched OFF controls. **Observed baseline, pre-landing-guard fix**; do not relabel it as a post-fix efficacy measurement.

| Profile / map | Actual outward flights / away-bound MCVs | Powered held turret ≤10 s / away deployments | All-MCV losses ON / OFF | Air / ground losses ON | Closed holding time; median / p95 | Open / superseded holds |
|---|---:|---:|---|---|---|---|
| EconomyFirst OFF / rs160 | 78/80 (97.5%) | 72/73 | 6/380 (1.58%) / 100/1079 (9.27%) | 0 / 6 | [1,461, 1,539) supplier-s; 12 / 29 s | 1 / 1 |
| EconomyFirst OFF / Air FFA | 23/23 (100.0%) | 22/22 | 0/84 (0.00%) / 15/271 (5.54%) | 0 / 0 | [293, 315) supplier-s; 12 / 17 s | 1 / 0 |

No OFF arm emitted an AirliftColonists flight request. This counts feature-requested flights, not a fabricated census of unrelated automatic transport. The physical OFF probe additionally demonstrates zero actual pickups with a free Carryall present. OFF `protected=0` in the trace means no callback from this feature; ordinary OFF turret placements were not spatially censused and must not be claimed absent.

In rs160, 70/72 turrets were nearer the closest hostile structure than their yard, one was at equal distance, and **one was farther**; median yard distance three tiles, maximum four. All were powered. This directional miss is reported, not hidden by the “placed” count. Geometry is in each artifact with actual turret/yard coordinates.

The rs160 baseline exposed one genuine landing-state edge: **166 further flight orders after a real pickup, all from one MCV out of 80 away-bound**. The pre-pickup supplier check also ran on an already landed passenger. The fix restricts it to `!job.lifted`; its new regression waits for a real pickup and actual landing, then injects only a stale supplier reference and requires the landing transition—not another pre-pickup cancellation. No physical success, completed turret or passenger location is fabricated. Native Air had zero such post-pickup reorders. Main explicitly authorized retaining these observed baseline arms and repeating only rs160 after the fix lands.

Observed Rocket commitment price was 250. The closed rs160 holding commitment lies in [365,250, 384,750) nominal credit-seconds; native Air [73,250, 78,750). These are capital-time opportunities, not credits permanently lost. Open/superseded episodes are not included in those closed bounds. The original elapsed-from-first-ready calculation was discarded because one source timer reset bridged two episodes; native `wait_s` is authoritative.

### Fixed rs160 confirmation and the EconomyFirst combination

Main authorized repeating only rs160 after the landing guard landed. Exact landed source `51cdb57747c2358f793f292cfe3d08b2d68e35c2`, job `20261128T213308-colonist-landing-confirm-rs160-07e5b3`: **96 unique cases, 24 seeds × four rotations, zero errors**. Post-real-lift reorders are **0, from zero MCVs**, versus the observed baseline's 166 from one. Flight share is **79/81 = 97.53%**, versus 78/80 = 97.50%; no loss of flight activation. All-native-MCV losses are **5/383 (all ground)** versus OFF **101/1077 (all ground)**. Powered protection within ten seconds is **73/75** away deployments. These remain explicitly observed fixed-source results, not retroactive same-binary authority for older un-hashed multi-host CSVs.

Closed ready-idle holding: **[1,260,1,338) supplier-seconds** across 78 closed episodes (four releases), median logged twelve seconds, p95 twenty-eight, one open and no superseded episodes. Every observed Rocket commitment was 250 credits: **[315,000,334,500) nominal credit-seconds**, not permanent cash loss. Full physical coordinates, deadlines and power witnesses are in `airlift-fixed-rs160-24seed-confirmation.json`.

The complete **EconomyFirst A + Air** observed baseline (`20261128T204028-colonist-current-economy-air-b2170d`, source 4a11d608...) also has 96 unique cases / 24 seeds / zero errors: one away-bound mission, one real flight and landing, then that MCV was lost on the ground before deployment. Thus **0 away deployments: protection is not measured in that natural arm**, not a fabricated 100% and not evidence of effectiveness with EconomyFirst. All-MCV losses ON 1/544 versus OFF 3/1632 (all ground). It held one paid turret for [27,28) seconds and released it. The mandatory real-engine EconomyFirst-ON flight/protection arm is positive; the natural Air opportunity count is simply too small for that efficacy claim.

Airlift ships default OFF and is not promoted by these observations. The signed Air playtest opt-in is Stefan's separate decision; staging is not an installed/deployed receipt.

The fixed rs160 deadline miss is explicit: seed9451/MCV1177 received a powered turret at18s, rather than the required10s; one further away deployment had no feature placement callback. Neither is counted as timely protection.

## Completed artifact-authoritative A–E study (collected 29 November)

The study is **complete: ten arms, 960 unique games, 24 seeds × four FFA rotations for every arm/map, zero failed/error cases**. Each game contains one candidate and three matched OFF control houses; this is not an additional all-OFF four-house match. All three declared workers ran the fixed source `edad50e5eb68b0ab37061930c6756f53a0a3eea2` at priority ten. **Every one of the 960 final `games.csv` rows records the same actual SHA-256**, `88613992fb3d7466b559e7b84719eceac11fd2f82c0d5ecc3bf237ad9a8eabf8`. No source SID or missing-hash backfill is used as artifact identity.

Exact complete-panel results, paired effects, activation, openings, MCV birth/outcome conservation and job IDs are in `outputs/air-game-20261128/economy-first-canonical-full-study.json`. The source and inputs are fixed; this complete result supersedes any older unqualified e49 score/verdict artifact.

Score effect is candidate placing score minus the mean of its three OFF controls, averaged over four rotations per seed. Intervals are 95% percentile intervals from 10,000 bootstrap samples of the **24 seed clusters**, fixed random seed 20261128 and numeric-sorted seed panel. All games are included without footprint/survival conditioning. These are not win-rate percentages; paired comparisons are exploratory and are not multiplicity-adjusted. Tiny floating-point residuals display as 0.000, not as evidence of strict positivity.

**Opening units are median factory-valued accepted non-MCV order commitments at minutes 3 / 10, not actual cash debited.** Matched-OFF fractions expose the remaining opening-spend shortfall rather than implying that A copies Stefan's 3,850 / 8,050 opening.

## Air map, FFA rotation

| Arm | Score effect [95% interval] | Units 3 / 10 min | Fraction of matched OFF | Mechanic activation | MCV losses / births |
|---|---|---:|---|---|---:|
| A | +0.168 [0.000, +0.338] | 18,300 / 20,925 | 90.5% / 84.4% | fire 96/96 | 1/503 |
| B | -0.536 [-0.693, -0.373] | 3,225 / 3,575 | 15.5% / 13.7% | fire 96/96; paced 96/96, violations 0; turret order/stand 86/81 | 1/824 |
| C | +0.254 [+0.073, +0.427] | 2,900 / 3,975 | 14.0% / 15.1% | fire 96/96; paced 96/96, violations 0 | 0/873 |
| D | -0.342 [-0.498, -0.170] | 18,525 / 19,975 | 91.6% / 80.4% | fire 96/96; turret order/stand 95/94 | 0/367 |
| E | +0.126 [-0.024, +0.288] | 12,225 / 13,925 | 59.9% / 54.8% | fire 96/96; paced 96/96, violations 0 | 2/614 |

## BigCityLife, FFA rotation

| Arm | Score effect [95% interval] | Units 3 / 10 min | Fraction of matched OFF | Mechanic activation | MCV losses / births |
|---|---|---:|---|---|---:|
| A | +0.230 [+0.114, +0.347] | 4,250 / 13,400 | 92.4% / 105.9% | fire 96/96 | 0/737 |
| B | +0.139 [+0.030, +0.247] | 3,200 / 7,800 | 68.8% / 62.2% | fire 96/96; paced 96/96, violations 0; turret order/stand 82/82 | 0/754 |
| C | +0.311 [+0.228, +0.389] | 3,200 / 7,800 | 68.8% / 61.9% | fire 96/96; paced 96/96, violations 0 | 0/893 |
| D | +0.062 [-0.021, +0.149] | 4,250 / 12,200 | 92.4% / 97.0% | fire 96/96; turret order/stand 85/84 | 0/765 |
| E | +0.240 [+0.152, +0.335] | 3,650 / 12,025 | 79.3% / 96.8% | fire 96/96; paced 94/96, violations 0 | 0/773 |

### Outcomes and the recommendation

**Recommend A as the canonical/first-playtest choice, not as a statistically proven universal winner, and do not enable the shipped-default switch.** A has the strongest eligible Air point estimate and a positive BigCityLife result without the extra pacing/turret schedules. C has the highest point estimate on both maps, but its current composed-source growth probe reports only **11 zones versus OFF 7 at minute ten**, short of the required OFF + 10: `misses=1 recommendation_eligible=0`, despite its 14/14 implementation gate. It is disqualified by that real outcome, not by designed immediate-production conflicts. E's corresponding growth probe is **68 versus 7, misses=0, recommendation_eligible=1**.

B and D are disqualified for the Air play recommendation by their negative Air game scores, not their five/two designed probe conflicts. E is a genuine eligible alternative: its BigCityLife point estimate exceeds A by only +0.010, with paired interval [−0.138, +0.157]; on Air E−A is −0.041 [−0.240, +0.166]. Neither comparison proves an A/E difference. A's own Air-versus-OFF interval touches zero. Thus “A still wins” means **A remains the recommended eligible compromise for Stefan's Air**, not that A ranks first on every map or beats E with statistical certainty.

| Arm − A | Air paired score effect [95%] | BigCityLife paired score effect [95%] |
|---|---|---|
| B | -0.703 [-0.888, -0.513] | -0.091 [-0.209, +0.024] |
| C | +0.087 [-0.139, +0.308] | +0.081 [-0.030, +0.192] |
| D | -0.510 [-0.693, -0.328] | -0.168 [-0.301, -0.031] |
| E | -0.041 [-0.240, +0.166] | +0.010 [-0.138, +0.157] |

The native footprint-goal flag is a reported outcome, never a substitute for activation or a survivor filter. Counts of games reaching that flag are:

| Arm | Air footprint-goal games | BigCityLife footprint-goal games |
|---|---:|---:|
| A | 37/96 | 0/96 |
| B | 41/96 | 20/96 |
| C | 57/96 | 29/96 |
| D | 29/96 | 0/96 |
| E | 55/96 | 1/96 |

EconomyFirst activated in 96/96 games in every arm/map. B/C pacing refused and accepted orders in 96/96 on both maps. E pacing refusals occurred in 96/96 Air and 94/96 BigCityLife games, while E pacing accepts occurred in 96/96 on both maps. Observed curve violations are zero. B scheduled/standing-turret game counts are 86/81 on Air and 82/82 in BigCityLife; D 95/94 and 85/84. The mandatory funded native curve still demonstrates 77 accepted Rocket Turrets; natural games are not falsely reported as meeting a quota they cannot fund.

All-native-MCV cohorts (not just away missions) are conserved by assigned birth ID. Losses shown below are all on the ground; unresolved live births at game end remain censored, not silently counted as deployed/successful. Zero observed losses does not establish zero risk.

| Arm | Map | Candidate losses / births | Matched OFF losses / births | Censored candidate / OFF |
|---|---|---:|---:|---:|
| A | Air FFA | 1/503 | 8/173 | 0 / 6 |
| A | BigCityLife FFA | 0/737 | 0/1151 | 0 / 23 |
| B | Air FFA | 1/824 | 12/190 | 0 / 9 |
| B | BigCityLife FFA | 0/754 | 1/1181 | 2 / 19 |
| C | Air FFA | 0/873 | 6/157 | 0 / 3 |
| C | BigCityLife FFA | 0/893 | 0/1189 | 14 / 25 |
| D | Air FFA | 0/367 | 14/235 | 0 / 10 |
| D | BigCityLife FFA | 0/765 | 0/1170 | 5 / 13 |
| E | Air FFA | 2/614 | 7/160 | 0 / 9 |
| E | BigCityLife FFA | 0/773 | 0/1133 | 0 / 15 |

### Completed game job receipts

| Arm | Air FFA job (96/96) | BigCityLife FFA job (96/96) |
|---|---|---|
| A | `20261128T221036-ef-canonical-a-air-1v3-a90d1e` | `20261128T221036-ef-canonical-a-bigcitylife-8648eb` |
| B | `20261128T221036-ef-canonical-b-air-1v3-a36417` | `20261128T221036-ef-canonical-b-bigcitylife-1bea73` |
| C | `20261128T221036-ef-canonical-c-air-1v3-b60511` | `20261128T221036-ef-canonical-c-bigcitylife-83ce86` |
| D | `20261128T221036-ef-canonical-d-air-1v3-755cb8` | `20261128T221036-ef-canonical-d-bigcitylife-785599` |
| E | `20261128T221036-ef-canonical-e-air-1v3-d8829a` | `20261128T221036-ef-canonical-e-bigcitylife-12cb58` |

The terminal native queue records show all ten jobs completed 96/96 with zero failures; each local panel additionally validates 96 unique game keys, exactly 24 × four seeds/rotations, four house results per game and complete telemetry. `dunecity-queue report` was attempted for every native job, but that command supports CTest jobs only and returns `no ctest job`; native completion is established by the terminal native job records and complete collected rows, not admission. This reporting limitation was filed rather than inventing a CTest receipt.

### Remaining limits, not hidden acceptance passes

- The Air benchmark is **air-1v3 map, FFA rotation**, not allied 1v3. Stefan's Air playtest is the real 1v3 check; this worker does not claim a current installed/playable Air receipt.
- A's opening commitments are 90.5% / 84.4% of matched OFF on Air, and 92.4% / 105.9% on BigCityLife; it does not halve early unit orders or reproduce Stefan's cash spend.
- Airlift's four statistical panels remain observations on their explicitly named source revisions; they lack the later canonical study's per-row cross-worker artifact proof. They are not retroactively called same-binary causal efficacy measurements.
- The fixed rs160 arm still has one 18-second protection miss and one missing feature callback (73/75 timely powered sites), plus one open hold. EconomyFirst + Air has zero natural away deployments, so its natural protection efficacy is unmeasured despite the mandatory real-engine ON probe.
- Historical MCV losses 51/221 (23%, 25 last hit by Ornithopters) are not a matched cohort for all-native-MCV birth counts. No claim that the historical 23% risk is eliminated follows from these measurements.
- The extra “enemy within 12 tiles” no-launch caution was removed: feature trips delayed by that unrequested rule are zero. This does not claim that no enemies came near home.
- Default switches remain OFF. Neither scoped 15/15 nor this experiment is whole-repository/release qualification.
