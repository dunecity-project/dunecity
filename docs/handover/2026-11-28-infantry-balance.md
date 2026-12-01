# Infantry balance: measured alternatives to a cheap Soldier

Stefan, 2026-11-28: “infantry seem very bad compared to other units. if we were to reverse the cost change we made 60->30 earlier. what could we do to make them better. faster? more range? what would you recommend”.

## Acceptance and measurement contract

- Real headless game-cycle fights at exactly equal purchased credits: Soldier and Trooper against Trike, Quad, Tank, Launcher and each other, mirrored starts and fixed seeds, in open terrain and a city with actual zone footprints/road lanes.
- Both single-Soldier prices30 and60; squads remain three Soldiers for50 and three Troopers for200, so bundle-cost observations must not be labelled single-cost results.
- Every terminal casualty in those fights is accounted once: tracked crushing, a projectile's intended target killed by that impact (shot), or another victim of its blast (splash). Splash is not guessed from weapon names or from a radius band.
- Every tested variant proves its data reached the running game and its proximate effect happened: acquired/fire at extended sight/range, faster physical travel, or healthy infantry blocking a tracked vehicle and weakened infantry becoming crushable.
- Same-source24-seed `air-1v3` free-for-all arms retain placement scores, paired95% intervals, timeouts, infantry share and actual infantry use. A changed setting without infantry use is not an effective-arm result.
- The recommendation remains default-off and must be handed to the integrator with exact source/job/result identities. This is not broad release qualification or proof of an installed Air copy.

## Code-verified diagnosis

`TrackedUnit::checkPos` squashes infantry on the tile when the vehicle stops. `TrackedUnit::canPass` permits an enemy infantry-only tile; `UnitBase::engageTarget` deliberately drives a forced tracked attack onto infantry. The normal no-argument `Tile::squash` destroys every infantry occupant, independent of HP. Crushing bypasses projectile damage.

Soldier uses `Bullet_ShellSmall`. Trooper uses that gun within two tiles and `Bullet_SmallRocket` further away; the ranged payload loses one integer quarter before launch, so configured5 becomes4. `Bullet::destroy` delivers these to `Map::damage`; `OrdinaryDamagePolicy` gives light guns and Trooper rockets the full centre payload, halved per quarter-tile band. There is no ordinary victim-armour matrix penalising infantry versus a vehicle. Centre hits are Soldier3, Trooper gun5/rocket4, Trike5, Quad7, Tank12 and Launcher37 in the shipped city-damage mode. Thus V5 is inapplicable, not an invented armour fix. Tornie's independent faction/research modifiers remain unchanged.

Target acquisition requires explored, unfogged target ground (`ObjectBase::isTileVisibleToSeeker`) as well as a visible target. Soldier/Trooper reveal only one tile while their weapons reach2/5; allied sight and the target's firing reveal can mask the deficit. Soldier's configured speed cap0.56 is half Trooper1.12; light-vehicle cap2.56 is4.57 times Soldier's and2.29 times Trooper's. These are cap ratios, not realised terrain/step speeds: Dynasty's terrain throttling and quantized movement affect actual travel. More speed does not by itself eliminate every kite opportunity.

Stefan's captured Air options have **Original Unit Damage=true**, **Fog of War=false** and **Start with Explored Map=true**. The first restores Tank25 and Launcher75 centre hits without increasing infantry's3/5/4; the latter two can remove the practical ground-sight bottleneck. Equal-credit probes use original damage but deliberately retain fog/unexplored ground to expose sight/contact mechanics. City probes have real buildings/roads but disable garrisons and disasters, isolating the purchased armies rather than granting free shelter. New AI arms retain the captured visibility/damage settings, enable garrisons and current AllUnits, and use the current Air script's seven switches on every seat: EconomyFirst, RepairReturnCheck, SquadOrders, InfantryLanes, InfantryInMix, GarrisonHold, AirliftColonists. The last two are an explicit change from the historical five-switch arms below; those old rows must not be pooled with the new study.

One all-price60 control game is played for each of24 seeds9461–9484. Each candidate plays all four possible candidate seats for every seed against three price60 controls (96 games/arm). Placement differences are paired with the corresponding control house/seed, averaged within seed, then bootstrapped as24 clusters. Infantry share uses the real emitted-single creation ledger and nominal unit value, not cash spent on discounted squad orders.

