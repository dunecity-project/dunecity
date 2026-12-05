# QuantBot team knowledge and native order foundation

`FogHonestSightings` remains **default 0**. This pair adds shared team memory for tactical danger and limits native target acquisition and held locks for orders actually issued by QuantBot. It does **not** make every QuantBot planner fog-honest: raid, air-strike, objective, base-defence, statistics and city roots still need migration. A default-1 decision requires a proper fog-ON strength sample after those roots migrate.

## Knowledge and player control

With fog on, current enemy sightings require an explored, unfogged tile for the team. Mobile contacts retain their last legitimately observed position and value until expiry. Buildings remain remembered as last seen; a hidden change is not a new observation. Own/allied information and the public roster remain available. Fog off retains the legacy decision path.

Native authority follows the accepted order's actual issuer, not its house or attack mode. Human and ambiguous older orders remain unclaimed. Scheduled commands and mixed unit queues retain Human/QuantBot/Unknown provenance through saves and seat replacement. A rejected hidden-target command cannot clear a human queue, HOLD stance, formation or transport request. Projectile homing after firing remains shared weapon physics and is unchanged.

## Save compatibility: 9925

The pair uses **one save-format bump, 9924 → 9925**, for persistent team knowledge and accepted-order provenance. Current saves require a build that supports 9925; older builds cannot load them. Older saves remain supported and initialize the new knowledge/provenance state without guessing the origin of ambiguous orders.

The same bump fixes a pre-existing saved-game animation discontinuity. Structure animation bounds, current frame, counter and placement timer now survive a current-format save/load. Observer runtime 11 preserves the same state and still reads runtime 9 and 10. Older save formats keep their original load initialization.

Save/replay command-manager records retain accepted provenance. `Command` and `CommandList` network payloads are unchanged; the integrator owns the release's protocol and release-note review. The private legacy-input CMake registration and personal saves are qualification material only and must not be landed.

## Observed results

Native product source: `8ab78177e52a2e1d3e9e3c2b2dd6b1da14099b38`, following prerequisite `9088795e3896a7c2d723e15b8fcb8c302dbd9f07`. These are targeted observations, not a whole-bot strength verdict.

Fog-ON Bottle Neck, Hard, Harkonnen seed 42, both physical starts:

| Mode / candidate start | OFF | ON | Peak native missions / held locks, ON |
|---|---|---|---:|
| Vanilla / Player 1 | Win | Loss | 18 / 7 |
| Vanilla / Player 2 | Loss | Loss | 13 / 7 |
| DuneCity / Player 1 | Win | Time limit | 44 / 24 |
| DuneCity / Player 2 | Loss | Loss | 7 / 6 |

The four treated games changed **2 wins / 2 losses → 0 wins / 3 losses / 1 limit** against their controls. That direction needs watching; four treated games are too few for a strength conclusion. The limited city game still harvested 26,408 spice, sent two hunts/two waves and reached year 15 with 90 zones; the limit is not recorded as a win or proof of a stall.

All 16 declared fog/flag/mode/start keys reconciled. All four fog-OFF pairs matched every sampled and final world digest. Native authority activated in all four treated fog games and remained absent in the 12 controls and all 16 opponents. Previously accepted unchanged tactical-stage evidence covers 96 games and 24 fog-OFF identity pairs separately.

The fixed active-Fighter performance case maintained 323 units through 64 warmup and 512 measured cycles per arm. Six interleaved process-CPU ON/OFF ratios were `0.980152, 0.861738, 0.981689, 1.006146, 0.988580, 0.946706`: median `0.980920`, range `0.861738–1.006146`, CPU medians OFF/ON `35.066/34.544 ms`. This meets the requested approximately 1.10 limit for that case, not a universal speedup claim. Shared load was retained; clocks never control simulation.

## Targeted qualification and limits

Actual queue wait/report receipts on the product above:

- `20261205T191405-fog-native-r14-boundary-f03593`: **3/3 passed** — native assertions, scope/cost and the affected sparse command-history consumer.
- `20261205T191816-fog-foundation-r15-lean16-2ae5a5`: **6/6 passed** — team assertions, all three `quantbot_air-defense_*` cases and the 16 declared games.
- Current-format live versus saved continuation matched complete world/mission trajectories and every structure animation frame over 1,600 cycles, for two ordinary loads and one observer load, with actual animation advancement.
- Exact historical 9924 and genuine 9854 files, unchanged with their original pinned content, matched the unchanged 9924 product's loaded and 600-cycle semantic world, command-schedule and animation observations. Baseline job `20261205T192413-fog-save-baseline9924-c1cb9f`: **1/1 passed**. Candidate/older-fixture job `20261205T192623-fog-save-candidate9925-78a096`: **2/2 passed**. Private instrumentation refs `2517e6d5dd` and `8e6e7346c8` change tests only and are excluded from landing.

Compact evidence is under `outputs/quantbot-fog-honest-20261205/`: the qualified-pair and consolidated hand-over manifests bind immutable source/queue receipts, measurements and separate feature/private qualification patches. No default flip, model/API games, AWS run, public push or installation is claimed here.

## Consolidated test surface

The test-only successor retains the same product code. Net nonblank test/support growth fell **2,919 → 1,934 lines**, with a covering `Test-Budget` trailer. Component/object/byte-offset diagnostics, one-off profiles, repeated save/scope/cost trajectories and reporting-only match telemetry were removed. The separate command probe and duplicate team-scope mode were removed; the established match CLI remains unchanged.

| Independent contract | Retained real-path scenario |
|---|---|
| Visible acquisition, hidden primary/secondary/air locks | `acquiredCombatAndSecondary`, `airLocks`, `rapidAntiAir` |
| Hidden-live/dead noninterference | `hiddenLiveDeathEquivalence` |
| Remembered value/position, expiry, empty-footprint disproof | `coverageAndLifetime` |
| Allied sharing, unrelated isolation, hidden capture | `alliedSightAndCapture` |
| Actual capture/death authority release | `alliedRosterAndRelease` |
| Complete world/mission/animation save continuation | `persistentMissionRoundtrip`, with native animation advancement |
| Genuine legacy load remains unclaimed | `pre9925LoadsUnclaimed` |
| Scheduled/mixed-order origin survives replacement | `savedPendingInput`, `retiredPartnerOriginsOnLoad`, `networkAndReplayOrigins` |
| Hidden rejection preserves human orders and transport | `commandAcceptanceAndIsolation`, with visible positive controls |
| Patrol/full-queue, constructor and malformed input | `patrolInsertionAndRotation`, Palace registration, malformed command/authority controls |
| Real HUNT progress without an unseen object target | `emptyEnemyHuntProgress` |
| Fog-OFF identity and fixed large-army cost | `largeArmyPerformance` and the match harness's complete sampled/final pair comparison |

The compact match harness still declares all four maps, both modes, three difficulties, both seeded factions and starts, and fog/flag arms. Its 16-game joined selection retained all original final digests, digest-sample counts and outcomes. Full intermediate fog-OFF equality is enforced inside each cell; cross-harness intermediate digest values are not separately retained in the summary rows. The default remains 0 until the remaining roots and a proper fog-ON strength sample are complete.