## Default-off switch

`ObjectData.ini` → `[Map Settings] InfantryBalanceVariant = N`, also supporting existing house suffixes such as `(A)`. Select before starting a new game.0 preserves all loaded values. Every supported nonzero arm sets single-Soldier price60; squad prices, HP, damage/reload and all unrelated modifiers are untouched. Supported selectors are0/7/1/2/3/6;4 and5 are rejected, never accepted as no-ops.

Tornie-family content does not apply these standard-content experiments, even when loading neutral vanilla blueprints with its custom roster disabled. An Air-copy template override must not rewrite those authors' balance. Current AllUnits availability/builder changes and the9907 garrison/collapse settings are preserved; infantry variants do not change those fields. The unsupported crush-rule experiment has been removed from production, leaving TrackedUnit and UnitBase unchanged.

| Selector | Isolated change |
|---|---|
| 0 | Current control: single Soldier30 |
| 7 | Old-price control: single Soldier60 |
| 1 | Soldier sight3, Trooper sight=weapon range5 |
| 2 | Both infantry speeds×1.5 |
| 3 | Soldier weapon range at least3 |
| 4/5 | Rejected: retired crush experiment / no applicable armour fix |
| 6 | Sight+speed+Soldier range candidate combination |

The sight request contains “View = Weapon range” and “Soldier2→3 view”, whereas shipped Soldier view is1. V1 deliberately tests the stronger explicit sight3 reading and Trooper5; it does not claim1→2 was measured. Crushing accounted for only0.033% of the observed Air baseline's infantry deaths, so V4 was retired and excluded from new research admissions. V6 is not called best until its measured result is compared with the isolated arms.

## State guarantees

| Property | Enforcement | Verification scope |
|---|---|---|
| OFF retains the existing blueprints and capability hash | Selector0 returns without mutation; no selector suffix enters the hash when all are0 | Fresh-load negative controls |
| Same saved ObjectData retains its rules | Selector bytes follow the complete9907 tail: healing time, collapse-damage percent, then selectors; save9909 guard, old saves default0 | Current/legacy ObjectData stream, hash, sentinel and strict-EOF fixtures |
| Existing9907 unit/collapse state remains intact | Append-only ObjectData suffix; no infantry feature changes to UnitBase or TrackedUnit | Historical research/formation/deviation/worm/garrison projections retained, not weakened |
| Observation does not change play | Nullable death observer; no RNG or heap state from observations; scoped intended-target identity | Every measured casualty reconciles with starting/surviving identities |

Protocol166 and save9909 are reserved for the current composition, based on canonical-mapping/per-game-hash HEAD `670c64157151b356a82a1c5ddb4328ac1707286b` and its gameplay ancestor `51cdb57747c2358f793f292cfe3d08b2d68e35c2`; AllUnits, capture/Hold and the landed Airlift guard are preserved. Final identifiers must remain monotonic when composed with independently landed changes. No borrowed MOD19 bits, whole-ObjectData overlays or production environment overrides are used. Earlier code/test results below are historical evidence, not qualification of this superseding composition.

## Retained pilot evidence and qualification boundary

Production rules are frozen at `d3cc0c3610e081ae57631e3248c116a3e34ca25c`, based on `2659756454dcc6ab4f6a3308058f9683e49eb732`; later commits repair only the experiment harness and its documentation.

The completed **pilot**, not the requested full experiment, contains80 validated single-purchase fights: Soldier versus Trike/Tank, seeds11/22, mirrored starts, both terrains and contact/guard/forced-crush orders. Its retained source is `83ff6d95a88d319291faa0a407bac95b281e3d99`. The overall pilot job `20261128T200509-infantry-native-pilot-83-f4ffcf` failed its squad cases: an independent power bill contaminated setup accounting, and concurrent activation invocations shared mutable output paths. Both causes are repaired in `4aaa4cba3e34742effe059f098f06d49e58384d6`; they must not be described as a passing full pilot.

Ordinary contact/guard Soldier deaths were shot1724(72.29%), splash661(27.71%), crushed0. Deliberately forced tracked attacks caused shot157(21.81%), splash42(5.83%), crushed521(72.36%). This qualifies V4 as a forced-assault diagnostic, not as proof that ordinary AI losses are mainly crushing.

| Pilot control | Open exchange [seed95%] | City exchange [seed95%] | City wins |
|---|---:|---:|---:|
| Soldier30 (selector0) |0.052 [0.052,0.052]|2.043 [1.918,2.182]|15/16|
| Soldier60 (selector7) |0.000 [0.000,0.000]|0.354 [0.344,0.365]|0/16|

Exchange is enemy destroyed credits / own destroyed credits, pooling Trike/Tank and contact/guard only. These intervals have just two independent seeds, not24. The underlying fight/summary CSVs and input-log hashes are in `/Users/stefan/Documents/projects/outputs/infantry-balance-20261128/native-pilot-83/`. The full Trooper/Quad/Launcher/infantry-pair matrix and variant exchanges are not completed by this pilot.

Real activation at source `953bb0be47d7247be68d71c84f00b5dacc954091` passed job `20261128T200133-infantry-activation-953-4ad44a`. Observed eight-tile travel was Soldier2289→1544 cycles and Trooper1170→798; extended-sight controls acquired/fired0→6 shots, and the three-tile Soldier range control fired0→7 shots. The repaired-source qualification `20261128T201802-infantry-paid-qualification-4a-e9b1f6` passed all3 selected tests: real activation plus real paid Soldier/open/Trike and Trooper/city/Tank squad exchanges. Its20 validated fights and5 summary groups are retained under `/Users/stefan/Documents/projects/outputs/infantry-balance-20261128/native-qualification-4a/`. This is narrow harness qualification, not a completed variant matrix.

The600 scheduled Air games use the same frozen production source and exact captured Air options. Their placement-score intervals and infantry shares must come from completed result rows, never submission success:

| Arm | Queue job |
|---|---|
| Soldier60 baseline,24 games | `20261128T195412-infantry-b60-d3-8e87e7` |
| Current Soldier30,96 games | `20261128T195412-infantry-v0-d3-193208` |
| V1,96 games | `20261128T195412-infantry-v1-d3-df14cf` |
| V2,96 games | `20261128T195412-infantry-v2-d3-1dbf21` |
| V3,96 games | `20261128T195412-infantry-v3-d3-9ade38` |
| V4,96 games | `20261128T201716-infantry-v4-d3-1bb724` |
| V6,96 games | `20261128T195413-infantry-v6-d3-c1f03d` |

Their result root is `/Users/stefan/Documents/projects/outputs/infantry-balance-20261128/d3cc0c3610/`, children `b60`, `v0`, `v1`, `v2`, `v3`, `v4`, `v6`. `tests/ai/infantry-balance-report.py` validates the complete24-seed/four-seat schedule and identities before reporting. `tests/units/run-infantry-balance-probe.py --collect <retained-ctest-job-directories> --output-dir <results-directory>` reconstructs native evidence without rerunning games. No variant is yet a measured winner or authorised Air enablement.

## Collected Air artifact-isolation failure

The24 baseline games and96-game V2/V6 arms subsequently completed and explicit `dunecity-queue wait` calls succeeded. The wrapper's exit2 came from an incorrect automatic CTest follow-up (`no ctest job`), not a game failure. The baseline has24 game rows with no recorded errors,7 winners and17 games reaching the80-minute horizon.

The fail-closed scorecard nevertheless rejects these results: `probe_hash` has three values within each arm, although source/config/options/map/content identities are constant. Baseline per-attempt `COLLECTED.json` records `aws` for `.0.f98674` (probe `5880f135…`), `aws-mel4` for `.4.07caba` (`27b0e310…`) and `aws-mel2` for `.23.c458ab` (`ab04ca8d…`). These manifests live below the baseline's `cluster-evidence/20261128T195412-infantry-b60-d3-8e87e7.*` directories. ClusterInfra's audit confirms a Main-authorized operator extension of these initially aws-only jobs to aws-mel2/aws-mel4 at20:00:39; `aws` is not a group alias, and the scheduler did not silently violate the original filter.

The incorrect follower was reported as a tooling issue; the initial host-filter issue report was corrected after the operator audit. ClusterInfra is mapping the three worker artifacts. The native-binary identity gate and retained evidence remain intact; no resubmission, score waiver or evidence rewrite was authorised. Completed games alone do not establish a valid paired score interval, infantry-share comparison or winning variant under the declared experiment contract.

All600 scheduled games are now collected: baseline24 and96 each for V0/V1/V2/V3/V4/V6, each covering24 seeds, with zero recorded game errors. All except V4 contain three binary identities; V4 contains one. The complete scorecard remains unaccepted under the unchanged identity gate.

The raw24-game price60 baseline observed98,856 infantry losses: shot73,448(74.298%), splash24,874(25.162%), crushed33(0.033%), other/unclassified501(0.507%). This descriptive event tally is not a cross-artifact treatment comparison. It does not support crushing as the main infantry weakness in the captured Air AI setting.

Mechanism counters show V1 extended-sight firing104,366 events and V3 extended-range firing24,238 events. V4 recorded2,154,639 protected-infantry pathability blocks but0 squash-skip events, with its protected-unit firing/survival counters0. Thus passability was exercised, not the full squash/follow-on-fire observation chain. No arm has a valid paired score interval, comparative infantry-share result or winning recommendation yet; the complete native variant matrix also remains unrun.

## Current-source qualification and reproducible rerun

- Frozen gameplay/test source: `cf1e2b40ff7afa0a6dce769e02d795be10facb30`, based on `670c64157151b356a82a1c5ddb4328ac1707286b`, including the canonical staging-path mapping and actual-binary provenance fixes.
- Qualified **14/14** in `20261128T230728-infantry-166-compat-v3-637a58`: real activation; current and historical strict ObjectData/save projections; save-compat; full save roundtrip; garrison; research; formation; projectile mechanics/continuation; wrapper lifecycle; both Civ resolutions; and real paid-squad fights.
- Protocol **166**, save **9909**. Selectors follow both existing garrison-heal and collapse-damage fields; values 4/5 reject. Standard OFF and custom/historical loaded data remain unchanged. No UnitBase or TrackedUnit rule changes.
- Integrator landed the cumulative feature as `8c2be0f5e1fdb8caf6ef840b6dccc48fea09e183`; selector 0/Air OFF remains unchanged. Scores from the frozen study are not qualification or score evidence for that newer combined source.
- Three explicit-host native witnesses passed (jobs `20261128T230728-infantry-166-native-aws-v3-c9707a`, `20261128T230728-infantry-166-native-aws-mel2-v3-7fd9bd`, `20261128T230728-infantry-166-native-aws-mel4-v3-a6cbc6`). Their duplicate fights agree and share actual binary SHA256 `08b6f105d5ea1f1d14e4be945ccea3d4b1027a966e2af153b4ebe0744bbdc951`.
- Three actual AI witnesses have identical probe SHA256 `527709fa2bf97fb2f3e245f9d61f6b85a528ddbdb213198e817d6eb95d45c392`, identical seed-9461 state digest, and zero game errors.
- Those initial one-minute AI witnesses revealed **All Units OFF**, despite city UI defaults. They are setup/byte proofs only and cannot be scored as current-Air arms. The generic headless options constructor needs the city default explicitly selected when the legacy Air options snapshot omits the key.
- Corrected setup `20261128T231618-infantry-166-current-options-61a9ef` observes **all_units=1, garrison=1, observing=1**, all seven current Air switches, and all four real Soldier60/Trooper100 startup tables. Probe SHA remains identical. Final runtime options SHA256 is `8f23d650290573126fee93e1410d75f2e759a246fc9a6bcf82bdb4aa23dae8ff`.
- Every full arm uses the same frozen `outputs/infantry-balance-20261128/r166-cf1e2b40ff/air-current-game-options.ini`, explicitly enabling All Units and Garrisoning. The harness now also supplies the missing All Units city default for infantry-labelled studies, while preserving an explicitly supplied value, just as it does for Garrisoning.
- Full native matrix: `20261128T231556-infantry-native-full-166-fd318a`, six modes, eight mirrored seeds, 720 shards/6,912 fights. Forced crush and paid squads remain separate diagnostics.
- Full AI arms use seeds 9461–9484 and all three workers: control `20261128T232142-infantry-166-b60-1c27fd` (24 games); V1 `20261128T232142-infantry-166-v1-0654cb`; V2 `20261128T232142-infantry-166-v2-a7877e`; V3 `20261128T232142-infantry-166-v3-b2df27`; V6 `20261128T232142-infantry-166-v6-550362`; price30 reference `20261128T232142-infantry-166-v0-61e63c` (96 games each, candidate rotated through every seat for every seed).
- Results root: `outputs/infantry-balance-20261128/r166-cf1e2b40ff/`. Earlier 600-game mixed-artifact results are never pooled, scored, backfilled or used to relax the strict source/options/map/content/actual-binary gate.

## Completed current-source native measurements

`20261128T231556-infantry-native-full-166-fd318a` passed **720/720** shards, **6,912 fights**, on aws/aws-mel2/aws-mel4 in 35m56s. Every row has source `cf1e2b40ff7afa0a6dce769e02d795be10facb30` and actual native binary `08b6f105d5ea1f1d14e4be945ccea3d4b1027a966e2af153b4ebe0744bbdc951`. Every prescribed casualty reconciles exactly to shot, splash or crushed.

Primary table: 1,800 credits each; Soldier/Trooper versus Trike, Quad, Tank and Launcher; 128 fights per unit/terrain/mode; eight seed clusters with mirrored positions; half HuntToward contact and half holding infantry AreaGuard against approaching opponents. City has eight real 2x2 blocks for **each** side plus roads, not an infantry-only fortress; garrisoning and city disasters/economy are disabled. This measures these actual navigation/targeting encounters, not a stationary armour-only DPS calculation. Exchange is prescribed enemy credits destroyed / prescribed own credits destroyed; surviving partial-HP credit damage is separate.

| Mode | Soldier price | Soldier open / city exchange | Trooper open / city exchange | Paid Soldier pack open / city exchange |
|---|---:|---:|---:|---:|
| 0 current | 30 | 0.275 / 2.873 | 0.120 / 3.444 | 0.257 / 4.813 |
| 7 control | 60 | 0.040 / 0.696 | 0.120 / 3.444 | 0.257 / 4.813 |
| 1 sight | 60 | 0.042 / 0.699 | 0.127 / 3.434 | 0.327 / 5.135 |
| 2 speed | 60 | 0.167 / 0.651 | 0.230 / 1.276 | 0.562 / 6.508 |
| 3 Soldier range | 60 | 0.028 / 1.041 | 0.120 / 3.429 | 0.946 / 9.832 |
| 6 combined | 60 | 0.133 / 1.107 | 0.238 / 1.284 | 1.328 / 22.737 |

Paid-pack diagnostics use real builder payment/deployment at unchanged 3 Soldiers/50 and 3 Troopers/200; their two opponents are Trikes and Tanks, so those columns are **not** the four-opponent single-purchase aggregate. Trooper-pack city exchange changes from 4.488 to 1.386 with speed and 1.332 with the combination. A blanket speed increase is therefore not a universally beneficial stat change in these city encounters.

Price30 Soldiers win 26/128 open and 127/128 city fights; price60 control wins 5/128 and 32/128. Troopers win 7/128 open and 124/128 city in both controls. Current-source 95% seed-cluster intervals: Soldier30 0.247–0.298 open, 2.806–2.934 city; Soldier60 0.008–0.072 open, 0.685–0.707 city. Complete variant intervals, win rates, partial-HP values and exact scope are in `native-analysis.json`; all opponent/infantry-duel/forced-assault rows and 432 group summaries are in `native-full/fights.csv` and `native-full/summary.csv`.

Price60 normal vehicle encounters: **9,692** infantry deaths, shot **7,420 (76.558%)**, splash **2,272 (23.442%)**, crushed **0**. Price30: **12,578**, shot **9,374 (74.527%)**, splash **3,204 (25.473%)**, crushed **0**. Artificial forced tracked assaults are separate: price60 shot356/splash421/crushed2,295 of3,072 (74.707% crushed); price30 shot488/splash502/crushed4,002 of4,992 (80.168% crushed). Forced assaults prove the mechanic, not its ordinary-game prevalence.

Code diagnosis: standard DuneCity has no infantry-versus-vehicle armour multiplier to repair. `OrdinaryDamagePolicy` applies the same target-independent quarter-tile falloff; Soldier payload3 becomes3/1/0/0 across its four bands. A Trooper uses payload5 up close but subtracts `damage/4` beyond two tiles, giving payload4 rockets. Original Unit Damage is ON in both these native tests and the frozen Air options. Tracked units can path onto enemy infantry and squash them at full health; HP is not a crush threshold. View1 is real, but it is not a blanket one-tile targeting cap: Guard/Hold scan weapon range, Ambush scans view, and visibility still matters under fog. The Air study is fog OFF/explored ON. Raw MaxSpeed is terrain/road/formation adjusted in the engine.

## Completed AI control and read-only scorecard corrections

Control `20261128T232142-infantry-166-b60-1c27fd` completed **24/24**, zero errors, all 24 declared seeds and 96 complete house observations. It retains exact source `cf1`, actual probe `527709…45c392`, options `8f23…e8ff`, and actual All Units/Garrisoning/observer ON with all seven Air switches. Mean placement is **−0.151**, seed-bootstrap 95% **[−0.180, −0.117]**; **20/24** games reach the 80-minute timeout, so placement comparisons must retain the censored/draw scoring rather than invent winners.

Actual control infantry losses, including free escapees: **77,469**, intended-shot **47,893 (61.822%)**, splash **29,387 (37.934%)**, crushed **11 (0.0142%)**, other/unclassified **178 (0.230%)**. This independently confirms that crush immunity is not a useful priority.

The legacy-named CSV fields `infantry_created`/`units_created` come from initial armies plus `House::getNumBuiltItems` factory/starport completions, not a census of every later spawned escapee. `BuilderBase` reports each actually emitted squad member, while free building/vehicle escapees do not use that completion path. Control completion counts are **9,631 infantry / 42,357 units (22.738%)**; their nominal catalogue-value share is **4.091%**, not cash spending. Losses include free escapees and therefore need not be bounded by completion counts. Actual observed-men/hit counters, not completion counts, establish mechanism use.

The read-only scorecard now takes `--game-options` for the exact frozen common INI and reproduces the harness's missing-key defaults. This fixes its stale legacy-input hash expectation; it does **not** waive source, actual binary, config, map, content, complete-seed/seat schedule, startup-table, actual-option-bit or effect gates. The corrected current-source control passes the complete reader using the declared frozen `air-current-game-options.ini`. No raw rows, accepted job arguments, game source, pairings or outcomes are changed or replayed. The helper's separately tested legacy-input default proof remains distinct from this study.

## Completed canonical cohort and recommendation (2026-11-29)

All six jobs completed: **504 games, zero game failures**, source `cf1e2b40ff7afa0a6dce769e02d795be10facb30`, identical actual AI probe `527709fa2bf97fb2f3e245f9d61f6b85a528ddbdb213198e817d6eb95d45c392` on all three AWS hosts. Every arm passed the strict source/binary/options/map/content, four-seat rotation, startup-data, seven-Air-flag and actual-effect gates. The fixed input remains `r166-cf1e2b40ff/air-current-game-options.ini`, rendered SHA `8f23d650290573126fee93e1410d75f2e759a246fc9a6bcf82bdb4aa23dae8ff`; these are not scores for the later combined staging HEAD.

The control has 24 seeds and four house observations per seed. Each candidate has 96 games: one candidate and three price-60 controls, rotating through all four houses for each of the same 24 seeds. Scores are `match_score` placement, not infantry duel win rates; higher is better. Four same-seed/house comparisons are averaged before the 24-seed bootstrap (2,000 draws, 95% intervals). The 80-game-minute caps are retained as censored placement results, not invented victories.

| Arm | AI score [95% CI] | Paired difference vs 60 [95% CI] | Infantry body completion share | Capped games |
|---|---|---|---|---|
| 0: current Soldier 30 | -0.141 [-0.248, -0.035] | +0.010 [-0.101, +0.118] | 22.34% | 76/96 |
| 7: Soldier 60 only | -0.151 [-0.180, -0.117] | control | 22.74% | 20/24 |
| 1: view 3/5, Soldier 60 | -0.141 [-0.214, -0.060] | +0.010 [-0.057, +0.086] | 21.61% | 86/96 |
| 2: both infantry speeds +50%, Soldier 60 | -0.179 [-0.270, -0.077] | -0.028 [-0.127, +0.082] | 23.72% | 81/96 |
| 3: Soldier range 3, price 60 | -0.216 [-0.297, -0.141] | -0.065 [-0.141, +0.009] | 22.04% | 79/96 |
| 6: view, speed and range combined, Soldier 60 | -0.166 [-0.260, -0.065] | -0.015 [-0.110, +0.087] | 20.79% | 84/96 |

No candidate has a statistically established AI-score improvement. **Recommendation: retain default 0 and Soldier 30; if Stefan wants to trial the price-60 rollback, choose opt-in variant 1 (sight only), not a blanket speed/range combination.** Variant 1 has the best price-60 point estimate, but its +0.010 difference is not proof of a win. Its single-body native exchanges remain close to control: Soldier open/city 0.042/0.699 versus 0.040/0.696, Trooper 0.127/3.434 versus 0.120/3.444. It does not compensate for doubling the single Soldier's price, and it should not be advertised as doing so.

The alternatives have material tradeoffs, not a universal buff. Speed improves the native open-ground Soldier/Trooper exchange to 0.167/0.230 but lowers this fixture's Trooper city exchange from 3.444 to 1.276. Soldier range 3 improves the paid three-Soldier squad open exchange against Trikes/Tanks from 0.257 to 0.946; the combined mode reaches 1.328, but its city squad exchange jumps from 4.813 to 22.737. The range-only arm has the worst AI point estimate. Those paid squad prices remain 50/200 in every arm, so changing a single Soldier's catalogue price is not the same as changing squad purchase cost.

Native city results are fixture-specific, not neutral-role rankings: contact and own AreaGuard versus enemy HuntToward are pooled, with mirrored macro positions but without swapping the order roles. Even identical Trooper/Trooper controls win 32/32 city fights (16 contact, 16 guard), compared with 8/32 on open ground; open contact alone is exactly 8/16 with exchange 1.000. The same fixture is used for every variant. All 44 price-30/60 per-opponent/terrain cells, their win counts and exchange intervals are retained in `native-price-matchups.json`; the full six-mode detail remains `native-full/summary.csv` and `native-full/fights.csv`. Do not infer a general city balance multiplier from the pooled ratios.

The completed control's infantry losses, including free escapees, are **47,893 intended shots (61.822%), 29,387 splash (37.934%), 11 crushed (0.014%), and 178 other/unclassified (0.230%)**, total 77,469. The regular native vehicle fights have zero prescribed infantry crush deaths at either price; forced run-over diagnostics are separate. There is no standard target-armour penalty to repair, so no variant 5; crushing is not the measured main cause, so no variant 4.

Additional code diagnosis: `UnitBase::destroy()` and `StructureBase::destroy()` spawn ordinary Soldier escapees at **half maximum health: 10 HP**, not the fresh Soldier's 20 HP. This can contribute to the perception that infantry melt; it is not a measured estimate of what proportion of losses came from crews. The AI observer explicitly counts Soldier/Trooper actors only, not Colonists. Guard/Hold acquisition uses weapon range despite view 1, and the Air input has fog disabled, so view 1 is not a universal one-tile firing cap. Ordinary Soldier damage is not reduced specifically against vehicles; Trooper long-range rockets reduce the payload from 5 to 4 before the ordinary spatial falloff.

Air trial handoff: in `[Map Settings]`, set `InfantryBalanceVariant = 1` for a **new game** after the qualified feature build is available. This sets Soldier 60/view 3 and Trooper view 5, leaving their speed, damage and weapon ranges unchanged. Public/default configuration remains `0`; old saved games retain their saved rules. This document records a recommended opt-in, not a claim that the Air copy was enabled.

Full retained outputs: `/Users/stefan/Documents/projects/outputs/infantry-balance-20261128/r166-cf1e2b40ff/{ai-scorecard.txt,ai-analysis.json,native-analysis.json,native-price-matchups.json,native-full/}`. Reproduce the scorecard with `tests/ai/infantry-balance-report.py --baseline <root>/b60 --game-options <root>/air-current-game-options.ini --candidate 0=<root>/v0 --candidate 1=<root>/v1 --candidate 2=<root>/v2 --candidate 3=<root>/v3 --candidate 6=<root>/v6`.

Completed job IDs (common prefix `20261128T232142-infantry-166-`): control `b60-1c27fd`, current-price reference `v0-61e63c`, sight `v1-0654cb`, speed `v2-a7877e`, range `v3-b2df27`, combination `v6-550362`. Native matrix: `20261128T231556-infantry-native-full-166-fd318a` (720/720 CTest cases, 6,912 actual fights); focused compatibility/mechanics: `20261128T230728-infantry-166-compat-v3-637a58` (14/14).

